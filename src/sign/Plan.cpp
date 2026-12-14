#include "sign/Plan.h"

#include "core/Text.h"
#include "sign/Glob.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <filesystem>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace kompou::sign {

const char* originName(Origin o) {
    switch (o) {
    case Origin::Binary: return "binary";
    case Origin::CaHost: return "cahost";
    case Origin::Bundle: return "bundle";
    default: return "file";
    }
}

const char* actionName(Action a) {
    switch (a) {
    case Action::Sign: return "sign";
    case Action::Copy: return "copy";
    default: return "skip";
    }
}

std::vector<Candidate> candidates(const ir::Package& pkg, const std::string& caHost) {
    auto relative = [&](const std::string& source) {
        auto rel = fs::u8path(source).lexically_relative(fs::u8path(pkg.baseDir));
        std::string r = rel.empty() ? source : rel.generic_u8string();
        return r;
    };
    std::vector<Candidate> out;
    for (auto& c : pkg.components)
        for (auto& f : c.files) out.push_back({Origin::File, f.where, f.source, relative(f.source)});
    for (auto& [id, path] : pkg.msi.binaries) out.push_back({Origin::Binary, "binaries." + id, path, relative(path)});
    if (!caHost.empty()) out.push_back({Origin::CaHost, "cahost", caHost, "[custom action host] " + fs::u8path(caHost).filename().u8string()});
    return out;
}

std::vector<PlanEntry> makePlan(const std::vector<Candidate>& items, const ir::Signing& policy, Diagnostics& d) {
    std::vector<PlanEntry> plan;
    std::set<std::string> includeUsed, excludeUsed;
    auto firstMatch = [&](const std::vector<std::string>& patterns, const Candidate& c, std::set<std::string>& used) -> std::string {
        if (c.origin == Origin::CaHost) return {};
        for (auto& p : patterns)
            if (globMatch(p, c.display)) {
                used.insert(p);
                return p;
            }
        return {};
    };

    for (auto& item : items) {
        PlanEntry e;
        e.item = item;
        std::string ext = toLowerAscii(fs::u8path(item.source).extension().u8string());
        std::string excluded = firstMatch(policy.exclude, item, excludeUsed);
        std::string included = firstMatch(policy.include, item, includeUsed);
        PeInfo pe = inspectPe(item.source);
        if (pe.isPe) e.kind = Kind::Pe;
        else if (isScriptExtension(ext, true)) e.kind = Kind::Script;

        if (item.origin == Origin::CaHost) {
            // Kompou has just embedded the deferred scripts in it: whatever signature it had is broken.
            e.action = Action::Sign;
            e.kind = Kind::Pe;
            e.replace = true;
            e.reason = "changed by Kompou; replaces any signature";
        } else if (!excluded.empty()) {
            e.reason = "excluded by \"" + excluded + "\"";
        } else if (e.kind == Kind::None) {
            if (!included.empty())
                d.error("KOMPOU0414", policy.where + ".include",
                        "\"" + included + "\" includes " + item.display + ", which is neither a PE file nor a script",
                        "Only PE files (exe, dll, sys, ...) and scripts (.ps1 .psm1 .psd1 .vbs .js .wsf) carry Authenticode\n"
                        "signatures. Narrow the pattern, or exclude the file.");
            e.reason = "not a PE file or script";
        } else if (e.kind == Kind::Script && ext == ".js" && included.empty()) {
            e.reason = ".js files are signed only when signing.include lists them";
        } else {
            bool isSigned = e.kind == Kind::Pe ? pe.hasSignature : scriptHasSignature(item.source);
            e.action = Action::Sign;
            if (isSigned && policy.alreadySigned == "skip") {
                e.action = Action::Skip;
                e.reason = "already signed (alreadySigned: \"skip\")";
            } else if (isSigned && policy.alreadySigned == "replace" && pe.kernelMode) {
                e.action = Action::Skip;
                e.reason = "a signed driver is not re-signed (its Microsoft signature must stay)";
                d.warning("KOMPOU0415", item.id,
                          item.display + " is a kernel-mode driver that is already signed; it keeps its signature",
                          "Windows loads drivers only with a Microsoft signature (attestation or WHQL), which \"replace\"\n"
                          "would remove. Use alreadySigned: \"append\" to add your signature, or exclude the file.");
            } else if (isSigned) {
                e.replace = policy.alreadySigned == "replace";
                e.append = policy.alreadySigned == "append";
                e.reason = e.replace ? "replaces the existing signature" : "adds a signature to the existing one";
            }
            if (e.action == Action::Sign && e.kind == Kind::Pe && pe.appendedData)
                d.warning("KOMPOU0416", item.id, item.display + " has data after its last section",
                          "Self-extracting and packed programs read such data from the end of the file; the signature is\n"
                          "appended there and can break them. Test the signed file, or exclude it.");
        }
        if (e.kind != Kind::None) e.sourceSha256 = sha256File(item.source);
        plan.push_back(std::move(e));
    }

    // Same content, same signing mode: sign the first, copy the signed file to the others.
    std::map<std::string, size_t> first;
    for (size_t i = 0; i < plan.size(); ++i) {
        auto& e = plan[i];
        if (e.action != Action::Sign || e.sourceSha256.empty()) continue;
        std::string key = e.sourceSha256 + (e.replace ? "|r" : e.append ? "|a" : "");
        auto [it, inserted] = first.emplace(key, i);
        if (!inserted) {
            e.action = Action::Copy;
            auto& signedOne = plan[it->second].item;
            e.duplicateOf = signedOne.id;
            e.reason = signedOne.display == e.item.display ? "same file as " + signedOne.id + " (signed once)"
                                                           : "same content as " + signedOne.display + " (signed once)";
        }
    }

    for (auto* list : {&policy.include, &policy.exclude}) {
        auto& used = list == &policy.include ? includeUsed : excludeUsed;
        for (size_t i = 0; i < list->size(); ++i)
            if (!used.count((*list)[i]))
                d.warning("KOMPOU0424", policy.where + (list == &policy.include ? ".include[" : ".exclude[") + std::to_string(i) + "]",
                          "\"" + (*list)[i] + "\" matches no file of the package",
                          "Patterns match the source path relative to installer.ts with / (\"payload/bin/*.dll\"); a pattern\n"
                          "without / matches the file name in any folder. Check the spelling.");
    }
    return plan;
}

std::vector<std::string> formatPlan(const std::vector<PlanEntry>& plan) {
    std::vector<std::string> lines;
    // A file declared more than once shows where each declaration is.
    std::map<std::string, int> seen;
    for (auto& e : plan) ++seen[e.item.display];
    auto label = [&](const PlanEntry& e) { return seen[e.item.display] > 1 ? e.item.display + " (" + e.item.id + ")" : e.item.display; };
    size_t width = 0;
    for (auto& e : plan) width = std::max(width, label(e).size());
    width = std::min<size_t>(width, 60);
    size_t sign = 0, copy = 0, skip = 0;
    for (auto& e : plan) {
        std::string line = std::string(actionName(e.action)) + "  " + (e.kind == Kind::None ? "-" : kindName(e.kind));
        line.resize(14, ' ');
        std::string name = label(e);
        if (name.size() < width) name.resize(width, ' ');
        line += name;
        if (!e.reason.empty()) line += "  " + e.reason;
        while (!line.empty() && line.back() == ' ') line.pop_back();
        lines.push_back("  " + line);
        (e.action == Action::Sign ? sign : e.action == Action::Copy ? copy : skip)++;
    }
    lines.push_back("  " + std::to_string(sign) + " file(s) to sign, " + std::to_string(copy) + " copied from a signed file, " +
                    std::to_string(skip) + " skipped");
    return lines;
}

} // namespace kompou::sign
