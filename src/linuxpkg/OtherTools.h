// What a .deb or .rpm that another tool built (dpkg-deb, rpmbuild) says about itself, in the words of a definition, for `kompou import`
// (linuxpkg/Import.h). A definition has no key for much of it: relations such as Breaks or Suggests, triggers.
// Nothing of that goes missing without being named: it is in `changed`, `leftOut` or `notes`.
//
// The parts that `kompou diff` reads as well (linuxpkg/Compare.h) are below, on their own.
#pragma once

#include "linuxpkg/DebReader.h"
#include "linuxpkg/Lower.h"
#include "linuxpkg/RpmHeader.h"
#include "linuxpkg/RpmTags.h"

#include <cstdint>
#include <map>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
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
        std::string options;  // of an .rpm: "expand" (%pre -e), "critical", "priority 100"
    };
    std::vector<Script> scripts;

    std::set<std::string> config;  // the paths of the configuration files
    /// What the header of an .rpm says about its files, by their paths. They need not be in the package (%ghost).
    struct File {
        uint64_t size = 0;
        uint32_t flags = 0, mode = 0;  // `mode`: with the kind
        std::string link;
        std::string owner;         // "user:group", "" for root:root
        std::string capabilities;  // "cap_net_raw=ep"
    };
    std::map<std::string, File> files;
};

/// Throw Unsupported, or std::runtime_error when the package is damaged.
OtherPackage describeDeb(const DebFile& deb);
OtherPackage describeRpm(const RpmHeader& header);

/// The fields of a control file (deb-control(5)): name and value by the name in lowercase, as dpkg compares them. A value of several
/// lines is without the space at the start of each.
std::map<std::string, std::pair<std::string, std::string>> debFields(const std::string& control);

struct RpmRelationEntry {
    std::string name, version, text;  // `text`: "name >= 1.2"
    uint32_t flags = 0;
};
std::vector<RpmRelationEntry> rpmRelations(const RpmHeader& header, const rpmtag::RelationTags& tags);

/// The scripts of an .rpm and of its triggers ("trigger-1").
std::vector<OtherPackage::Script> rpmScripts(const RpmHeader& header);

/// What starts the triggers of an .rpm: `script` is one of rpmScripts, "trigger-1", or `kind` when the header does not say which.
struct RpmTrigger {
    std::string kind, script;
    RpmRelationEntry on;
};
std::vector<RpmTrigger> rpmTriggers(const RpmHeader& header);

/// What the header of an .rpm says about a file.
struct RpmFileEntry {
    std::string path;
    uint32_t mode = 0;  // with the kind
    uint64_t size = 0;
    uint32_t flags = 0;
    std::string link, owner, capabilities;  // `owner`: "user:group"
};
/// Throws std::runtime_error for paths that no system has: many files can share the text of one long folder.
std::vector<RpmFileEntry> rpmFiles(const RpmHeader& header);

/// f file, d folder, l link, c character device, b block device, p pipe, s another kind: of a mode with the kind.
char kindOf(uint32_t mode);

/// The installed path of an entry of an archive, "/opt/example" for "./opt/example/"; "/" for the folder at the top. Some tools leave
/// out the "." or all of the "./".
std::string installedPath(const std::string& archived);

/// "user:group" of an entry of a .deb: dpkg takes the names when the system has them, else the numbers.
std::string ownerOf(const TarEntry& entry);

/// "a, b, c and 4 more": up to five of `names`, of `all` (0: as many as there are).
std::string shortList(const std::vector<std::string>& names, size_t all = 0);

/// `s` for a definition: a text that is not UTF-8 is read as Latin-1, and control characters become spaces, but for line feeds when
/// `lines` is set.
std::string plainText(const std::string& s, bool lines = false);
bool isUtf8(const std::string& s);

} // namespace kompou::linuxpkg
