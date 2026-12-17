// Which files of a package are signed, and why the others are not.
//
// The candidates are what the package will contain as code: every file of the File table (the
// components' files), every entry of the Binary table (`binaries`: DLLs run as custom actions are
// loaded from there, outside the File table), and the private copy of the custom action host.
//
//   PE files       found by their headers, whatever the extension (a DLL named plugin.dat is signed)
//   scripts        .ps1 .psm1 .psd1 .vbs .wsf by extension; .js only when signing.include lists it
//                  (most .js files are web or Node.js code, which a signature block would only change)
//   include        signs a file that the rules above skip (it must still be a PE file or a script)
//   exclude        never signs the file (wins over include)
//   already signed skipped by default (alreadySigned: "skip"); "replace" replaces the signature, except
//                  for drivers (kernel mode), whose Microsoft signature must stay; "append" adds one
//   same content   signed once; the other files get a copy of the signed file (cloud signing is billed
//                  per signature)
//
// The custom action host is always signed, replacing any signature: Kompou has just changed it.
//
// A macOS package (sign/MacStage.h) has two kinds of candidates: its bundles (folders with
// Contents/Info.plist: .app, .vst3, .component, .clap, ...), each signed as a whole folder with what it holds,
// nested bundles included, and its Mach-O files outside bundles.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "sign/Detect.h"

#include <string>
#include <vector>

namespace kompou::sign {

enum class Origin { File, Binary, CaHost, Bundle };
const char* originName(Origin o);

/// A file of a bundle (macOS).
struct BundleFile {
    std::string path;    // relative to the bundle, with '/': "Contents/MacOS/Synth"
    std::string source;  // the file on the build machine
    std::string sha256;
    std::string link;    // a symbolic link: its target; sha256 is that of the target then
};

struct Candidate {
    Origin origin = Origin::File;
    std::string id;       // where it is declared: "components.App.files[0]", "binaries.Helper", "cahost"
    std::string source;   // absolute path of the input file
    std::string display;  // what the plan shows: the path relative to installer.ts, or the id
};

enum class Action { Sign, Copy, Skip };
const char* actionName(Action a);

struct PlanEntry {
    Candidate item;
    Kind kind = Kind::None;
    Action action = Action::Skip;
    std::string reason;        // why it is skipped (Skip), or a note
    std::string sourceSha256;  // content of the input (PE files and scripts)
    std::string duplicateOf;   // Copy: the id of the entry signed for it ("components.App.files[0]")
    bool replace = false;      // replace existing signatures (the CA host, alreadySigned: "replace")
    bool append = false;       // add to existing signatures (alreadySigned: "append")
    // Set by staging and signing (sign/Stage.h).
    std::string staged;        // path of the copy, relative to the staging folder
    std::string signedSha256;  // content of the signed copy (a bundle: of the list of its files and their SHA-256)
    // macOS packages
    std::string installPath;              // where it is installed: "/Library/Audio/Plug-Ins/VST3/Synth.vst3"
    std::vector<BundleFile> bundleFiles;  // Kind::Bundle: its files (staged: the paths of the copies are not kept)
};

/// The candidates of a package. `caHost` is the private copy of the CA host DLL ("" when the package has none).
std::vector<Candidate> candidates(const ir::Package& pkg, const std::string& caHost);

/// Decides for each candidate. Reports KOMPOU0414 (include names a file that cannot be signed),
/// KOMPOU0415 (a driver is not re-signed), KOMPOU0416 (a PE file with appended data) and KOMPOU0424
/// (a pattern matches nothing).
std::vector<PlanEntry> makePlan(const std::vector<Candidate>& items, const ir::Signing& policy, Diagnostics& d);

/// The plan as lines for the log ("sign  pe      payload/app.exe", "skip  ...  reason").
std::vector<std::string> formatPlan(const std::vector<PlanEntry>& plan);

} // namespace kompou::sign
