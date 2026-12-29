#include "linuxpkg/OtherTools.h"

#include "core/Bytes.h"
#include "core/PackageDiff.h"
#include "core/Text.h"
#include "linuxpkg/Check.h"
#include "linuxpkg/Deb.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/RpmTags.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace kompou::linuxpkg {

namespace {

constexpr size_t kMaxScripts = 1000;
constexpr size_t kMaxPath = 4096;            // PATH_MAX of Linux
constexpr size_t kMaxPathBytes = 64u << 20;  // of the paths in the header of an .rpm, together

/// The address that a maintainer gets who has none. The domain can never exist (RFC 2606).
constexpr const char* kNoAddress = "unknown@example.invalid";

bool isDigit(char c) { return c >= '0' && c <= '9'; }

/// `s` in one line, with single spaces.
std::string words(const std::string& s) {
    std::string out;
    for (auto& word : split(plainText(s), ' '))
        if (!word.empty()) out += (out.empty() ? "" : " ") + word;
    return out;
}

/// What both kinds of package have, with the words of a definition.
class Description {
public:
    void name(const std::string& original) {
        auto& name = out.product.name;
        for (char c : toLowerAscii(original)) name += c == '_' ? '-' : c;
        if (!isPackageName(name)) throw Unsupported("its name '" + plainText(original) + "' is none that a definition can have (linux.packageName)");
        change("name", original, name);
    }

    /// The version, epoch and revision of `original` in the form that a definition can have, for `target`.
    void version(const Product& original, const std::string& target) {
        auto& p = out.product;
        for (char c : original.version.substr(std::min(original.version.find_first_of("0123456789"), original.version.size())))
            p.version += c == '^' ? '+' : isVersion(std::string("0") + c) ? c : '.';
        if (p.version.empty()) p.version = "0";
        p.epoch = original.epoch < 0 || original.epoch > kMaxEpoch ? 0 : original.epoch;
        for (char c : original.revision) p.revision += isRevision(std::string(1, c), target) ? c : '.';
        // The release of an .rpm is 1 when the definition has no revision.
        auto whole = [&](const Product& of) { return fullVersion(of) + (target == "rpm" && of.revision.empty() ? "-1" : ""); };
        change("version", whole(original), whole(p));
        if (whole(original) == whole(p)) out.sameVersion = whole(p);
    }

    void platform(const std::string& name, const std::string& target) {
        static const std::map<std::string, ir::Platform> known = {
            {"amd64", ir::Platform::X64},  {"x86_64", ir::Platform::X64}, {"all", ir::Platform::X64},  {"noarch", ir::Platform::X64}, {"arm64", ir::Platform::Arm64},
            {"aarch64", ir::Platform::Arm64}, {"i386", ir::Platform::X86},   {"i486", ir::Platform::X86}, {"i586", ir::Platform::X86},   {"i686", ir::Platform::X86}};
        auto it = known.find(name);
        if (it == known.end()) throw Unsupported("it is for the processor '" + plainText(name) + "', and a definition is for x64, arm64 or x86");
        out.product.platform = it->second;
        const std::string written = target == "rpm" ? rpmArchitecture(it->second) : debArchitecture(it->second);
        if (name == "all" || name == "noarch") out.changed.push_back("architecture " + name + " (every processor) -> x64");
        else change("architecture", name, written);  // "i586"
    }

    /// "Name <address>" from what the package has.
    void maintainer(const std::string& original, const std::string& otherName) {
        const auto text = words(original);
        auto& m = out.product.maintainer;
        if (const auto first = text.substr(0, std::min(text.find('>'), text.size() - (text.empty() ? 0 : 1)) + 1); isMaintainer(first)) {
            m = first;  // of a list, the first one
            if (first != text) out.notes.push_back("the maintainer is the first one of: " + text);
            return;
        }
        std::string name;
        for (char c : text.substr(0, text.find('<')))
            if (c != '>') name += c;
        const bool address = name.find('@') != std::string::npos && name.find(' ') == std::string::npos;
        const auto mail = address ? name : std::string(kNoAddress);
        name = words(address || name.empty() ? otherName : name);
        m = name + " <" + mail + ">";
        if (!isMaintainer(m)) m = out.product.name + " <" + kNoAddress + ">";
        out.notes.push_back("linux.maintainer is made up, because the package has " + (text.empty() ? "none" : "'" + text + "', without a name and an address") + ": " + m);
    }

    void texts(const std::string& summary, const std::string& description, const std::string& homepage) {
        auto& p = out.product;
        p.summary = plainText(summary);
        p.description = plainText(description, true);
        while (!p.description.empty() && p.description.back() == '\n') p.description.pop_back();
        if (p.description == p.summary) p.description.clear();
        p.homepage = plainText(homepage);
        if (!isUtf8(summary) || !isUtf8(description)) out.notes.push_back("texts that are not UTF-8 are read as Latin-1");
    }

    void leaveOut(const std::string& what) { out.leftOut.push_back(what); }

    /// Adds a relation to a list of the product, once.
    void relation(std::vector<std::string>& list, const std::string& r) {
        if (relations[&list].insert(r).second) list.push_back(r);
    }

    OtherPackage out;

private:
    std::map<const std::vector<std::string>*, std::set<std::string>> relations;

    void change(const std::string& what, const std::string& from, const std::string& to) {
        if (from != to) out.changed.push_back(what + " " + (from.empty() ? "(none)" : plainText(from)) + " -> " + to);
    }
};

using rpmtag::RelationTags;

/// Whether the build finds this requirement in the programs of the package again (Contents::checkPrograms in linuxpkg/Lower.cpp).
bool isFoundAgain(const std::string& name, ir::Platform platform) {
    const auto library = name.substr(0, name.find('('));
    return library.find(".so") != std::string::npos && (startsWith(library, "lib") || startsWith(library, "ld")) &&
           endsWith(name, "(64bit)") == (platform != ir::Platform::X86);
}

struct TriggerKind { const char* name; uint32_t script, program, flags, priorities, index; const RelationTags& on; };
constexpr TriggerKind kTriggerKinds[] = {
    {"trigger", rpmtag::kTriggerScripts, rpmtag::kTriggerScriptProg, rpmtag::kTriggerScriptFlags, 0, rpmtag::kTriggerIndex, rpmtag::kTriggers},
    {"filetrigger", rpmtag::kFileTriggerScripts, rpmtag::kFileTriggerScriptProg, rpmtag::kFileTriggerScriptFlags, rpmtag::kFileTriggerPriorities, rpmtag::kFileTriggerIndex,
     rpmtag::kFileTriggers},
    {"transfiletrigger", rpmtag::kTransFileTriggerScripts, rpmtag::kTransFileTriggerScriptProg, rpmtag::kTransFileTriggerScriptFlags, rpmtag::kTransFileTriggerPriorities,
     rpmtag::kTransFileTriggerIndex, rpmtag::kTransFileTriggers}};
constexpr uint64_t kUsualPriority = 1000000;  // of a file trigger without -P

std::string numbered(const std::string& name, uint64_t index) { return name + "-" + std::to_string(index + 1); }

} // namespace

std::map<std::string, std::pair<std::string, std::string>> debFields(const std::string& control) {
    std::map<std::string, std::pair<std::string, std::string>> out;
    std::string* last = nullptr;
    for (auto line : split(control, '\n')) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        if (line[0] == ' ' || line[0] == '\t') {
            if (last) *last += "\n" + line.substr(1);
            continue;
        }
        const auto colon = line.find(':');
        if (colon == std::string::npos) throw std::runtime_error("its control file is damaged");
        const auto start = std::min(line.find_first_not_of(" \t", colon + 1), line.size());
        const auto name = line.substr(0, colon);
        auto& field = out[toLowerAscii(name)];
        field = {name, line.substr(start)};
        last = &field.second;
    }
    return out;
}

std::vector<RpmRelationEntry> rpmRelations(const RpmHeader& h, const RelationTags& tags) {
    const auto names = h.stringValues(tags.name), versions = h.stringValues(tags.version);
    const auto flags = h.numbers(tags.flags);
    if (names.empty()) return {};
    // Without a version for any of them, the lists of versions and flags can be missing.
    if ((names.size() != versions.size() && !versions.empty()) || (names.size() != flags.size() && !flags.empty()))
        throw std::runtime_error("a damaged list of packages in the header");
    std::vector<RpmRelationEntry> out;
    for (size_t i = 0; i < names.size(); ++i) {
        RpmRelationEntry r{names[i], versions.empty() ? std::string() : versions[i], names[i], flags.empty() ? 0 : uint32_t(flags[i])};
        const std::string compare = std::string(r.flags & rpmtag::kLess ? "<" : r.flags & rpmtag::kGreater ? ">" : "") + (r.flags & rpmtag::kEqual ? "=" : "");
        if (!compare.empty()) r.text += " " + compare + " " + r.version;
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<OtherPackage::Script> rpmScripts(const RpmHeader& h) {
    using namespace rpmtag;
    std::vector<OtherPackage::Script> out;
    auto add = [&](const std::string& name, const std::string& text, const std::string& program, const std::vector<uint64_t>& flags, size_t i, uint64_t priority) {
        if (text.empty() && program.empty()) return;
        if (out.size() >= kMaxScripts) throw std::runtime_error("the package has too many scripts");
        std::string options;
        for (auto& [flag, word] : kScriptFlagNames)
            if (i < flags.size() && flags[i] & flag) options += (options.empty() ? "" : ", ") + std::string(word);
        if (priority != kUsualPriority) options += (options.empty() ? "" : ", ") + ("priority " + std::to_string(priority));
        out.push_back({name, text, program, options});
    };
    const struct { const char* name; uint32_t script, program, flags; } scripts[] = {
        {"pre", kPreIn, kPreInProg, kPreInFlags}, {"post", kPostIn, kPostInProg, kPostInFlags}, {"preun", kPreUn, kPreUnProg, kPreUnFlags},
        {"postun", kPostUn, kPostUnProg, kPostUnFlags}, {"pretrans", kPreTrans, kPreTransProg, kPreTransFlags},
        {"posttrans", kPostTrans, kPostTransProg, kPostTransFlags}, {"preuntrans", kPreUnTrans, kPreUnTransProg, kPreUnTransFlags},
        {"postuntrans", kPostUnTrans, kPostUnTransProg, kPostUnTransFlags}, {"verifyscript", kVerifyScript, kVerifyScriptProg, kVerifyScriptFlags}};
    for (auto& s : scripts) {
        const auto text = h.stringValues(s.script);
        add(s.name, text.empty() ? std::string() : text[0], join(h.stringValues(s.program), " "), h.numbers(s.flags), 0, kUsualPriority);
    }
    for (auto& t : kTriggerKinds) {
        const auto texts = h.stringValues(t.script), programs = h.stringValues(t.program);
        const auto flags = h.numbers(t.flags), priorities = t.priorities ? h.numbers(t.priorities) : std::vector<uint64_t>();
        for (size_t i = 0; i < texts.size(); ++i)
            add(numbered(t.name, i), texts[i], i < programs.size() ? programs[i] : "/bin/sh", flags, i, i < priorities.size() ? priorities[i] : kUsualPriority);
    }
    return out;
}

std::vector<RpmTrigger> rpmTriggers(const RpmHeader& h) {
    std::vector<RpmTrigger> out;
    for (auto& t : kTriggerKinds) {
        auto relations = rpmRelations(h, t.on);
        const auto index = h.numbers(t.index);
        for (size_t i = 0; i < relations.size(); ++i) out.push_back({t.name, i < index.size() ? numbered(t.name, index[i]) : t.name, std::move(relations[i])});
    }
    return out;
}

char kindOf(uint32_t mode) {
    switch (mode & 0170000) {
    case 0100000: return 'f';
    case 0040000: return 'd';
    case 0120000: return 'l';
    case 0020000: return 'c';
    case 0060000: return 'b';
    case 0010000: return 'p';
    default: return 's';
    }
}

std::vector<RpmFileEntry> rpmFiles(const RpmHeader& h) {
    using namespace rpmtag;
    const auto names = h.stringValues(kBaseNames), folders = h.stringValues(kDirNames), links = h.stringValues(kFileLinkTos), users = h.stringValues(kFileUserName),
               groups = h.stringValues(kFileGroupName), capabilities = h.stringValues(kFileCaps);
    const auto indexes = h.numbers(kDirIndexes), modes = h.numbers(kFileModes), sizes = h.numbers(h.has(kLongFileSizes) ? kLongFileSizes : kFileSizes), flags = h.numbers(kFileFlags);
    const size_t n = names.size();
    for (auto size : {indexes.size(), modes.size(), sizes.size(), flags.size(), users.size(), groups.size(), links.empty() ? n : links.size(), capabilities.empty() ? n : capabilities.size()})
        if (size != n) throw std::runtime_error("a damaged list of files in the header");
    std::vector<RpmFileEntry> out;
    size_t bytes = 0;
    for (size_t i = 0; i < n; ++i) {
        if (indexes[i] >= folders.size()) throw std::runtime_error("a damaged list of files in the header");
        const size_t path = folders[size_t(indexes[i])].size() + names[i].size();
        if (path > kMaxPath) throw std::runtime_error("a path that is too long: " + names[i].substr(0, 100));
        if ((bytes += path) > kMaxPathBytes) throw std::runtime_error("the package has too many files");
        out.push_back({folders[size_t(indexes[i])] + names[i], uint32_t(modes[i]), sizes[i], uint32_t(flags[i]), links.empty() ? "" : links[i], users[i] + ":" + groups[i],
                       capabilities.empty() ? "" : capabilities[i]});
    }
    return out;
}

std::string installedPath(const std::string& archived) {
    std::string p = startsWith(archived, "./") ? archived.substr(1) : archived == "." ? "/" : startsWith(archived, "/") ? archived : "/" + archived;
    if (p.size() > 1 && p.back() == '/') p.pop_back();
    return p;
}

std::string ownerOf(const TarEntry& e) {
    auto name = [](const std::string& text, uint64_t id) { return !text.empty() ? text : id ? std::to_string(id) : std::string("root"); };
    return name(e.owner, e.uid) + ":" + name(e.group, e.gid);
}

bool isUtf8(const std::string& s) {
    for (size_t i = 0; i < s.size();) {
        const auto c = uint8_t(s[i]);
        const size_t more = c < 0x80 ? 0 : c >= 0xC2 && c < 0xE0 ? 1 : c >= 0xE0 && c < 0xF0 ? 2 : c >= 0xF0 && c < 0xF5 ? 3 : 9;
        if (more > s.size() - i - 1) return false;
        uint32_t v = c & (0xFF >> (more + 2));
        for (size_t k = 1; k <= more; ++k) {
            if ((uint8_t(s[i + k]) & 0xC0) != 0x80) return false;
            v = v << 6 | (uint8_t(s[i + k]) & 0x3F);
        }
        if ((more == 2 && (v < 0x800 || (v >= 0xD800 && v < 0xE000))) || (more == 3 && (v < 0x10000 || v > 0x10FFFF))) return false;
        i += more + 1;
    }
    return true;
}

std::string plainText(const std::string& s, bool lines) {
    std::string out;
    if (isUtf8(s)) out = s;
    else
        for (char c : s) appendUtf8(out, uint8_t(c));
    for (auto& c : out)
        if ((uint8_t(c) < 0x20 && !(lines && c == '\n')) || c == 0x7F) c = ' ';
    return out;
}

std::string shortList(const std::vector<std::string>& names, size_t all) {
    const size_t shown = std::min<size_t>(names.size(), 5);
    all = std::max(all, names.size());
    std::string out;
    for (size_t i = 0; i < shown; ++i) out += (i ? ", " : "") + plainText(names[i]);
    return all > shown ? out + " and " + std::to_string(all - shown) + " more" : out;
}

OtherPackage describeDeb(const DebFile& deb) {
    auto file = [&](const char* name) {
        auto it = deb.controls.find(name);
        return it == deb.controls.end() ? std::string() : it->second;
    };
    auto fields = debFields(file("control"));
    /// Takes a field; what is left at the end has no place in a definition.
    auto take = [&](const char* name) {
        auto node = fields.extract(name);
        return node.empty() ? std::string() : node.mapped().second;
    };
    Description d;
    d.name(take("package"));
    Product version;
    setFullVersion(version, take("version"));
    d.version(version, "deb");
    d.platform(take("architecture"), "deb");
    d.maintainer(take("maintainer"), d.out.product.name);
    d.out.manufacturer = d.out.product.maintainer.substr(0, d.out.product.maintainer.find(" <"));
    const auto description = take("description");
    const auto end = std::min(description.find('\n'), description.size());
    std::string text;
    for (auto& line : split(end < description.size() ? description.substr(end + 1) : std::string(), '\n')) text += (line == "." ? std::string() : line) + "\n";
    d.texts(description.substr(0, end), text, take("homepage"));

    auto& p = d.out.product.deb;
    const std::pair<const char*, std::vector<std::string>*> lists[] = {
        {"pre-depends", &p.depends}, {"depends", &p.depends}, {"recommends", &p.recommends}, {"conflicts", &p.conflicts}, {"replaces", &p.replaces}};
    for (auto& [name, list] : lists) {
        auto it = fields.find(name);
        if (it == fields.end()) continue;
        const auto shown = it->second.first;
        std::vector<std::string> early;
        for (auto& relation : split(take(name), ',')) {
            const auto r = words(relation);
            if (r.empty()) continue;
            if (!isDebRelation(r)) d.leaveOut(shown + ": " + r);
            else d.relation(*list, r);
            if (std::string(name) == "pre-depends") early.push_back(r);
        }
        if (!early.empty()) d.out.notes.push_back("the packages of Pre-Depends are in linux.deb.depends, which does not ask for them before the files are unpacked: " + shortList(early));
    }
    const auto section = take("section");
    p.section = section;
    if (section.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-/") != std::string::npos) {
        p.section.clear();
        d.leaveOut("Section: " + words(section));
    }
    for (auto* name : {"provides", "breaks", "suggests", "enhances", "multi-arch", "essential", "protected"})
        if (auto it = fields.find(name); it != fields.end()) {
            d.leaveOut(it->second.first + ": " + words(it->second.second));
            fields.erase(it);
        }
    take("installed-size");  // counted again
    if (auto it = fields.find("priority"); it != fields.end() && it->second.second == "optional") fields.erase(it);
    std::vector<std::string> others;
    for (auto& [name, field] : fields) others.push_back(field.first);
    if (!others.empty()) d.out.notes.push_back("left out, of the control file: " + shortList(others));

    for (auto& line : split(file("conffiles"), '\n')) {
        if (startsWith(line, "/")) d.out.config.insert(line.substr(0, line.find_last_not_of(" \t\r") + 1));
        else if (!words(line).empty()) d.leaveOut("conffiles: " + words(line));  // "remove-on-upgrade /etc/example"
    }
    for (auto& line : split(file("triggers"), '\n'))
        if (!words(line).empty() && line[0] != '#') d.leaveOut("triggers: " + words(line));
    static const std::set<std::string> read = {"control", "conffiles", "triggers", "md5sums"}, scripts = {"preinst", "postinst", "prerm", "postrm", "config", "templates"};
    others.clear();
    for (auto& [name, bytes] : deb.controls) {
        if (scripts.count(name) && !bytes.empty()) d.out.scripts.push_back({name, bytes, {}});
        else if (!scripts.count(name) && !read.count(name)) others.push_back(name);
    }
    if (deb.controls.count("md5sums")) others.push_back("md5sums");
    if (!others.empty()) d.out.notes.push_back("left out, of the control archive: " + shortList(others));
    return std::move(d.out);
}

OtherPackage describeRpm(const RpmHeader& h) {
    using namespace rpmtag;
    auto text = [&](uint32_t tag) {
        const auto values = h.stringValues(tag);
        return values.empty() ? std::string() : values[0];
    };
    if (!h.has(kSourceRpm)) throw Unsupported("it is a source package");
    if (h.has(kLongFileSizes)) throw Unsupported("it has a file of 4 GiB or larger, which Kompou does not put into an .rpm");
    Description d;
    d.name(text(kName));
    const auto epoch = h.numbers(kEpoch);
    Product version;
    version.version = text(kVersion);
    version.epoch = epoch.empty() ? 0 : int64_t(epoch[0]);
    if (const auto release = text(kRelease); release != "1") version.revision = release;
    d.version(version, "rpm");
    d.platform(text(kArch), "rpm");
    d.out.manufacturer = d.out.product.vendor = words(text(kVendor));
    d.maintainer(text(kPackager), d.out.manufacturer.empty() ? d.out.product.name : d.out.manufacturer);
    if (d.out.manufacturer.empty()) {
        d.out.manufacturer = d.out.product.maintainer.substr(0, d.out.product.maintainer.find(" <"));
        d.out.notes.push_back("product.manufacturer is the name of the maintainer: the package has no vendor");
    }
    d.texts(text(kSummary), text(kDescription), text(kUrl));
    auto& p = d.out.product.rpm;
    p.license = words(text(kLicense));
    if (p.license.empty()) {
        p.license = "LicenseRef-Unknown";
        d.out.notes.push_back("linux.rpm.license is made up: the package names no license");
    }

    bool found = false;
    std::vector<std::string> early;
    auto add = [&](const char* name, const RelationTags& tags, std::vector<std::string>& list) {
        for (auto& r : rpmRelations(h, tags)) {
            if (&list == &p.requires_) {
                if (r.flags & (kInterpreter | kRpmlib | kConfigRelation)) continue;  // of scripts that do not run, and those that rpm itself adds
                if (r.flags & kFoundRequires && (isFoundAgain(r.name, d.out.product.platform) || r.name == "rtld(GNU_HASH)")) {
                    found = true;
                    continue;
                }
                if (r.flags & kMissingOk) {
                    d.leaveOut(std::string(name) + "(missingok): " + r.text);
                    continue;
                }
                if (r.flags & (kScriptPreIn | kScriptPreIn << 1 | kScriptPreIn << 2 | kScriptPreIn << 3 | kScriptPreIn << 4 | kScriptPostTrans | 1u << 7 | 1u << 20 | 1u << 21)) early.push_back(r.text);
            }
            const auto parsed = isUtf8(r.text) ? parseRpmRelation(r.text) : std::nullopt;
            if (!parsed || (&list == &p.obsoletes && parsed->name[0] == '(')) d.leaveOut(std::string(name) + ": " + r.text);
            else d.relation(list, r.text);
        }
    };
    add("Requires", kRequires, p.requires_);
    add("Recommends", kRecommends, p.recommends);
    add("Conflicts", kConflicts, p.conflicts);
    add("Obsoletes", kObsoletes, p.obsoletes);
    if (found) d.out.notes.push_back("the libraries that the programs need are not in linux.rpm.requires: the build finds them again");
    if (!early.empty()) d.out.notes.push_back("requirements of the scripts, such as Requires(post), are in linux.rpm.requires as those of the package: " + shortList(early));
    // Every package provides its name in its version, also with the processor, and rpm its configuration. The definition gets these.
    // Others can look alike: "nodejs(engine) = 18".
    const auto own = text(kName), ownIsa = own + "(" + rpmIsa(d.out.product.platform) + ")";
    const auto whole = (epoch.empty() || !epoch[0] ? std::string() : std::to_string(epoch[0]) + ":") + text(kVersion) + "-" + text(kRelease);
    for (auto& r : rpmRelations(h, kProvides)) {
        const bool isOwn = (r.name == own || r.name == ownIsa) && (r.flags & (kLess | kGreater | kEqual)) == kEqual && (r.version == whole || r.version == "0:" + whole);
        if (!isOwn && !(r.flags & kConfigRelation)) d.leaveOut("Provides: " + r.text);
    }
    const std::pair<const char*, const RelationTags&> others[] = {
        {"Suggests", kSuggests}, {"Supplements", kSupplements}, {"Enhances", kEnhances}, {"OrderWithRequires", kOrder}};
    for (auto& [name, tags] : others)
        for (auto& r : rpmRelations(h, tags)) d.leaveOut(std::string(name) + ": " + r.text);
    for (auto& prefix : h.stringValues(kPrefixes)) d.leaveOut("Prefix: " + prefix);

    d.out.scripts = rpmScripts(h);
    for (auto& t : rpmTriggers(h)) d.leaveOut(t.kind + " on " + t.on.text);
    d.out.notes.push_back("left out: what describes the build of the package in its header, such as the changelog, the group and the build host");

    // What rpm knows of a file besides: `dnf --setopt=tsflags=nodocs` leaves out the documentation, for one.
    std::vector<size_t> marked(std::size(kFileFlagNames));
    for (auto& f : rpmFiles(h)) {
        if (f.flags & kConfig) d.out.config.insert(f.path);
        for (size_t i = 0; i < marked.size(); ++i) marked[i] += f.flags & kFileFlagNames[i].flag && !(f.flags & kGhost);
        d.out.files[f.path] = {f.size, f.flags, f.mode, f.link, f.owner == "root:root" ? "" : f.owner, f.capabilities};
    }
    std::vector<std::string> marks;
    for (size_t i = 0; i < marked.size(); ++i)
        if (marked[i] && !(kFileFlagNames[i].flag & (kConfig | kNoReplace))) marks.push_back(kFileFlagNames[i].name + (" (" + counted(marked[i], "file") + ")"));
    const auto languages = h.stringValues(kFileLangs);
    if (const auto n = std::count_if(languages.begin(), languages.end(), [](auto& l) { return !l.empty(); })) marks.push_back("lang (" + counted(uint64_t(n), "file") + ")");
    if (!marks.empty()) d.out.notes.push_back("left out: what the package marks files as: " + join(marks, ", "));
    return std::move(d.out);
}

} // namespace kompou::linuxpkg
