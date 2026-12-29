#include "ir/FromJson.h"

#include "core/Json.h"
#include "core/Text.h"
#include "core/Uuid.h"

#include <choc/text/choc_JSON.h>

#include <filesystem>
#include <initializer_list>
#include <set>

namespace fs = std::filesystem;
using ValueView = kompou::json::View;

namespace kompou::ir {

namespace {

std::string typeName(const ValueView& v) {
    if (v.isVoid()) return "null";
    if (v.isString()) return "string";
    if (v.isBool()) return "boolean";
    if (v.isInt() || v.isFloat()) return "number";
    if (v.isArray()) return "array";
    if (v.isObject()) return "object";
    return "value";
}

/// Typed access to one JSON object with unknown-key detection.
class Fields {
public:
    Fields(const ValueView& v, std::string path, Diagnostics& d, std::initializer_list<const char*> known)
        : v_(v), path_(std::move(path)), d_(d) {
        for (auto k : known) known_.insert(k);
        if (!v.isObject()) {
            d_.error("KOMPOU0101", path_, "expected an object, got " + typeName(v), "Use { ... } here.");
            ok_ = false;
            return;
        }
        for (uint32_t i = 0; i < v.size(); ++i) {
            std::string key = v.getObjectMemberAt(i).name;
            if (known_.count(key)) continue;
            std::string best;
            size_t bestD = 99;
            for (auto& k : known_) {
                auto dist = editDistance(key, k);
                if (dist < bestD) { bestD = dist; best = k; }
            }
            std::string fix = bestD <= 3 ? "Did you mean '" + best + "'?" : "Allowed keys: " + join({known_.begin(), known_.end()}, ", ");
            d_.error("KOMPOU0102", path_ + "." + key, "unknown key '" + key + "'", fix);
        }
    }

    bool ok() const { return ok_; }
    const std::string& path() const { return path_; }
    std::string at(const std::string& key) const { return path_ + "." + key; }

    bool has(const char* key) const { return ok_ && v_.hasObjectMember(key) && !v_[key].isVoid(); }
    bool present(const char* key) const { return ok_ && v_.hasObjectMember(key); }  // includes explicit null
    ValueView get(const char* key) const { return v_[key]; }

    std::string str(const char* key, const std::string& def = {}, bool required = false) {
        if (!has(key)) {
            if (required) d_.error("KOMPOU0103", at(key), "'" + std::string(key) + "' is required", "Add " + std::string(key) + ": \"...\".");
            return def;
        }
        auto x = v_[key];
        if (x.isString()) return std::string(x.getString());
        if (x.isInt()) return std::to_string(x.getInt64());
        d_.error("KOMPOU0104", at(key), "expected a string, got " + typeName(x), "Use a string value.");
        return def;
    }
    bool boolean(const char* key, bool def) {
        if (!has(key)) return def;
        auto x = v_[key];
        if (x.isBool()) return x.getBool();
        d_.error("KOMPOU0104", at(key), "expected true/false, got " + typeName(x), "Use a boolean value.");
        return def;
    }
    int integer(const char* key, int def) {
        if (!has(key)) return def;
        auto x = v_[key];
        if (x.isInt()) return int(x.getInt64());
        if (x.isFloat()) {
            double f = x.getFloat64();
            if (f == double(static_cast<long long>(f))) return int(f);
        }
        d_.error("KOMPOU0104", at(key), "expected an integer, got " + typeName(x), "Use a whole number.");
        return def;
    }
    std::string oneOf(const char* key, const std::string& def, std::initializer_list<const char*> allowed) {
        auto s = str(key, def);
        for (auto a : allowed)
            if (s == a) return s;
        std::vector<std::string> list(allowed.begin(), allowed.end());
        d_.error("KOMPOU0105", at(key), "invalid value '" + s + "'", "Use one of: " + join(list, ", "));
        return def;
    }
    std::vector<std::string> strings(const char* key) {
        std::vector<std::string> out;
        if (!has(key)) return out;
        auto x = v_[key];
        if (x.isString()) return {std::string(x.getString())};
        if (!x.isArray()) {
            d_.error("KOMPOU0104", at(key), "expected a string or an array of strings", "e.g. [\"A\", \"B\"]");
            return out;
        }
        for (uint32_t i = 0; i < x.size(); ++i) {
            if (x[i].isString()) out.emplace_back(x[i].getString());
            else d_.error("KOMPOU0104", at(key) + "[" + std::to_string(i) + "]", "expected a string", "Use a string.");
        }
        return out;
    }

private:
    ValueView v_;
    std::string path_;
    Diagnostics& d_;
    std::set<std::string> known_;
    bool ok_ = true;
};

class Parser {
    bool arpNoModifyGiven = false;

public:
    Parser(const std::string& baseDir, Package& p, Diagnostics& d) : base(baseDir), pkg(p), diags(d) {}

    void parse(const ValueView& root) {
        Fields f(root, "definition", diags,
                 {"product", "arp", "majorUpgrade", "media", "directories", "features", "components", "properties",
                  "secureProperties", "hiddenProperties", "launchConditions", "searches", "icons", "binaries", "customActions", "closeApplications", "sequences",
                  "tables", "ui", "signing", "macos", "linux"});
        if (!f.ok()) return;
        if (!f.has("product"))
            diags.error("KOMPOU0110", "definition.product", "`product` is required",
                        "Add product: { name, manufacturer, version, upgradeCode }.");
        else
            product(f.get("product"));
        if (f.has("arp")) arp(f.get("arp"));
        if (f.has("ui")) ui(f.get("ui"));
        // Dialog sets with a feature tree offer "Change" in maintenance mode.
        if (!arpNoModifyGiven) {
            auto& d = pkg.ui.dialogs;
            pkg.arp.noModify = !(d == "features" || d == "setupType" || d == "scope");
        }
        if (f.present("majorUpgrade")) majorUpgrade(f.get("majorUpgrade"));
        if (f.has("media")) media(f.get("media"));
        if (f.has("signing")) signing(f.get("signing"));
        if (f.has("macos")) macos(f.get("macos"));
        if (f.has("linux")) linuxSection(f.get("linux"));
        forEachMember(f, "directories", [&](const std::string& id, const ValueView& v, const std::string& path) {
            directory(id, v, path);
        });
        forEachMember(f, "features", [&](const std::string& id, const ValueView& v, const std::string& path) {
            feature(id, v, path);
        });
        forEachMember(f, "components", [&](const std::string& id, const ValueView& v, const std::string& path) {
            component(id, v, path);
        });
        forEachMember(f, "properties", [&](const std::string& id, const ValueView& v, const std::string& path) {
            if (v.isString()) pkg.msi.properties.emplace_back(id, std::string(v.getString()));
            else if (v.isInt()) pkg.msi.properties.emplace_back(id, std::to_string(v.getInt64()));
            else diags.error("KOMPOU0111", path, "property values must be strings or integers", "Use \"value\".");
        });
        pkg.msi.secureProperties = f.strings("secureProperties");
        pkg.msi.hiddenProperties = f.strings("hiddenProperties");
        forEachItem(f, "launchConditions", [&](const ValueView& v, const std::string& path) {
            Fields lf(v, path, diags, {"condition", "message"});
            if (!lf.ok()) return;
            pkg.launchConditions.push_back({lf.str("condition", {}, true), lf.str("message", {}, true), path});
        });
        forEachMember(f, "searches", [&](const std::string& prop, const ValueView& v, const std::string& path) {
            search(prop, v, path);
        });
        forEachMember(f, "icons", [&](const std::string& id, const ValueView& v, const std::string& path) {
            if (!v.isString()) diags.error("KOMPOU0112", path, "icon must be a file path", "e.g. \"assets/app.ico\"");
            else pkg.msi.icons.emplace_back(id, resolve(std::string(v.getString())));
        });
        forEachMember(f, "binaries", [&](const std::string& id, const ValueView& v, const std::string& path) {
            if (!v.isString()) diags.error("KOMPOU0112", path, "binary must be a file path", "e.g. \"assets/data.bin\"");
            else pkg.msi.binaries.emplace_back(id, resolve(std::string(v.getString())));
        });
        forEachMember(f, "customActions", [&](const std::string& id, const ValueView& v, const std::string& path) {
            customAction(id, v, path);
        });
        forEachMember(f, "closeApplications", [&](const std::string& id, const ValueView& v, const std::string& path) {
            closeApplication(id, v, path);
        });
        forEachMember(f, "sequences", [&](const std::string& table, const ValueView& v, const std::string& path) {
            if (!v.isArray()) {
                diags.error("KOMPOU0113", path, "expected an array of sequence entries",
                            "e.g. InstallExecuteSequence: [{ action: \"MyCA\", after: \"InstallFiles\" }]");
                return;
            }
            for (uint32_t i = 0; i < v.size(); ++i) {
                auto ipath = path + "[" + std::to_string(i) + "]";
                Fields sf(v[i], ipath, diags, {"action", "after", "before", "sequence", "condition"});
                if (!sf.ok()) continue;
                SequenceEntry e;
                e.action = sf.str("action", {}, true);
                e.ref = seqRef(sf);
                e.ref.table = table;
                e.where = ipath;
                pkg.msi.sequenceEntries.push_back(e);
            }
        });
        forEachMember(f, "tables", [&](const std::string& name, const ValueView& v, const std::string& path) {
            rawTable(name, v, path);
        });
    }

private:
    std::string base;
    Package& pkg;
    Diagnostics& diags;

    std::string resolve(const std::string& p) {
        if (p.empty()) return p;
        auto path = fs::u8path(p);
        if (path.is_relative()) path = fs::u8path(base) / path;
        return path.lexically_normal().u8string();
    }

    template <typename Fn>
    void forEachMember(Fields& f, const char* key, Fn&& fn) {
        if (!f.has(key)) return;
        auto v = f.get(key);
        if (!v.isObject()) {
            diags.error("KOMPOU0101", f.at(key), "expected an object keyed by id", "e.g. " + std::string(key) + ": { Id: { ... } }");
            return;
        }
        for (uint32_t i = 0; i < v.size(); ++i) {
            auto m = v.getObjectMemberAt(i);
            fn(std::string(m.name), m.value, f.at(key) + "." + std::string(m.name));
        }
    }

    template <typename Fn>
    void forEachItem(Fields& f, const char* key, Fn&& fn) {
        if (!f.has(key)) return;
        auto v = f.get(key);
        if (!v.isArray()) {
            diags.error("KOMPOU0101", f.at(key), "expected an array", "Use [ ... ].");
            return;
        }
        for (uint32_t i = 0; i < v.size(); ++i) fn(v[i], f.at(key) + "[" + std::to_string(i) + "]");
    }

    static RegistryRoot registryRoot(const std::string& root) {
        return root == "HKCR" ? RegistryRoot::HKCR : root == "HKCU" ? RegistryRoot::HKCU
             : root == "HKLM" ? RegistryRoot::HKLM : root == "HKU" ? RegistryRoot::HKU : RegistryRoot::HKMU;
    }

    void product(const ValueView& v) {
        Fields f(v, "product", diags,
                 {"name", "manufacturer", "version", "upgradeCode", "productCode", "language", "codepage", "scope",
                  "platform", "description", "comments", "keywords"});
        if (!f.ok()) return;
        auto& p = pkg.product;
        p.name = f.str("name", {}, true);
        p.manufacturer = f.str("manufacturer", {}, true);
        p.version = f.str("version", {}, true);
        auto uc = f.str("upgradeCode", {}, true);
        if (auto g = normalizeGuid(uc)) p.upgradeCode = *g;
        else if (!uc.empty())
            diags.error("KOMPOU0120", "product.upgradeCode", "'" + uc + "' is not a GUID",
                        "Run `kompou guid` once and paste the result; never change it afterwards.");
        if (f.has("productCode")) {
            auto pc = f.str("productCode");
            if (auto g = normalizeGuid(pc)) p.productCode = *g;
            else diags.error("KOMPOU0121", "product.productCode", "'" + pc + "' is not a GUID",
                             "Remove productCode to derive it from upgradeCode+version (recommended).");
        }
        p.languageSet = f.has("language");
        p.codepageSet = f.has("codepage");
        p.language = f.integer("language", 1033);
        p.codepage = f.integer("codepage", 1252);
        auto scope = f.oneOf("scope", "perMachine", {"perMachine", "perUser", "perUserOrMachine"});
        p.scope = scope == "perUser"            ? InstallScope::PerUser
                  : scope == "perUserOrMachine" ? InstallScope::PerUserOrMachine
                                                : InstallScope::PerMachine;
        auto plat = f.oneOf("platform", "x64", {"x64", "x86", "arm64"});
        p.platform = plat == "x86" ? Platform::X86 : plat == "arm64" ? Platform::Arm64 : Platform::X64;
        p.description = f.str("description");
        p.comments = f.str("comments");
        p.keywords = f.str("keywords");
    }

    void arp(const ValueView& v) {
        Fields f(v, "arp", diags,
                 {"contact", "helpLink", "helpTelephone", "aboutLink", "updateLink", "comments", "readme", "icon",
                  "noModify", "noRepair", "noRemove"});
        if (!f.ok()) return;
        auto& a = pkg.arp;
        a.contact = f.str("contact");
        a.helpLink = f.str("helpLink");
        a.helpTelephone = f.str("helpTelephone");
        a.aboutLink = f.str("aboutLink");
        a.updateLink = f.str("updateLink");
        a.comments = f.str("comments");
        a.readme = f.str("readme");
        a.icon = f.str("icon");
        arpNoModifyGiven = f.has("noModify");
        a.noModify = f.boolean("noModify", true);
        a.noRepair = f.boolean("noRepair", false);
        a.noRemove = f.boolean("noRemove", false);
    }

    void ui(const ValueView& v) {
        Fields f(v, "ui", diags,
                 {"dialogs", "license", "installDirectory", "bannerBitmap", "dialogBitmap", "language", "font", "launch",
                  "exitText", "strings", "pages"});
        if (!f.ok()) return;
        auto& u = pkg.ui;
        // The names before v0.4.1, accepted for now.
        static const std::map<std::string, std::string> renamed = {
            {"minimal", "simple"}, {"installDir", "folder"}, {"featureTree", "features"}, {"mondo", "setupType"}, {"advanced", "scope"}};
        if (auto old = renamed.find(f.str("dialogs")); old != renamed.end()) {
            diags.warning("KOMPOU1212", f.at("dialogs"), "dialog set '" + old->first + "' is now called '" + old->second + "'",
                          "Write dialogs: \"" + old->second + "\" (the old name will be removed).");
            u.dialogs = old->second;
        } else {
            u.dialogs = f.oneOf("dialogs", "simple", {"simple", "folder", "features", "setupType", "scope"});
        }
        if (f.has("license")) u.license = resolve(f.str("license"));
        u.installDirectory = f.str("installDirectory");
        if (f.has("bannerBitmap")) u.bannerBitmap = resolve(f.str("bannerBitmap"));
        if (f.has("dialogBitmap")) u.dialogBitmap = resolve(f.str("dialogBitmap"));
        if (f.has("language"))
            diags.error("KOMPOU1210", f.at("language"), "ui.language was replaced by the culture of the build",
                        "Remove it. The dialog texts follow product.language (1041 = ja-JP) or --culture ja-JP;\n"
                        "texts for other languages come from strings/<culture>.json (see docs/localization.md).");
        if (f.has("font")) {
            Fields ff(f.get("font"), f.at("font"), diags, {"face", "size"});
            if (ff.ok()) {
                u.fontFace = ff.str("face", {}, true);
                u.fontSize = ff.integer("size", 0);
            }
        }
        if (f.has("launch")) {
            Fields lf(f.get("launch"), f.at("launch"), diags, {"file", "text", "arguments", "checked"});
            if (lf.ok()) {
                u.launchFile = lf.str("file", {}, true);
                u.launchText = lf.str("text");
                u.launchArguments = lf.str("arguments");
                u.launchChecked = lf.boolean("checked", true);
            }
        }
        u.exitText = f.str("exitText");
        forEachMember(f, "strings", [&](const std::string& id, const ValueView& sv, const std::string& path) {
            if (!sv.isString()) {
                diags.error("KOMPOU0104", path, "expected a string", "Give the replacement text as a string.");
                return;
            }
            u.strings.emplace_back(id, std::string(sv.getString()));
        });
        forEachMember(f, "pages", [&](const std::string& id, const ValueView& pv, const std::string& path) {
            Fields pf(pv, path, diags, {"after", "title", "description", "controls", "nextCondition"});
            if (!pf.ok()) return;
            UiPage p;
            p.id = id;
            p.where = path;
            p.after = pf.str("after");
            p.title = pf.str("title", {}, true);
            p.description = pf.str("description");
            p.nextCondition = pf.str("nextCondition");
            forEachItem(pf, "controls", [&](const ValueView& cv, const std::string& cpath) {
                if (!cv.isObject() || !cv.hasObjectMember("type") || !cv["type"].isString()) {
                    diags.error("KOMPOU0101", cpath, "expected a control with a `type`",
                                "e.g. { type: \"edit\", property: \"SERVER\", label: \"Server:\" }");
                    return;
                }
                UiPageControl c;
                c.where = cpath;
                c.type = std::string(cv["type"].getString());
                auto fields = [&](std::initializer_list<const char*> keys) { return Fields(cv, cpath, diags, keys); };
                if (c.type != "text" && c.type != "edit" && c.type != "checkBox" && c.type != "radioButtons" &&
                    c.type != "comboBox") {
                    diags.error("KOMPOU0105", cpath + ".type", "invalid control type '" + c.type + "'",
                                "Use one of: text, edit, checkBox, radioButtons, comboBox");
                    return;
                }
                Fields cf = c.type == "text"           ? fields({"type", "text", "lines"})
                            : c.type == "edit"         ? fields({"type", "property", "label", "value", "password", "maxLength"})
                            : c.type == "checkBox"     ? fields({"type", "property", "text", "checked"})
                            : c.type == "radioButtons" ? fields({"type", "property", "value", "choices"})
                                                       : fields({"type", "property", "label", "value", "choices"});
                if (!cf.ok()) return;
                if (c.type == "text") {
                    c.text = cf.str("text", {}, true);
                    c.lines = cf.integer("lines", 0);
                } else {
                    c.property = cf.str("property", {}, true);
                }
                if (c.type == "edit" || c.type == "comboBox") c.label = cf.str("label");
                if (c.type == "edit" || c.type == "radioButtons" || c.type == "comboBox") c.value = cf.str("value");
                if (c.type == "edit") {
                    c.password = cf.boolean("password", false);
                    c.maxLength = cf.integer("maxLength", 0);
                }
                if (c.type == "checkBox") {
                    c.text = cf.str("text", {}, true);
                    if (cf.boolean("checked", false)) c.value = "1";
                }
                if (c.type == "radioButtons" || c.type == "comboBox") {
                    if (!cf.has("choices"))
                        diags.error("KOMPOU0103", cf.at("choices"), "'choices' is required",
                                    "Add choices: [{ value: \"a\", text: \"&First choice\" }, ...].");
                    forEachItem(cf, "choices", [&](const ValueView& ch, const std::string& chPath) {
                        Fields chf(ch, chPath, diags, {"value", "text"});
                        if (!chf.ok()) return;
                        auto value = chf.str("value", {}, true);
                        c.choices.emplace_back(value, chf.str("text", value));
                    });
                }
                p.controls.push_back(std::move(c));
            });
            u.pages.push_back(std::move(p));
        });
    }

    void majorUpgrade(const ValueView& v) {
        auto& m = pkg.majorUpgrade;
        if (v.isBool()) {
            m.enabled = v.getBool();
            return;
        }
        if (v.isVoid()) {
            m.enabled = false;
            return;
        }
        Fields f(v, "majorUpgrade", diags,
                 {"allowDowngrades", "allowSameVersionUpgrades", "migrateFeatures", "downgradeErrorMessage", "schedule"});
        if (!f.ok()) return;
        m.enabled = true;
        m.allowDowngrades = f.boolean("allowDowngrades", false);
        m.allowSameVersionUpgrades = f.boolean("allowSameVersionUpgrades", false);
        m.migrateFeatures = f.boolean("migrateFeatures", true);
        m.downgradeErrorMessage = f.str("downgradeErrorMessage", m.downgradeErrorMessage);
        m.schedule = f.oneOf("schedule", "afterInstallValidate",
                             {"afterInstallValidate", "afterInstallInitialize", "afterInstallExecute", "afterInstallFinalize"});
    }

    void signing(const ValueView& v) {
        Fields f(v, "signing", diags, {"description", "url", "include", "exclude", "alreadySigned", "verifyExternalCabinets"});
        if (!f.ok()) return;
        auto& s = pkg.signing;
        s.description = f.str("description");
        s.url = f.str("url");
        s.include = f.strings("include");
        s.exclude = f.strings("exclude");
        s.alreadySigned = f.oneOf("alreadySigned", "skip", {"skip", "replace", "append"});
        s.verifyExternalCabinets = f.boolean("verifyExternalCabinets", true);
        s.where = "signing";
    }

    /// A required size in points, from `least` to `most`.
    int points(Fields& f, const char* key, int least, int most) {
        if (!f.has(key)) {
            diags.error("KOMPOU0103", f.at(key), "'" + std::string(key) + "' is required", "Add " + std::string(key) + ": a size in points.");
            return 0;
        }
        int n = f.integer(key, least);
        if (n < least || n > most)
            diags.error("KOMPOU0105", f.at(key), "invalid value " + std::to_string(n),
                        "Use a size in points from " + std::to_string(least) + " to " + std::to_string(most) + ".");
        return n;
    }

    void macos(const ValueView& v) {
        Fields f(v, "macos", diags, {"pkg", "dmg"});
        if (!f.ok()) return;
        if (f.has("pkg")) {
            Fields pf(f.get("pkg"), f.at("pkg"), diags,
                      {"identifier", "version", "hostArchitectures", "minimumSystemVersion", "cultures", "welcome", "readme", "license",
                       "conclusion", "background", "preinstall", "postinstall", "installLocations", "previousFeatures", "packageIdentifiers",
                       "uninstaller"});
            if (pf.ok()) {
                auto& p = pkg.macos.pkg;
                p.where = pf.path();
                p.identifier = pf.str("identifier");
                p.version = pf.str("version");
                p.hostArchitectures = pf.strings("hostArchitectures");
                for (size_t i = 0; i < p.hostArchitectures.size(); ++i)
                    if (p.hostArchitectures[i] != "arm64" && p.hostArchitectures[i] != "x86_64")
                        diags.error("KOMPOU0105", pf.at("hostArchitectures") + "[" + std::to_string(i) + "]",
                                    "invalid value '" + p.hostArchitectures[i] + "'", "Use one of: arm64, x86_64");
                p.minimumSystemVersion = pf.str("minimumSystemVersion");
                p.cultures = pf.strings("cultures");
                const std::pair<const char*, std::string*> files[] = {
                    {"welcome", &p.welcome},       {"readme", &p.readme},         {"license", &p.license},
                    {"conclusion", &p.conclusion}, {"preinstall", &p.preinstall}, {"postinstall", &p.postinstall}};
                for (auto& [key, field] : files)
                    if (pf.has(key)) *field = resolve(pf.str(key));
                if (pf.has("background") && pf.get("background").isObject()) {
                    Fields bf(pf.get("background"), pf.at("background"), diags, {"file", "dark", "alignment", "scaling"});
                    p.background = resolve(bf.str("file", {}, true));
                    p.backgroundDark = resolve(bf.str("dark"));
                    p.backgroundAlignment = bf.oneOf("alignment", p.backgroundAlignment,
                                                     {"center", "left", "right", "top", "bottom", "topleft", "topright", "bottomleft", "bottomright"});
                    p.backgroundScaling = bf.oneOf("scaling", p.backgroundScaling, {"none", "proportional", "tofit"});
                } else if (pf.has("background")) {
                    p.background = resolve(pf.str("background"));
                }
                forEachMember(pf, "installLocations", [&](const std::string& id, const ValueView& lv, const std::string& path) {
                    if (!lv.isString()) diags.error("KOMPOU0104", path, "expected a string", "Give the absolute path, e.g. \"/Library/Audio/Plug-Ins/VST3\".");
                    else p.installLocations.emplace_back(id, std::string(lv.getString()));
                });
                forEachMember(pf, "previousFeatures", [&](const std::string& id, const ValueView& fv, const std::string& path) {
                    ir::MacPreviousFeature previous{id, {}, path};
                    bool ok = fv.isArray();
                    for (uint32_t i = 0; ok && i < fv.size(); ++i) {
                        ok = fv[i].isString();
                        if (ok) previous.features.emplace_back(fv[i].getString());
                    }
                    if (ok) p.previousFeatures.push_back(std::move(previous));
                    else diags.error("KOMPOU0104", path, "expected an array of feature ids",
                                     "List the features of this release that it became, e.g. [\"Sounds\"], or [] when it was removed.");
                });
                forEachMember(pf, "packageIdentifiers", [&](const std::string& id, const ValueView& iv, const std::string& path) {
                    if (!iv.isString()) diags.error("KOMPOU0104", path, "expected a string", "Give the identifier of the package, e.g. \"com.example.synth.vst3.pkg\".");
                    else p.packageIdentifiers.emplace_back(id, std::string(iv.getString()));
                });
                if (pf.has("uninstaller")) {
                    auto& u = p.uninstaller;
                    u.where = pf.at("uninstaller");
                    u.given = true;
                    if (pf.get("uninstaller").isBool()) {
                        u.enabled = pf.get("uninstaller").getBool();
                        if (u.enabled)
                            diags.error("KOMPOU0104", u.where, "expected false or an object, got true",
                                        "Leave it out: the uninstaller is written by default. false writes none.");
                    } else {
                        Fields uf(pf.get("uninstaller"), u.where, diags, {"script"});
                        if (uf.has("script")) u.script = resolve(uf.str("script"));
                    }
                }
            }
        }
        if (f.has("dmg")) {
            Fields df(f.get("dmg"), f.at("dmg"), diags, {"volumeName", "background", "window", "iconSize"});
            if (df.ok()) {
                auto& m = pkg.macos.dmg;
                m.where = df.path();
                m.volumeName = df.str("volumeName");
                if (df.has("background")) m.background = resolve(df.str("background"));
                if (df.has("window")) {
                    Fields wf(df.get("window"), df.at("window"), diags, {"width", "height"});
                    if (wf.ok()) {
                        m.windowWidth = points(wf, "width", 100, 10000);
                        m.windowHeight = points(wf, "height", 100, 10000);
                    }
                }
                if (df.has("iconSize")) m.iconSize = points(df, "iconSize", 16, 512);  // what the Finder offers
            }
        }
    }

    void linuxSection(const ValueView& v) {
        Fields f(v, "linux", diags,
                 {"packageName", "version", "epoch", "revision", "maintainer", "summary", "description", "homepage", "links", "configFiles", "modes", "preinstall",
                  "postinstall", "preremove", "postremove", "deb", "rpm"});
        if (!f.ok()) return;
        auto& l = pkg.linuxExtras;
        l.packageName = f.str("packageName");
        l.version = f.str("version");
        l.epoch = f.integer("epoch", 0);
        if (f.has("epoch") && f.get("epoch").isInt()) l.epoch = f.get("epoch").getInt64();  // not cut to an int: linuxpkg::check reports it
        l.revision = f.str("revision");
        l.maintainer = f.str("maintainer");
        l.summary = f.str("summary");
        l.description = f.str("description");
        l.homepage = f.str("homepage");
        forEachMember(f, "links", [&](const std::string& link, const ValueView& lv, const std::string& path) {
            if (!lv.isString())
                diags.error("KOMPOU0104", path, "expected a string", "Give the installed path that the link leads to, e.g. \"/opt/example/bin/example\".");
            else
                l.links.emplace_back(link, std::string(lv.getString()));
        });
        l.configFiles = f.strings("configFiles");
        forEachMember(f, "modes", [&](const std::string& file, const ValueView& mv, const std::string& path) {
            if (!mv.isString()) diags.error("KOMPOU0104", path, "expected a string", "Give the permissions as octal digits in quotes, e.g. \"0600\".");
            else l.modes.emplace_back(file, std::string(mv.getString()));
        });
        const std::pair<const char*, std::string*> scripts[] = {
            {"preinstall", &l.preinstall}, {"postinstall", &l.postinstall}, {"preremove", &l.preremove}, {"postremove", &l.postremove}};
        for (auto& [key, field] : scripts)
            if (f.has(key)) *field = resolve(f.str(key));
        if (f.has("deb")) {
            Fields df(f.get("deb"), f.at("deb"), diags, {"depends", "recommends", "conflicts", "replaces", "section"});
            l.deb.depends = df.strings("depends");
            l.deb.recommends = df.strings("recommends");
            l.deb.conflicts = df.strings("conflicts");
            l.deb.replaces = df.strings("replaces");
            l.deb.section = df.str("section");
        }
        if (f.has("rpm")) {
            Fields rf(f.get("rpm"), f.at("rpm"), diags, {"license", "requires", "recommends", "conflicts", "obsoletes"});
            l.rpm.license = rf.str("license");
            l.rpm.requires_ = rf.strings("requires");
            l.rpm.recommends = rf.strings("recommends");
            l.rpm.conflicts = rf.strings("conflicts");
            l.rpm.obsoletes = rf.strings("obsoletes");
        }
    }

    void media(const ValueView& v) {
        Fields f(v, "media", diags, {"layout", "cabinet", "compression", "maxCabinetSize", "maxCabinetFiles"});
        if (!f.ok()) return;
        auto& m = pkg.media;
        m.layout = f.oneOf("layout", "embedded", {"embedded", "external", "uncompressed"});
        m.cabinet = f.str("cabinet", "product.cab");
        m.compression = f.oneOf("compression", "mszip", {"none", "mszip", "lzx"});
        m.maxCabinetSize = f.integer("maxCabinetSize", 0);
        m.maxCabinetFiles = f.integer("maxCabinetFiles", 65535);
        if (m.layout == "uncompressed")
            for (auto k : {"cabinet", "compression", "maxCabinetSize", "maxCabinetFiles"})
                if (f.has(k)) m.unusedKeys.push_back(k);
    }

    void directory(const std::string& id, const ValueView& v, const std::string& path) {
        Fields f(v, path, diags, {"parent", "name", "shortName"});
        if (!f.ok()) return;
        Directory d;
        d.id = id;
        d.parent = f.str("parent", {}, true);
        d.name = f.str("name", {}, true);
        d.shortName = f.str("shortName");
        d.where = path;
        pkg.directories.push_back(d);
    }

    void feature(const std::string& id, const ValueView& v, const std::string& path) {
        Fields f(v, path, diags,
                 {"title", "description", "level", "parent", "display", "allowAbsent", "allowAdvertise",
                  "configurableDirectory", "conditions"});
        if (!f.ok()) return;
        Feature x;
        x.id = id;
        x.title = f.str("title", id);
        x.description = f.str("description");
        x.level = f.integer("level", 1);
        x.parent = f.str("parent");
        x.display = f.oneOf("display", "collapse", {"expand", "collapse", "hidden"});
        x.allowAbsent = f.boolean("allowAbsent", true);
        x.allowAdvertise = f.boolean("allowAdvertise", false);
        x.configurableDirectory = f.str("configurableDirectory");
        forEachItem(f, "conditions", [&](const ValueView& cv, const std::string& cpath) {
            Fields cf(cv, cpath, diags, {"level", "condition"});
            if (!cf.ok()) return;
            FeatureCondition c;
            c.where = cpath;
            if (!cf.has("level"))
                diags.error("KOMPOU0103", cf.at("level"), "'level' is required",
                            "Add level: 0 (disable the feature) or the install level to use when the condition is true.");
            c.level = cf.integer("level", 0);
            c.condition = cf.str("condition", {}, true);
            x.conditions.push_back(c);
        });
        x.where = path;
        pkg.features.push_back(x);
    }

    void component(const std::string& id, const ValueView& v, const std::string& path) {
        Fields f(v, path, diags,
                 {"directory", "feature", "features", "guid", "condition", "permanent", "neverOverwrite",
                  "sharedDllRefCount", "transitive", "win64", "file", "files", "registry", "removeRegistry", "shortcuts", "removeFiles",
                  "createFolders", "environment", "services", "iniFiles", "extensions", "classes", "typeLibs",
                  "duplicateFiles", "moveFiles", "firewall", "configEdits", "scheduledTasks"});
        if (!f.ok()) return;
        Component c;
        c.id = id;
        c.where = path;
        c.directory = f.str("directory", {}, true);
        c.features = f.strings("feature");
        for (auto& x : f.strings("features")) c.features.push_back(x);
        if (f.present("guid")) {
            auto g = f.get("guid");
            if (g.isVoid() || (g.isBool() && !g.getBool())) c.guid = std::string();
            else c.guid = f.str("guid");
        }
        c.condition = f.str("condition");
        c.permanent = f.boolean("permanent", false);
        c.neverOverwrite = f.boolean("neverOverwrite", false);
        c.sharedDllRefCount = f.boolean("sharedDllRefCount", false);
        c.transitive = f.boolean("transitive", false);
        if (f.has("win64")) c.win64 = f.boolean("win64", true);

        auto addFile = [&](const ValueView& fv, const std::string& fpath) {
            File file;
            file.where = fpath;
            if (fv.isString()) {
                file.source = resolve(std::string(fv.getString()));
            } else {
                Fields ff(fv, fpath, diags,
                          {"source", "id", "name", "shortName", "keyPath", "vital", "readOnly", "hidden", "system", "permissions",
                           "font"});
                if (!ff.ok()) return;
                file.source = resolve(ff.str("source", {}, true));
                file.id = ff.str("id");
                file.name = ff.str("name");
                file.shortName = ff.str("shortName");
                file.keyPath = ff.boolean("keyPath", false);
                file.vital = ff.boolean("vital", true);
                file.readOnly = ff.boolean("readOnly", false);
                file.hidden = ff.boolean("hidden", false);
                file.system = ff.boolean("system", false);
                file.permissions = ff.str("permissions");
                if (ff.has("font")) {
                    auto fv2 = ff.get("font");
                    if (fv2.isBool()) file.font = fv2.getBool();
                    else {
                        Fields tf(fv2, ff.at("font"), diags, {"title"});
                        if (tf.ok()) {
                            file.font = true;
                            file.fontTitle = tf.str("title", {}, true);
                        }
                    }
                }
            }
            c.files.push_back(file);
        };
        if (f.has("file")) addFile(f.get("file"), f.at("file"));
        forEachItem(f, "files", addFile);

        forEachItem(f, "registry", [&](const ValueView& rv, const std::string& rpath) {
            Fields rf(rv, rpath, diags, {"id", "root", "key", "name", "type", "value", "keyPath", "permissions"});
            if (!rf.ok()) return;
            RegistryValue r;
            r.where = rpath;
            r.id = rf.str("id");
            r.root = registryRoot(rf.oneOf("root", "HKMU", {"HKCR", "HKCU", "HKLM", "HKU", "HKMU"}));
            r.key = rf.str("key", {}, true);
            if (rf.has("name")) r.name = rf.str("name");
            r.type = rf.oneOf("type", "string",
                              {"string", "expandString", "multiString", "integer", "binary", "createKey",
                               "createAndRemoveKey", "removeKeyOnUninstall"});
            r.keyPath = rf.boolean("keyPath", false);
            r.permissions = rf.str("permissions");
            bool keyOnly = r.type == "createKey" || r.type == "createAndRemoveKey" || r.type == "removeKeyOnUninstall";
            if (keyOnly) {
                if (rf.has("value") || rf.has("name"))
                    diags.error("KOMPOU0130", rpath, "type '" + r.type + "' acts on the key; it takes no name/value",
                                "Remove `name` and `value`, or use type \"string\"/\"integer\".");
            } else if (!rf.has("value")) {
                diags.error("KOMPOU0131", rpath + ".value", "registry value needs `value`",
                            "Add value: \"...\" (or a number for type \"integer\").");
            } else if (r.type == "multiString") {
                r.multi = rf.strings("value");
            } else if (r.type == "integer") {
                auto x = rf.get("value");
                if (x.isInt()) r.value = std::to_string(x.getInt64());
                else if (x.isString()) r.value = std::string(x.getString());  // e.g. "[PROPERTY]"
                else diags.error("KOMPOU0132", rpath + ".value", "integer registry value must be a number", "e.g. value: 1");
            } else {
                r.value = rf.str("value");
                if (r.type == "binary" && r.value.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
                    diags.error("KOMPOU0133", rpath + ".value", "binary registry value must be hex digits", "e.g. value: \"0A0B0C\"");
            }
            c.registry.push_back(r);
        });

        forEachItem(f, "removeRegistry", [&](const ValueView& rv, const std::string& rpath) {
            Fields rf(rv, rpath, diags, {"id", "root", "key", "name"});
            if (!rf.ok()) return;
            RemoveRegistryEntry r;
            r.where = rpath;
            r.id = rf.str("id");
            r.root = registryRoot(rf.oneOf("root", "HKMU", {"HKCR", "HKCU", "HKLM", "HKU", "HKMU"}));
            r.key = rf.str("key", {}, true);
            if (rf.present("name")) r.name = rf.str("name");
            c.removeRegistry.push_back(r);
        });

        forEachItem(f, "shortcuts", [&](const ValueView& sv, const std::string& spath) {
            Fields sf(sv, spath, diags,
                      {"id", "directory", "name", "shortName", "target", "arguments", "description", "icon", "iconIndex",
                       "workingDirectory", "show"});
            if (!sf.ok()) return;
            Shortcut s;
            s.where = spath;
            s.id = sf.str("id");
            s.directory = sf.str("directory", {}, true);
            s.name = sf.str("name", {}, true);
            s.shortName = sf.str("shortName");
            if (sf.has("target")) {
                auto t = sf.get("target");
                if (t.isString()) s.target = std::string(t.getString());
                else {
                    Fields tf(t, spath + ".target", diags, {"file"});
                    if (tf.ok()) s.targetFile = tf.str("file", {}, true);
                }
            }
            s.arguments = sf.str("arguments");
            s.description = sf.str("description");
            s.icon = sf.str("icon");
            s.iconIndex = sf.integer("iconIndex", 0);
            s.workingDirectory = sf.str("workingDirectory");
            s.show = sf.oneOf("show", "normal", {"normal", "maximized", "minimized"});
            c.shortcuts.push_back(s);
        });

        forEachItem(f, "removeFiles", [&](const ValueView& rv, const std::string& rpath) {
            Fields rf(rv, rpath, diags, {"id", "directory", "name", "on"});
            if (!rf.ok()) return;
            RemoveFile r;
            r.where = rpath;
            r.id = rf.str("id");
            r.directory = rf.str("directory", {}, true);
            r.name = rf.str("name");
            r.on = rf.oneOf("on", "uninstall", {"install", "uninstall", "both"});
            c.removeFiles.push_back(r);
        });
        if (f.has("createFolders") && f.get("createFolders").isString())  // a single directory id
            c.createFolders.push_back({std::string(f.get("createFolders").getString()), {}, f.at("createFolders")});
        else forEachItem(f, "createFolders", [&](const ValueView& dv, const std::string& dpath) {
            CreateFolderEntry e;
            e.where = dpath;
            if (dv.isString()) {
                e.directory = std::string(dv.getString());
            } else {
                Fields df(dv, dpath, diags, {"directory", "permissions"});
                if (!df.ok()) return;
                e.directory = df.str("directory", {}, true);
                e.permissions = df.str("permissions");
            }
            c.createFolders.push_back(e);
        });
        forEachItem(f, "environment", [&](const ValueView& ev, const std::string& epath) {
            Fields ef(ev, epath, diags, {"id", "name", "value", "part", "system", "removeOnUninstall"});
            if (!ef.ok()) return;
            EnvironmentVariable e;
            e.where = epath;
            e.id = ef.str("id");
            e.name = ef.str("name", {}, true);
            e.value = ef.str("value", {}, true);
            e.part = ef.oneOf("part", "all", {"all", "first", "last"});
            e.system = ef.boolean("system", pkg.product.scope == InstallScope::PerMachine);
            e.removeOnUninstall = ef.boolean("removeOnUninstall", true);
            c.environment.push_back(e);
        });

        // ServiceInstall / ServiceControl
        forEachItem(f, "services", [&](const ValueView& sv, const std::string& spath) {
            Fields sf(sv, spath, diags,
                      {"id", "name", "displayName", "description", "type", "start", "errorControl", "vital",
                       "interactive", "account", "password", "arguments", "dependencies", "startOn", "stopOn",
                       "removeOn", "wait", "permissions"});
            if (!sf.ok()) return;
            Service s;
            s.where = spath;
            s.id = sf.str("id");
            s.name = sf.str("name", {}, true);
            s.displayName = sf.str("displayName", s.name);
            s.description = sf.str("description");
            s.type = sf.oneOf("type", "ownProcess", {"ownProcess", "shareProcess"});
            s.start = sf.oneOf("start", "auto", {"auto", "demand", "disabled", "delayedAuto"});
            s.errorControl = sf.oneOf("errorControl", "normal", {"ignore", "normal", "critical"});
            s.vital = sf.boolean("vital", false);
            s.interactive = sf.boolean("interactive", false);
            s.account = sf.str("account");
            s.password = sf.str("password");
            s.arguments = sf.str("arguments");
            s.dependencies = sf.strings("dependencies");
            if (sf.has("startOn")) s.startOn = sf.oneOf("startOn", "install", {"none", "install", "uninstall", "both"});
            s.stopOn = sf.oneOf("stopOn", "both", {"none", "install", "uninstall", "both"});
            s.removeOn = sf.oneOf("removeOn", "uninstall", {"none", "install", "uninstall", "both"});
            s.wait = sf.boolean("wait", true);
            s.permissions = sf.str("permissions");
            c.services.push_back(s);
        });

        // IniFile
        forEachItem(f, "iniFiles", [&](const ValueView& iv, const std::string& ipath) {
            Fields inf(iv, ipath, diags, {"id", "file", "directory", "section", "key", "value", "action"});
            if (!inf.ok()) return;
            IniEntry e;
            e.where = ipath;
            e.id = inf.str("id");
            e.file = inf.str("file", {}, true);
            e.directory = inf.str("directory", c.directory);
            e.section = inf.str("section", {}, true);
            e.key = inf.str("key", {}, true);
            e.value = inf.str("value", {}, true);
            e.action = inf.oneOf("action", "set", {"set", "create", "addTag"});
            c.iniFiles.push_back(e);
        });

        // Extension / ProgId / Verb / MIME
        forEachItem(f, "extensions", [&](const ValueView& ev, const std::string& epath) {
            Fields xf(ev, epath, diags, {"extension", "progId", "description", "icon", "iconIndex", "contentType", "verbs"});
            if (!xf.ok()) return;
            FileExtension x;
            x.where = epath;
            x.extension = xf.str("extension", {}, true);
            if (startsWith(x.extension, ".")) x.extension.erase(0, 1);
            x.progId = xf.str("progId");
            x.description = xf.str("description");
            x.icon = xf.str("icon");
            x.iconIndex = xf.integer("iconIndex", 0);
            x.contentType = xf.str("contentType");
            forEachItem(xf, "verbs", [&](const ValueView& vv, const std::string& vpath) {
                Fields vf(vv, vpath, diags, {"verb", "command", "argument"});
                if (!vf.ok()) return;
                Verb v;
                v.where = vpath;
                v.verb = vf.str("verb", {}, true);
                v.command = vf.str("command");
                v.argument = vf.str("argument", "\"%1\"");
                x.verbs.push_back(v);
            });
            c.extensions.push_back(x);
        });

        // Class / ProgId
        forEachItem(f, "classes", [&](const ValueView& cv, const std::string& cpath) {
            Fields cf(cv, cpath, diags,
                      {"clsid", "context", "description", "progId", "versionIndependentProgId", "threadingModel",
                       "argument", "icon", "iconIndex"});
            if (!cf.ok()) return;
            ComClass k;
            k.where = cpath;
            auto clsid = cf.str("clsid", {}, true);
            if (auto g = normalizeGuid(clsid)) k.clsid = *g;
            else if (!clsid.empty())
                diags.error("KOMPOU0160", cpath + ".clsid", "'" + clsid + "' is not a GUID",
                            "Use the CLSID your COM server registers, e.g. \"{6F1D5A0E-1D2C-4B3A-9F8E-7D6C5B4A3F21}\".");
            k.context = cf.oneOf("context", "inprocServer32", {"inprocServer32", "localServer32"});
            k.description = cf.str("description");
            k.progId = cf.str("progId");
            k.versionIndependentProgId = cf.str("versionIndependentProgId");
            if (cf.has("threadingModel"))
                k.threadingModel = cf.oneOf("threadingModel", "apartment", {"apartment", "free", "both", "neutral"});
            k.argument = cf.str("argument");
            k.icon = cf.str("icon");
            k.iconIndex = cf.integer("iconIndex", 0);
            c.classes.push_back(k);
        });

        // DuplicateFile
        forEachItem(f, "duplicateFiles", [&](const ValueView& dv, const std::string& dpath) {
            Fields df(dv, dpath, diags, {"id", "file", "directory", "name", "shortName"});
            if (!df.ok()) return;
            DuplicateFileEntry d;
            d.where = dpath;
            d.id = df.str("id");
            d.file = df.str("file", {}, true);
            d.directory = df.str("directory");
            d.name = df.str("name");
            d.shortName = df.str("shortName");
            c.duplicateFiles.push_back(d);
        });

        // MoveFile
        forEachItem(f, "moveFiles", [&](const ValueView& mv, const std::string& mpath) {
            Fields mf(mv, mpath, diags, {"id", "sourceFolder", "sourceName", "destFolder", "destName", "move"});
            if (!mf.ok()) return;
            MoveFileEntry m;
            m.where = mpath;
            m.id = mf.str("id");
            m.sourceFolder = mf.str("sourceFolder", {}, true);
            m.sourceName = mf.str("sourceName");
            m.destFolder = mf.str("destFolder", {}, true);
            m.destName = mf.str("destName");
            m.move = mf.boolean("move", false);
            c.moveFiles.push_back(m);
        });

        // TypeLib
        forEachItem(f, "typeLibs", [&](const ValueView& tv, const std::string& tpath) {
            Fields tf(tv, tpath, diags, {"libId", "version", "language", "description", "helpDirectory"});
            if (!tf.ok()) return;
            TypeLib t;
            t.where = tpath;
            auto id = tf.str("libId", {}, true);
            if (auto g = normalizeGuid(id)) t.libId = *g;
            else if (!id.empty())
                diags.error("KOMPOU0161", tpath + ".libId", "'" + id + "' is not a GUID",
                            "Use the uuid of the `library` statement in the .idl, e.g. \"{58525714-16CE-4CB2-862B-243D75498D1E}\".");
            auto ver = tf.str("version", "1.0");
            auto dot = ver.find('.');
            bool ok = dot != std::string::npos && dot > 0 && dot + 1 < ver.size() &&
                      ver.find_first_not_of("0123456789.") == std::string::npos && ver.find('.', dot + 1) == std::string::npos;
            if (ok) {
                t.major = std::atoi(ver.substr(0, dot).c_str());
                t.minor = std::atoi(ver.substr(dot + 1).c_str());
                ok = ver.size() < 12 && t.major <= 65535 && t.minor <= 255;
            }
            if (!ok)
                diags.error("KOMPOU0162", tpath + ".version", "type library version '" + ver + "' is invalid",
                            "Use \"major.minor\" as in the .idl's version(...) attribute: major 0-65535, minor 0-255.");
            t.language = tf.integer("language", 0);
            t.description = tf.str("description");
            t.helpDirectory = tf.str("helpDirectory");
            c.typeLibs.push_back(t);
        });
        nativeEntries(f, c.id);
        pkg.components.push_back(std::move(c));
    }

    // ------------------------------------------------------------ native actions of the CA host
    /// Builds the JSON settings of a native entry. `formatted` lists the string settings that are
    /// resolved at install time (MsiFormatRecord) when they contain a [reference].
    struct NativeBuilder {
        NativeEntry e;
        choc::value::Value spec = choc::value::createObject("");
        std::vector<std::string> formattable;

        void str(const std::string& key, const std::string& value, bool formatted = false) {
            spec.addMember(key, value);
            if (formatted) e.fields.emplace_back(key, value);
        }
        template <typename T>
        void val(const std::string& key, T value) { spec.addMember(key, value); }
        void done(std::vector<NativeEntry>& out) {
            for (auto& [k, v] : e.fields) e.formatted.push_back(k);
            e.spec = choc::json::toString(spec);
            out.push_back(std::move(e));
        }
    };

    static bool endsWithJson(std::string file) {
        while (!file.empty() && (file.back() == ']' || file.back() == ' ')) file.pop_back();
        return file.size() >= 5 && toLowerAscii(file.substr(file.size() - 5)) == ".json";
    }

    void nativeEntries(Fields& f, const std::string& component) {
        std::map<std::string, int> n;  // per kind: App_Firewall1, App_Task1, ...
        auto start = [&](const char* kind, const char* prefix, Fields& ef, const std::string& epath) {
            NativeBuilder b;
            b.e.kind = kind;
            b.e.component = component;
            b.e.where = epath;
            b.e.id = ef.str("id", component + "_" + prefix + std::to_string(++n[prefix]));
            return b;
        };
        forEachItem(f, "firewall", [&](const ValueView& v, const std::string& epath) {
            Fields ef(v, epath, diags,
                      {"id", "name", "description", "program", "port", "protocol", "direction", "action", "profiles",
                       "remoteAddresses", "group"});
            if (!ef.ok()) return;
            auto b = start("firewall", "Firewall", ef, epath);
            b.str("name", ef.str("name", {}, true), true);
            b.str("description", ef.str("description"), true);
            b.str("program", ef.str("program"), true);
            std::string port;
            if (ef.has("port")) {
                auto pv = ef.get("port");
                if (pv.isInt()) port = std::to_string(pv.getInt64());
                else port = ef.str("port");
            }
            b.str("port", port, true);
            b.str("protocol", ef.oneOf("protocol", port.empty() ? "any" : "tcp", {"tcp", "udp", "any"}));
            b.str("direction", ef.oneOf("direction", "in", {"in", "out"}));
            b.str("action", ef.oneOf("action", "allow", {"allow", "block"}));
            int profiles = 0x7FFFFFFF;  // NET_FW_PROFILE2_ALL
            if (ef.has("profiles")) {
                auto pv = ef.get("profiles");
                if (pv.isString() && std::string(pv.getString()) == "all") {
                } else if (pv.isArray()) {
                    profiles = 0;
                    for (auto& x : ef.strings("profiles")) {
                        if (x == "domain") profiles |= 1;
                        else if (x == "private") profiles |= 2;
                        else if (x == "public") profiles |= 4;
                        else diags.error("KOMPOU0105", ef.at("profiles"), "invalid profile '" + x + "'", "Use domain, private or public.");
                    }
                } else {
                    diags.error("KOMPOU0104", ef.at("profiles"), "expected \"all\" or an array of profiles",
                                "e.g. profiles: [\"domain\", \"private\"]");
                }
            }
            b.val("profiles", profiles);
            b.str("remoteAddresses", ef.str("remoteAddresses"), true);
            b.str("group", ef.str("group"));
            b.done(pkg.native);
        });
        forEachItem(f, "configEdits", [&](const ValueView& v, const std::string& epath) {
            Fields ef(v, epath, diags, {"id", "file", "format", "path", "action", "value", "type", "namespaces", "onUninstall"});
            if (!ef.ok()) return;
            auto b = start("configEdit", "Edit", ef, epath);
            std::string file = ef.str("file", {}, true);
            b.str("file", file, true);
            // A file given as a [reference] only: its name is known at install time ("auto").
            std::string format = endsWithJson(file) ? "json" : !file.empty() && file.back() == ']' ? "auto" : "xml";
            b.str("format", ef.has("format") ? ef.oneOf("format", "xml", {"xml", "json"}) : format);
            b.str("path", ef.str("path", {}, true));
            std::string action = ef.oneOf("action", "set", {"set", "remove"});
            b.str("action", action);
            std::string value, type = "string";
            if (ef.has("value")) {
                auto vv = ef.get("value");
                if (vv.isBool()) value = vv.getBool() ? "true" : "false", type = "boolean";
                else if (vv.isInt()) value = std::to_string(vv.getInt64()), type = "number";
                else if (vv.isFloat()) value = choc::json::doubleToString(vv.getFloat64()), type = "number";
                else value = ef.str("value");
            } else if (action == "set") {
                diags.error("KOMPOU0103", ef.at("value"), "'value' is required to set a value", "Add value: \"...\", or use action: \"remove\".");
            }
            b.str("value", value, true);
            b.str("type", ef.oneOf("type", type, {"string", "number", "boolean", "json"}));
            auto ns = choc::value::createObject("");
            if (ef.has("namespaces")) {
                auto nv = ef.get("namespaces");
                if (!nv.isObject()) diags.error("KOMPOU0104", ef.at("namespaces"), "expected an object prefix -> URI", "e.g. { x: \"urn:x\" }");
                else
                    for (uint32_t i = 0; i < nv.size(); ++i) {
                        auto m = nv.getObjectMemberAt(i);
                        if (m.value.isString()) ns.addMember(m.name, std::string(m.value.getString()));
                        else diags.error("KOMPOU0104", ef.at("namespaces") + "." + m.name, "expected a namespace URI", "Use a string.");
                    }
            }
            b.val("namespaces", ns);
            b.str("onUninstall", ef.oneOf("onUninstall", "restore", {"restore", "keep"}));
            b.done(pkg.native);
        });
        forEachItem(f, "scheduledTasks", [&](const ValueView& v, const std::string& epath) {
            Fields ef(v, epath, diags,
                      {"id", "name", "folder", "description", "program", "arguments", "workingDirectory", "runAs", "highest",
                       "triggers", "enabled", "hidden", "startWhenAvailable", "runOnBattery", "timeLimit"});
            if (!ef.ok()) return;
            auto b = start("scheduledTask", "Task", ef, epath);
            b.str("name", ef.str("name", {}, true), true);
            b.str("folder", ef.str("folder"), true);
            b.str("description", ef.str("description"), true);
            b.str("program", ef.str("program", {}, true), true);
            b.str("arguments", ef.str("arguments"), true);
            b.str("workingDirectory", ef.str("workingDirectory"), true);
            std::string runAs = ef.oneOf("runAs", pkg.product.scope == InstallScope::PerUser ? "installingUser" : "system",
                                         {"system", "localService", "networkService", "users", "installingUser"});
            b.str("runAs", runAs);
            // The account of the installing user (the deferred action may run as LocalSystem).
            b.str("user", runAs == "installingUser" ? "[LogonUser]" : "", runAs == "installingUser");
            b.val("highest", ef.boolean("highest", false));
            auto triggers = choc::value::createEmptyArray();
            if (!ef.has("triggers")) diags.error("KOMPOU0103", ef.at("triggers"), "'triggers' is required", "e.g. triggers: [{ daily: { at: \"03:00\" } }]");
            forEachItem(ef, "triggers", [&](const ValueView& tv, const std::string& tpath) {
                Fields tf(tv, tpath, diags, {"daily", "weekly", "logon", "boot"});
                if (!tf.ok()) return;
                int kinds = int(tf.has("daily")) + int(tf.has("weekly")) + int(tf.has("logon")) + int(tf.has("boot"));
                if (kinds != 1) {
                    diags.error("KOMPOU0141", tpath, "a trigger needs exactly one of daily, weekly, logon or boot",
                                "e.g. { daily: { at: \"03:00\" } } or { logon: true }");
                    return;
                }
                auto t = choc::value::createObject("");
                const char* kind = tf.has("daily") ? "daily" : tf.has("weekly") ? "weekly" : tf.has("logon") ? "logon" : "boot";
                t.addMember("type", std::string(kind));
                auto kv = tf.get(kind);
                if (kv.isBool()) {
                    if (std::string(kind) == "daily" || std::string(kind) == "weekly" || !kv.getBool())
                        diags.error("KOMPOU0104", tf.at(kind), "expected an object", "e.g. " + std::string(kind) + ": { at: \"03:00\" }");
                    t.addMember("delay", std::string());
                } else {
                    Fields kf(kv, tf.at(kind), diags,
                              std::string(kind) == "daily"    ? std::initializer_list<const char*>{"at", "every", "repeat"}
                              : std::string(kind) == "weekly" ? std::initializer_list<const char*>{"at", "days", "repeat"}
                                                              : std::initializer_list<const char*>{"delay"});
                    if (!kf.ok()) return;
                    if (std::string(kind) == "daily" || std::string(kind) == "weekly") {
                        t.addMember("at", kf.str("at", {}, true));
                        t.addMember("repeat", kf.str("repeat"));
                        if (std::string(kind) == "daily") t.addMember("every", kf.integer("every", 1));
                        else {
                            auto days = choc::value::createEmptyArray();
                            for (auto& d : kf.strings("days")) days.addArrayElement(d);
                            if (!kf.has("days")) diags.error("KOMPOU0103", kf.at("days"), "'days' is required", "e.g. days: [\"monday\"]");
                            t.addMember("days", days);
                        }
                    } else {
                        t.addMember("delay", kf.str("delay"));
                    }
                }
                triggers.addArrayElement(t);
            });
            b.val("triggers", triggers);
            b.val("enabled", ef.boolean("enabled", true));
            b.val("hidden", ef.boolean("hidden", false));
            b.val("startWhenAvailable", ef.boolean("startWhenAvailable", true));
            b.val("runOnBattery", ef.boolean("runOnBattery", true));
            b.str("timeLimit", ef.str("timeLimit", "PT72H"));
            b.done(pkg.native);
        });
    }

    void closeApplication(const std::string& id, const ValueView& v, const std::string& path) {
        Fields f(v, path, diags, {"target", "condition", "terminate", "timeout"});
        if (!f.ok()) return;
        NativeBuilder b;
        b.e.kind = "closeApplication";
        b.e.id = id;
        b.e.where = path;
        b.str("target", f.str("target", {}, true), true);
        b.str("condition", f.str("condition"));
        b.val("terminate", f.boolean("terminate", false));
        b.val("timeout", f.integer("timeout", 10));
        b.done(pkg.native);
    }

    // AppSearch / RegLocator / DrLocator / Signature
    void search(const std::string& prop, const ValueView& v, const std::string& path) {
        Fields f(v, path, diags, {"registry", "directory", "file"});
        if (!f.ok()) return;
        int kinds = f.has("registry") + f.has("directory") + f.has("file");
        if (kinds != 1) {
            diags.error("KOMPOU0170", path, "a search needs exactly one of `registry`, `directory` or `file`",
                        "e.g. " + prop + ": { registry: { root: \"HKLM\", key: \"Software\\\\Vendor\\\\App\", name: \"InstallDir\" } }");
            return;
        }
        Search s;
        s.property = prop;
        s.where = path;
        if (f.has("registry")) {
            Fields rf(f.get("registry"), f.at("registry"), diags, {"root", "key", "name", "as", "win64"});
            if (!rf.ok()) return;
            s.kind = "registry";
            s.root = rf.oneOf("root", "HKLM", {"HKCR", "HKCU", "HKLM", "HKU"});
            s.key = rf.str("key", {}, true);
            if (rf.has("name")) s.name = rf.str("name");
            s.as = rf.oneOf("as", "raw", {"raw", "directory"});
            if (rf.has("win64")) s.win64 = rf.boolean("win64", true);
        } else if (f.has("directory")) {
            Fields df(f.get("directory"), f.at("directory"), diags, {"path", "depth"});
            if (!df.ok()) return;
            s.kind = "directory";
            s.path = df.str("path", {}, true);
            s.depth = df.integer("depth", 0);
        } else {
            Fields ff(f.get("file"), f.at("file"), diags, {"name", "path", "depth", "minVersion", "maxVersion"});
            if (!ff.ok()) return;
            s.kind = "file";
            s.fileName = ff.str("name", {}, true);
            s.path = ff.str("path", {}, true);
            s.depth = ff.integer("depth", 0);
            s.minVersion = ff.str("minVersion");
            s.maxVersion = ff.str("maxVersion");
        }
        pkg.searches.push_back(s);
    }

    SequenceRef seqRef(Fields& f) {
        SequenceRef r;
        r.after = f.str("after");
        r.before = f.str("before");
        if (f.has("sequence")) r.sequence = f.integer("sequence", 0);
        r.condition = f.str("condition");
        int n = !r.after.empty() + !r.before.empty() + r.sequence.has_value();
        if (n != 1)
            diags.error("KOMPOU0140", f.path(), "give exactly one of `after`, `before` or `sequence`",
                        "e.g. { after: \"InstallFiles\" }");
        return r;
    }

    void customAction(const std::string& id, const ValueView& v, const std::string& path) {
        Fields f(v, path, diags, {"script", "execute", "impersonate", "ignoreResult", "data", "hideData", "sequence", "code"});
        if (!f.ok()) return;
        ScriptCustomAction ca;
        ca.id = id;
        ca.where = path;
        if (f.has("code")) ca.bundledCode = f.str("code");  // already bundled by the front end
        else ca.scriptPath = resolve(f.str("script", {}, true));
        if (f.has("script") && f.has("code")) ca.scriptPath = resolve(f.str("script"));
        ca.execute = f.oneOf("execute", "immediate", {"immediate", "deferred", "rollback", "commit"});
        ca.impersonate = f.boolean("impersonate", true);
        ca.ignoreResult = f.boolean("ignoreResult", false);
        ca.data = f.str("data");
        ca.hideData = f.boolean("hideData", false);
        if (f.has("sequence")) {
            auto s = f.get("sequence");
            auto one = [&](const ValueView& sv, const std::string& spath) {
                Fields sf(sv, spath, diags, {"table", "after", "before", "sequence", "condition"});
                if (!sf.ok()) return;
                auto r = seqRef(sf);
                r.table = sf.oneOf("table", "InstallExecuteSequence",
                                   {"InstallExecuteSequence", "InstallUISequence", "AdminExecuteSequence",
                                    "AdminUISequence", "AdvtExecuteSequence"});
                ca.sequences.push_back(r);
            };
            if (s.isArray())
                for (uint32_t i = 0; i < s.size(); ++i) one(s[i], f.at("sequence") + "[" + std::to_string(i) + "]");
            else
                one(s, f.at("sequence"));
        }
        pkg.customActions.push_back(ca);
    }

    void rawTable(const std::string& name, const ValueView& v, const std::string& path) {
        RawTable t;
        t.name = name;
        t.where = path;
        ValueView rows = v;
        if (v.isObject()) {
            Fields f(v, path, diags, {"columns", "rows"});
            if (!f.ok()) return;
            if (f.has("columns")) {
                auto cols = f.get("columns");
                if (!cols.isObject()) {
                    diags.error("KOMPOU0150", f.at("columns"), "columns must be an object",
                                "e.g. columns: { Id: \"s72*\", Value: \"S255\" }");
                    return;
                }
                for (uint32_t i = 0; i < cols.size(); ++i) {
                    auto m = cols.getObjectMemberAt(i);
                    RawColumnDecl c;
                    c.name = m.name;
                    c.type = m.value.isString() ? std::string(m.value.getString()) : "";
                    if (endsWith(c.type, "*")) {
                        c.primaryKey = true;
                        c.type.pop_back();
                    }
                    t.columns.push_back(c);
                }
            }
            if (!f.has("rows")) {
                pkg.msi.tables.push_back(t);
                return;
            }
            rows = f.get("rows");
        }
        if (!rows.isArray()) {
            diags.error("KOMPOU0151", path, "expected an array of rows", "e.g. tables: { Property: [{ Property: \"X\", Value: \"1\" }] }");
            return;
        }
        for (uint32_t i = 0; i < rows.size(); ++i) {
            auto r = rows[i];
            auto rpath = path + "[" + std::to_string(i) + "]";
            if (!r.isObject()) {
                diags.error("KOMPOU0152", rpath, "a row must be an object of column: value", "e.g. { Property: \"X\", Value: \"1\" }");
                continue;
            }
            std::vector<std::pair<std::string, RawCell>> row;
            for (uint32_t c = 0; c < r.size(); ++c) {
                auto m = r.getObjectMemberAt(c);
                RawCell cell;
                auto val = m.value;
                if (val.isVoid()) cell = std::monostate{};
                else if (val.isString()) cell = std::string(val.getString());
                else if (val.isInt()) cell = (long long)val.getInt64();
                else if (val.isFloat() && val.getFloat64() == double((long long)val.getFloat64())) cell = (long long)val.getFloat64();
                else if (val.isBool()) cell = (long long)(val.getBool() ? 1 : 0);
                else if (val.isObject() && val.hasObjectMember("file") && val["file"].isString())
                    cell = RawFileRef{resolve(std::string(val["file"].getString()))};
                else {
                    diags.error("KOMPOU0153", rpath + "." + std::string(m.name), "unsupported cell value",
                                "Use a string, an integer, null, or { file: \"path\" } for binary columns.");
                    continue;
                }
                row.emplace_back(std::string(m.name), std::move(cell));
            }
            t.rows.push_back(std::move(row));
        }
        pkg.msi.tables.push_back(t);
    }
};

} // namespace

bool packageFromJson(const std::string& definitionJson, const std::string& baseDir, Package& out, Diagnostics& diags) {
    json::Value root;
    try {
        root = json::parse(definitionJson);
    } catch (const choc::json::ParseError& e) {
        diags.error("KOMPOU0100", "definition", std::string("invalid JSON: ") + e.what(),
                    "The definition must evaluate to a plain object (defineProduct({...})).");
        return false;
    } catch (const std::exception& e) {  // a key that appears twice in one object
        diags.error("KOMPOU0100", "definition", std::string("invalid JSON: ") + e.what(),
                    "Each key may appear only once in an object; ids (directories, components, ...) must be unique.");
        return false;
    }
    out.baseDir = baseDir;
    Parser p(baseDir, out, diags);
    p.parse(root);
    return !diags.hasErrors();
}

} // namespace kompou::ir
