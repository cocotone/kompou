#include "msi/Compare.h"

#include "core/Text.h"

#include <map>
#include <set>

namespace kompou::msi {

namespace {

/// A row for the terminal, as everything of a package in the output of the diff: printable().
std::string rowJson(const SnapshotTable& t, const std::vector<SnapshotCell>& cells) {
    std::string json = "{";
    for (size_t c = 0; c < cells.size(); ++c) {
        if (cells[c].kind == SnapshotCell::Kind::Null) continue;
        json += (json.size() > 1 ? ", " : "") + t.columns[c] + ": " + cells[c].json();
    }
    return printable(json + "}");
}

/// Long target name from a Filename/DefaultDir value ("SHORT|Long", "target:source").
std::string longName(std::string v) {
    if (auto colon = v.find(':'); colon != std::string::npos) v = v.substr(0, colon);
    if (auto bar = v.find('|'); bar != std::string::npos) v = v.substr(bar + 1);
    return v;
}

/// Directory id -> path made of long names below TARGETDIR (lowercase), e.g. "programfiles64folder\my app".
std::string directoryPath(const Snapshot& s, const std::string& id) {
    auto t = s.table("Directory");
    if (!t) return toLowerAscii(id);
    std::string path, cur = id;
    for (int guard = 0; guard < 64 && !cur.empty(); ++guard) {
        auto parent = t->get(cur, "Directory_Parent");
        if (parent.empty() || parent == cur) break;  // TARGETDIR
        std::string name = longName(t->get(cur, "DefaultDir"));
        // Standard folders resolve at install time: identify them by id, not by placeholder name.
        bool standard = parent == "TARGETDIR";
        std::string part = standard ? cur : name;
        if (part != ".") path = toLowerAscii(part) + (path.empty() ? "" : "\\" + path);
        cur = parent;
    }
    return path;
}

/// What a component's key path points at, independent of table keys.
std::string keyPathIdentity(const Snapshot& s, const std::string& component) {
    auto comp = s.table("Component");
    if (!comp) return {};
    auto dir = comp->get(component, "Directory_");
    auto keyPath = comp->get(component, "KeyPath");
    int attrs = std::atoi(comp->get(component, "Attributes").c_str());
    std::string bits = (attrs & 256) ? "|64" : "|32";
    if (keyPath.empty()) return "folder " + directoryPath(s, dir) + bits;
    if (attrs & 4) {  // msidbComponentAttributesRegistryKeyPath
        auto reg = s.table("Registry");
        if (!reg) return "registry " + keyPath;
        return "registry " + reg->get(keyPath, "Root") + "\\" + toLowerAscii(reg->get(keyPath, "Key")) + "\\" +
               toLowerAscii(reg->get(keyPath, "Name")) + bits;
    }
    if (attrs & 32) return "odbc " + keyPath;  // msidbComponentAttributesODBCDataSource
    auto file = s.table("File");
    if (!file) return "file " + keyPath;
    return "file " + directoryPath(s, dir) + "\\" + toLowerAscii(longName(file->get(keyPath, "FileName"))) + bits;
}

std::vector<int> versionParts(const std::string& v, size_t count) {
    std::vector<int> out;
    for (auto& p : split(v, '.')) out.push_back(std::atoi(p.c_str()));
    out.resize(count, 0);
    return out;
}

int compareVersions(const std::string& a, const std::string& b, size_t fields) {
    auto x = versionParts(a, fields), y = versionParts(b, fields);
    return x < y ? -1 : x > y ? 1 : 0;
}

bool isVersion(const std::string& v) {
    return !v.empty() && v.find_first_not_of("0123456789.") == std::string::npos;
}

} // namespace

DiffResult diffSnapshots(const Snapshot& a, const Snapshot& b) {
    DiffResult r;
    std::string& out = r.text;

    std::map<std::string, std::string> sa(a.summary.begin(), a.summary.end()), sb(b.summary.begin(), b.summary.end());
    std::string sum;
    for (auto& [k, v] : sb) {
        auto it = sa.find(k);
        if (it == sa.end()) sum += "  + " + k + ": " + printable(v) + "\n";
        else if (it->second != v) sum += "  ~ " + k + ": " + printable(it->second) + " -> " + printable(v) + "\n";
        else continue;
        ++r.changes;
    }
    for (auto& [k, v] : sa)
        if (!sb.count(k)) {
            sum += "  - " + k + ": " + printable(v) + "\n";
            ++r.changes;
        }
    if (!sum.empty()) out += "summary information\n" + sum;

    std::set<std::string> names;
    for (auto& [n, t] : a.tables) names.insert(n);
    for (auto& [n, t] : b.tables) names.insert(n);
    for (auto& name : names) {
        auto ta = a.table(name), tb = b.table(name);
        if (!ta) {
            out += "table " + printable(name) + " (added, " + std::to_string(tb->rows.size()) + " rows)\n";
            for (auto& [key, cells] : tb->rows) out += "  + " + printable(key) + "  " + rowJson(*tb, cells) + "\n";
            r.changes += tb->rows.size() + 1;
            continue;
        }
        if (!tb) {
            out += "table " + printable(name) + " (removed, " + std::to_string(ta->rows.size()) + " rows)\n";
            r.changes += ta->rows.size() + 1;
            continue;
        }
        std::string body;
        if (ta->columns != tb->columns) {
            body += "  ~ columns: " + printable(join(ta->columns, ", ") + " -> " + join(tb->columns, ", ")) + "\n";
            ++r.changes;
        }
        for (auto& [key, cells] : tb->rows) {
            auto it = ta->rows.find(key);
            if (it == ta->rows.end()) {
                body += "  + " + printable(key) + "  " + rowJson(*tb, cells) + "\n";
                ++r.changes;
                continue;
            }
            std::string changes;
            for (size_t c = 0; c < tb->columns.size(); ++c) {
                int ac = ta->column(tb->columns[c]);
                SnapshotCell old = ac >= 0 ? it->second[size_t(ac)] : SnapshotCell{};
                if (!(old == cells[c])) changes += (changes.empty() ? "" : ", ") + tb->columns[c] + ": " + old.json() + " -> " + cells[c].json();
            }
            if (!changes.empty()) {
                body += "  ~ " + printable(key) + "  " + printable(changes) + "\n";
                ++r.changes;
            }
        }
        for (auto& [key, cells] : ta->rows)
            if (!tb->rows.count(key)) {
                body += "  - " + printable(key) + "  " + rowJson(*ta, cells) + "\n";
                ++r.changes;
            }
        if (!body.empty()) out += "table " + printable(name) + "\n" + body;
    }
    if (r.changes == 0) out = "no differences\n";
    return r;
}

void checkUpgrade(const Snapshot& prev, const Snapshot& cur, Diagnostics& diags) {
    const std::string where = "baseline";
    auto oldUpgrade = prev.property("UpgradeCode"), newUpgrade = cur.property("UpgradeCode");
    if (!oldUpgrade.empty() && oldUpgrade != newUpgrade)
        diags.warning("KOMPOU6001", where, "UpgradeCode changed from " + oldUpgrade + " to " + newUpgrade,
                      "The new package will not find (or remove) the previous one. Keep product.upgradeCode\n"
                      "unchanged for the life of the product unless the two should be installable side by side.");

    auto oldVersion = prev.property("ProductVersion"), newVersion = cur.property("ProductVersion");
    auto oldCode = prev.property("ProductCode"), newCode = cur.property("ProductCode");
    int cmp = compareVersions(newVersion, oldVersion, 3);
    if (oldUpgrade == newUpgrade) {
        if (cmp < 0)
            diags.warning("KOMPOU6002", "product.version",
                          "version " + newVersion + " is lower than the baseline " + oldVersion,
                          "Installing it over the baseline is blocked as a downgrade. Raise product.version.");
        else if (cmp == 0 && oldCode == newCode)
            diags.warning("KOMPOU6003", "product.version",
                          "version " + newVersion + " equals the baseline (Windows Installer compares the first three fields)",
                          "Windows Installer treats both packages as the same product: users who have the baseline\n"
                          "installed get \"Another version of this product is already installed\". Raise product.version.");
        else if (cmp != 0 && !oldCode.empty() && oldCode == newCode)
            diags.warning("KOMPOU6004", "product.productCode",
                          "ProductCode is unchanged although the version changed (" + oldVersion + " -> " + newVersion + ")",
                          "A major upgrade needs a new ProductCode. Remove product.productCode so it is derived per version.");
    }

    // Component rules (reference: "Changing the Component Code", "What happens if the component rules are broken?").
    auto cprev = prev.table("Component"), ccur = cur.table("Component");
    if (!cprev || !ccur) return;
    std::map<std::string, std::pair<std::string, std::string>> prevByGuid;  // GUID -> (component, identity)
    for (auto& [key, cells] : cprev->rows) {
        auto guid = cprev->get(key, "ComponentId");
        if (!guid.empty()) prevByGuid[guid] = {key, keyPathIdentity(prev, key)};
    }
    std::map<std::string, std::string> prevByIdentity;  // identity -> GUID
    for (auto& [guid, v] : prevByGuid) prevByIdentity[v.second] = guid;

    for (auto& [key, cells] : ccur->rows) {
        auto guid = ccur->get(key, "ComponentId");
        if (guid.empty()) continue;
        auto identity = keyPathIdentity(cur, key);
        if (auto it = prevByGuid.find(guid); it != prevByGuid.end() && it->second.second != identity)
            diags.error("KOMPOU6010", "components." + key,
                        "component GUID " + guid + " now describes a different key path (" + it->second.second + " -> " +
                            identity + ")",
                        "A component GUID must always describe the same resource. Let Kompou derive the GUID (remove\n"
                        "`guid`), or give the moved component a new GUID.");
        else if (auto jt = prevByIdentity.find(identity); jt != prevByIdentity.end() && jt->second != guid)
            diags.warning("KOMPOU6011", "components." + key,
                          "the key path " + identity + " has a new component GUID (" + jt->second + " -> " + guid + ")",
                          "With RemoveExistingProducts scheduled after the new files are installed\n"
                          "(majorUpgrade.schedule afterInstallExecute/afterInstallFinalize), removing the old component\n"
                          "can delete the resource. Keep the GUID stable or use the default schedule.");
    }

    // Versioned files that went backwards are not replaced when the old product is removed late.
    auto fprev = prev.table("File"), fcur = cur.table("File");
    if (fprev && fcur) {
        for (auto& [key, cells] : fcur->rows) {
            auto nv = fcur->get(key, "Version"), ov = fprev->get(key, "Version");
            if (isVersion(nv) && isVersion(ov) && compareVersions(nv, ov, 4) < 0)
                diags.warning("KOMPOU6012", "files." + key,
                              "file version went down (" + ov + " -> " + nv + ")",
                              "Windows Installer does not replace a newer file with an older one; with a late\n"
                              "RemoveExistingProducts the old file stays. Raise the file version.");
        }
    }
}

} // namespace kompou::msi
