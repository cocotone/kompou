#include "sign/MacStage.h"

#include "core/Text.h"
#include "pkg/Bom.h"
#include "sign/Detect.h"
#include "sign/Glob.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

constexpr uint32_t kDir = 0040000, kReg = 0100000;
const std::string kInfoPlist = "/Contents/Info.plist";

std::string readText(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

std::string firstBytes(const std::string& path, size_t n) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    std::string buf(n, '\0');
    in.read(buf.data(), std::streamsize(n));
    buf.resize(size_t(std::max<std::streamsize>(in.gcount(), 0)));
    return buf;
}

std::string relativeTo(const std::string& baseDir, const std::string& source) {
    auto rel = fs::u8path(source).lexically_relative(fs::u8path(baseDir));
    return rel.empty() ? source : rel.generic_u8string();
}

/// The files of the product by the path they install to ("/Library/..."); the first of equal paths.
std::map<std::string, const pkg::PayloadItem*> payloadFiles(const pkg::Product& p) {
    std::map<std::string, const pkg::PayloadItem*> out;
    for (auto& cp : p.packages)
        for (auto& item : cp.payload)
            if (!item.directory && item.path.size() > 1) out.emplace(item.path.substr(1), &item);
    return out;
}

/// The bundles that are not inside another bundle.
std::vector<std::string> topBundles(const std::map<std::string, const pkg::PayloadItem*>& files) {
    std::set<std::string> all;
    for (auto& [path, item] : files)
        if (endsWith(path, kInfoPlist) && path.size() > kInfoPlist.size()) all.insert(path.substr(0, path.size() - kInfoPlist.size()));
    std::vector<std::string> top;
    for (auto& b : all) {
        bool nested = false;
        for (auto& other : all) nested = nested || (other != b && startsWith(b, other + "/"));
        if (!nested) top.push_back(b);
    }
    return top;
}

/// The bundle of `path`, or "".
std::string bundleOf(const std::string& path, const std::vector<std::string>& bundles) {
    for (auto& b : bundles)
        if (startsWith(path, b + "/")) return b;
    return {};
}

std::string filesSha256(const std::vector<BundleFile>& files) {
    std::vector<std::string> lines;
    for (auto& f : files) lines.push_back(f.path + "\t" + (f.link.empty() ? "" : "-> ") + f.sha256 + "\n");
    std::sort(lines.begin(), lines.end());
    std::string all;
    for (auto& l : lines) all += l;
    return sha256Hex(all);
}

void folderError(Diagnostics& d, const std::string& dir, const std::string& what) {
    d.error("KOMPOU0417", dir, what, "Check the staging folder (-o / --staging / --payload): it must be writable, and a folder\n"
                                      "that is not empty must be a staging folder from an earlier run (it has kompou-stage.json).");
}

bool copyInto(const std::string& from, const fs::path& to, const std::string& dir, const std::string& what, Diagnostics& d) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    fs::copy_file(fs::u8path(from), to, fs::copy_options::overwrite_existing, ec);
    if (ec) {
        folderError(d, dir, "could not copy " + what + " into the staging folder: " + ec.message());
        return false;
    }
    fs::permissions(to, fs::perms::owner_write, fs::perm_options::add, ec);  // the signing tool changes it
    return true;
}

/// The symbolic link `f` of a bundle, made again in the staging folder.
bool linkInto(const BundleFile& f, const fs::path& to, const std::string& dir, const std::string& what, Diagnostics& d) {
    std::error_code ec;
    fs::create_directories(to.parent_path(), ec);
    auto target = fs::u8path(f.link).make_preferred();
    // Windows has links to files and links to folders.
    if (fs::is_directory(fs::u8path(f.source), ec)) fs::create_directory_symlink(target, to, ec);
    else fs::create_symlink(target, to, ec);
    if (ec) {
        folderError(d, dir, "could not make the symbolic link " + what + " in the staging folder: " + ec.message());
        return false;
    }
    return true;
}

} // namespace

std::vector<PlanEntry> makeMacPlan(const pkg::Product& product, const std::string& baseDir, const ir::Signing& policy, Diagnostics& d) {
    auto files = payloadFiles(product);
    auto bundles = topBundles(files);
    std::vector<PlanEntry> plan;
    std::set<std::string> includeUsed, excludeUsed;
    auto firstMatch = [&](const std::vector<std::string>& patterns, const std::string& display, std::set<std::string>& used) {
        for (auto& p : patterns)
            if (globMatch(p, display)) {
                used.insert(p);
                return p;
            }
        return std::string();
    };
    // What is done with code that has this signature.
    auto decide = [&](PlanEntry& e, AppleSignature signature, const std::string& excluded) {
        if (!excluded.empty()) {
            e.reason = "excluded by \"" + excluded + "\"";
            return;
        }
        e.action = Action::Sign;
        if (signature == AppleSignature::AdHoc) e.reason = "replaces its ad hoc signature";
        if (signature != AppleSignature::Certificate) return;
        if (policy.alreadySigned == "skip") {
            e.action = Action::Skip;
            e.reason = "already signed (alreadySigned: \"skip\")";
        } else if (policy.alreadySigned == "replace") {
            e.replace = true;
            e.reason = "replaces the existing signature";
        } else {
            e.action = Action::Skip;
            d.error("KOMPOU0421", policy.where + ".alreadySigned", e.item.display + " is signed, and Apple's code signatures cannot be appended to",
                    "A Mach-O file or bundle has one signature. Use alreadySigned: \"skip\" to keep the vendor's signature or\n"
                    "\"replace\" to sign it with yours (for macOS builds: target() === \"msi\" ? \"append\" : \"skip\").");
        }
    };

    for (auto& b : bundles) {
        PlanEntry e;
        e.kind = Kind::Bundle;
        e.installPath = b;
        const pkg::PayloadItem* plist = files.at(b + kInfoPlist);
        std::string folder = fs::u8path(plist->source).parent_path().parent_path().u8string();
        e.item = {Origin::Bundle, b, folder, relativeTo(baseDir, folder)};
        std::vector<std::string> rels;
        for (auto it = files.lower_bound(b + "/"); it != files.end() && startsWith(it->first, b + "/"); ++it) {
            auto& item = *it->second;
            e.bundleFiles.push_back({it->first.substr(b.size() + 1), item.source,
                                     item.link.empty() ? sha256File(item.source) : sha256Hex(item.link), item.link});
            if (item.link.empty()) rels.push_back(e.bundleFiles.back().path);
        }
        e.sourceSha256 = filesSha256(e.bundleFiles);
        AppleSignature signature = AppleSignature::None;
        if (std::find(rels.begin(), rels.end(), "Contents/_CodeSignature/CodeResources") != rels.end()) {
            std::string exe = bundleExecutable(readText(plist->source), rels);
            signature = exe.empty() ? AppleSignature::AdHoc : inspectMachO(files.at(b + "/" + exe)->source).signature;
        }
        firstMatch(policy.include, e.item.display, includeUsed);
        decide(e, signature, firstMatch(policy.exclude, e.item.display, excludeUsed));
        plan.push_back(std::move(e));
    }

    for (auto& [path, item] : files) {
        if (!bundleOf(path, bundles).empty() || !item->link.empty()) continue;
        PlanEntry e;
        e.installPath = path;
        e.item = {Origin::File, path, item->source, relativeTo(baseDir, item->source)};
        std::string excluded = firstMatch(policy.exclude, e.item.display, excludeUsed);
        std::string included = firstMatch(policy.include, e.item.display, includeUsed);
        MachOInfo m = inspectMachO(item->source);
        if (!m.isMachO) {
            if (!included.empty() && excluded.empty())
                d.error("KOMPOU0414", policy.where + ".include", "\"" + included + "\" includes " + e.item.display + ", which is not a Mach-O file",
                        "In a macOS package, Mach-O files and bundles carry code signatures. Narrow the pattern, or exclude the file.");
            e.reason = excluded.empty() ? "not a Mach-O file or bundle" : "excluded by \"" + excluded + "\"";
            plan.push_back(std::move(e));
            continue;
        }
        e.kind = Kind::MachO;
        e.sourceSha256 = sha256File(item->source);
        decide(e, m.signature, excluded);
        plan.push_back(std::move(e));
    }

    // Same content, same signing mode: sign the first, copy the signed file to the others.
    std::map<std::string, size_t> first;
    for (size_t i = 0; i < plan.size(); ++i) {
        auto& e = plan[i];
        if (e.action != Action::Sign || e.kind != Kind::MachO) continue;
        auto [it, inserted] = first.emplace(e.sourceSha256 + (e.replace ? "|r" : ""), i);
        if (!inserted) {
            e.action = Action::Copy;
            e.duplicateOf = plan[it->second].item.id;
            e.reason = "same content as " + plan[it->second].item.display + " (signed once)";
        }
    }

    for (auto* list : {&policy.include, &policy.exclude}) {
        auto& used = list == &policy.include ? includeUsed : excludeUsed;
        for (size_t i = 0; i < list->size(); ++i)
            if (!used.count((*list)[i]))
                d.warning("KOMPOU0424", policy.where + (list == &policy.include ? ".include[" : ".exclude[") + std::to_string(i) + "]",
                          "\"" + (*list)[i] + "\" matches no file of the package",
                          "Patterns match the source path relative to installer.ts with / (\"payload/bin/*\"); a bundle is matched\n"
                          "by its folder (\"plugins/Synth.vst3\"). A pattern without / matches the name in any folder.");
    }
    return plan;
}

bool prepareMacStage(const ir::Package& pkg, const pkg::Product& product, const std::string& dir, bool planOnly, Stage& out,
                     Diagnostics& d) {
    std::error_code ec;
    out.dir = fs::absolute(fs::u8path(dir), ec).lexically_normal().u8string();
    out.target = "pkg";
    out.productName = pkg.product.name;
    out.productVersion = pkg.product.version;
    out.policy = pkg.signing;
    if (out.policy.description.empty()) out.policy.description = pkg.product.name;
    size_t errors = d.count(Severity::Error);
    out.entries = makeMacPlan(product, pkg.baseDir, pkg.signing, d);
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
        auto name = fs::u8path(e.installPath).filename();
        auto rel = fs::u8path(std::string("files/") + originName(e.item.origin) + "/" + std::to_string(i)) / name;
        e.staged = rel.generic_u8string();
        if (e.kind == Kind::Bundle) {
            for (auto& f : e.bundleFiles) {
                auto to = root / rel / fs::u8path(f.path);
                std::string what = e.item.display + "/" + f.path;
                if (!(f.link.empty() ? copyInto(f.source, to, out.dir, what, d) : linkInto(f, to, out.dir, what, d))) return false;
            }
        } else if (!copyInto(e.item.source, root / rel, out.dir, e.item.display, d)) {
            return false;
        }
    }
    return writeStage(out, d);
}

bool applyMacStage(pkg::Product& product, const std::string& baseDir, const Stage& stage, Diagnostics& d) {
    if (stage.target != "pkg") {
        d.error("KOMPOU0418", stage.dir, "the staging folder " + stage.dir + " was made for a .msi, not a .pkg",
                "Stage the payload for the macOS package: kompou stage <installer.ts> --target pkg -o <folder>.");
        return false;
    }
    if (!stage.payloadSigned) {
        d.error("KOMPOU0419", stage.dir, "the payload in " + stage.dir + " has not been signed",
                "Run `kompou sign --stage payload " + stage.dir + " --signing <signing.json>` first: the package must be\n"
                "built from signed code, because signing a file inside a finished .pkg would break the package.");
        return false;
    }
    size_t errors = d.count(Severity::Error);
    std::map<std::string, const PlanEntry*> staged;
    for (auto& e : stage.entries) staged[e.installPath] = &e;
    // The candidates of the product as it is now; the decisions are those of the staging folder.
    Diagnostics ignored;
    ir::Signing all;
    all.alreadySigned = "replace";
    auto now = makeMacPlan(product, baseDir, all, ignored);
    std::map<std::string, std::pair<Kind, std::string>> replacement;  // install path -> kind, signed copy
    size_t matched = 0;
    for (auto& c : now) {
        auto it = staged.find(c.installPath);
        if (it == staged.end()) {
            d.error("KOMPOU0418", c.item.id, c.item.display + " is not in the staging folder " + stage.dir,
                    "The definition changed since `kompou stage`. Stage and sign the payload again.");
            continue;
        }
        ++matched;
        const PlanEntry& e = *it->second;
        if (e.action == Action::Skip) continue;
        if (c.kind != e.kind || c.sourceSha256 != e.sourceSha256) {
            d.error("KOMPOU0418", c.item.id, c.item.display + " changed since it was staged",
                    "The file or bundle was rebuilt after `kompou stage`. Stage and sign the payload again, so that the\n"
                    "package contains the signed form of the current files.");
            continue;
        }
        std::string copy = (fs::u8path(stage.dir) / fs::u8path(e.staged)).make_preferred().u8string();
        if (!hasSignature(copy, e.kind, stage.adHoc)) {
            d.error("KOMPOU0412", c.item.id, "the staged copy of " + c.item.display + " is not signed",
                    "Run `kompou sign --stage payload` again; the staging folder may have been changed.");
            continue;
        }
        // A staging folder that was copied without its links has the files they point to twice, and the signature of
        // the bundle does not hold.
        auto lost = std::find_if(e.bundleFiles.begin(), e.bundleFiles.end(), [&](const BundleFile& f) {
            return !f.link.empty() && pkg::linkTarget((fs::u8path(copy) / fs::u8path(f.path)).u8string()) != f.link;
        });
        if (lost != e.bundleFiles.end()) {
            d.error("KOMPOU0418", c.item.id, lost->path + " in the staged copy of " + c.item.display + " is not the symbolic link to " +
                                                 lost->link + " any more",
                    "Copy the staging folder with its symbolic links, for example as a .tar: a .zip file or an artifact of a CI\n"
                    "service may have what they point to instead.");
            continue;
        }
        replacement[c.installPath] = {e.kind, copy};
    }
    if (matched != stage.entries.size())
        d.error("KOMPOU0418", stage.dir, "the staging folder has files that the definition no longer has",
                "The definition changed since `kompou stage`. Stage and sign the payload again.");
    if (d.count(Severity::Error) != errors) return false;

    for (size_t pi = 0; pi < product.packages.size(); ++pi) {
        auto& cp = product.packages[pi];
        bool changed = false;
        for (auto& [install, what] : replacement) {
            auto& [kind, copy] = what;
            if (kind == Kind::MachO) {
                for (auto& item : cp.payload)
                    if (!item.directory && item.link.empty() && item.path == "." + install) {
                        std::error_code ec;
                        item.source = copy;
                        item.size = fs::file_size(fs::u8path(copy), ec);
                        changed = true;
                    }
                continue;
            }
            // A bundle: its files are replaced by the signed folder's. A package without the bundle's Info.plist
            // (a bundle split among features) only gets the signed form of its own files; the one with it gets
            // the rest, the files signing added (CodeResources) included.
            std::string prefix = "." + install + "/";
            bool whole = std::any_of(cp.payload.begin(), cp.payload.end(), [&](auto& i) { return i.path == "." + install + kInfoPlist; });
            bool any = std::any_of(cp.payload.begin(), cp.payload.end(), [&](auto& i) { return startsWith(i.path, prefix); });
            if (!any) continue;
            changed = true;
            std::set<std::string> dirs, own, others;
            for (auto& i : cp.payload) {
                if (i.directory) dirs.insert(i.path);
                else if (startsWith(i.path, prefix)) own.insert(i.path);
            }
            for (size_t oi = 0; oi < product.packages.size(); ++oi)
                if (oi != pi)
                    for (auto& i : product.packages[oi].payload)
                        if (!i.directory && startsWith(i.path, prefix)) others.insert(i.path);
            if (whole) cp.payload.erase(std::remove_if(cp.payload.begin(), cp.payload.end(),
                                                       [&](auto& i) { return !i.directory && startsWith(i.path, prefix); }),
                                        cp.payload.end());
            std::error_code ec;
            auto root = fs::u8path(copy);
            for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
                std::string path = prefix + it->path().lexically_relative(root).generic_u8string();
                if (std::string source = it->path().u8string(), link = pkg::linkTarget(source); !link.empty()) {
                    if (whole && !others.count(path)) cp.payload.push_back({path, false, pkg::kLinkMode, 0, 0, source, link.size(), link});
                    continue;
                }
                if (it->is_directory(ec)) {
                    if (whole && dirs.insert(path).second) cp.payload.push_back({path, true, kDir | 0755, 0, 0, {}, 0, {}});
                    continue;
                }
                if (!it->is_regular_file(ec)) continue;
                std::string source = it->path().u8string();
                uint64_t size = fs::file_size(it->path(), ec);
                if (whole && !others.count(path)) {
                    cp.payload.push_back({path, false, kReg | pkg::filePermissions(firstBytes(source, 8)), 0, 0, source, size, {}});
                } else if (!whole && own.count(path)) {
                    for (auto& i : cp.payload)
                        if (i.path == path) {
                            i.source = source;
                            i.size = size;
                        }
                }
            }
        }
        if (!changed) continue;
        std::sort(cp.payload.begin(), cp.payload.end(), [](auto& a, auto& b) { return pkg::payloadPathLess(a.path, b.path); });
        cp.installKBytes = 0;
        for (auto& item : cp.payload) cp.installKBytes += (item.size + 4095) / 4096 * 4;
    }
    return true;
}

bool signMacPackage(const std::string& pkgPath, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d,
                    const Log& log, bool notarize) {
    std::string name = fs::u8path(pkgPath).filename().u8string();
    if (config.signer != SignerType::Command && !config.developerIdInstaller.present) {
        d.warning("KOMPOU0423", "signing.json.developerIdInstaller", name + " is not signed: there is no Developer ID Installer certificate",
                  "macOS Installer shows an unsigned package as from an unidentified developer, and Gatekeeper blocks it when\n"
                  "it was downloaded. Add \"developerIdInstaller\" (and \"notarization\") to signing.json for a release.");
        return true;
    }
    if (auto why = unsupportedKind(config, Kind::Pkg); !why.empty()) {
        d.error("KOMPOU0421", "signing.json.signer", why, "Sign the .pkg with \"signer\": \"rcodesign\" (or \"apple\" on a Mac).");
        return false;
    }
    log("signing " + name + " with " + signer.name());
    SignContext ctx;
    ctx.kind = Kind::Pkg;
    if (!signer.sign({pkgPath}, ctx, d)) return false;
    if (!pkgHasSignature(pkgPath)) {
        d.error("KOMPOU0412", pkgPath, name + " is not signed after signing",
                "The signing tool reported success but the package has no signature. Check its output above.");
        return false;
    }
    if (!runVerifyCommand(config, pkgPath, secrets, d, log)) return false;
    if (!notarize) return true;
    if (!config.notarization.present) {
        d.warning("KOMPOU0423", "signing.json.notarization", name + " is signed but not notarized",
                  "Gatekeeper blocks a downloaded package that Apple has not notarized. Add \"notarization\" to signing.json\n"
                  "for a release.");
        return true;
    }
    log("notarizing " + name + " (Apple's answer takes a few minutes)");
    if (!signer.notarize(pkgPath, d)) return false;
    log("notarized " + name + " and stapled the ticket");
    return true;
}

bool signDiskImage(const std::string& dmgPath, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d,
                   const Log& log) {
    std::string name = fs::u8path(dmgPath).filename().u8string();
    if (config.signer != SignerType::Command && !config.developerIdApplication.present) {
        d.warning("KOMPOU0423", "signing.json.developerIdApplication", name + " is not signed: there is no Developer ID Application certificate",
                  "Gatekeeper blocks an unsigned disk image when it was downloaded. Add \"developerIdApplication\" (and\n"
                  "\"notarization\") to signing.json for a release.");
        return true;
    }
    if (auto why = unsupportedKind(config, Kind::Dmg); !why.empty()) {
        d.error("KOMPOU0421", "signing.json.signer", why, "Sign the .dmg with \"signer\": \"rcodesign\" (or \"apple\" on a Mac).");
        return false;
    }
    log("signing " + name + " with " + signer.name());
    SignContext ctx;
    ctx.kind = Kind::Dmg;
    if (!signer.sign({dmgPath}, ctx, d)) return false;
    if (dmgSignature(dmgPath) == AppleSignature::None) {
        d.error("KOMPOU0412", dmgPath, name + " is not signed after signing",
                "The signing tool reported success but the disk image has no signature. Check its output above.");
        return false;
    }
    if (!runVerifyCommand(config, dmgPath, secrets, d, log)) return false;
    if (!config.notarization.present) {
        d.warning("KOMPOU0423", "signing.json.notarization", name + " is signed but not notarized",
                  "Gatekeeper blocks a downloaded disk image that Apple has not notarized. Add \"notarization\" to\n"
                  "signing.json for a release.");
        return true;
    }
    log("notarizing " + name + " with what is inside (Apple's answer takes a few minutes)");
    if (!signer.notarize(dmgPath, d)) return false;
    log("notarized " + name + " and stapled the ticket");
    return true;
}

std::string macPackageStep(const Config* config, const std::string& pkgPath, const std::string& dmgPath,
                           const std::string& uninstallerPath) {
    bool signsPkg = !config || config->signer == SignerType::Command || config->developerIdInstaller.present;
    std::string packages = uninstallerPath.empty() ? "the package " + pkgPath : "the packages " + pkgPath + " and " + uninstallerPath;
    std::string step = "then: " + packages + (signsPkg ? " (pkg)" : ", not signed (no developerIdInstaller)");
    if (dmgPath.empty()) {
        if (signsPkg && config && config->notarization.present) step += ", then its notarization";
        return step;
    }
    bool signsDmg = !config || config->signer == SignerType::Command || config->developerIdApplication.present;
    step += "; then the disk image " + dmgPath + (signsDmg ? " (dmg)" : ", not signed (no developerIdApplication)");
    if (signsDmg && config && config->notarization.present) step += ", then its notarization";
    return step;
}

} // namespace kompou::sign
