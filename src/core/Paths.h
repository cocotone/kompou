// Work folders in the temporary folder, the folders of a project, and links in folders that came from somewhere else.
#pragma once

#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>
#include <vector>
#if !defined(_WIN32)
#include <sys/stat.h>
#endif

namespace kompou {

/// Makes a new folder "kompou-<what>-<random>" in the temporary folder, which only this user can open (on Windows it
/// inherits the rights of the temporary folder, which is the user's own). A folder that is there already is never taken:
/// in a shared /tmp, another user could have made it and could change what is built in it.
inline std::filesystem::path makePrivateFolder(const std::string& what) {
    namespace fs = std::filesystem;
    const auto base = fs::temp_directory_path();
    std::random_device random;
    for (int attempt = 0; attempt < 16; ++attempt) {
        char name[32];
        std::snprintf(name, sizeof name, "%08x%08x", unsigned(random()), unsigned(random()));
        auto dir = base / ("kompou-" + what + "-" + name);
#if defined(_WIN32)
        std::error_code ec;
        if (fs::create_directory(dir, ec)) return dir;
#else
        if (::mkdir(dir.c_str(), 0700) == 0) return dir;
        if (errno != EEXIST) break;
#endif
    }
    throw std::runtime_error("cannot make a work folder in " + base.u8string());
}

/// A folder of makePrivateFolder(), removed with the object.
struct PrivateFolder {
    std::filesystem::path path;
    explicit PrivateFolder(const std::string& what) : path(makePrivateFolder(what)) {}
    PrivateFolder(const PrivateFolder&) = delete;
    PrivateFolder& operator=(const PrivateFolder&) = delete;
    ~PrivateFolder() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

/// The folders where the files of a project that `start` is in may be, `start` first: up to the project's folder, which is
/// the nearest one with a .git (a folder, or the file of a worktree or submodule), else the nearest one with a package.json.
/// Without either only `start`. Never a folder that every user can make files in, such as /tmp and /Users/Shared, nor what is
/// above it; and the .git of the root of a disk does not count, where every user of Windows can make a folder.
inline std::vector<std::filesystem::path> projectFolders(const std::filesystem::path& start) {
    namespace fs = std::filesystem;
    std::vector<fs::path> folders;
    std::error_code ec;
    if (start.empty()) return folders;
    auto dir = fs::absolute(start, ec).lexically_normal();
    if (!dir.has_filename() && dir != dir.root_path()) dir = dir.parent_path();  // "a/" is "a"
    size_t project = 0;  // how many of the folders belong to the project
    for (; !dir.empty(); dir = dir.parent_path()) {
        const auto perms = fs::status(dir, ec).permissions();
        const auto shared = fs::perms::sticky_bit | fs::perms::others_write;
        if (!ec && (perms & shared) == shared) break;
        const bool root = dir == dir.root_path();
        folders.push_back(dir);
        if (!root && fs::exists(dir / ".git", ec)) return folders;
        if (!project && fs::is_regular_file(dir / "package.json", ec)) project = folders.size();
        if (root) break;
    }
    if (!folders.empty()) folders.resize(project ? project : 1);
    return folders;
}

/// Whether a step of `relative`, below the folder `root`, is a link (a symbolic link, or a junction of Windows) or cannot be
/// looked at. Steps that do not exist are none.
inline bool hasLinkBelow(const std::filesystem::path& root, const std::filesystem::path& relative) {
    namespace fs = std::filesystem;
    auto step = root;
    for (const auto& name : relative) {
        step /= name;
        std::error_code ec;
        auto type = fs::symlink_status(step, ec).type();
        if (type == fs::file_type::not_found) return false;
        if (type != fs::file_type::regular && type != fs::file_type::directory) return true;
    }
    return false;
}

/// The first link in the folder `dir` that leads out of it, or "". Links that stay inside are part of macOS bundles.
inline std::string linkOutOf(const std::filesystem::path& dir) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto root = fs::canonical(dir, ec);
    if (ec || !fs::is_directory(root, ec)) return {};  // missing, or a file: nothing in it
    fs::recursive_directory_iterator it(root, ec), end;
    for (; !ec && it != end; it.increment(ec)) {
        std::error_code e;
        auto type = it->symlink_status(e).type();
        if (type == fs::file_type::regular || type == fs::file_type::directory) continue;
        auto target = fs::weakly_canonical(it->path(), e);
        auto rel = target.lexically_relative(root);
        if (e || rel.empty() || *rel.begin() == "..") return it->path().lexically_relative(root).generic_u8string();
    }
    return ec ? std::string(".") : std::string();
}

} // namespace kompou
