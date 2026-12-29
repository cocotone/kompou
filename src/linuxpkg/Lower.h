// From a checked definition (linuxpkg::check) to what a Linux package contains, the same for every package format.
//
//   - The package has the files of all features: dpkg and rpm have none to choose from.
//   - Files are owned by root:root. ELF files and those that start with "#!" get 0755, others 0644, folders 0755, but for those of
//     linux.modes.
//   - A source that is a symbolic link is packaged as the link. It must lead to something in the package (KOMPOU1810), as
//     must the links of linux.links.
//   - Files below /etc, and those of linux.configFiles, are configuration files: an upgrade keeps the changes of the user.
//   - The units of LinuxSystemdSystemFolder that can be enabled (an [Install] section) are managed by the scripts that
//     Kompou writes (linuxpkg/Scripts.h).
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "linuxpkg/Check.h"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

struct Item {
    std::string path;    // "/opt/example/bin/example"
    bool directory = false;
    bool config = false;
    uint32_t mode = 0;   // the permissions alone
    std::string source;  // files: the file on the build machine
    uint64_t size = 0;   // files
    std::string link;    // a symbolic link: its target
};

struct Product {
    std::string name, version, revision, vendor, maintainer, summary, homepage;
    std::string description;  // lines separated by "\n"
    int64_t epoch = 0;        // 0: none
    ir::Platform platform = ir::Platform::X64;
    std::vector<Item> items;         // by path, a folder before what is in it, without "/"
    std::vector<std::string> units;  // "example.service": enabled and started
    std::string preinstall, postinstall, preremove, postremove;  // the text of the scripts of the definition
    ir::LinuxDeb deb;
    ir::LinuxRpm rpm;
    /// The libraries that the programs load and the package does not have, as rpm names them: "libc.so.6()(64bit)", and
    /// "libc.so.6(GLIBC_2.34)(64bit)" for a version of its symbols. Those of programs for other processors are left out.
    std::vector<std::string> libraries;
};

/// The version as apt and dnf compare it: "2:1.5-4", without an epoch of 0, and without a revision when there is none.
std::string fullVersion(const Product& p);

/// Gives `p` the parts of `text`, a version as fullVersion writes it. The epoch is -1 when it is none that dpkg takes.
void setFullVersion(Product& p, const std::string& text);

/// The largest file that the header of a tar archive describes in octal digits: 8 GiB - 1.
constexpr uint64_t kMaxFileSize = 077777777777ull;

/// The product of a definition that linuxpkg::check accepted for `target` (`layout` is its result). Reports what the files show:
/// two entries at one path (KOMPOU4202), links that lead nowhere, programs for another processor, and what some systems of rpm refuse.
Product lower(const ir::Package& pkg, const Layout& layout, const std::string& target, Diagnostics& d);

/// The permissions that a file gets which starts with these bytes: the first 64, or all of a shorter one.
uint32_t filePermissions(const std::string& start);

/// What the symbolic link at `path` with the target `link` leads to in a package, through other links of it: a path, or "" when it leads
/// to nothing there. `linkAt` gives for a path of the package the target of the link there, or an empty text for a file or folder; null
/// when there is nothing.
std::string followInPackage(const std::string& path, const std::string& link, const std::function<const std::string*(const std::string&)>& linkAt);

/// Whether systemd can enable the unit `name` with this text: a unit with an [Install] section that is no template.
bool isManagedUnit(const std::string& name, const std::string& text);

} // namespace kompou::linuxpkg
