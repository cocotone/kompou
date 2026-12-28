// What a .deb or .rpm that another tool built (dpkg-deb, rpmbuild) says about itself, in the words of a definition, for `kompou import`
// (linuxpkg/Import.h). A definition has no key for much of it: relations such as Breaks or Suggests, triggers.
// Nothing of that goes missing without being named: it is in `changed`, `leftOut` or `notes`.
#pragma once

#include "linuxpkg/DebReader.h"
#include "linuxpkg/Lower.h"
#include "linuxpkg/RpmHeader.h"

#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

/// No definition can build a package like this one.
struct Unsupported : std::runtime_error {
    using std::runtime_error::runtime_error;
};

struct OtherPackage {
    /// Without items, libraries and scripts. Its name, version, maintainer and relations are such that linuxpkg::check takes them.
    Product product;
    std::string manufacturer;
    std::string sameVersion;           // the whole version, "2:5.1-2", when the definition keeps it
    std::vector<std::string> changed;  // "version 5.1^2-1 -> 5.1+2-1"
    std::vector<std::string> leftOut;  // relations and the like: "Breaks: example (<< 2)"
    std::vector<std::string> notes;

    struct Script {
        std::string name;     // "postinst", "post"
        std::string text;     // "" when `program` alone runs
        std::string program;  // of an .rpm: "/bin/sh", "<lua>"; "" for a .deb, whose scripts name it in their first line
    };
    std::vector<Script> scripts;

    std::set<std::string> config;  // the paths of the configuration files
    /// What the header of an .rpm says about its files, by their paths. They need not be in the package (%ghost).
    struct File {
        uint64_t size = 0;
        uint32_t flags = 0;
        std::string owner;         // "user:group", "" for root:root
        std::string capabilities;  // "cap_net_raw=ep"
    };
    std::map<std::string, File> files;
};

/// Throw Unsupported, or std::runtime_error when the package is damaged.
OtherPackage describeDeb(const DebFile& deb);
OtherPackage describeRpm(const RpmHeader& header);

/// "a, b, c and 4 more": up to five of `names`, of `all` (0: as many as there are).
std::string shortList(const std::vector<std::string>& names, size_t all = 0);

/// `s` for a definition: a text that is not UTF-8 is read as Latin-1, and control characters become spaces, but for line feeds when
/// `lines` is set.
std::string plainText(const std::string& s, bool lines = false);
bool isUtf8(const std::string& s);

} // namespace kompou::linuxpkg
