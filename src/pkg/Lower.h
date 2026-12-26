// From a checked definition (pkg::check) to what a product archive (.pkg) contains: the component
// packages with their files, the choices of the installer and its pages.
//
//   - Each feature with components is a component package "<identifier>.<feature id in lowercase>" (or what
//     macos.pkg.packageIdentifiers says, pkg/Identifiers.h) and a choice with that id; features nest as their choices do. A component in several features is in each
//     of their packages. macOS selects a choice with choices below it only as those are, so a feature with a
//     package and features below it has its package in a hidden choice of its own, "<identifier>.<feature>$files".
//   - The packages install to "/" (install-location) and their Payload holds the full paths:
//     "./Library/Audio/Plug-Ins/VST3/Synth.vst3/...". In a package installed into the user's home
//     folder (product.scope perUser or perUserOrMachine) "/" is the home folder. The Payload has the
//     folders above the files too; the existing ones keep their permissions
//     (overwrite-permissions="false"), and the ones made get 0755 root:wheel (/Applications: 0775
//     root:admin).
//   - Files are owned by root:wheel. A file is executable (0755) when it is a Mach-O file or starts
//     with "#!"; others get 0644. Folders get 0755.
//   - A source that is a symbolic link is packaged as the link. It must lead to something in the same package
//     (KOMPOU1711): what it names on the build machine may not be on another Mac.
//   - macos.pkg.preinstall runs in a package "<identifier>.preinstall" installed before all others,
//     postinstall in "<identifier>.postinstall" after all others: hidden choices, always selected.
//   - A feature of macos.pkg.previousFeatures is removed by a package of its own without files, "<identifier>.<feature
//     id in lowercase>-previous", after the features and before postinstall: a hidden choice that is selected when all
//     features that it became are.
//   - A feature that is installed and that the user clears is removed by a package of its own without files too,
//     "<identifier>.<feature id in lowercase>-leftout", before the features. So is one of macos.pkg.previousFeatures when one
//     of the features that it became is cleared.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "pkg/Check.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kompou::pkg {

struct PayloadItem {
    std::string path;  // "." or "./Library/..."
    bool directory = false;
    uint32_t mode = 0;  // full st_mode (S_IFDIR, S_IFREG or S_IFLNK | permissions)
    uint32_t uid = 0, gid = 0;
    std::string source;  // files: the file on the build machine
    uint64_t size = 0;   // files
    std::string link;    // a symbolic link: its target, with '/' ("Versions/Current/Synth"); `source` is the link itself
};

/// The target of the symbolic link `source`, with '/'; "" when it is none.
std::string linkTarget(const std::string& source);
constexpr uint32_t kLinkMode = 0120755;  // as pkgbuild writes links

struct ComponentPackage {
    std::string identifier;  // "com.example.synth.main"
    std::string fileName;    // "Main.pkg": its folder in the product archive
    std::vector<PayloadItem> payload;  // in payload order ("." first); empty: scripts only
    std::string preinstall, postinstall;  // script files on the build machine
    std::string preinstallData, postinstallData;  // the text of a script that Kompou writes (pkg/Uninstaller.h), instead of a file
    std::string uninstallHook;            // a script file next to it, packed as "uninstall", which it runs
    std::string previous;  // the package of an earlier release that its postinstall removes (pkg/Uninstaller.h)
    uint64_t installKBytes = 0;
};

struct Choice {
    std::string id;
    std::string title, description;
    bool visible = true, enabled = true, selected = true;
    std::vector<std::string> packages;  // identifiers
    // The hidden choice with the package of the feature above it: the user changes it with that feature (`ofFeature`: one
    // that is visible), and it is selected with any of `neededBy`, the choices with packages of the features below.
    bool ofFeature = false;
    std::vector<std::string> neededBy;
    std::vector<std::string> previous;  // packages of earlier releases that count as this one: it is installed when one is
    bool followsInstalled = false;  // an upgrade selects it when its package is installed, instead of `selected`
    std::vector<std::string> selectedWithAll;  // selected when all of these choices are, and only then
    // Selected when the package `leftOut` is installed and not all of the choices `leftOutOf`, which follow it, are selected.
    std::string leftOut;
    std::vector<std::string> leftOutOf;
    std::vector<Choice> children;
};

struct Resource {
    std::string element;   // welcome | readme | license | conclusion | background | background-darkAqua
    std::string source;    // the file on the build machine, or the folder of an .rtfd
    std::string name;      // its name under Resources/ ("license.rtf")
    std::string data;      // the text of a page that Kompou writes, instead of `source`
    std::string language;  // the Language it is for: in its .lproj; "" = all, in Resources/ itself
};

/// A language of a package with several (pkg/Languages.h).
struct Language {
    std::string name;     // of its .lproj: "ja", "zh-Hans"
    std::string culture;  // "ja-JP"
    std::map<std::string, std::string> texts;  // Localizable.strings: key -> text
};

struct Product {
    std::string title;
    std::string identifier;  // macos.pkg.identifier
    std::string version;
    bool localSystem = true, currentUserHome = false;
    std::string hostArchitectures;     // "arm64,x86_64"
    std::string minimumSystemVersion;  // "" = any
    std::string newerMessage;          // what the installer says when a newer release is installed, which it then keeps; "" = no check
    // An uninstaller for either domain: the packages that it removes, and what the installer says before the user chooses the
    // destination when they are in the home folder only, or for the computer too.
    std::vector<std::string> removes;
    std::string inHomeMessage, inBothMessage;
    std::vector<Resource> resources;
    std::string backgroundAlignment, backgroundScaling;
    // The languages of a package with several, the culture of the build first; else empty. The title, those of the choices, their
    // descriptions and the messages are then keys of `texts`.
    std::vector<Language> languages;
    std::vector<ComponentPackage> packages;  // in the order they install
    std::vector<Choice> choices;             // the outline
    std::vector<std::string> sharedFolders;  // folders that no script deletes (pkg/Uninstaller.h)
    std::string generator;                   // generator-version of PackageInfo: "Kompou <version>"
};

/// The product of a definition that pkg::check accepted (`layout` is its result). Reports files
/// that a .pkg cannot carry (KOMPOU4101).
Product lower(const ir::Package& pkg, const Layout& layout, Diagnostics& d);

/// What the installer says when a newer release is installed, with the properties of an .msi in it filled in; "" = no check.
std::string newerMessage(const ir::Package& pkg);

/// A page or picture of the installer; `source` is "" when the definition has none.
struct Page {
    std::string element;   // as in Resource
    std::string key;       // where the definition has it: "macos.pkg.welcome"
    std::string source;
    std::string resource;  // its name under Resources/
};
/// All pages and pictures, always the same ones in the same order.
std::vector<Page> pages(const ir::Package& pkg);

/// Sets followsInstalled of the choices of features.
void followInstalled(std::vector<Choice>& features);

/// The permissions a file gets from its first bytes: 0755 for Mach-O files and "#!" scripts, else 0644.
uint32_t filePermissions(const std::string& firstBytes);

} // namespace kompou::pkg
