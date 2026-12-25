// Practices (practices/README.md): JSON files that say how a kind of product is installed, with their sources.
//
// Kompou finds them in two kinds of places:
//   vendor   the practices that come with Kompou, as files next to the program: practices/ in the Windows zip and the
//            Linux tar.gz, kompou-gui.app/Contents/Resources/practices (macOS), /usr/share/kompou/practices (the
//            .deb and .rpm packages), <source>/practices in a build of the source tree. KOMPOU_PRACTICES_DIRECTORY names
//            another folder.
//   user     the user's own, which take the place of a vendor practice with the same id:
//              --practice paths of a command                    (kind "command line")
//              KOMPOU_PRACTICE_PATH, paths separated by ; (Windows) or : (macOS, Linux)   ("environment")
//              paths added with `kompou practices add` or in kompou-gui, kept in <settings>/kompou/practices.json
//                                                               ("added")
//              "Kompou Practices" in the user's Documents folder ("documents")
// A path is a practice file or a folder of them (its *.json files, not those of its subfolders; *.schema.json is not a
// practice). Where two practices have the same id, the first in the order above is used and the other is listed as
// hidden by it.
#pragma once

#include <string>
#include <vector>

namespace kompou::practice {

/// Where a practice was found.
enum class Origin { CommandLine, Environment, Added, Documents, Vendor };

/// "command line", "environment", "added", "documents", "vendor".
const char* originName(Origin o);

/// A practice file that was read and looks like a practice (format, id and title; the full check is
/// tools/check-practices.mjs).
struct Practice {
    std::string id;
    std::string titleEn, titleJa;
    std::string summaryEn, summaryJa;
    std::string checkedOn;
    std::string path;  // the file (UTF-8)
    Origin origin = Origin::Vendor;
    std::string hiddenBy;  // the path of the practice used instead (same id, found first); empty if this one is used

    bool isVendor() const { return origin == Origin::Vendor; }
};

/// A file that is not a practice of this version of Kompou, or a path that cannot be read.
struct Problem {
    std::string path;
    std::string message;
};

/// One place that was searched.
struct Place {
    Origin origin = Origin::Vendor;
    std::string path;
    bool exists = false;
};

struct Catalog {
    std::vector<Practice> practices;  // used ones by id, then hidden ones
    std::vector<Problem> problems;
    std::vector<Place> places;  // in the order they are searched
};

/// The folder of the vendor practices: KOMPOU_PRACTICES_DIRECTORY (as it is), else the one found near the program;
/// empty if there is none.
std::string vendorFolder();

/// "Kompou Practices" in the user's Documents folder (it need not exist); empty if there is no Documents folder.
std::string userFolder();

/// The file that keeps the added paths: practices.json in <settings>/kompou.
std::string addedPathsFile();

/// The added paths, in the order they were added.
std::vector<std::string> addedPaths();

/// Adds a practice file or a folder to the added paths (made absolute). Returns an error message, or empty on success
/// (also when the path was there already).
std::string addPath(const std::string& path);

/// Removes a path from the added paths. Returns an error message, or empty on success.
std::string removePath(const std::string& path);

/// Reads every place. `commandLine` are paths given to a command (searched first).
Catalog load(const std::vector<std::string>& commandLine = {});

/// The catalog as JSON: { practices: [...], problems: [...], places: [...] }.
std::string toJson(const Catalog& c);

} // namespace kompou::practice
