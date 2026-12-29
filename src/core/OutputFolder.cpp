#include "core/OutputFolder.h"

#include "core/Paths.h"
#include "core/Text.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou {

void OutputFolder::open(const std::string& definition, bool force) {
    definition_ = fs::absolute(fs::u8path(definition));
    folder_ = definition_.parent_path();
    std::error_code ec;
    if (fs::is_symlink(definition_, ec)) {  // also one that leads nowhere, which exists() does not see
        d_.error("KOMPOU8004", definition_.u8string(), "the definition would be written through a link", "Delete the link, or choose another file with -o.");
        throw Refused();
    }
    if (fs::exists(definition_, ec) && !force) {
        d_.error("KOMPOU8002", definition_.u8string(), "the file already exists", "Pass --force to overwrite it, or choose another file with -o.");
        throw Refused();
    }
}

void OutputFolder::checkPath(const std::string& path, bool link) {
    // What Windows refuses in a name besides that would otherwise stop the import after some files are written.
    const bool refused = kWindows && std::any_of(path.begin(), path.end(), [](unsigned char c) { return c < 0x20 || std::strchr("\"<>|?*", c); });
    if (refused || !isPathBelow(path, kWindows)) {
        const bool name = isPathBelow(path, false);
        d_.error("KOMPOU8004", package_, "cannot write " + path + (name ? ": Windows does not allow this name" : ": it is not a path in the output folder"),
                 name ? "Import the package on macOS or Linux." : "The package is damaged, or it is not one that Kompou built.");
        throw Refused();
    }
    if (!hasLinkBelow(folder_, fs::u8path(link ? path.substr(0, path.rfind('/')) : path))) return;
    d_.error("KOMPOU8004", at(path).u8string(), "cannot write " + path + ": there is a link on the way to it", "Delete the link, or choose another folder with -o.");
    throw Refused();
}

void OutputFolder::cannotWrite(const std::string& path, const std::string& why) {
    d_.error("KOMPOU8004", path, "cannot write " + at(path).u8string() + (why.empty() ? "" : ": " + why), "Check the output folder.");
    throw Refused();
}

void OutputFolder::add(const std::string& path, const std::string& bytes, bool executable) {
    checkPath(path);
    if (!added_.emplace(path, Added{bytes, executable}).second) throw std::runtime_error("the package has two files for " + path);
}

void OutputFolder::prepare(const std::vector<Item>& items) {
    auto clear = [&](const std::string& path, bool link) {
        checkPath(path, link);
        std::error_code ec;
        const auto type = fs::symlink_status(at(path), ec).type();
        if (type != fs::file_type::regular && type != fs::file_type::symlink) return;
        if (!fs::remove(at(path), ec) && ec) cannotWrite(path, ec.message());
    };
    for (auto& [path, file] : added_) clear(path, false);
    for (auto& item : items) clear(item.path, item.link);
    for (auto& [path, file] : added_) {
        auto out = create(path);
        out.write(file.bytes.data(), std::streamsize(file.bytes.size()));
        close(out, path, file.executable);
    }
}

/// prepare() deleted what was at `path`: a file or link that is there now is of this package.
void OutputFolder::refuseTwin(const std::string& path) {
    std::error_code ec;
    const auto type = fs::symlink_status(at(path), ec).type();
    if (type != fs::file_type::regular && type != fs::file_type::symlink) return;
    auto twin = std::find_if(written_.begin(), written_.end(), [&](auto& w) { return iequals(w, path); });
    d_.error("KOMPOU8004", package_,
             "cannot write both " + (twin == written_.end() ? "another file of the package" : *twin) + " and " + path + ": they are the same file on this disk",
             "Choose an output folder on a case-sensitive volume, or import the package on Linux.");
    throw Refused();
}

std::ofstream OutputFolder::create(const std::string& path) {
    checkPath(path);
    refuseTwin(path);
    std::error_code ec;
    fs::create_directories(at(path).parent_path(), ec);
    std::ofstream out(at(path), std::ios::binary | std::ios::trunc);
    if (!out) cannotWrite(path);
    written_.push_back(path);
    return out;
}

void OutputFolder::close(std::ofstream& out, const std::string& path, bool executable) {
    out.close();
    if (!out) cannotWrite(path);
    std::error_code ec;
    if (executable)
        fs::permissions(at(path), fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
}

void OutputFolder::makeLinks(std::vector<std::pair<std::string, std::string>> links) {
    // Windows has to know whether a link leads to a folder, so there those that lead to another link wait until it is made.
    std::vector<std::pair<std::string, std::string>> waiting;
    for (int round = kWindows ? 8 : 0; !links.empty(); --round) {
        for (auto& [path, to] : links) {
            const auto target = fs::u8path(to).make_preferred();
            std::error_code ec;
            if (round > 0 && !fs::exists(at(path).parent_path() / target, ec)) waiting.emplace_back(path, to);
            else makeLink(path, target);
        }
        if (waiting.size() == links.size()) round = 1;  // none of them will have its target
        links = std::exchange(waiting, {});
    }
}

void OutputFolder::makeLink(const std::string& path, const fs::path& target) {
    checkPath(path, true);
    refuseTwin(path);
    std::error_code ec;
    fs::create_directories(at(path).parent_path(), ec);
    if (fs::is_directory(at(path).parent_path() / target, ec)) fs::create_directory_symlink(target, at(path), ec);
    else fs::create_symlink(target, at(path), ec);
    if (!ec) {
        written_.push_back(path);
        return;
    }
    if (!kWindows) cannotWrite(path, ec.message());
    if (!linkWarned_)
        d_.warning("KOMPOU8009", at(path).u8string(), "cannot make the symbolic link " + at(path).u8string() + ": " + ec.message(),
                   "Turn on the developer mode of Windows (or run as administrator) to make symbolic links, or import the\n"
                   "package on macOS or Linux. The definition does not build without them.");
    linkWarned_ = true;
}

void OutputFolder::writeDefinition(const std::string& text) {
    std::error_code ec;
    fs::create_directories(folder_, ec);
    std::ofstream f(definition_, std::ios::binary | std::ios::trunc);
    f << text;
    f.close();
    if (f) return;
    d_.error("KOMPOU8004", definition_.u8string(), "cannot write the definition", "Check the output path.");
    throw Refused();
}

bool linkStaysBelow(const std::string& path, const std::string& target) {
    if (target.empty() || target[0] == '/' || target.find('\0') != std::string::npos) return false;
    if (kWindows && target.find_first_of("\\:") != std::string::npos) return false;
    size_t depth = size_t(std::count(path.begin(), path.end(), '/')) - (path[0] == '/' ? 1 : 0);  // of the folder of the link
    for (auto& part : split(target, '/')) {
        if (part.empty() || part == ".") continue;
        if (part != "..") ++depth;
        else if (depth-- == 0) return false;
    }
    return true;
}

} // namespace kompou
