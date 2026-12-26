#include "msi/Import.h"

#include "core/Paths.h"
#include "core/Text.h"
#include "msi/Cabinet.h"
#include "msi/Dump.h"
#include "msi/Lower.h"
#include "msi/MsiHandle.h"
#include "msi/Schema.h"
#include "msi/Sequences.h"
#include "msi/ShortNames.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>

namespace fs = std::filesystem;

namespace kompou::msi {

namespace {

// ---------------------------------------------------------------------------
// TypeScript text

std::string q(std::string_view s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '\\': o += "\\\\"; break;
        case '"': o += "\\\""; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) {
                char b[8];
                snprintf(b, sizeof b, "\\x%02x", c);
                o += b;
            } else {
                o += char(c);
            }
        }
    }
    return o + "\"";
}

std::string jsKey(std::string_view s) {
    bool ok = !s.empty() && !(s[0] >= '0' && s[0] <= '9');
    for (char c : s)
        ok = ok && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$');
    return ok ? std::string(s) : q(s);
}

/// A JavaScript value to print: raw text, an object or an array.
struct Js {
    enum class Kind { Raw, Object, Array } kind = Kind::Raw;
    std::string raw;
    std::vector<std::pair<std::string, Js>> members;
    std::vector<std::string> comments;  // per member: comment lines printed above it
    std::vector<Js> items;
    bool multiline = false;

    static Js text(std::string_view s) { Js j; j.raw = q(s); return j; }
    static Js number(long long v) { Js j; j.raw = std::to_string(v); return j; }
    static Js boolean(bool b) { Js j; j.raw = b ? "true" : "false"; return j; }
    static Js null() { Js j; j.raw = "null"; return j; }
    static Js object(bool multi = false) { Js j; j.kind = Kind::Object; j.multiline = multi; return j; }
    static Js array(bool multi = false) { Js j; j.kind = Kind::Array; j.multiline = multi; return j; }

    Js& set(const std::string& k, Js v, const std::string& comment = {}) {
        members.emplace_back(k, std::move(v));
        comments.push_back(comment);
        return members.back().second;
    }
    Js& push(Js v) {
        items.push_back(std::move(v));
        return items.back();
    }
    bool has(const std::string& k) const {
        for (auto& [n, v] : members)
            if (n == k) return true;
        return false;
    }
    bool empty() const { return kind == Kind::Object ? members.empty() : kind == Kind::Array ? items.empty() : raw.empty(); }
};

std::string inlineJs(const Js& v) {
    switch (v.kind) {
    case Js::Kind::Raw: return v.raw;
    case Js::Kind::Object: {
        if (v.members.empty()) return "{}";
        std::string s = "{ ";
        for (size_t i = 0; i < v.members.size(); ++i)
            s += (i ? ", " : "") + jsKey(v.members[i].first) + ": " + inlineJs(v.members[i].second);
        return s + " }";
    }
    case Js::Kind::Array: {
        std::string s = "[";
        for (size_t i = 0; i < v.items.size(); ++i) s += (i ? ", " : "") + inlineJs(v.items[i]);
        return s + "]";
    }
    }
    return {};
}

bool anyComment(const Js& v) {
    for (auto& c : v.comments)
        if (!c.empty()) return true;
    return false;
}

/// `column`: where the value starts on its line (to keep lines within about 110 characters).
std::string renderJs(const Js& v, int indent, size_t column) {
    if (v.kind == Js::Kind::Raw) return v.raw;
    if (!v.multiline && !anyComment(v)) {
        auto s = inlineJs(v);
        if (column + s.size() <= 110) return s;
    }
    if (v.empty()) return v.kind == Js::Kind::Object ? "{}" : "[]";
    std::string pad(size_t(indent), ' '), pad2(size_t(indent + 2), ' ');
    std::string s = v.kind == Js::Kind::Object ? "{\n" : "[\n";
    if (v.kind == Js::Kind::Object) {
        for (size_t i = 0; i < v.members.size(); ++i) {
            if (!v.comments[i].empty())
                for (auto& line : split(v.comments[i], '\n')) s += pad2 + "// " + commentText(line) + "\n";
            auto k = jsKey(v.members[i].first);
            s += pad2 + k + ": " + renderJs(v.members[i].second, indent + 2, size_t(indent) + 4 + k.size()) + ",\n";
        }
        return s + pad + "}";
    }
    for (auto& item : v.items) s += pad2 + renderJs(item, indent + 2, size_t(indent) + 2) + ",\n";
    return s + pad + "]";
}

// ---------------------------------------------------------------------------
// Helpers

/// "a2" < "a10": digit runs compare as numbers.
bool naturalLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    while (i < a.size() && j < b.size()) {
        if (digit(a[i]) && digit(b[j])) {
            size_t i2 = i, j2 = j;
            while (i2 < a.size() && digit(a[i2])) ++i2;
            while (j2 < b.size() && digit(b[j2])) ++j2;
            std::string x = a.substr(i, i2 - i), y = b.substr(j, j2 - j);
            x.erase(0, std::min(x.find_first_not_of('0'), x.size() - 1));
            y.erase(0, std::min(y.find_first_not_of('0'), y.size() - 1));
            if (x.size() != y.size()) return x.size() < y.size();
            if (x != y) return x < y;
            i = i2;
            j = j2;
        } else {
            if (a[i] != b[j]) return a[i] < b[j];
            ++i;
            ++j;
        }
    }
    return a.size() - i < b.size() - j;
}

std::string jsonUnquote(const std::string& v) {
    if (v.size() < 2 || v.front() != '"') return v;
    std::string out;
    for (size_t i = 1; i + 1 < v.size(); ++i) {
        char c = v[i];
        if (c != '\\' || i + 2 >= v.size()) {
            out += c;
            continue;
        }
        char e = v[++i];
        switch (e) {
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u': {
            unsigned cp = unsigned(std::strtoul(v.substr(i + 1, 4).c_str(), nullptr, 16));
            i += 4;
            out += narrow(std::wstring(1, wchar_t(cp)));
            break;
        }
        default: out += e;
        }
    }
    return out;
}

/// "SHORT|Long" -> {short, long}; without '|' both are the name.
std::pair<std::string, std::string> shortLong(const std::string& v) {
    auto bar = v.find('|');
    if (bar == std::string::npos) return {v, v};
    return {v.substr(0, bar), v.substr(bar + 1)};
}

const char* rootName(int root) {
    switch (root) {
    case 0: return "HKCR";
    case 1: return "HKCU";
    case 2: return "HKLM";
    case 3: return "HKU";
    default: return "HKMU";
    }
}

bool isInt32Text(const std::string& s) {
    if (s.empty() || s.size() > 11) return false;
    size_t i = s[0] == '-' ? 1 : 0;
    if (i == s.size()) return false;
    for (size_t k = i; k < s.size(); ++k)
        if (s[k] < '0' || s[k] > '9') return false;
    if (s.size() - i > 1 && s[i] == '0') return false;
    long long v = std::stoll(s);
    return v >= INT_MIN && v <= INT_MAX;
}

/// One row of a snapshot table.
struct R {
    const SnapshotTable* t = nullptr;
    std::string key;
    const std::vector<SnapshotCell>* cells = nullptr;

    std::string operator[](const char* col) const {
        int i = t->column(col);
        return i < 0 ? std::string() : (*cells)[size_t(i)].text;
    }
    bool isNull(const char* col) const {
        int i = t->column(col);
        return i < 0 || (*cells)[size_t(i)].kind == SnapshotCell::Kind::Null;
    }
    int num(const char* col) const {
        auto s = (*this)[col];
        return s.empty() ? 0 : std::atoi(s.c_str());
    }
};

std::string readStream(MSIHANDLE rec, unsigned field) {
    std::string data;
    char buf[65536];
    for (;;) {
        DWORD n = sizeof buf;
        if (MsiRecordReadStream(rec, field, buf, &n) != ERROR_SUCCESS || n == 0) break;
        data.append(buf, n);
    }
    return data;
}

bool writeFile(const fs::path& p, const std::string& bytes) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f.write(bytes.data(), std::streamsize(bytes.size()));
    return bool(f);
}

const char* kSequenceTables[] = {"InstallUISequence", "InstallExecuteSequence", "AdminUISequence", "AdminExecuteSequence",
                                 "AdvtExecuteSequence"};

// ---------------------------------------------------------------------------

class Importer {
public:
    Importer(const ImportOptions& o, ImportReport& r, Diagnostics& d) : opt(o), rep(r), diags(d) {}

    bool run() {
        outFile = fs::absolute(fs::u8path(opt.outPath));
        outDir = outFile.parent_path();
        std::error_code ec;
        if (fs::is_symlink(outFile, ec)) {  // also one that leads nowhere, which exists() does not see
            diags.error("KOMPOU8004", outFile.u8string(), "the definition would be written through a link",
                        "Delete the link, or choose another file with -o.");
            return false;
        }
        if (fs::exists(outFile, ec) && !opt.force) {
            diags.error("KOMPOU8002", outFile.u8string(), "the file already exists",
                        "Pass --force to overwrite it, or choose another file with -o.");
            return false;
        }
        msiPath = fs::absolute(fs::u8path(opt.msiPath));
        try {
            snap = readSnapshot(msiPath.u8string());
            check(MsiOpenDatabaseW(msiPath.wstring().c_str(), MSIDBOPEN_READONLY, db.put()), "MsiOpenDatabase");
        } catch (const FatalError& e) {
            diags.error("KOMPOU8001", opt.msiPath, "cannot read the package: " + e.diag.message,
                        "Give the path of a Windows Installer package (.msi).");
            return false;
        }
        for (auto& [k, v] : snap.summary) summary[k] = jsonUnquote(v);

        product();
        arp();
        upgrade();
        directories();
        features();
        components();
        if (diags.hasErrors()) return false;  // a file outside of the output folder: nothing is written
        properties();
        launchConditions();
        iconsAndBinaries();
        if (diags.hasErrors()) return false;
        media();
        if (diags.hasErrors()) return false;
        sequences();
        rawTables();
        otherStreams();
        return write();
    }

private:
    const ImportOptions& opt;
    ImportReport& rep;
    Diagnostics& diags;
    fs::path outFile, outDir, msiPath;
    Snapshot snap;
    Handle db;
    std::map<std::string, std::string> summary;

    Js jProduct = Js::object(true), jArp = Js::object(), jUpgrade, jMedia = Js::object(), jDirs = Js::object(true),
       jFeatures = Js::object(true), jComponents = Js::object(true), jProps = Js::object(true), jSecure = Js::array(),
       jHidden = Js::array(), jLaunch = Js::array(true), jIcons = Js::object(true), jBinaries = Js::object(true),
       jSequences = Js::object(true), jTables = Js::object(true);
    bool hasUpgrade = false;

    std::string version, upgradeCode, platform = "x64", scope = "perMachine", language = "1033";
    std::map<std::string, std::set<std::string>> consumed;  // table -> keys turned into definitions
    std::set<std::string> handledProps = {"ProductCode",      "ProductName",           "ProductVersion", "ProductLanguage",
                                          "Manufacturer",     "UpgradeCode",           "SecureCustomProperties",
                                          "MsiHiddenProperties"};
    std::set<std::string> generatedSecure;
    bool upgradePattern = false, hasDowngradeRow = false;
    std::string schedule = "afterInstallValidate";

    std::map<std::string, std::string> userDirs;  // id -> parent
    std::map<std::string, ShortNameScope> scopes;
    std::set<std::string> components_, skippedComponents;
    std::map<std::string, std::string> fileRel;   // File key -> path relative to installer.ts
    std::set<std::string> usedPaths;              // lowercase relative paths

    void note(const std::string& s) {
        if (std::find(rep.notes.begin(), rep.notes.end(), s) == rep.notes.end()) rep.notes.push_back(s);
    }

    std::vector<R> rows(const std::string& table) const {
        std::vector<R> out;
        auto t = snap.table(table);
        if (!t) return out;
        for (auto& [k, c] : t->rows) out.push_back(R{t, k, &c});
        std::stable_sort(out.begin(), out.end(), [](const R& a, const R& b) { return naturalLess(a.key, b.key); });
        return out;
    }
    std::map<std::string, std::vector<R>> byComponent(const std::string& table) const {
        std::map<std::string, std::vector<R>> out;
        for (auto& r : rows(table)) out[r["Component_"]].push_back(r);
        return out;
    }
    bool nonEmpty(const char* table) const {
        auto t = snap.table(table);
        return t && !t->rows.empty();
    }
    bool knownDirectory(const std::string& id) const { return userDirs.count(id) || isStandardDirectory(id); }

    /// Standard directory at the root of a directory.
    std::string rootOf(std::string id) const {
        for (int guard = 0; guard < 256; ++guard) {
            auto it = userDirs.find(id);
            if (it == userDirs.end()) return id;
            id = it->second;
        }
        return id;
    }

    /// Short name handling of a Filename / DefaultDir value written by Kompou into `scope`:
    /// returns the explicit shortName to declare ("" when Kompou generates the same value).
    std::string shortNameFor(ShortNameScope& names, const std::string& value) {
        auto [shortName, longName] = shortLong(value);
        if (names.preview(longName) == value) {
            names.makeFilename(longName);
            return {};
        }
        names.makeFilename(longName, shortName);
        return shortName;
    }

    // ------------------------------------------------------------------ product
    void product() {
        auto P = [&](const char* n) { return snap.property(n); };
        version = P("ProductVersion");
        upgradeCode = P("UpgradeCode");
        language = P("ProductLanguage").empty() ? "1033" : P("ProductLanguage");
        jProduct.set("name", Js::text(P("ProductName")));
        jProduct.set("manufacturer", Js::text(P("Manufacturer")));
        jProduct.set("version", Js::text(version));
        jProduct.set("upgradeCode", Js::text(upgradeCode));
        if (!P("ProductCode").empty())
            jProduct.set("productCode", Js::text(P("ProductCode")),
                         "The ProductCode of the imported package. Remove it to give every new version its own\n"
                         "(derived from upgradeCode + version), as a major upgrade needs (docs/migration.md).");
        if (upgradeCode.empty()) note("the package has no UpgradeCode; set product.upgradeCode (kompou guid)");

        std::string templ = summary["Template"];
        std::string plat = templ.substr(0, templ.find(';'));
        if (plat == "Intel" || plat.empty()) platform = "x86";
        else if (plat == "Arm64") platform = "arm64";
        else if (plat != "x64") note("platform '" + plat + "' (Summary Information Template) is not supported; imported as x64");
        if (language.find_first_not_of("0123456789") != std::string::npos)
            note("ProductLanguage '" + language + "' is not one language; imported as 1033");
        else if (language != "1033")
            jProduct.set("language", Js::number(std::stoll(language)));
        int codepage = std::atoi(summary["Codepage"].c_str());
        if (codepage != 1252 || language != "1033") jProduct.set("codepage", Js::number(codepage));

        // ALLUSERS / MSIINSTALLPERUSER (reference: "Single Package Authoring").
        std::string allUsers = P("ALLUSERS"), perUser = P("MSIINSTALLPERUSER");
        auto secure = split(P("SecureCustomProperties"), ';');
        bool securePerUser = std::find(secure.begin(), secure.end(), "MSIINSTALLPERUSER") != secure.end();
        if (allUsers == "1") {
            scope = "perMachine";
        } else if (allUsers == "2" && perUser == "1") {
            scope = securePerUser ? "perUserOrMachine" : "perUser";
            handledProps.insert("MSIINSTALLPERUSER");
            if (securePerUser) generatedSecure.insert("MSIINSTALLPERUSER");
        } else if (allUsers.empty()) {
            scope = "perUser";
            note("the package has no ALLUSERS property (a per-user installation); imported as scope \"perUser\", "
                 "which adds ALLUSERS=2 and MSIINSTALLPERUSER=1");
        } else {
            scope = "perMachine";
            note("ALLUSERS=" + allUsers + (perUser.empty() ? "" : " with MSIINSTALLPERUSER=" + perUser) +
                 " has no exact scope; imported as \"perMachine\" (ALLUSERS=1)");
        }
        handledProps.insert("ALLUSERS");
        if (scope != "perMachine") jProduct.set("scope", Js::text(scope));
        if (platform != "x64") jProduct.set("platform", Js::text(platform));

        // Summary Information: Comments = product.comments (or description), Keywords.
        if (!summary["Comments"].empty()) jProduct.set("comments", Js::text(summary["Comments"]));
        if (!summary["Keywords"].empty() && summary["Keywords"] != "Installer")
            jProduct.set("keywords", Js::text(summary["Keywords"]));
        if (summary["Subject"] != P("ProductName"))
            note("Summary Information Subject '" + summary["Subject"] + "' becomes the product name");
        if (summary["Author"] != P("Manufacturer"))
            note("Summary Information Author '" + summary["Author"] + "' becomes the manufacturer");
    }

    void arp() {
        struct Text { const char* prop; const char* key; };
        const Text texts[] = {{"ARPCONTACT", "contact"},       {"ARPHELPLINK", "helpLink"},       {"ARPHELPTELEPHONE", "helpTelephone"},
                              {"ARPURLINFOABOUT", "aboutLink"}, {"ARPURLUPDATEINFO", "updateLink"}, {"ARPCOMMENTS", "comments"},
                              {"ARPREADME", "readme"},          {"ARPPRODUCTICON", "icon"}};
        for (auto& t : texts) {
            auto v = snap.property(t.prop);
            if (v.empty()) continue;
            jArp.set(t.key, Js::text(v));
            handledProps.insert(t.prop);
        }
        // ARPNOMODIFY is on by default (no dialogs to change the installation).
        auto flag = [&](const char* prop, const char* key, bool byDefault) {
            auto v = snap.property(prop);
            if (v.empty()) {
                if (byDefault) jArp.set(key, Js::boolean(false));
                return;
            }
            if (v != "1") note(std::string(prop) + "=" + v + " becomes " + prop + "=1");
            if (!byDefault) jArp.set(key, Js::boolean(true));
            handledProps.insert(prop);
        };
        flag("ARPNOMODIFY", "noModify", true);
        flag("ARPNOREPAIR", "noRepair", false);
        flag("ARPNOREMOVE", "noRemove", false);
    }

    // ------------------------------------------------------------------ major upgrade
    void upgrade() {
        auto up = rows("Upgrade");
        if (up.empty()) {
            jUpgrade = Js::boolean(false);
            hasUpgrade = true;
            return;
        }
        // The rows Kompou writes itself (Lower.cpp majorUpgrade()).
        const R *detect = nullptr, *downgrade = nullptr;
        bool ok = true;
        for (auto& r : up) {
            if (!iequals(r["UpgradeCode"], upgradeCode) || !r.isNull("Language") || !r.isNull("Remove")) ok = false;
            if (r["ActionProperty"] == "KOMPOU_UPGRADE_DETECTED" && !detect) detect = &r;
            else if (r["ActionProperty"] == "KOMPOU_DOWNGRADE_DETECTED" && !downgrade) downgrade = &r;
            else ok = false;
        }
        bool migrate = false, allowDowngrades = false, allowSame = false;
        if (ok && detect) {
            int a = detect->num("Attributes");
            migrate = a & 1;
            if (!downgrade) {
                allowDowngrades = true;
                ok = (*detect)["VersionMin"] == "0.0.0" && detect->isNull("VersionMax") && (a & ~1) == 256;
            } else {
                allowSame = a & 512;
                ok = detect->isNull("VersionMin") && (*detect)["VersionMax"] == version && (a & ~(1 | 512)) == 0 &&
                     (*downgrade)["VersionMin"] == version && downgrade->isNull("VersionMax") && downgrade->num("Attributes") == 2;
            }
        } else {
            ok = false;
        }
        if (!ok) {
            jUpgrade = Js::boolean(false);
            hasUpgrade = true;
            note("the Upgrade table is kept as rows in `tables` (majorUpgrade: false); FindRelatedProducts and "
                 "RemoveExistingProducts are in `sequences`. Consider majorUpgrade: {} instead (docs/migration.md)");
            return;
        }
        upgradePattern = true;
        hasDowngradeRow = downgrade != nullptr;
        for (auto& r : up) consumed["Upgrade"].insert(r.key);
        generatedSecure.insert("KOMPOU_UPGRADE_DETECTED");
        if (downgrade) generatedSecure.insert("KOMPOU_DOWNGRADE_DETECTED");

        Js m = Js::object();
        if (allowDowngrades) m.set("allowDowngrades", Js::boolean(true));
        if (allowSame) m.set("allowSameVersionUpgrades", Js::boolean(true));
        if (!migrate) m.set("migrateFeatures", Js::boolean(false));
        if (downgrade) {
            const std::string lc = "Installed OR NOT KOMPOU_DOWNGRADE_DETECTED";
            auto t = snap.table("LaunchCondition");
            std::string message = t && t->rows.count(lc) ? t->get(lc, "Description") : std::string();
            if (t && t->rows.count(lc)) consumed["LaunchCondition"].insert(lc);
            if (message != "A newer version of [ProductName] is already installed.")
                m.set("downgradeErrorMessage", Js::text(message));
        }
        if (auto ex = snap.table("InstallExecuteSequence"); ex && ex->rows.count("RemoveExistingProducts")) {
            int s = std::atoi(ex->get("RemoveExistingProducts", "Sequence").c_str());
            schedule = s == 1501 ? "afterInstallInitialize" : s == 6501 ? "afterInstallExecute" : s == 6601 ? "afterInstallFinalize"
                                                                                                     : "afterInstallValidate";
            if (schedule != "afterInstallValidate") m.set("schedule", Js::text(schedule));
        }
        if (!m.empty()) {
            jUpgrade = m;
            hasUpgrade = true;
        }
    }

    // ------------------------------------------------------------------ directories
    void directories() {
        std::map<std::string, std::vector<std::string>> children;
        std::map<std::string, std::string> defaultDir;
        auto all = rows("Directory");
        std::set<std::string> ids;
        for (auto& r : all) ids.insert(r.key);
        for (auto& r : all) {
            std::string id = r.key, parent = r["Directory_Parent"];
            if (id == "TARGETDIR" || isStandardDirectory(id)) {
                consumed["Directory"].insert(id);
                continue;
            }
            if (parent.empty() || parent == id) {
                note("directory '" + id + "' has no parent; it is left out");
                consumed["Directory"].insert(id);
                continue;
            }
            if (!ids.count(parent)) note("the parent '" + parent + "' of directory '" + id + "' does not exist");
            userDirs[id] = parent;
            defaultDir[id] = r["DefaultDir"];
            children[parent].push_back(id);
            consumed["Directory"].insert(id);
        }
        // Parents before children, so that the tree reads top down.
        std::set<std::string> done;
        auto visit = [&](const std::string& root) {
            std::vector<std::string> next(children[root].rbegin(), children[root].rend());  // the last one comes first
            while (!next.empty()) {
                auto id = std::move(next.back());
                next.pop_back();
                if (!done.insert(id).second) continue;
                emitDirectory(id, userDirs[id], defaultDir[id]);
                if (auto it = children.find(id); it != children.end())
                    next.insert(next.end(), it->second.rbegin(), it->second.rend());
            }
        };
        std::vector<std::string> roots;
        for (auto& [parent, kids] : children)
            if (!userDirs.count(parent)) roots.push_back(parent);
        std::sort(roots.begin(), roots.end(), naturalLess);
        for (auto& r : roots) visit(r);
        for (auto& [id, parent] : userDirs)  // cycles
            if (!done.count(id)) {
                done.insert(id);
                emitDirectory(id, parent, defaultDir[id]);
            }
        rep.directories = userDirs.size();
    }

    void emitDirectory(const std::string& id, const std::string& parent, const std::string& dd) {
        auto colon = dd.find(':');
        std::string target = dd.substr(0, colon);
        if (colon != std::string::npos && dd.substr(colon + 1) != target)
            note("directory '" + id + "': the source folder name '" + dd.substr(colon + 1) +
                 "' (DefaultDir target:source) is not kept; uncompressed layouts use the target name");
        Js d = Js::object();
        d.set("parent", Js::text(parent));
        if (target == ".") {
            d.set("name", Js::text("."));
        } else {
            auto sn = shortNameFor(scopes[parent], target);
            d.set("name", Js::text(shortLong(target).second));
            if (!sn.empty()) d.set("shortName", Js::text(sn));
        }
        jDirs.set(id, d);
    }

    // ------------------------------------------------------------------ features
    void features() {
        auto all = rows("Feature");
        auto display = [](const R& r) {
            int d = r.num("Display");
            return d == 0 ? INT_MAX : d;
        };
        std::stable_sort(all.begin(), all.end(), [&](const R& a, const R& b) { return display(a) < display(b); });
        auto conditions = rows("Condition");
        for (auto& r : all) {
            Js f = Js::object();
            // The title defaults to the feature id.
            if (r["Title"] != r.key) f.set("title", Js::text(r["Title"]));
            if (!r["Description"].empty()) f.set("description", Js::text(r["Description"]));
            int level = r.isNull("Level") ? 1 : r.num("Level");
            if (level != 1) f.set("level", Js::number(level));
            if (!r["Feature_Parent"].empty()) f.set("parent", Js::text(r["Feature_Parent"]));
            int d = r.num("Display");
            if (d == 0) f.set("display", Js::text("hidden"));
            else if (d % 2) f.set("display", Js::text("expand"));
            int attrs = r.num("Attributes");
            if (attrs & 16) f.set("allowAbsent", Js::boolean(false));
            if (!(attrs & 8)) f.set("allowAdvertise", Js::boolean(true));
            if (int other = attrs & ~(8 | 16))
                note("feature '" + r.key + "': Attributes " + std::to_string(other) +
                     " (favor source / follow parent / favor advertise / no unsupported advertise) are not kept");
            std::string dir = r["Directory_"];
            if (!dir.empty()) {
                if (userDirs.count(dir) && toUpperAscii(dir) == dir) f.set("configurableDirectory", Js::text(dir));
                else note("feature '" + r.key + "': the configurable directory '" + dir + "' is not kept (Kompou needs an UPPERCASE directory of the package)");
            }
            Js conds = Js::array();
            std::vector<const R*> mine;
            for (auto& c : conditions)
                if (c["Feature_"] == r.key) mine.push_back(&c);
            std::sort(mine.begin(), mine.end(), [](const R* a, const R* b) { return a->num("Level") < b->num("Level"); });
            for (auto c : mine) {
                Js x = Js::object();
                x.set("level", Js::number(c->num("Level")));
                x.set("condition", Js::text((*c)["Condition"]));
                conds.push(x);
                consumed["Condition"].insert(c->key);
            }
            if (!conds.empty()) f.set("conditions", conds);
            jFeatures.set(r.key, f);
            consumed["Feature"].insert(r.key);
        }
        rep.features = all.size();
    }

    // ------------------------------------------------------------------ components
    std::optional<Js> registryValue(const R& r, const std::string& id) {
        std::string name = r["Name"], value = r["Value"];
        bool nullValue = r.isNull("Value");
        Js x = Js::object();
        if (!id.empty()) x.set("id", Js::text(id));
        int root = r.num("Root");
        if (root != -1) x.set("root", Js::text(rootName(root)));
        x.set("key", Js::text(r["Key"]));
        if (nullValue) {
            if (name == "+") x.set("type", Js::text("createKey"));
            else if (name == "*") x.set("type", Js::text("createAndRemoveKey"));
            else if (name == "-") x.set("type", Js::text("removeKeyOnUninstall"));
            else return std::nullopt;
            return x;
        }
        if (name == "+" || name == "*" || name == "-") return std::nullopt;
        if (!r.isNull("Name")) x.set("name", Js::text(name));
        if (startsWith(value, "#x")) {
            x.set("type", Js::text("binary"));
            x.set("value", Js::text(value.substr(2)));
        } else if (startsWith(value, "#%")) {
            x.set("type", Js::text("expandString"));
            x.set("value", Js::text(value.substr(2)));
        } else if (startsWith(value, "##")) {
            x.set("value", Js::text(value.substr(1)));
        } else if (startsWith(value, "#")) {
            x.set("type", Js::text("integer"));
            auto v = value.substr(1);
            x.set("value", isInt32Text(v) ? Js::number(std::stoll(v)) : Js::text(v));
        } else if (value.size() >= 6 && startsWith(value, "[~]") && endsWith(value, "[~]")) {
            std::vector<std::string> items;
            std::string rest = value.substr(3);
            for (;;) {
                auto p = rest.find("[~]");
                if (p == std::string::npos) break;
                items.push_back(rest.substr(0, p));
                rest = rest.substr(p + 3);
            }
            std::string again = "[~]";
            for (auto& s : items) again += s + "[~]";
            if (!rest.empty() || again != value) {
                x.set("value", Js::text(value));
            } else {
                x.set("type", Js::text("multiString"));
                Js arr = Js::array();
                for (auto& s : items) arr.push(Js::text(s));
                x.set("value", arr);
            }
        } else {
            x.set("value", Js::text(value));
        }
        return x;
    }

    /// A ServiceInstall row (with the ServiceControl and MsiServiceConfig rows Kompou writes for it)
    /// as a `services` entry; nullopt keeps it as rows.
    std::optional<Js> service(const R& s, const std::string& component, size_t index) {
        int type = s.num("ServiceType"), start = s.num("StartType"), error = s.num("ErrorControl");
        std::string deps = s["Dependencies"];
        bool ok = s.isNull("LoadOrderGroup") && !s.isNull("DisplayName") && (type & ~0x100) >= 0x10 && (type & ~0x100) <= 0x20 &&
                  (type & ~0x130) == 0 && start >= 2 && start <= 4 && ((error & ~0x8000) == 0 || (error & ~0x8000) == 1 || (error & ~0x8000) == 3);
        std::vector<std::string> dependencies;
        if (!deps.empty()) {
            ok = ok && endsWith(deps, "[~][~]");
            std::string rest = deps.substr(0, deps.size() - 6);
            for (size_t p = 0;;) {
                auto e = rest.find("[~]", p);
                dependencies.push_back(rest.substr(p, e == std::string::npos ? std::string::npos : e - p));
                if (e == std::string::npos) break;
                p = e + 3;
            }
            ok = ok && !rest.empty() && join(dependencies, "[~]") + "[~][~]" == deps;
        }
        if (!ok) return std::nullopt;
        std::string name = s["Name"];
        consumed["ServiceInstall"].insert(s.key);

        // The ServiceControl row Kompou writes for it.
        int event = 0, wait = 1;
        auto ctl = snap.table("ServiceControl");
        std::string ctlKey = limitIdentifier(s.key + ".ctl");
        if (ctl && ctl->rows.count(ctlKey)) {
            R c{ctl, ctlKey, &ctl->rows.at(ctlKey)};
            int e = c.num("Event");
            if (c["Name"] == name && c["Component_"] == component && c.isNull("Arguments") && !c.isNull("Wait") &&
                (e & ~(1 | 2 | 8 | 16 | 32 | 128)) == 0 && e != 0) {
                event = e;
                wait = c.num("Wait");
                consumed["ServiceControl"].insert(ctlKey);
            }
        }
        // Delayed automatic start (MsiServiceConfig).
        bool delayed = false;
        auto cfg = snap.table("MsiServiceConfig");
        std::string cfgKey = limitIdentifier(s.key + ".delayed");
        if (cfg && start == 2 && cfg->rows.count(cfgKey)) {
            R c{cfg, cfgKey, &cfg->rows.at(cfgKey)};
            if (c["Name"] == name && c.num("Event") == 1 && c.num("ConfigType") == 3 && c["Argument"] == "1" && c["Component_"] == component) {
                delayed = true;
                consumed["MsiServiceConfig"].insert(cfgKey);
            }
        }

        Js x = Js::object();
        if (s.key != limitIdentifier(component + ".svc" + std::to_string(index))) x.set("id", Js::text(s.key));
        x.set("name", Js::text(name));
        if (s["DisplayName"] != name) x.set("displayName", Js::text(s["DisplayName"]));
        if (!s["Description"].empty()) x.set("description", Js::text(s["Description"]));
        if ((type & ~0x100) == 0x20) x.set("type", Js::text("shareProcess"));
        std::string startText = delayed ? "delayedAuto" : start == 3 ? "demand" : start == 4 ? "disabled" : "auto";
        if (startText != "auto") x.set("start", Js::text(startText));
        if ((error & ~0x8000) == 0) x.set("errorControl", Js::text("ignore"));
        if ((error & ~0x8000) == 3) x.set("errorControl", Js::text("critical"));
        if (error & 0x8000) x.set("vital", Js::boolean(true));
        if (type & 0x100) x.set("interactive", Js::boolean(true));
        if (!s["StartName"].empty()) x.set("account", Js::text(s["StartName"]));
        if (!s["Password"].empty()) x.set("password", Js::text(s["Password"]));
        if (!s["Arguments"].empty()) x.set("arguments", Js::text(s["Arguments"]));
        if (!dependencies.empty()) {
            Js a = Js::array();
            for (auto& d : dependencies) a.push(Js::text(d));
            x.set("dependencies", a);
        }
        auto on = [&](int installBit, int uninstallBit) -> std::string {
            bool i = event & installBit, u = event & uninstallBit;
            return i && u ? "both" : i ? "install" : u ? "uninstall" : "none";
        };
        std::string startDefault = start == 2 ? "install" : "none";
        if (on(1, 16) != startDefault) x.set("startOn", Js::text(on(1, 16)));
        if (on(2, 32) != "both") x.set("stopOn", Js::text(on(2, 32)));
        if (on(8, 128) != "uninstall") x.set("removeOn", Js::text(on(8, 128)));
        if (event && !wait) x.set("wait", Js::boolean(false));
        return x;
    }

    void components() {
        auto all = rows("Component");
        std::map<std::string, std::vector<std::string>> featuresOf;
        for (auto& r : rows("FeatureComponents")) {
            featuresOf[r["Component_"]].push_back(r["Feature_"]);
            consumed["FeatureComponents"].insert(r.key);
        }
        std::map<std::string, std::vector<R>> filesOf = byComponent("File");
        for (auto& [c, fs_] : filesOf)
            std::stable_sort(fs_.begin(), fs_.end(), [](const R& a, const R& b) { return a.num("Sequence") < b.num("Sequence"); });
        auto firstSeq = [&](const R& c) {
            auto it = filesOf.find(c.key);
            return it == filesOf.end() || it->second.empty() ? INT_MAX : it->second.front().num("Sequence");
        };
        std::stable_sort(all.begin(), all.end(), [&](const R& a, const R& b) { return firstSeq(a) < firstSeq(b); });

        auto registry = byComponent("Registry"), removeRegistry = byComponent("RemoveRegistry"), shortcuts = byComponent("Shortcut"),
             removeFiles = byComponent("RemoveFile"), createFolders = byComponent("CreateFolder"), environment = byComponent("Environment"),
             services = byComponent("ServiceInstall");
        for (auto& r : all) components_.insert(r.key);

        for (auto& r : all) {
            const std::string id = r.key, dir = r["Directory_"];
            consumed["Component"].insert(id);
            auto feats = featuresOf[id];
            if (feats.empty()) {
                note("component '" + id + "' belongs to no feature (it is never installed); it is left out with its files");
                skippedComponents.insert(id);
                for (auto& f : filesOf[id]) consumed["File"].insert(f.key);
                continue;
            }
            ++rep.components;
            Js c = Js::object();
            c.set("directory", Js::text(dir));
            if (feats.size() == 1) c.set("feature", Js::text(feats[0]));
            else {
                Js a = Js::array();
                for (auto& f : feats) a.push(Js::text(f));
                c.set("features", a);
            }
            c.set("guid", r.isNull("ComponentId") ? Js::null() : Js::text(r["ComponentId"]));
            if (!r["Condition"].empty()) c.set("condition", Js::text(r["Condition"]));
            int attrs = r.num("Attributes");
            if (attrs & 16) c.set("permanent", Js::boolean(true));
            if (attrs & 128) c.set("neverOverwrite", Js::boolean(true));
            if (attrs & 8) c.set("sharedDllRefCount", Js::boolean(true));
            if (attrs & 64) c.set("transitive", Js::boolean(true));
            bool profile = false, bits32 = false;
            standardDirectoryFlags(rootOf(dir), profile, bits32);
            bool win64Default = platform != "x86" && !bits32;
            if (bool(attrs & 256) != win64Default) c.set("win64", Js::boolean(attrs & 256));
            if (int other = attrs & ~(4 | 8 | 16 | 64 | 128 | 256))
                note("component '" + id + "': Attributes " + std::to_string(other) +
                     " (source / optional / ODBC / registry reflection / uninstall on supersedence / shared) are not kept");
            std::string keyPath = r["KeyPath"];
            bool regKeyPath = attrs & 4;

            // Files, in sequence order.
            struct FileItem { Js spec; std::string key; bool onlySource; };
            std::vector<FileItem> files;
            auto& myFiles = filesOf[id];
            for (auto& f : myFiles) {
                consumed["File"].insert(f.key);
                std::string value = f["FileName"];
                auto longName = shortLong(value).second;
                auto sn = shortNameFor(scopes[dir], value);
                std::string rel = "files/" + dir + "/" + longName;
                if (!usedPaths.insert(toLowerAscii(rel)).second) {
                    rel = "files/" + dir + "/" + f.key + "/" + longName;
                    usedPaths.insert(toLowerAscii(rel));
                }
                checkPath(rel);
                fileRel[f.key] = rel;
                Js x = Js::object();
                x.set("source", Js::text(rel));
                std::string defId = myFiles.size() == 1 ? id : limitIdentifier(id + "." + toMsiIdentifier(longName));
                if (f.key != defId) x.set("id", Js::text(f.key));
                if (!sn.empty()) x.set("shortName", Js::text(sn));
                int fa = f.num("Attributes");
                if (!(fa & 512)) x.set("vital", Js::boolean(false));
                if (fa & 1) x.set("readOnly", Js::boolean(true));
                if (fa & 2) x.set("hidden", Js::boolean(true));
                if (fa & 4) x.set("system", Js::boolean(true));
                if (int other = fa & ~(1 | 2 | 4 | 512))
                    note("file '" + f.key + "': Attributes " + std::to_string(other) + " (compressed / checksum / patch bits) are not kept");
                auto ver = f["Version"];
                if (!ver.empty() && ver.find_first_not_of("0123456789.") != std::string::npos)
                    note("file '" + f.key + "': the companion file version '" + ver + "' is not kept (Kompou reads the version from the file)");
                files.push_back({x, f.key, x.members.size() == 1});
            }
            rep.files += myFiles.size();

            // Registry values.
            struct RegItem { Js spec; std::string key; };
            std::vector<RegItem> regs;
            for (auto& g : registry[id]) {
                std::string defId = limitIdentifier(id + ".reg" + std::to_string(regs.size()));
                auto spec = registryValue(g, g.key == defId ? std::string() : g.key);
                if (!spec) continue;
                consumed["Registry"].insert(g.key);
                regs.push_back({*spec, g.key});
            }

            // Key path: Kompou takes the only file, else the only registry value, unless one is marked.
            std::string inferred;
            if (files.size() == 1) inferred = files[0].key;
            else if (files.empty() && regs.size() == 1) inferred = regs[0].key;
            if (keyPath != inferred) {
                bool marked = false;
                for (auto& f : files)
                    if (f.key == keyPath && !regKeyPath) {
                        f.spec.set("keyPath", Js::boolean(true));
                        f.onlySource = false;
                        marked = true;
                    }
                for (auto& g : regs)
                    if (g.key == keyPath && regKeyPath) {
                        g.spec.set("keyPath", Js::boolean(true));
                        marked = true;
                    }
                if (!marked) {
                    if (keyPath.empty())
                        note("component '" + id + "' has no key path; Kompou makes '" + (files.size() > 1 ? files[0].key : inferred) + "' its key path");
                    else
                        note("component '" + id + "': the key path '" + keyPath + "' is not one of its files or registry values here");
                    if (keyPath.empty() && files.size() > 1) {
                        files[0].spec.set("keyPath", Js::boolean(true));
                        files[0].onlySource = false;
                    }
                }
            }
            if (files.size() == 1) {
                if (files[0].onlySource) c.set("file", files[0].spec.members[0].second);
                else c.set("file", files[0].spec);
            } else if (!files.empty()) {
                Js a = Js::array(true);
                for (auto& f : files) a.push(f.onlySource ? f.spec.members[0].second : f.spec);
                c.set("files", a);
            }
            if (!regs.empty()) {
                Js a = Js::array(true);
                for (auto& g : regs) a.push(g.spec);
                c.set("registry", a);
            }

            // Registry values removed on install.
            Js rr = Js::array(true);
            for (auto& g : removeRegistry[id]) {
                std::string name = g["Name"];
                if (name == "+" || name == "*") continue;
                std::string defId = limitIdentifier(id + ".rmreg" + std::to_string(rr.items.size()));
                Js x = Js::object();
                if (g.key != defId) x.set("id", Js::text(g.key));
                if (g.num("Root") != -1) x.set("root", Js::text(rootName(g.num("Root"))));
                x.set("key", Js::text(g["Key"]));
                if (g.isNull("Name")) x.set("name", Js::text(""));
                else if (name != "-") x.set("name", Js::text(name));
                rr.push(x);
                consumed["RemoveRegistry"].insert(g.key);
            }
            if (!rr.empty()) c.set("removeRegistry", rr);

            // Shortcuts (after the files: they share the short names of their folder).
            Js sc = Js::array(true);
            for (auto& s : shortcuts[id]) {
                bool ok = s.isNull("Hotkey") && s.isNull("DisplayResourceDLL") && s.isNull("DisplayResourceId") &&
                          s.isNull("DescriptionResourceDLL") && s.isNull("DescriptionResourceId") && knownDirectory(s["Directory_"]);
                int show = s.isNull("ShowCmd") ? 1 : s.num("ShowCmd");
                ok = ok && (show == 1 || show == 3 || show == 7);
                if (!ok) continue;
                std::string defId = limitIdentifier(id + ".lnk" + std::to_string(sc.items.size()));
                Js x = Js::object();
                if (s.key != defId) x.set("id", Js::text(s.key));
                x.set("directory", Js::text(s["Directory_"]));
                auto sn = shortNameFor(scopes[s["Directory_"]], s["Name"]);
                x.set("name", Js::text(shortLong(s["Name"]).second));
                if (!sn.empty()) x.set("shortName", Js::text(sn));
                x.set("target", Js::text(s["Target"]));
                if (!s["Arguments"].empty()) x.set("arguments", Js::text(s["Arguments"]));
                if (!s["Description"].empty()) x.set("description", Js::text(s["Description"]));
                if (!s["Icon_"].empty()) {
                    x.set("icon", Js::text(s["Icon_"]));
                    if (s.num("IconIndex") != 0) x.set("iconIndex", Js::number(s.num("IconIndex")));
                }
                if (!s["WkDir"].empty()) x.set("workingDirectory", Js::text(s["WkDir"]));
                if (show == 3) x.set("show", Js::text("maximized"));
                if (show == 7) x.set("show", Js::text("minimized"));
                if (s.isNull("ShowCmd")) note("shortcut '" + s.key + "': an empty ShowCmd becomes 1 (normal)");
                sc.push(x);
                consumed["Shortcut"].insert(s.key);
            }
            if (!sc.empty()) c.set("shortcuts", sc);

            // Files and folders removed.
            Js rf = Js::array(true);
            for (auto& f : removeFiles[id]) {
                std::string d = f["DirProperty"];
                bool p = false, b = false;
                standardDirectoryFlags(rootOf(d), p, b);
                // Kompou removes the folders it creates in the user profile itself (ICE64).
                if (f.key == limitIdentifier("rmdir." + d) && f.isNull("FileName") && f.num("InstallMode") == 2 && userDirs.count(d) && p) {
                    consumed["RemoveFile"].insert(f.key);
                    continue;
                }
                int mode = f.num("InstallMode");
                if (!knownDirectory(d) || mode < 1 || mode > 3) continue;
                std::string defId = limitIdentifier(id + ".rm" + std::to_string(rf.items.size()));
                Js x = Js::object();
                if (f.key != defId) x.set("id", Js::text(f.key));
                x.set("directory", Js::text(d));
                if (!f.isNull("FileName")) x.set("name", Js::text(f["FileName"]));
                if (mode == 1) x.set("on", Js::text("install"));
                if (mode == 3) x.set("on", Js::text("both"));
                rf.push(x);
                consumed["RemoveFile"].insert(f.key);
            }
            if (!rf.empty()) c.set("removeFiles", rf);

            // Folders created (the component's own folder is created by Kompou when it has no key path).
            Js cf = Js::array();
            for (auto& f : createFolders[id]) {
                std::string d = f["Directory_"];
                if (keyPath.empty() && d == dir) {
                    consumed["CreateFolder"].insert(f.key);
                    continue;
                }
                if (!knownDirectory(d)) continue;
                cf.push(Js::text(d));
                consumed["CreateFolder"].insert(f.key);
            }
            if (!cf.empty()) c.set("createFolders", cf);

            // Environment variables.
            Js env = Js::array(true);
            for (auto& e : environment[id]) {
                std::string name = e["Name"], value = e["Value"];
                if (name.empty() || name[0] != '=' || e.isNull("Value")) continue;
                size_t i = 1;
                bool remove = false, system = false;
                if (i < name.size() && name[i] == '-') { remove = true; ++i; }
                if (i < name.size() && name[i] == '*') { system = true; ++i; }
                std::string var = name.substr(i);
                if (var.empty() || std::string("=+-!*").find(var[0]) != std::string::npos) continue;
                std::string part = "all";
                if (startsWith(value, "[~];")) { part = "last"; value = value.substr(4); }
                else if (endsWith(value, ";[~]")) { part = "first"; value = value.substr(0, value.size() - 4); }
                if (value.find("[~]") != std::string::npos) continue;
                std::string defId = limitIdentifier(id + ".env" + std::to_string(env.items.size()));
                Js x = Js::object();
                if (e.key != defId) x.set("id", Js::text(e.key));
                x.set("name", Js::text(var));
                x.set("value", Js::text(value));
                if (part != "all") x.set("part", Js::text(part));
                if (system) x.set("system", Js::boolean(true));
                if (remove) x.set("removeOnUninstall", Js::boolean(true));
                env.push(x);
                consumed["Environment"].insert(e.key);
            }
            if (!env.empty()) c.set("environment", env);

            // Services: the executable is the component's key path (Kompou requires it).
            bool keyFile = !keyPath.empty() && !regKeyPath && std::any_of(files.begin(), files.end(), [&](auto& f) { return f.key == keyPath; });
            Js svc = Js::array(true);
            if (keyFile && scope == "perMachine")
                for (auto& s : services[id])
                    if (auto x = service(s, id, svc.items.size())) svc.push(*x);
            if (!svc.empty()) c.set("services", svc);

            jComponents.set(id, c);
        }
        // Rows of left-out components cannot be kept either.
        for (auto table : {"Registry", "RemoveRegistry", "Shortcut", "RemoveFile", "CreateFolder", "Environment", "ServiceInstall",
                           "ServiceControl", "MsiServiceConfig"})
            for (auto& r : rows(table))
                if (skippedComponents.count(r["Component_"])) consumed[table].insert(r.key);
    }

    // ------------------------------------------------------------------ properties
    void properties() {
        for (auto& r : rows("Property")) {
            consumed["Property"].insert(r.key);
            if (handledProps.count(r.key)) continue;
            jProps.set(r.key, Js::text(r["Value"]));
        }
        // The names Kompou adds itself are left out, unless the package has them in another order.
        std::vector<std::string> secure, own, expected;
        for (auto& s : split(snap.property("SecureCustomProperties"), ';'))
            if (!s.empty()) secure.push_back(s);
        for (auto& s : secure)
            if (!generatedSecure.count(s)) own.push_back(s);
        if (generatedSecure.count("KOMPOU_UPGRADE_DETECTED")) expected.push_back("KOMPOU_UPGRADE_DETECTED");
        if (generatedSecure.count("MSIINSTALLPERUSER")) expected.push_back("MSIINSTALLPERUSER");
        expected.insert(expected.end(), own.begin(), own.end());
        if (generatedSecure.count("KOMPOU_DOWNGRADE_DETECTED") && hasDowngradeRow) expected.push_back("KOMPOU_DOWNGRADE_DETECTED");
        for (auto& s : expected == secure ? own : secure) jSecure.push(Js::text(s));
        for (auto& s : split(snap.property("MsiHiddenProperties"), ';'))
            if (!s.empty()) jHidden.push(Js::text(s));
    }

    void launchConditions() {
        for (auto& r : rows("LaunchCondition")) {
            if (consumed["LaunchCondition"].count(r.key)) continue;
            Js x = Js::object();
            x.set("condition", Js::text(r["Condition"]));
            x.set("message", Js::text(r["Description"]));
            jLaunch.push(x);
            consumed["LaunchCondition"].insert(r.key);
        }
    }

    // ------------------------------------------------------------------ streams
    /// Calls fn(key, column index, bytes) for every non-null stream cell of a table.
    void forEachStream(const std::string& table, const std::function<void(const std::string&, size_t, const std::string&)>& fn) {
        auto t = snap.table(table);
        if (!t) return;
        bool any = false;
        for (auto& ty : t->types) any = any || (!ty.empty() && tolower(ty[0]) == 'v');
        if (!any) return;
        Handle view;
        if (MsiDatabaseOpenViewW(db.get(), widen("SELECT * FROM `" + table + "`").c_str(), view.put()) != ERROR_SUCCESS) return;
        MsiViewExecute(view.get(), 0);
        for (;;) {
            Handle rec;
            if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
            std::string key;
            for (size_t c = 0; c < t->columns.size(); ++c) {
                if (!t->isKey[c]) continue;
                std::string text;
                if (!MsiRecordIsNull(rec.get(), UINT(c + 1)))
                    text = tolower(t->types[c][0]) == 'i' ? std::to_string(MsiRecordGetInteger(rec.get(), UINT(c + 1)))
                                                          : recordString(rec.get(), unsigned(c + 1));
                key += (key.empty() ? "" : "/") + text;
            }
            for (size_t c = 0; c < t->columns.size(); ++c)
                if (tolower(t->types[c][0]) == 'v' && !MsiRecordIsNull(rec.get(), UINT(c + 1)))
                    fn(key, c, readStream(rec.get(), unsigned(c + 1)));
        }
    }

    /// Reports a path in the output folder, made of names of the package, that would be elsewhere.
    bool checkPath(const std::string& rel) {
        if (!isPathBelow(rel, kWindows)) {
            diags.error("KOMPOU8004", opt.msiPath, "cannot write " + rel + ": the names in the package lead out of the output folder",
                        "The package is damaged, or made to write elsewhere: do not trust it if it is not yours.");
            return false;
        }
        if (!hasLinkBelow(outDir, fs::u8path(rel))) return true;
        diags.error("KOMPOU8004", (outDir / fs::u8path(rel)).u8string(), "cannot write " + rel + ": there is a link on the way to it",
                    "Delete the link, or choose another folder with -o.");
        return false;
    }

    bool save(const std::string& rel, const std::string& bytes) {
        if (!checkPath(rel)) return false;
        if (writeFile(outDir / fs::u8path(rel), bytes)) return true;
        diags.error("KOMPOU8004", rel, "cannot write " + (outDir / fs::u8path(rel)).u8string(), "Check the output folder.");
        return false;
    }

    void iconsAndBinaries() {
        forEachStream("Icon", [&](const std::string& key, size_t, const std::string& bytes) {
            std::string rel = "icons/" + key;
            if (save(rel, bytes)) jIcons.set(key, Js::text(rel));
        });
        forEachStream("Binary", [&](const std::string& key, size_t, const std::string& bytes) {
            std::string rel = "binary/" + key;
            if (save(rel, bytes)) jBinaries.set(key, Js::text(rel));
        });
        for (auto t : {"Icon", "Binary"})
            for (auto& r : rows(t)) consumed[t].insert(r.key);
    }

    // ------------------------------------------------------------------ media and files
    std::string readCabinetStream(const std::string& name) {
        Handle view;
        if (MsiDatabaseOpenViewW(db.get(), L"SELECT `Name`, `Data` FROM `_Streams`", view.put()) != ERROR_SUCCESS) return {};
        MsiViewExecute(view.get(), 0);
        for (;;) {
            Handle rec;
            if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
            if (recordString(rec.get(), 1) == name) return readStream(rec.get(), 2);
        }
        return {};
    }

    /// Compression of the first folder of a cabinet (CFHEADER / CFFOLDER, "Microsoft Cabinet Format").
    static std::string cabinetCompression(const fs::path& cab) {
        std::ifstream f(cab, std::ios::binary);
        std::string h(4096, '\0');
        f.read(h.data(), std::streamsize(h.size()));
        h.resize(size_t(f.gcount()));
        if (h.size() < 36 || h.compare(0, 4, "MSCF") != 0) return {};
        auto u16 = [&](size_t o) { return o + 1 < h.size() ? unsigned(uint8_t(h[o])) | unsigned(uint8_t(h[o + 1])) << 8 : 0u; };
        unsigned flags = u16(30);
        size_t o = 36;
        if (flags & 4) o += 4 + u16(36);
        for (int k = 0; k < ((flags & 1) ? 2 : 0) + ((flags & 2) ? 2 : 0); ++k) {
            while (o < h.size() && h[o]) ++o;
            ++o;
        }
        switch (u16(o + 6) & 0x0F) {
        case 0: return "none";
        case 1: return "mszip";
        case 3: return "lzx";
        default: return "other";
        }
    }

    void media() {
        auto medias = rows("Media");
        std::stable_sort(medias.begin(), medias.end(), [](const R& a, const R& b) { return a.num("DiskId") < b.num("DiskId"); });
        for (auto& m : medias) consumed["Media"].insert(m.key);
        for (auto& r : rows("MsiFileHash")) consumed["MsiFileHash"].insert(r.key);

        // Files to bring out, by media.
        std::vector<R> files;
        for (auto& f : rows("File"))
            if (fileRel.count(f.key)) files.push_back(f);
        std::stable_sort(files.begin(), files.end(), [](const R& a, const R& b) { return a.num("Sequence") < b.num("Sequence"); });
        auto mediaOf = [&](int seq) -> const R* {
            for (auto& m : medias)
                if (seq <= m.num("LastSequence")) return &m;
            return medias.empty() ? nullptr : &medias.back();
        };

        bool anyCab = false, anyLoose = false, embedded = false;
        std::vector<std::string> cabNames;
        std::vector<size_t> counts;
        int prevLast = 0;
        for (auto& m : medias) {
            std::string cab = m["Cabinet"];
            if (!m["DiskPrompt"].empty() || !m["VolumeLabel"].empty() || !m["Source"].empty())
                note("Media row " + m.key + ": DiskPrompt, VolumeLabel and Source are not kept");
            size_t n = 0;
            for (auto& f : files)
                if (f.num("Sequence") > prevLast && f.num("Sequence") <= m.num("LastSequence")) ++n;
            prevLast = std::max(prevLast, m.num("LastSequence"));
            if (cab.empty()) {
                anyLoose = anyLoose || n > 0;  // a Media row without files (WiX writes one) does not count
                continue;
            }
            anyCab = true;
            if (cab[0] == '#') embedded = true;
            cabNames.push_back(cab[0] == '#' ? cab.substr(1) : cab);
            counts.push_back(n);
        }
        if (anyCab && anyLoose) note("the package mixes cabinets and loose files; imported with cabinets only");

        // Bring the files out.
        std::map<std::string, std::map<std::string, std::string>> perCab;  // cabinet -> name in cabinet -> destination
        std::vector<const R*> loose;
        std::map<std::string, bool> cabEmbedded;
        for (auto& f : files) {
            auto m = mediaOf(f.num("Sequence"));
            std::string cab = m ? (*m)["Cabinet"] : std::string();
            if (cab.empty() || (f.num("Attributes") & 16384)) {
                loose.push_back(&f);
                continue;
            }
            std::string name = cab[0] == '#' ? cab.substr(1) : cab;
            cabEmbedded[name] = cab[0] == '#';
            perCab[name][f.key] = (outDir / fs::u8path(fileRel[f.key])).u8string();
        }
        std::error_code ec;
        std::string compression;
        size_t looseMissing = 0;
        std::string firstLoose;
        auto missing = [&](size_t n, const std::string& why) {
            rep.missingFiles += n;
            diags.warning("KOMPOU8003", "media", std::to_string(n) + " file(s) could not be extracted: " + why,
                          "Their `source` paths in the definition are where they should be: copy the files there (e.g. from\n"
                          "your build output) or change the paths. Cached packages (C:\\Windows\\Installer) have no files.");
        };
        // A folder of the output that cannot be created is an error of the output, not of the package.
        std::map<fs::path, bool> folders;
        auto makeFolder = [&](const fs::path& dir) {
            auto it = folders.find(dir);
            if (it != folders.end()) return it->second;
            fs::create_directories(dir, ec);
            bool ok = fs::is_directory(dir, ec);
            if (!ok) diags.error("KOMPOU8004", dir.u8string(), "cannot create the folder " + dir.u8string(), "Check the output folder.");
            return folders[dir] = ok;
        };
        // Files are read from below the package's folder only: a package of anyone could name any other file of this
        // computer, to have it copied among the files of the definition. Its paths are Windows paths on every system.
        auto besidePackage = [&](const std::string& path) -> std::optional<fs::path> {
            auto p = replaceAll(path, "\\", "/");
            if (!isPathBelow(p, true) || hasLinkBelow(msiPath.parent_path(), fs::u8path(p))) return std::nullopt;
            return (msiPath.parent_path() / fs::u8path(p)).make_preferred();
        };
        ExtractLimit limit{opt.maxFiles, false};
        std::set<fs::path> counted;
        auto allowFor = [&](const fs::path& file) {
            if (auto size = fs::file_size(file, ec); !ec && counted.insert(file).second) limit.left += size * opt.maxGrowth;
        };
        allowFor(msiPath);
        size_t tooLarge = 0;
        const std::string tmpName = ".kompou-import";
        auto tmp = outDir / tmpName;
        if (!checkPath(tmpName)) return;
        for (auto& [name, want] : perCab) {
            bool writable = true;
            for (auto& [k, dest] : want) writable = makeFolder(fs::u8path(dest).parent_path()) && writable;
            if (!writable) continue;
            fs::path cabPath;
            if (cabEmbedded[name]) {
                auto bytes = readCabinetStream(name);
                cabPath = tmp / "embedded.cab";  // not `name`, which can be any path
                if (bytes.empty() || !writeFile(cabPath, bytes)) {
                    missing(want.size(), "the embedded cabinet '" + name + "' cannot be read");
                    continue;
                }
            } else {
                auto beside = besidePackage(name);
                if (!beside) {
                    missing(want.size(), "the cabinet " + name + " is outside of the folder of the package, or a link");
                    continue;
                }
                cabPath = *beside;
                if (!fs::is_regular_file(cabPath, ec)) {
                    missing(want.size(), "the cabinet " + cabPath.u8string() + " is missing");
                    continue;
                }
            }
            if (compression.empty()) compression = cabinetCompression(cabPath);
            if (!cabEmbedded[name]) allowFor(cabPath);
            limit.reached = false;
            size_t got = extractFromCabinet(cabPath.u8string(), want, &limit);
            if (limit.reached) tooLarge += want.size() - got;
            else if (got < want.size()) missing(want.size() - got, "the cabinet " + name + " does not have them");
        }
        fs::remove_all(tmp, ec);

        // Loose files: the source image below the package's folder (reference: "Using a Source Image").
        bool shortNames = std::atoi(summary["WordCount"].c_str()) & 1;
        auto pick = [&](const std::string& v) {
            auto [s, l] = shortLong(v);
            return shortNames ? s : l;
        };
        std::map<std::string, std::string> cache;
        std::function<std::string(const std::string&, int)> sourceDir = [&](const std::string& id, int depth) -> std::string {
            if (auto it = cache.find(id); it != cache.end()) return it->second;
            auto t = snap.table("Directory");
            if (!t || !t->rows.count(id) || depth > 256) return {};
            std::string parent = t->get(id, "Directory_Parent"), dd = t->get(id, "DefaultDir");
            if (parent.empty() || parent == id) return cache[id] = {};
            auto colon = dd.find(':');
            std::string name = pick(colon == std::string::npos ? dd : dd.substr(colon + 1));
            std::string p = sourceDir(parent, depth + 1);
            if (name != "." && !name.empty() && p.size() <= 32767) p += name + "/";  // longer than any path of Windows
            return cache[id] = p;
        };
        auto comp = snap.table("Component");
        size_t looseOutside = 0;
        std::string firstOutside;
        for (auto f : loose) {
            std::string dir = comp ? comp->get((*f)["Component_"], "Directory_") : std::string();
            auto path = sourceDir(dir, 0) + pick((*f)["FileName"]);
            auto src = besidePackage(path);
            if (!src) {
                if (!looseOutside++) firstOutside = path;
                continue;
            }
            auto dest = outDir / fs::u8path(fileRel[f->key]);
            if (!makeFolder(dest.parent_path())) continue;
            allowFor(*src);
            if (auto size = fs::file_size(*src, ec); !ec && size > limit.left) {
                ++tooLarge;
                continue;
            } else if (!ec) {
                limit.left -= size;
            }
            if (!fs::copy_file(*src, dest, fs::copy_options::overwrite_existing, ec)) {
                if (!looseMissing++) firstLoose = src->u8string();
            }
        }
        if (tooLarge) missing(tooLarge, "they are far larger together than the package, which can be made to fill the disk");
        if (looseOutside)
            missing(looseOutside, "their uncompressed source files are outside of the folder of the package, or links (e.g. " + firstOutside + ")");
        if (looseMissing) missing(looseMissing, "the uncompressed source files are not next to the package (e.g. " + firstLoose + ")");

        // media: layout, cabinet name, compression and how the cabinets were split.
        if (!anyCab) {
            if (!files.empty()) jMedia.set("layout", Js::text("uncompressed"));
            return;
        }
        if (!embedded) jMedia.set("layout", Js::text("external"));
        std::string base = cabNames[0];
        if (cabNames.size() > 1) {
            auto dot = base.rfind('.');
            std::string stem = base.substr(0, dot), ext = dot == std::string::npos ? "" : base.substr(dot);
            if (!stem.empty() && stem.back() == '1') stem.pop_back();
            base = stem + ext;
            for (size_t i = 0; i < cabNames.size(); ++i)
                if (cabinetName(base, i + 1, cabNames.size()) != cabNames[i]) {
                    note("the cabinets are not named <name>1.cab, <name>2.cab, ...; Kompou names them after '" + base + "'");
                    break;
                }
        }
        if (!isValidShortName(base)) {
            note("the cabinet name '" + base + "' is not an 8.3 name; Kompou uses product.cab");
            base = "product.cab";
        }
        if (base != "product.cab") jMedia.set("cabinet", Js::text(base));
        if (compression == "none" || compression == "lzx") jMedia.set("compression", Js::text(compression));
        if (cabNames.size() > 1) {
            std::vector<CabEntry> entries;
            for (auto& f : files) entries.push_back({"", f.key, uint64_t(f.num("FileSize"))});
            uint64_t mb = 1024 * 1024, def = embedded ? 16 : 512;
            auto fits = [&](uint64_t size, size_t maxFiles) { return planCabinets(entries, size * mb, maxFiles) == counts; };
            size_t most = *std::max_element(counts.begin(), counts.end());
            if (fits(def, 65535)) {
            } else if (fits(def, most)) {
                jMedia.set("maxCabinetFiles", Js::number(static_cast<long long>(most)));
            } else {
                bool found = false;
                for (uint64_t size = 1; size <= 2047 && !found; ++size)
                    for (size_t maxFiles : {size_t(65535), most})
                        if (!found && fits(size, maxFiles)) {
                            jMedia.set("maxCabinetSize", Js::number(static_cast<long long>(size)));
                            if (maxFiles != 65535) jMedia.set("maxCabinetFiles", Js::number(static_cast<long long>(maxFiles)));
                            found = true;
                        }
                if (!found) note("the files are split into cabinets differently than Kompou splits them");
            }
        }
    }

    // ------------------------------------------------------------------ sequences
    void sequences() {
        StandardActionNeeds n;
        n.upgrade = upgradePattern;
        n.removeExistingProductsSchedule = schedule;
        n.launchConditions = nonEmpty("LaunchCondition");
        n.appSearch = nonEmpty("AppSearch");
        n.files = !fileRel.empty();
        n.removeFiles = nonEmpty("RemoveFile");
        n.registry = nonEmpty("Registry");
        n.removeRegistry = nonEmpty("RemoveRegistry");
        n.shortcuts = nonEmpty("Shortcut");
        n.environment = nonEmpty("Environment");
        n.createFolders = nonEmpty("CreateFolder");
        n.duplicateFiles = nonEmpty("DuplicateFile");
        n.iniFiles = nonEmpty("IniFile");
        n.serviceConfig = nonEmpty("MsiServiceConfig");
        n.services = nonEmpty("ServiceInstall") || nonEmpty("ServiceControl") || n.serviceConfig;
        n.classInfo = nonEmpty("Class");
        n.extensionInfo = nonEmpty("Extension");
        n.progIdInfo = nonEmpty("ProgId");
        n.mimeInfo = nonEmpty("MIME");
        n.fonts = nonEmpty("Font");
        n.moveFiles = nonEmpty("MoveFile");
        n.typeLibs = nonEmpty("TypeLib");
        auto standard = standardSequences(n);

        for (auto table : kSequenceTables) {
            for (auto& r : rows(table)) consumed[table].insert(r.key);
            std::map<std::string, SequenceItem> expected;
            std::set<int> used;
            for (auto& t : standard)
                if (t.name() == table)
                    for (auto& item : t.items()) {
                        expected[item.action] = item;
                        used.insert(item.sequence);
                    }
            auto all = rows(table);
            std::stable_sort(all.begin(), all.end(), [](const R& a, const R& b) { return a.num("Sequence") < b.num("Sequence"); });
            Js entries = Js::array(true);
            for (auto& r : all) {
                std::string action = r["Action"], condition = r["Condition"];
                if (r.isNull("Sequence")) {
                    note(std::string(table) + ": '" + action + "' has no sequence number and is left out");
                    continue;
                }
                int seq = r.num("Sequence");
                if (auto it = expected.find(action); it != expected.end()) {
                    if (it->second.sequence != seq || it->second.condition != condition)
                        note(std::string(table) + ": the standard action " + action + " is at " + std::to_string(seq) +
                             (condition.empty() ? "" : " (" + condition + ")") + "; Kompou puts it at " +
                             std::to_string(it->second.sequence) + (it->second.condition.empty() ? "" : " (" + it->second.condition + ")"));
                    continue;
                }
                int at = seq;
                while (used.count(at)) ++at;
                if (at != seq) note(std::string(table) + ": '" + action + "' moves from " + std::to_string(seq) + " to " + std::to_string(at) + " (the number is taken)");
                used.insert(at);
                Js x = Js::object();
                x.set("action", Js::text(action));
                x.set("sequence", Js::number(at));
                if (!condition.empty()) x.set("condition", Js::text(condition));
                entries.push(x);
                ++rep.sequenceEntries;
            }
            if (!entries.empty()) jSequences.set(table, entries);
        }
    }

    // ------------------------------------------------------------------ raw tables
    /// The signer certificates of signed external cabinets (MsiDigitalSignature rows of the Media table, and the
    /// certificates nothing else uses). The rebuilt cabinets are not signed, so Windows Installer would refuse them
    /// with these rows; `kompou build --signing` records them again.
    void dropCabinetSignatures() {
        std::set<std::string> mediaCerts, otherCerts;
        for (auto& r : rows("MsiDigitalSignature")) {
            if (r["Table"] == "Media") {
                mediaCerts.insert(r["DigitalCertificate_"]);
                consumed["MsiDigitalSignature"].insert(r.key);
            } else {
                otherCerts.insert(r["DigitalCertificate_"]);
            }
        }
        for (const char* other : {"MsiPackageCertificate", "MsiPatchCertificate"})
            for (auto& r : rows(other)) otherCerts.insert(r["DigitalCertificate_"]);
        for (auto& r : rows("MsiDigitalCertificate"))
            if (mediaCerts.count(r["DigitalCertificate"]) && !otherCerts.count(r["DigitalCertificate"]))
                consumed["MsiDigitalCertificate"].insert(r.key);
        if (!mediaCerts.empty())
            note("the external cabinets were signed; MsiDigitalSignature is not carried over (kompou build --signing records it again)");
    }

    void rawTables() {
        dropCabinetSignatures();
        for (auto& entry : snap.tables) {
            const std::string& name = entry.first;
            const SnapshotTable& t = entry.second;
            std::vector<R> left;
            for (auto& r : rows(name))
                if (!consumed[name].count(r.key)) left.push_back(r);
            if (left.empty() && (name == "MsiDigitalSignature" || name == "MsiDigitalCertificate") && !consumed[name].empty()) continue;
            // An empty table stays an empty table, except the ones whose mere presence makes Kompou
            // schedule standard actions (Lower.cpp sequences()).
            static const std::set<std::string> scheduling = {
                "Registry", "Shortcut", "Environment", "RemoveFile", "AppSearch", "DuplicateFile", "IniFile", "ServiceInstall",
                "ServiceControl", "RemoveRegistry", "LaunchCondition", "MsiServiceConfig", "Class", "Extension", "ProgId", "MIME",
                "Font", "MoveFile", "TypeLib"};
            bool keepEmpty = t.rows.empty() && !scheduling.count(name);
            // kompou build writes an empty Signature table with AppSearch (Lower.cpp sequences()).
            if (name == "Signature" && nonEmpty("AppSearch")) keepEmpty = false;
            if (left.empty() && !keepEmpty) continue;
            if (name == "File" || name == "Component" || name == "Directory" || name == "Feature" || name == "Property") continue;
            std::map<std::string, std::map<size_t, std::string>> streams;  // key -> column -> path
            forEachStream(name, [&](const std::string& key, size_t col, const std::string& bytes) {
                if (consumed[name].count(key)) return;
                std::string file = toMsiIdentifier(replaceAll(key, "/", "."));
                std::string rel = "streams/" + name + "/" + file + (t.columns.size() > 2 ? "." + t.columns[col] : "");
                if (save(rel, bytes)) streams[key][col] = rel;
            });
            Js rowsJs = Js::array(true);
            for (auto& r : left) {
                Js x = Js::object();
                for (size_t c = 0; c < t.columns.size(); ++c) {
                    auto& cell = (*r.cells)[c];
                    switch (cell.kind) {
                    case SnapshotCell::Kind::Null: break;
                    case SnapshotCell::Kind::Integer: x.set(t.columns[c], Js::number(std::stoll(cell.text))); break;
                    case SnapshotCell::Kind::String: x.set(t.columns[c], Js::text(cell.text)); break;
                    case SnapshotCell::Kind::Stream: {
                        Js file = Js::object();
                        file.set("file", Js::text(streams[r.key][c]));
                        x.set(t.columns[c], file);
                        break;
                    }
                    }
                }
                rowsJs.push(x);
            }
            if (findStandardTable(name)) {
                jTables.set(name, rowsJs);
            } else {
                Js spec = Js::object(true), cols = Js::object();
                for (size_t c = 0; c < t.columns.size(); ++c) cols.set(t.columns[c], Js::text(t.types[c] + (t.isKey[c] ? "*" : "")));
                spec.set("columns", cols);
                spec.set("rows", rowsJs);
                jTables.set(name, spec);
            }
            rep.rawTables.emplace_back(name, left.size());
        }
    }

    /// Streams and storages that no table refers to; parts kept as rows that have a form in Kompou.
    void otherStreams() {
        if (nonEmpty("KompouScript"))
            note("the script custom actions are kept as rows with their bundled scripts (binary/KompouJs.*); "
                 "declare them in `customActions` with their sources instead");
        if (nonEmpty("Dialog"))
            note("the dialogs are kept as rows (Dialog, Control, ...); `ui` declares Kompou's dialog sets instead");
        Handle view;
        if (MsiDatabaseOpenViewW(db.get(), L"SELECT `Name` FROM `_Streams`", view.put()) == ERROR_SUCCESS) {
            MsiViewExecute(view.get(), 0);
            for (;;) {
                Handle rec;
                if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
                auto name = recordString(rec.get(), 1);
                if (name.find("DigitalSignature") != std::string::npos)
                    note("the package is signed; sign the rebuilt one (kompou build --signing, docs/signing.md)");
            }
        }
        Handle sv;
        if (MsiDatabaseOpenViewW(db.get(), L"SELECT `Name` FROM `_Storages`", sv.put()) == ERROR_SUCCESS) {
            MsiViewExecute(sv.get(), 0);
            for (;;) {
                Handle rec;
                if (MsiViewFetch(sv.get(), rec.put()) != ERROR_SUCCESS) break;
                note("the embedded storage '" + recordString(rec.get(), 1) + "' (a transform or nested package) is not kept");
            }
        }
    }

    // ------------------------------------------------------------------ output
    bool write() {
        Js root = Js::object(true);
        root.set("product", jProduct);
        if (!jArp.empty()) root.set("arp", jArp);
        if (hasUpgrade) root.set("majorUpgrade", jUpgrade);
        if (!jMedia.empty()) root.set("media", jMedia);
        if (!jDirs.empty()) root.set("directories", jDirs);
        if (!jFeatures.empty()) root.set("features", jFeatures);
        if (!jComponents.empty()) root.set("components", jComponents);
        if (!jProps.empty()) root.set("properties", jProps);
        if (!jSecure.empty()) root.set("secureProperties", jSecure);
        if (!jHidden.empty()) root.set("hiddenProperties", jHidden);
        if (!jLaunch.empty()) root.set("launchConditions", jLaunch);
        if (!jIcons.empty()) root.set("icons", jIcons);
        if (!jBinaries.empty()) root.set("binaries", jBinaries);
        if (!jSequences.empty())
            root.set("sequences", jSequences,
                     "Actions that are not standard actions Kompou schedules itself, at their original numbers.");
        if (!jTables.empty())
            root.set("tables", jTables, "Rows that have no declarative form in Kompou, as they were in the package.");

        std::string msiName = commentText(msiPath.filename().u8string());
        std::string ts = "// Imported from " + msiName + " by `kompou import` (Kompou " + KOMPOU_VERSION + ").\n"
                         "//\n"
                         "// Rebuild it and compare the result with the original:\n"
                         "//   kompou build " + outFile.filename().u8string() + " -o rebuilt.msi\n"
                         "//   kompou diff \"" + msiName + "\" rebuilt.msi\n";
        if (!rep.notes.empty()) {
            ts += "//\n// Not carried over exactly:\n";
            for (auto& n : rep.notes) ts += "//   - " + commentText(n) + "\n";
        }
        ts += "import { defineProduct } from \"kompou\";\n\nexport default defineProduct(" + renderJs(root, 0, 30) + ");\n";
        std::error_code ec;
        fs::create_directories(outDir, ec);
        std::ofstream f(outFile, std::ios::binary);
        f << ts;
        if (!f) {
            diags.error("KOMPOU8004", outFile.u8string(), "cannot write the definition", "Check the output path.");
            return false;
        }
        return true;
    }
};

} // namespace

bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags) {
    try {
        Importer imp(opt, report, diags);
        return imp.run() && !diags.hasErrors();
    } catch (const FatalError& e) {
        diags.add(e.diag);
        return false;
    }
}

} // namespace kompou::msi
