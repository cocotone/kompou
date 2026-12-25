#include "sign/Stage.h"

#include "core/Paths.h"
#include "core/Process.h"
#include "core/Text.h"
#include "sign/Sha256.h"

#include <choc/text/choc_JSON.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

std::string key(const std::string& id, const std::string& display) { return id + "\n" + display; }

Kind kindFromName(const std::string& s) {
    if (s == "pe") return Kind::Pe;
    if (s == "script") return Kind::Script;
    if (s == "msi") return Kind::Msi;
    if (s == "cab") return Kind::Cab;
    if (s == "macho") return Kind::MachO;
    if (s == "bundle") return Kind::Bundle;
    if (s == "pkg") return Kind::Pkg;
    if (s == "dmg") return Kind::Dmg;
    return Kind::None;
}

/// Warns about code that had entitlements before it was signed and has them no more (KOMPOU0426).
void warnLostEntitlements(const PlanEntry& e, const std::map<std::string, std::set<std::string>>& before, const std::string& path,
                          Diagnostics& d) {
    if (before.empty()) return;
    auto after = entitlementsOf(path, e.kind);
    for (auto& [file, keys] : before) {
        std::string lost;
        for (auto& k : keys)
            // Xcode gives it to builds for the debugger, and notarization refuses it.
            if (k != "com.apple.security.get-task-allow" && !after[file].count(k)) lost += (lost.empty() ? "" : ", ") + k;
        if (lost.empty()) continue;
        d.warning("KOMPOU0426", e.item.id, e.item.display + (file.empty() ? "" : "/" + file) + " lost its entitlements when it was signed: " + lost,
                  "What they allow (the microphone, for example) does not work in the package. The signers \"rcodesign\" and\n"
                  "\"apple\" keep entitlements; a command has to keep them itself (codesign: --preserve-metadata=entitlements).\n"
                  "See docs/signing.md, \"Entitlements\".");
    }
}

} // namespace

std::string treeSha256(const std::string& dir) {
    std::vector<std::string> lines;
    std::error_code ec;
    auto root = fs::u8path(dir);
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (it->is_symlink(ec))
            lines.push_back(it->path().lexically_relative(root).generic_u8string() + "\t-> " +
                            fs::read_symlink(it->path(), ec).generic_u8string() + "\n");
        else if (it->is_regular_file(ec))
            lines.push_back(it->path().lexically_relative(root).generic_u8string() + "\t" + sha256File(it->path().u8string()) + "\n");
    std::sort(lines.begin(), lines.end());
    std::string all;
    for (auto& l : lines) all += l;
    return sha256Hex(all);
}

namespace {

void folderError(Diagnostics& d, const std::string& dir, const std::string& what) {
    d.error("KOMPOU0417", dir, what, "Check the staging folder (-o / --staging / --payload): it must be writable, and a folder\n"
                                      "that is not empty must be a staging folder from an earlier run (it has kompou-stage.json).");
}

} // namespace

bool prepareStage(const ir::Package& pkg, const std::string& caHost, const std::string& dir, bool planOnly, Stage& out,
                  Diagnostics& d) {
    std::error_code ec;
    out.dir = fs::absolute(fs::u8path(dir), ec).lexically_normal().u8string();
    out.productName = pkg.product.name;
    out.productVersion = pkg.product.version;
    out.policy = pkg.signing;
    if (out.policy.description.empty()) out.policy.description = pkg.product.name;
    size_t errors = d.count(Severity::Error);
    out.entries = makePlan(candidates(pkg, caHost), pkg.signing, d);
    if (d.count(Severity::Error) != errors || planOnly) return d.count(Severity::Error) == errors;

    auto root = fs::u8path(out.dir);
    if (fs::exists(root, ec)) {
        bool empty = fs::is_directory(root, ec) && fs::directory_iterator(root, ec) == fs::directory_iterator();
        if (!empty && !fs::is_regular_file(root / kStageFile, ec)) {
            folderError(d, out.dir, "the staging folder " + out.dir + " is not empty and is not a staging folder");
            return false;
        }
        fs::remove_all(root / "files", ec);
        fs::remove(root / kStageFile, ec);
    }
    fs::create_directories(root, ec);
    for (size_t i = 0; i < out.entries.size(); ++i) {
        auto& e = out.entries[i];
        if (e.action == Action::Skip) continue;
        auto rel = fs::u8path(std::string("files/") + originName(e.item.origin) + "/" + std::to_string(i)) /
                   fs::u8path(e.item.source).filename();
        e.staged = rel.generic_u8string();
        fs::create_directories((root / rel).parent_path(), ec);
        fs::copy_file(fs::u8path(e.item.source), root / rel, fs::copy_options::overwrite_existing, ec);
        if (ec) {
            folderError(d, out.dir, "could not copy " + e.item.display + " into the staging folder: " + ec.message());
            return false;
        }
        // A read-only input stays read-only; its copy must be writable for the signing tool.
        fs::permissions(root / rel, fs::perms::owner_write, fs::perm_options::add, ec);
    }
    return writeStage(out, d);
}

bool writeStage(const Stage& s, Diagnostics& d) {
    auto root = choc::value::createObject("");
    root.addMember("format", "kompou-stage/1");
    root.addMember("target", s.target);
    auto product = choc::value::createObject("");
    product.addMember("name", s.productName);
    product.addMember("version", s.productVersion);
    root.addMember("product", product);
    auto policy = choc::value::createObject("");
    policy.addMember("description", s.policy.description);
    policy.addMember("url", s.policy.url);
    policy.addMember("alreadySigned", s.policy.alreadySigned);
    policy.addMember("verifyExternalCabinets", s.policy.verifyExternalCabinets);
    root.addMember("signing", policy);
    root.addMember("payloadSigned", s.payloadSigned);
    if (s.adHoc) root.addMember("adHoc", true);
    auto entries = choc::value::createEmptyArray();
    for (auto& e : s.entries) {
        auto x = choc::value::createObject("");
        x.addMember("origin", originName(e.item.origin));
        x.addMember("id", e.item.id);
        x.addMember("source", e.item.display);
        x.addMember("kind", kindName(e.kind));
        x.addMember("action", actionName(e.action));
        if (!e.reason.empty()) x.addMember("reason", e.reason);
        if (!e.sourceSha256.empty()) x.addMember("sourceSha256", e.sourceSha256);
        if (!e.staged.empty()) x.addMember("staged", e.staged);
        if (!e.signedSha256.empty()) x.addMember("signedSha256", e.signedSha256);
        if (!e.duplicateOf.empty()) x.addMember("duplicateOf", e.duplicateOf);
        if (e.replace) x.addMember("replace", true);
        if (e.append) x.addMember("append", true);
        if (!e.installPath.empty()) x.addMember("installPath", e.installPath);
        if (e.kind == Kind::Bundle) {
            auto files = choc::value::createEmptyArray();
            for (auto& f : e.bundleFiles) {
                auto y = choc::value::createObject("");
                y.addMember("path", f.path);
                y.addMember("sha256", f.sha256);
                if (!f.link.empty()) y.addMember("link", f.link);
                files.addArrayElement(y);
            }
            x.addMember("files", files);
        }
        entries.addArrayElement(x);
    }
    root.addMember("entries", entries);
    std::ofstream f(fs::u8path(s.dir) / kStageFile, std::ios::binary);
    f << choc::json::toString(root, true) << "\n";
    if (!f) {
        folderError(d, s.dir, "could not write " + (fs::u8path(s.dir) / kStageFile).u8string());
        return false;
    }
    return true;
}

bool readStage(const std::string& dir, Stage& s, Diagnostics& d) {
    std::error_code ec;
    s.dir = fs::absolute(fs::u8path(dir), ec).lexically_normal().u8string();
    auto path = fs::u8path(s.dir) / kStageFile;
    // The job that signs did not make this folder: a link in it would have any file of this computer read, signed or
    // overwritten. The links of macOS bundles are fine, they stay in their bundle.
    if (hasLinkBelow(fs::u8path(s.dir), kStageFile)) {
        folderError(d, s.dir, path.u8string() + " is a link");
        return false;
    }
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        folderError(d, s.dir, s.dir + " is not a staging folder (no " + kStageFile + ")");
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    try {
        auto root = choc::json::parse(ss.str());
        auto str = [](const choc::value::ValueView& v, const char* k) {
            return v.isObject() && v.hasObjectMember(k) && v[k].isString() ? std::string(v[k].getString()) : std::string();
        };
        if (str(root, "format") != "kompou-stage/1") throw std::runtime_error("unknown format (expected kompou-stage/1)");
        auto flag = [](const choc::value::ValueView& v, const char* k, bool def) {
            return v.isObject() && v.hasObjectMember(k) && v[k].isBool() ? v[k].getBool() : def;
        };
        s.target = str(root, "target");
        if (s.target.empty()) s.target = "msi";  // written before macOS packages
        if (s.target != "msi" && s.target != "pkg") throw std::runtime_error("unknown target " + s.target);
        s.adHoc = flag(root, "adHoc", false);
        s.productName = str(root["product"], "name");
        s.productVersion = str(root["product"], "version");
        auto p = root["signing"];
        s.policy.description = str(p, "description");
        s.policy.url = str(p, "url");
        s.policy.alreadySigned = str(p, "alreadySigned");
        s.policy.verifyExternalCabinets = flag(p, "verifyExternalCabinets", true);
        s.payloadSigned = flag(root, "payloadSigned", false);
        auto entries = root["entries"];
        for (uint32_t i = 0; entries.isArray() && i < entries.size(); ++i) {
            auto x = entries[i];
            PlanEntry e;
            std::string origin = str(x, "origin");
            e.item.origin = origin == "binary"   ? Origin::Binary
                            : origin == "cahost" ? Origin::CaHost
                            : origin == "bundle" ? Origin::Bundle
                                                 : Origin::File;
            e.item.id = str(x, "id");
            e.item.display = str(x, "source");
            e.kind = kindFromName(str(x, "kind"));
            std::string action = str(x, "action");
            e.action = action == "sign" ? Action::Sign : action == "copy" ? Action::Copy : Action::Skip;
            e.reason = str(x, "reason");
            e.sourceSha256 = str(x, "sourceSha256");
            e.staged = str(x, "staged");
            e.signedSha256 = str(x, "signedSha256");
            e.duplicateOf = str(x, "duplicateOf");
            e.replace = flag(x, "replace", false);
            e.append = flag(x, "append", false);
            e.installPath = str(x, "installPath");
            auto files = x["files"];
            for (uint32_t k = 0; files.isArray() && k < files.size(); ++k) {
                BundleFile bf{str(files[k], "path"), {}, str(files[k], "sha256"), str(files[k], "link")};
                auto rel = fs::u8path(bf.path).lexically_normal();
                if (bf.path.empty() || rel.is_absolute() || rel.has_root_name() || rel.begin()->u8string() == "..")
                    throw std::runtime_error("a file of a bundle points outside it");
                e.bundleFiles.push_back(std::move(bf));
            }
            // The staged path must stay inside the staging folder.
            if (!e.staged.empty()) {
                auto rel = fs::u8path(e.staged).lexically_normal();
                if (rel.is_absolute() || rel.has_root_name() || (!rel.empty() && rel.begin()->u8string() == ".."))
                    throw std::runtime_error("an entry points outside the staging folder");
                if (hasLinkBelow(fs::u8path(s.dir), rel)) throw std::runtime_error("the path " + e.staged + " has a link in it");
                if (auto link = linkOutOf(fs::u8path(s.dir) / rel); !link.empty())
                    throw std::runtime_error("the link " + e.staged + "/" + link + " leads out of its folder");
                e.item.source = (fs::u8path(s.dir) / rel).make_preferred().u8string();
            }
            s.entries.push_back(std::move(e));
        }
        for (auto& e : s.entries)
            if (e.action == Action::Copy &&
                std::none_of(s.entries.begin(), s.entries.end(),
                             [&](const PlanEntry& x) { return x.action == Action::Sign && x.item.id == e.duplicateOf; }))
                throw std::runtime_error("the entry " + e.item.id + " is a copy of " + e.duplicateOf + ", which is not an entry to sign");
    } catch (const std::exception& e) {
        folderError(d, s.dir, path.u8string() + " cannot be read: " + e.what());
        return false;
    }
    return true;
}

bool runVerifyCommand(const Config& config, const std::string& file, const Secrets& secrets, Diagnostics& d, const Log& log) {
    if (config.verify.empty()) return true;
    std::string exe = findExecutable(config.verify[0], config.dir);
    if (exe.empty() || isBatchFile(exe)) {
        d.error(exe.empty() ? "KOMPOU0407" : "KOMPOU0408", "signing.json.verify",
                exe.empty() ? "the verify program " + config.verify[0] + " was not found"
                            : "refusing to run " + exe + ": Windows runs .bat and .cmd files through cmd.exe",
                "Give the path of the program (relative to signing.json) or put it on PATH.");
        return false;
    }
    std::vector<std::string> args;
    for (size_t i = 1; i < config.verify.size(); ++i) args.push_back(replaceAll(config.verify[i], "{file}", file));
    ProcessResult r;
    try {
        r = runProcess(exe, args);
    } catch (const FatalError& e) {
        d.error("KOMPOU0407", "signing.json.verify", e.diag.message, "Check the verify command.");
        return false;
    }
    if (r.exitCode != 0) {
        std::string out = secrets.mask(r.output);
        if (out.size() > 2000) out = "...\n" + out.substr(out.size() - 2000);
        d.error("KOMPOU0413", "signing.json.verify",
                "the verify command rejected " + fs::u8path(file).filename().u8string() + " (exit code " + std::to_string(r.exitCode) +
                    "):\n" + out,
                "The file is signed, but the signature does not pass the check (certificate chain, digest, timestamp).\n"
                "Check the certificate and the verify command's trust settings.");
        return false;
    }
    log("  verified " + fs::u8path(file).filename().u8string());
    return true;
}

bool signPayload(Stage& stage, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d, const Log& log) {
    size_t errors = d.count(Severity::Error);
    auto root = fs::u8path(stage.dir);
    // One signer call per kind and signing mode, with every file of that group.
    struct Group {
        Kind kind;
        bool replace, append;
        std::vector<size_t> entries;
    };
    std::vector<Group> groups;
    // A signer that cannot sign one of the kinds stops the signing before anything is signed.
    for (auto& e : stage.entries)
        if (e.action == Action::Sign)
            if (auto why = unsupportedKind(config, e.kind); !why.empty()) {
                d.error("KOMPOU0421", e.item.id, why + ": " + e.item.display,
                        "Use a signer for this kind of file: jsign, signtool or command for Windows Installer packages;\n"
                        "rcodesign (or apple on a Mac) for macOS packages, which sign bundles too.");
                return false;
            }
    for (size_t i = 0; i < stage.entries.size(); ++i) {
        auto& e = stage.entries[i];
        if (e.action != Action::Sign) continue;
        auto it = std::find_if(groups.begin(), groups.end(),
                               [&](const Group& g) { return g.kind == e.kind && g.replace == e.replace && g.append == e.append; });
        if (it == groups.end()) groups.push_back({e.kind, e.replace, e.append, {i}});
        else it->entries.push_back(i);
    }
    std::map<size_t, std::map<std::string, std::set<std::string>>> entitlements;  // of the entries, before they are signed
    for (auto& g : groups) {
        if (isAppleKind(g.kind))
            for (size_t i : g.entries)
                entitlements[i] = entitlementsOf((root / fs::u8path(stage.entries[i].staged)).make_preferred().u8string(), g.kind);
        std::vector<std::string> files;
        for (size_t i : g.entries) files.push_back((root / fs::u8path(stage.entries[i].staged)).make_preferred().u8string());
        SignContext ctx{g.kind, stage.policy.description, stage.policy.url, g.replace, g.append};
        log("signing " + std::to_string(files.size()) + " " + (g.kind == Kind::Bundle ? std::string("bundle(s)") : kindName(g.kind) + std::string(" file(s)")) +
            " with " + signer.name() +
            (g.replace ? " (replacing signatures)" : g.append ? " (adding a signature)" : ""));
        if (!signer.sign(files, ctx, d)) return false;
    }

    // Verify the signed files, then give the duplicates a copy.
    std::map<std::string, size_t> byId;
    for (size_t i = 0; i < stage.entries.size(); ++i)
        if (stage.entries[i].action == Action::Sign) byId[stage.entries[i].item.id] = i;
    for (size_t i = 0; i < stage.entries.size(); ++i) {
        auto& e = stage.entries[i];
        if (e.action != Action::Sign) continue;
        auto path = (root / fs::u8path(e.staged)).make_preferred().u8string();
        if (!hasSignature(path, e.kind, signer.adHoc())) {
            d.error("KOMPOU0412", e.item.id, e.item.display + " is not signed after signing",
                    "The signing tool reported success but did not sign the file. Check the tool's settings (for the\n"
                    "command signer: that it signs the files in place) and its output above.");
            continue;
        }
        warnLostEntitlements(e, entitlements[i], path, d);
        runVerifyCommand(config, path, secrets, d, log);
        e.signedSha256 = e.kind == Kind::Bundle ? treeSha256(path) : sha256File(path);
    }
    for (auto& e : stage.entries) {
        if (e.action != Action::Copy) continue;
        auto it = byId.find(e.duplicateOf);
        if (it == byId.end()) continue;
        auto& from = stage.entries[it->second];
        std::error_code ec;
        fs::copy_file(root / fs::u8path(from.staged), root / fs::u8path(e.staged), fs::copy_options::overwrite_existing, ec);
        if (ec) folderError(d, stage.dir, "could not copy the signed " + from.item.display + ": " + ec.message());
        e.signedSha256 = from.signedSha256;
    }
    stage.payloadSigned = d.count(Severity::Error) == errors;
    stage.adHoc = signer.adHoc();
    writeStage(stage, d);
    return d.count(Severity::Error) == errors;
}

bool applyStage(ir::Package& pkg, const Stage& stage, std::string& caHost, Diagnostics& d) {
    if (stage.target != "msi") {
        d.error("KOMPOU0418", stage.dir, "the staging folder " + stage.dir + " was made for a .pkg, not a .msi",
                "Stage the payload for the Windows Installer package: kompou stage <installer.ts> -o <folder>.");
        return false;
    }
    if (!stage.payloadSigned) {
        d.error("KOMPOU0419", stage.dir, "the payload in " + stage.dir + " has not been signed",
                "Run `kompou sign --stage payload " + stage.dir + " --signing <signing.json>` first: the package must be\n"
                "built from signed files, because signing a file inside a finished package breaks the package.");
        return false;
    }
    size_t errors = d.count(Severity::Error);
    std::map<std::string, const PlanEntry*> byKey;
    for (auto& e : stage.entries) byKey[key(e.item.id, e.item.display)] = &e;
    std::map<std::string, std::string> replacement;  // candidate id -> staged path
    size_t matched = 0;
    for (auto& c : candidates(pkg, caHost)) {
        auto it = byKey.find(key(c.id, c.origin == Origin::CaHost ? std::string() : c.display));
        if (c.origin == Origin::CaHost) {
            it = std::find_if(byKey.begin(), byKey.end(), [](auto& x) { return x.second->item.origin == Origin::CaHost; });
        }
        if (it == byKey.end()) {
            d.error("KOMPOU0418", c.id, c.display + " is not in the staging folder " + stage.dir,
                    "The definition changed since `kompou stage`. Stage and sign the payload again.");
            continue;
        }
        ++matched;
        const PlanEntry& e = *it->second;
        if (e.action == Action::Skip) continue;
        if (sha256File(c.source) != e.sourceSha256) {
            d.error("KOMPOU0418", c.id, c.display + " changed since it was staged",
                    "The file was rebuilt after `kompou stage`. Stage and sign the payload again, so that the package\n"
                    "contains the signed form of the current file.");
            continue;
        }
        std::string staged = (fs::u8path(stage.dir) / fs::u8path(e.staged)).make_preferred().u8string();
        if (!hasSignature(staged, e.kind)) {
            d.error("KOMPOU0412", c.id, "the staged copy of " + c.display + " is not signed",
                    "Run `kompou sign --stage payload` again; the staging folder may have been changed.");
            continue;
        }
        replacement[c.id] = staged;
    }
    if (matched != stage.entries.size())
        d.error("KOMPOU0418", stage.dir, "the staging folder has files that the definition no longer has",
                "The definition changed since `kompou stage`. Stage and sign the payload again.");
    if (d.count(Severity::Error) != errors) return false;
    for (auto& comp : pkg.components)
        for (auto& f : comp.files)
            if (auto it = replacement.find(f.where); it != replacement.end()) f.source = it->second;
    for (auto& [id, path] : pkg.msi.binaries)
        if (auto it = replacement.find("binaries." + id); it != replacement.end()) path = it->second;
    if (auto it = replacement.find("cahost"); it != replacement.end()) caHost = it->second;
    return true;
}

void logPlan(const Stage& stage, const Log& log) {
    log("signing plan for " + stage.productName + " " + stage.productVersion + ":");
    for (auto& line : formatPlan(stage.entries)) log(line);
}

} // namespace kompou::sign
