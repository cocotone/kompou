// The folder that `kompou import` of a .pkg, .dmg, .deb or .rpm writes: the definition, and the files of the package next to it.
//
// The names come from a package, which anyone can have made. None may lead out of the folder: not by itself, not through a link that is
// in the folder already, and not through one of the package, because the links are made last. Two names that are one file on this
// disk ("A" and "a" on most Macs and on Windows) are refused, so that no file silently gets the content of another.
//
// Paths are relative to the folder, with "/" between their parts. The functions report what is wrong (KOMPOU8002, KOMPOU8004,
// KOMPOU8009) and then throw Refused.
#pragma once

#include "core/Diagnostics.h"

#include <filesystem>
#include <fstream>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kompou {

class OutputFolder {
public:
    /// Thrown after the error is reported.
    struct Refused {};

    /// `package`: the file that is imported, for the messages.
    OutputFolder(std::string package, Diagnostics& d) : package_(std::move(package)), d_(d) {}

    /// Takes the folder of `definition`, the installer.ts to write; one that is there needs `force`.
    void open(const std::string& definition, bool force);
    const std::filesystem::path& definition() const { return definition_; }

    /// Refuses a path that would be elsewhere, now or through a link that is there. `link`: the path itself may be a link, which is
    /// replaced.
    void checkPath(const std::string& path, bool link = false);

    /// A small file, which prepare() writes. Throws std::runtime_error when there is one with this path.
    void add(const std::string& path, const std::string& bytes, bool executable = false);
    bool has(const std::string& path) const { return added_.count(path) != 0; }

    struct Item {
        std::string path;
        bool link = false;
    };
    /// Before the first create(): deletes the files and links that an earlier import left at the paths of `items`, so that what is
    /// there afterwards is of this one, and writes the files of add().
    void prepare(const std::vector<Item>& items);
    std::ofstream create(const std::string& path);
    void close(std::ofstream& out, const std::string& path, bool executable);
    /// Makes symbolic links (their path and target), when every file is there. Where Windows does not allow it: KOMPOU8009, a warning.
    void makeLinks(std::vector<std::pair<std::string, std::string>> links);
    void writeDefinition(const std::string& text);

    [[noreturn]] void cannotWrite(const std::string& path, const std::string& why = {});

private:
    std::filesystem::path at(const std::string& path) const { return folder_ / std::filesystem::u8path(path); }
    void refuseTwin(const std::string& path);
    void makeLink(const std::string& path, const std::filesystem::path& target);

    struct Added {
        std::string bytes;
        bool executable = false;
    };
    std::string package_;
    Diagnostics& d_;
    std::filesystem::path definition_, folder_;
    std::map<std::string, Added> added_;
    std::vector<std::string> written_;
    bool linkWarned_ = false;
};

/// Whether `target`, of a symbolic link at `path`, stays below the folder that `path` is relative to (a "/" in front is ignored).
/// An absolute one does not.
bool linkStaysBelow(const std::string& path, const std::string& target);

} // namespace kompou
