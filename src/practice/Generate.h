// A definition (installer.ts) from a practice and the user's answers to its parameters (practices/README.md).
//
// The practice says where each kind of artifact goes; the answers say which of them the product has, its names and,
// where only a restricted SDK documents a folder, that folder. The definition installs the artifacts from paths the
// user fills in at its top (what their build makes), and carries the practice's facts, with their sources, as comments
// next to what follows them. `kompou init --practice` and kompou-gui's Practices dialog make it.
//
// A practice is for one platform, that of its targets. For Windows the definition builds a .msi; for macOS it uses the
// macOS folders (MacVST3Folder, ...), has macos.pkg.identifier and builds with `kompou build --target pkg` or `dmg`; for
// Linux it uses the Linux folders (LinuxVST3Folder, ...), has the `linux` section and builds with --target deb or rpm.
//
// What a parameter is for comes from its values: a choice or choices among the practice's targets chooses the targets,
// a choice among its scopes the scope, a choice or choices among the architecture folders of a target the architectures (in a
// practice for Linux the one of the package: product.platform).
#pragma once

#include <map>
#include <string>
#include <vector>

namespace kompou::practice {

/// One parameter of a practice, as the user is asked it.
struct Question {
    std::string id;
    std::string type;  // "name", "choice", "choices", "folder"
    std::string role;  // "targets", "scope", "archs", or empty
    std::string titleEn, titleJa;
    std::vector<std::string> values;      // choice, choices
    std::vector<std::string> valueTitles;  // the title of each value where it has one (a target's), else the value
    std::vector<std::string> defaults;    // choice: one, choices: some
    std::string example;                  // name
    std::string target;                   // asked only when this target is chosen
    std::string sourceUrl, sourceNote;    // folder: the restricted source to look the folder up in
    std::string noteEn, noteJa;           // what to know before answering (a value with a limit), or empty
};

/// A target the practice describes that the package it makes cannot install ("supported": false), such as Audio
/// Unit (macOS only) in a practice for Windows: the form says why it is not offered.
struct Unsupported {
    std::string id, title, platform;  // platform: "macos", ...
    std::string platformName;         // "macOS", ...
};

/// The questions of a practice.
struct Form {
    std::string id, titleEn, titleJa, summaryEn, summaryJa, checkedOn, path;
    std::string platform = "windows";     // of the targets it installs: "windows" (a .msi), "macos" (a .pkg, .dmg) or "linux" (a .deb, .rpm)
    std::string platformName = "Windows";  // "Windows", "macOS", "Linux"
    std::vector<Question> questions;
    std::vector<Unsupported> unsupported;
    std::string error;  // the file cannot be read as a practice
};

/// The questions of the practice in `file`.
Form readForm(const std::string& file);

/// The form as JSON: { id, title, summary, checkedOn, path, platform, platformName, unsupported: [...],
/// questions: [...] } or { error }.
std::string toJson(const Form& f);

/// The file of a practice: `idOrFile` is a practice file, or the id of a practice Kompou finds (practice/Practices.h).
/// Empty, with `error` set, if there is none.
std::string findPractice(const std::string& idOrFile, std::string& error);

struct Generated {
    std::string installerTs;          // empty when there are errors
    std::vector<std::string> errors;  // what is missing or wrong in the answers, one sentence each
};

/// The definition for these answers: parameter id -> value. A choices parameter takes its values separated by commas.
/// A parameter that is not answered takes its default; a name and a folder have none. `lang` ("en" or "ja") is the
/// language of the comments.
Generated generate(const std::string& practiceFile, const std::map<std::string, std::string>& answers,
                   const std::string& lang = "en");

/// The tsconfig.json of a new project (kompou init): installer.ts with the msi.d.ts next to it.
extern const char* const kProjectTsconfig;

} // namespace kompou::practice
