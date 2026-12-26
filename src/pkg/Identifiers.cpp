#include "pkg/Identifiers.h"

#include "core/Text.h"

#include <algorithm>
#include <map>
#include <set>

namespace kompou::pkg {

namespace {

bool isLetterOrDigit(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

/// The entry of macos.pkg.packageIdentifiers for `feature`, or null.
const std::string* given(const ir::MacPkg& mac, const std::string& feature) {
    for (auto& [id, identifier] : mac.packageIdentifiers)
        if (id == feature) return &identifier;
    return nullptr;
}

} // namespace

std::string packageIdentifier(const ir::MacPkg& mac, const std::string& feature) {
    auto* identifier = given(mac, feature);
    return identifier ? *identifier : mac.identifier + "." + toLowerAscii(feature);
}

bool isPackageIdentifier(const std::string& id) {
    return !id.empty() && id.size() <= 200 && isLetterOrDigit(id[0]) && id.back() != ' ' &&
           std::all_of(id.begin(), id.end(), [](char c) { return isLetterOrDigit(c) || std::string_view(" ._-+").find(c) != std::string_view::npos; });
}

void checkPackageIdentifiers(const ir::Package& pkg, Diagnostics& d) {
    auto& mac = pkg.macos.pkg;
    if (mac.packageIdentifiers.empty()) return;
    auto whereOf = [&](const std::string& feature) { return mac.where + ".packageIdentifiers." + feature; };

    std::set<std::string> features, withFiles, previous;
    for (auto& f : pkg.features) features.insert(f.id);
    for (auto& c : pkg.components) withFiles.insert(c.features.begin(), c.features.end());
    for (auto& f : mac.previousFeatures) previous.insert(f.id);
    for (auto& [feature, identifier] : mac.packageIdentifiers) {
        if (!features.count(feature) && !previous.count(feature))
            d.error("KOMPOU1721", whereOf(feature), "'" + feature + "' is neither a feature of this definition nor one of macos.pkg.previousFeatures",
                    "Give the id of a feature, in the same upper and lower case.");
        else if (features.count(feature) && !withFiles.count(feature))
            d.error("KOMPOU1721", whereOf(feature), "feature '" + feature + "' has no components, so it has no package",
                    "Leave it out, or name the features below it that have the files.");
        if (!isPackageIdentifier(identifier))
            d.error("KOMPOU1721", whereOf(feature), "'" + identifier + "' is not a package identifier that Kompou writes",
                    "Use up to 200 letters, digits, spaces, \".\", \"_\", \"-\" and \"+\", with a letter or digit first. `pkgutil --pkgs` lists\n"
                    "the identifiers of the installed packages.");
    }

    // macOS names the files of a receipt after the identifier, so upper and lower case are the same.
    struct Package {
        std::string what, feature;  // feature: with an entry here; "" for the others, which pkg::check compares
    };
    std::map<std::string, Package> packages;
    auto add = [&](const std::string& identifier, const std::string& what, const std::string& feature) {
        auto [it, fresh] = packages.emplace(toLowerAscii(identifier), Package{what, feature});
        if (!fresh && !feature.empty())
            d.error("KOMPOU1710", whereOf(feature), it->second.what + " and " + what + " would both be the package " + identifier,
                    "Each package needs an identifier of its own; upper and lower case are the same to macOS. A feature that keeps\n"
                    "the package of an earlier one takes its identifier, and the earlier one is not in previousFeatures.");
    };
    if (!mac.preinstall.empty()) add(mac.identifier + ".preinstall", "macos.pkg.preinstall", {});
    if (!mac.postinstall.empty()) add(mac.identifier + ".postinstall", "macos.pkg.postinstall", {});
    if (mac.uninstaller.enabled) add(mac.identifier + ".uninstaller", "the uninstaller", {});
    for (bool entries : {false, true}) {  // those with an entry last: they are what can be changed
        for (auto& id : withFiles)
            if (features.count(id) && (given(mac, id) != nullptr) == entries) add(packageIdentifier(mac, id), "feature '" + id + "'", entries ? id : "");
        for (auto& id : previous)
            if (!features.count(id) && (given(mac, id) != nullptr) == entries)
                add(packageIdentifier(mac, id), "the earlier feature '" + id + "'", entries ? id : "");
    }
    // The packages that remove a feature (pkg/Lower.h).
    for (auto& [identifier, package] : packages)
        for (auto* ending : {"-leftout", "-previous"}) {
            auto other = packages.find(identifier + ending);
            if (other == packages.end() || (package.feature.empty() && other->second.feature.empty())) continue;
            d.error("KOMPOU1710", whereOf(other->second.feature.empty() ? package.feature : other->second.feature),
                    other->second.what + " would be the package " + identifier + ending + ", with which Kompou removes " + package.what,
                    "Give one of the two another identifier.");
        }
}

} // namespace kompou::pkg
