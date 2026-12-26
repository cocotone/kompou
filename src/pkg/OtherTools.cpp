#include "pkg/OtherTools.h"

#include "core/Text.h"
#include "core/Xml.h"
#include "ir/Localization.h"
#include "pkg/Check.h"
#include "pkg/Identifiers.h"
#include "pkg/LanguagesReader.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <stdexcept>

namespace kompou::pkg {

namespace {

/// "a, b, c and 4 more".
std::string listed(const std::vector<std::string>& names, size_t most = 5) {
    std::string out;
    for (size_t i = 0; i < std::min(names.size(), most); ++i) out += (i ? ", " : "") + names[i];
    return names.size() > most ? out + " and " + std::to_string(names.size() - most) + " more" : out;
}

/// "My%20App.pkg" -> "My App.pkg", as productbuild writes the names of packages.
std::string percentDecoded(const std::string& s) {
    auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && digit(s[i + 1]) >= 0 && digit(s[i + 2]) >= 0) {
            out += char(digit(s[i + 1]) * 16 + digit(s[i + 2]));
            i += 2;
        } else {
            out += s[i];
        }
    }
    return out;
}

/// The part of `version` that macOS compares as numbers: "1.2.3-beta" -> "1.2.3"; "0" when it starts with none.
std::string dottedNumbers(const std::string& version) {
    std::string out, number;
    size_t parts = 0;
    for (size_t i = 0; i <= version.size() && parts < 4; ++i) {
        const char c = i < version.size() ? version[i] : '\0';
        if (c >= '0' && c <= '9') {
            number += c;
            continue;
        }
        if (number.empty()) break;
        out += (parts++ ? "." : "") + number;
        number.clear();
        if (c != '.') break;
    }
    return out.empty() ? "0" : out;
}

/// Whether the version `a`, of dottedNumbers(), is lower than `b`.
bool isLower(const std::string& a, const std::string& b) {
    const auto x = split(a, '.'), y = split(b, '.');
    for (size_t i = 0; i < std::max(x.size(), y.size()); ++i) {
        auto part = [&](const std::vector<std::string>& v) {
            const std::string s = i < v.size() ? v[i] : "0";
            const auto first = s.find_first_not_of('0');
            return first == std::string::npos ? std::string() : s.substr(first);
        };
        const auto p = part(x), q = part(y);
        if (p != q) return p.size() != q.size() ? p.size() < q.size() : p < q;
    }
    return false;
}

/// `text` as an identifier that macos.pkg.identifier takes: "com.example.my_app" -> "com.example.my-app".
std::string reverseDns(const std::string& text) {
    std::string out;
    for (auto& part : split(text, '.')) {
        std::string p;
        for (char c : part) {
            const bool ok = (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '-';
            p += ok ? c : '-';
        }
        if (!p.empty()) out += (out.empty() ? "" : ".") + p;
    }
    if (out.empty()) out = "package";
    return isReverseDnsIdentifier(out) ? out : "com.example." + out;
}

/// The culture of the folder `name`.lproj, or "".
std::string cultureOf(const std::string& name) {
    // The names of the first versions of Mac OS X, which are still read.
    static const std::map<std::string, std::string> kOld = {
        {"English", "en"}, {"Japanese", "ja"}, {"French", "fr"}, {"German", "de"}, {"Italian", "it"}, {"Spanish", "es"},
        {"Dutch", "nl"}, {"Danish", "da"}, {"Swedish", "sv"}, {"Finnish", "fi"}, {"Norwegian", "nb"}, {"Polish", "pl"},
        {"Portuguese", "pt"}, {"Russian", "ru"}, {"Korean", "ko"}, {"no", "nb"}};
    auto old = kOld.find(name);
    const std::string language = old == kOld.end() ? replaceAll(name, "_", "-") : old->second;
    try {
        return culturesOf({language}).at(0);
    } catch (const std::runtime_error&) {
        ir::Culture c;
        return ir::cultureFromName(language, c) && c.name.find('_') == std::string::npos ? c.name : std::string();
    }
}

void appendUtf8(std::string& out, uint32_t c) {
    if (c > 0x10FFFF || (c >= 0xD800 && c < 0xE000)) c = 0xFFFD;
    if (c < 0x80) out += char(c);
    else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
    else if (c < 0x10000) out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
    else out += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 0x3F)), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
}

/// The text of a file in UTF-8 or UTF-16, in UTF-8.
std::string decoded(const std::string& bytes) {
    if (startsWith(bytes, "\xEF\xBB\xBF")) return bytes.substr(3);
    if (bytes.size() < 2) return bytes;
    const auto a = uint8_t(bytes[0]), b = uint8_t(bytes[1]);
    const bool little = (a == 0xFF && b == 0xFE) || (a != 0 && b == 0), big = (a == 0xFE && b == 0xFF) || (a == 0 && b != 0);
    if (!little && !big) return bytes;
    std::string out;
    auto unit = [&](size_t i) { return uint32_t(uint8_t(bytes[i + (little ? 1 : 0)])) << 8 | uint8_t(bytes[i + (little ? 0 : 1)]); };
    for (size_t i = 0; i + 1 < bytes.size(); i += 2) {
        uint32_t c = unit(i);
        if (i == 0 && c == 0xFEFF) continue;
        if (c >= 0xD800 && c < 0xDC00 && i + 3 < bytes.size() && unit(i + 2) >= 0xDC00 && unit(i + 2) < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (unit(i + 2) - 0xDC00);
            i += 2;
        }
        appendUtf8(out, c);
    }
    return out;
}

class Reader {
public:
    Reader(const PackageArchive& p, const std::string& fileName) : in_(p), fileName_(fileName) {}

    OtherPackage read() {
        for (auto& c : in_.components) infos_.push_back(xml::parse(c.packageInfo));
        if (in_.productArchive) distribution_ = xml::parse(in_.distribution);
        // Before the groups: `kompou diff` compares the packages by these names.
        for (auto& c : in_.components) idOf_[&c] = uniqueId(in_.productArchive ? stem(c.name) : "Main");
        languages();
        if (in_.productArchive) choices();
        else onlyPackage();
        product();
        packages();
        checks();
        return std::move(out_);
    }

private:
    /// A choice of the Distribution.
    struct Choice {
        std::string id, title, description;
        bool visible = true, enabled = true, selected = true;
        std::vector<std::string> packages;  // pkg-ref ids
        std::vector<const Choice*> children;
    };

    void note(const std::string& n) { out_.notes.push_back(n); }

    size_t indexOf(const ComponentFolder* c) const { return size_t(c - in_.components.data()); }
    std::string shownName(const ComponentFolder* c) const { return c->name.empty() ? "the package" : c->name; }

    /// Whether every attribute of these is "true", or is not there. One in JavaScript counts as "true".
    bool flag(const xml::Node& e, std::initializer_list<const char*> names) {
        bool value = true;
        for (auto* name : names) {
            auto* a = e.attribute(name);
            if (!a) continue;
            const auto text = toLowerAscii(xml::trimmed(*a));
            if (text == "false") value = false;
            else if (text != "true") inScript_ = true;
        }
        return value;
    }

    /// An id for a feature, made from `name`, that no other one has. The installer does not tell "." from "_" (pkg/Check.cpp).
    std::string uniqueId(const std::string& name) {
        std::string base = toMsiIdentifier(name);
        if (base.size() > 60) base.resize(60);
        for (size_t& n = lastNumber_[toLowerAscii(base)];;) {
            const std::string id = ++n == 1 ? base : base + "_" + std::to_string(n);
            if (ids_.insert(replaceAll(toLowerAscii(id), ".", "_")).second) return id;
        }
    }

    static std::string stem(const std::string& folder) { return endsWith(folder, ".pkg") ? folder.substr(0, folder.size() - 4) : folder; }

    void languages() {
        const std::string ending = ".lproj";
        std::vector<std::string> used{"Localizable.strings"};
        for (auto* element : {"welcome", "readme", "license", "conclusion", "background", "background-darkAqua"})
            if (auto* e = distribution_.child(element)) used.push_back(e->attributeOr("file"));
        auto isUsed = [&](const std::string& file) {
            return std::any_of(used.begin(), used.end(), [&](auto& u) { return !u.empty() && (file == u || startsWith(file, u + "/")); });
        };
        std::map<std::string, std::string> folders;  // by the culture
        std::set<std::string> seen;
        for (auto& [path, data] : in_.resources) {
            const auto slash = path.find('/');
            if (slash == std::string::npos || !endsWith(path.substr(0, slash), ending)) continue;
            const std::string name = path.substr(0, slash - ending.size());
            if (!isUsed(path.substr(slash + 1)) || !seen.insert(name).second) continue;
            if (seen.size() > 1000) throw std::runtime_error("the package has too many languages");
            const std::string culture = cultureOf(name);
            if (culture.empty()) {
                note("left out: the language " + name + ", for which no culture is known");
            } else if (auto [it, first] = folders.emplace(culture, name); !first) {
                note("left out: the language " + name + ", which is " + culture + " as " + it->second + " is");
            } else {
                Language l{name, culture, {}};
                for (auto& [file, bytes] : in_.resources) {
                    if (file != name + ending + "/Localizable.strings") continue;
                    try {
                        l.texts = readAnyStringsFile(bytes);
                    } catch (const std::runtime_error& e) {
                        note("left out: the texts of the language " + name + ": " + e.what());
                    }
                }
                out_.languages.push_back(std::move(l));
            }
        }
        // The first one is the language of the definition.
        std::stable_partition(out_.languages.begin(), out_.languages.end(), [](auto& l) { return l.culture == "en-US"; });
    }

    // ------------------------------------------------------------------ the features

    /// The component package that the text of a pkg-ref names, or null: "#Main.pkg", "Main.pkg", "#My%20App.pkg".
    const ComponentFolder* packageAt(std::string ref) const {
        if (startsWith(ref, "file:")) ref = ref.substr(5);
        while (!ref.empty() && (ref[0] == '#' || startsWith(ref, "./"))) ref = ref.substr(ref[0] == '#' ? 1 : 2);
        while (!ref.empty() && ref.back() == '/') ref.pop_back();
        for (auto& name : {ref, percentDecoded(ref)})
            if (auto it = folders_.find(name); it != folders_.end()) return it->second;
        return nullptr;
    }

    void packageRefs(const xml::Node& in) {
        for (auto& e : in.children) {
            if (e.name == "choice") packageRefs(e);
            if (e.name != "pkg-ref") continue;
            const std::string id = e.attributeOr("id");
            if (auto conclusion = e.attributeOr("onConclusion", "none"); toLowerAscii(conclusion) != "none") conclusions_.insert(conclusion);
            if (e.child("must-close")) mustClose_ = true;
            if (e.attribute("active")) flag(e, {"active"});
            const std::string ref = xml::trimmed(e.text);
            if (ref.empty()) continue;
            if (auto* c = packageAt(ref)) refs_[id].insert(c);
            else missingRefs_.emplace(id, ref);
        }
    }

    void onlyPackage() {
        if (in_.components[0].payload) addFeature(idOf_[&in_.components[0]], nullptr, "", &in_.components[0]);
        installed_.insert(&in_.components[0]);
    }

    void choices() {
        for (auto& c : in_.components) folders_.emplace(c.name, &c);
        packageRefs(distribution_);
        auto* options = distribution_.child("options");
        customize_ = !options || toLowerAscii(options->attributeOr("customize")) != "never";
        std::map<std::string, Choice> byId;
        std::vector<const Choice*> all, top;
        for (auto* e : distribution_.all("choice")) {
            Choice c;
            c.id = e->attributeOr("id");
            c.title = e->attributeOr("title");
            c.description = e->attributeOr("description");
            c.visible = flag(*e, {"start_visible", "visible"});
            c.enabled = flag(*e, {"start_enabled", "enabled"});
            c.selected = flag(*e, {"start_selected", "selected"});
            if (e->attribute("customLocation")) customLocation_ = true;
            for (auto* ref : e->all("pkg-ref")) c.packages.push_back(ref->attributeOr("id"));
            auto [it, first] = byId.emplace(c.id, std::move(c));
            if (first) all.push_back(&it->second);
        }
        std::set<std::string> placed;
        std::function<void(const xml::Node&, std::vector<const Choice*>&)> lines = [&](const xml::Node& n, std::vector<const Choice*>& out) {
            for (auto* line : n.all("line")) {
                auto it = byId.find(line->attributeOr("choice"));
                if (it == byId.end() || !placed.insert(it->first).second) continue;
                out.push_back(&it->second);
                lines(*line, it->second.children);
            }
        };
        const xml::Node* outline = nullptr;
        for (auto* o : distribution_.all("choices-outline"))  // one with `ui` is for the App Store or Software Update
            if (!outline || (outline->attribute("ui") && !o->attribute("ui"))) outline = o;
        if (outline) lines(*outline, top);
        else top = all;
        for (auto* c : top) add(*c, "");
        if (all.empty())  // no choices at all
            for (auto& c : in_.components)
                if (c.payload) addFeature(idOf_[&c], nullptr, "", &c), installed_.insert(&c);
        std::vector<std::string> others;
        for (auto& c : in_.components)
            if (!installed_.count(&c)) others.push_back(c.name);
        if (!others.empty()) note("left out: packages that no choice installs: " + listed(others));
        if (!repeated_.empty()) note("packages that several choices install are in the feature of the first one only: " + listed({repeated_.begin(), repeated_.end()}));
        if (!withoutFiles_.empty()) note("left out: packages without files, which leave no receipt in the definition: " + listed(withoutFiles_));
        if (!empty_.empty()) note("left out: choices that install no files: " + listed(empty_));
    }

    std::string addFeature(const std::string& id, const Choice* c, const std::string& parent, const ComponentFolder* package) {
        OtherFeature f;
        f.id = id;
        f.parent = parent;
        if (c) {
            f.title = c->title;
            f.description = c->description;
            f.hidden = !c->visible || !customize_;
            f.enabled = c->enabled;
            f.selected = c->selected;
        }
        f.package = package;
        if (package) features_[package] = out_.features.size();
        out_.features.push_back(std::move(f));
        return id;
    }

    static bool installsBelow(const Choice& c) {
        return !c.packages.empty() || std::any_of(c.children.begin(), c.children.end(), [](auto* child) { return installsBelow(*child); });
    }

    /// Adds the features of a choice, below `parent`. A choice without a title or that is not shown, as the "default" of
    /// productbuild, is no group: what is below it goes to `parent`.
    void add(const Choice& c, std::string parent) {
        std::vector<const ComponentFolder*> packages;
        for (auto& id : c.packages) {
            auto refs = refs_.find(id);
            if (refs == refs_.end()) {
                auto ref = missingRefs_.find(id);
                out_.missing.push_back(id + (ref == missingRefs_.end() ? "" : " (" + ref->second + ")"));
                continue;
            }
            for (auto* p : refs->second) {
                if (!installed_.insert(p).second) repeated_.insert(p->name);
                else if (p->payload) packages.push_back(p);
                else withoutFiles_.push_back(p->name);
            }
        }
        const bool shown = c.visible && customize_ && !c.title.empty();
        const bool below = std::any_of(c.children.begin(), c.children.end(), [](auto* child) { return installsBelow(*child); });
        if (packages.size() == 1) {
            parent = addFeature(idOf_[packages[0]], &c, parent, packages[0]);
        } else if (shown && (below || !packages.empty())) {
            const bool named = std::any_of(c.title.begin(), c.title.end(), [](char x) { return (x >= 'a' && x <= 'z') || (x >= 'A' && x <= 'Z'); });
            parent = addFeature(uniqueId(named ? c.title : c.id), &c, parent, nullptr);
        } else if (shown) {
            empty_.push_back(c.title);
        }
        if (packages.size() > 1) {
            Choice part = c;
            part.title.clear();
            part.description.clear();
            for (auto* p : packages) addFeature(idOf_[p], &part, parent, p);
            if (shown) note("the choice '" + c.title + "' installs " + std::to_string(packages.size()) + " packages: each one is a feature below it, which the user can clear alone");
        }
        for (auto* child : c.children) add(*child, parent);
    }

    // ------------------------------------------------------------------ the product and its packages

    void product() {
        auto* title = distribution_.child("title");
        out_.title = title ? xml::trimmed(title->text) : std::string();
        if (out_.title.empty()) {
            out_.title = fileName_.empty() ? "Package" : fileName_;
            note("the package has no title: product.name is the name of the file");
        }

        // The version: that of the packages, by which macOS keeps them.
        std::vector<std::string> versions, each;
        for (auto& c : in_.components) {
            if (!features_.count(&c)) continue;
            const auto v = infos_[indexOf(&c)].attributeOr("version", "0");
            each.push_back(shownName(&c) + " " + v);
            if (std::find(versions.begin(), versions.end(), v) == versions.end()) versions.push_back(v);
        }
        auto* prod = distribution_.child("product");
        const std::string ofProduct = prod ? prod->attributeOr("version") : std::string();
        if (versions.empty()) versions.push_back(ofProduct);
        out_.version = dottedNumbers(versions[0]);
        for (auto& v : versions)
            if (isLower(out_.version, dottedNumbers(v))) out_.version = dottedNumbers(v);
        if (versions.size() > 1)
            note("the packages have versions of their own (" + listed(each) + "): in the definition all have the highest one, " + out_.version);
        else if (versions[0] != out_.version)
            note("the version '" + versions[0] + "' is not one to four numbers: product.version is " + out_.version);
        if (!ofProduct.empty() && ofProduct != out_.version) note("the product has the version " + ofProduct + ", and its packages " + out_.version);

        // The identifier of the product. That of a package is macos.pkg.packageIdentifiers.
        std::string id = prod ? prod->attributeOr("id") : std::string();
        out_.identifierMadeUp = id.empty();
        std::vector<std::string> ids;
        for (auto& c : in_.components)
            if (features_.count(&c)) ids.push_back(infos_[indexOf(&c)].attributeOr("identifier"));
        if (id.empty() && !ids.empty()) {
            auto common = split(ids[0], '.');
            for (auto& other : ids) {
                const auto parts = split(other, '.');
                size_t n = 0;
                while (n < common.size() && n < parts.size() && common[n] == parts[n]) ++n;
                common.resize(n);
            }
            if (common.size() < 2) common = split(ids[0], '.');
            for (auto& part : common) id += (id.empty() ? "" : ".") + part;
        }
        out_.identifier = reverseDns(id);
        for (auto& other : ids)
            if (toLowerAscii(other) == toLowerAscii(out_.identifier) + ".uninstaller") {
                out_.identifier += ".product";  // Kompou's uninstaller would have the identifier of that package
                out_.identifierMadeUp = true;
                break;
            }
        if (!out_.identifierMadeUp && out_.identifier != id) {
            note("the product id " + id + " has other characters than macos.pkg.identifier takes: it is " + out_.identifier);
        }
    }

    void packages() {
        std::vector<std::string> bundles, placed, renamed;
        std::set<std::string> identifiers;
        for (auto& c : in_.components) {
            const auto& info = infos_[indexOf(&c)];
            if (out_.tool.empty()) out_.tool = info.attributeOr("generator-version");
            const auto at = features_.find(&c);
            auto* feature = at == features_.end() ? nullptr : &out_.features[at->second];
            if (c.scripts) out_.scripts.emplace_back(&c, idOf_[&c]);
            if (!feature) continue;
            feature->root = installRoot(info.attributeOr("install-location", "/"));
            if (feature->root != "/") placed.push_back(shownName(&c) + " (" + feature->root + ")");
            const std::string id = info.attributeOr("identifier");
            if (isPackageIdentifier(id) && identifiers.insert(toLowerAscii(id)).second) feature->identifier = id;
            else renamed.push_back(shownName(&c) + " (" + id + ")");
            const auto action = toLowerAscii(info.attributeOr("postinstall-action", "none"));
            if (action != "none") conclusions_.insert(action);
            bool followsBundles = info.attributeOr("relocatable") == "true";
            for (auto* name : {"relocate", "bundle-version", "upgrade-bundle", "update-bundle", "atomic-update-bundle", "strict-identifier"})
                if (auto* e = info.child(name)) followsBundles = followsBundles || !e->children.empty();
            if (followsBundles) bundles.push_back(shownName(&c));
            if (info.child("must-close")) mustClose_ = true;
        }
        if (!placed.empty()) note("packages that are installed into a folder have the whole paths of their files in the definition: " + listed(placed));
        if (!renamed.empty())
            note("packages whose identifier a definition cannot give, or another package has too, get one of their own: " + listed(renamed));
        if (!bundles.empty())
            note("left out: rules for the bundles of " + listed(bundles) + ", as an application that the user moved or a newer one that is there: "
                 "the package of the definition always writes its files to their folder");
        if (!conclusions_.empty()) {
            std::vector<std::string> all(conclusions_.begin(), conclusions_.end());
            note("left out: what Installer asks for at the end (" + listed(all) + ")");
        }
        if (mustClose_) note("left out: the applications that have to be closed (must-close)");
        if (customLocation_) note("left out: folders that the user can choose (customLocation)");
    }

    void checks() {
        auto* options = distribution_.child("options");
        if (options) {
            std::vector<std::string> others;
            for (auto& a : split(options->attributeOr("hostArchitectures"), ',')) {
                const auto name = xml::trimmed(a);
                if (name == "arm64" || name == "x86_64") out_.hostArchitectures += (out_.hostArchitectures.empty() ? "" : ",") + name;
                else if (!name.empty()) others.push_back(name);
            }
            if (!others.empty()) note("left out: hostArchitectures " + listed(others));
        }
        if (in_.productArchive && out_.hostArchitectures.empty())
            note("the package names no hostArchitectures: that of the definition is for arm64 and x86_64");
        if (auto* d = distribution_.child("domains")) {
            const bool anywhere = d->attributeOr("enable_anywhere") == "true", home = d->attributeOr("enable_currentUserHome") == "true";
            const bool system = d->attributeOr("enable_localSystem") == "true" || anywhere;
            out_.scope = system && home ? "perUserOrMachine" : home ? "perUser" : "";
            if (anywhere) note("left out: the installation on another volume (enable_anywhere)");
        }
        bool otherVersions = false;
        for (auto* check : {"volume-check", "installation-check"}) {
            auto* v = distribution_.child(check);
            if (!v) continue;
            if (v->attribute("script")) inScript_ = true;
            if (auto* a = v->child("allowed-os-versions"))
                for (auto* os : a->all("os-version")) {
                    const auto min = os->attributeOr("min");
                    const bool usable = !min.empty() && dottedNumbers(min) == min && split(min, '.').size() <= 3;
                    if (usable && out_.minimumSystemVersion.empty()) out_.minimumSystemVersion = min;
                    else if (min != out_.minimumSystemVersion) otherVersions = true;
                    if (os->attribute("before")) otherVersions = true;
                }
            if (v->child("required-graphics") || v->child("ram") || v->child("required-bundles")) otherVersions = true;
        }
        if (otherVersions) note("left out: conditions on the Mac other than its lowest macOS (allowed-os-versions, ram and others)");
        for (auto* s : distribution_.all("script"))
            if (!xml::trimmed(s->text).empty() || s->attribute("file")) inScript_ = true;
        out_.hasChecks = inScript_;
    }

    const PackageArchive& in_;
    std::string fileName_;
    OtherPackage out_;
    xml::Node distribution_;
    std::vector<xml::Node> infos_;                                // of each component package
    std::map<std::string, const ComponentFolder*> folders_;       // by the name
    std::map<std::string, std::set<const ComponentFolder*>> refs_;  // pkg-ref id -> its packages
    std::map<std::string, std::string> missingRefs_;              // pkg-ref id -> its text
    std::set<const ComponentFolder*> installed_;                  // by a choice
    std::map<const ComponentFolder*, std::string> idOf_;          // the id that a feature of it has
    std::map<const ComponentFolder*, size_t> features_;           // the place of its feature
    std::set<std::string> ids_{"preinstall", "postinstall", "uninstaller", "distribution_xml"};
    std::map<std::string, size_t> lastNumber_;                    // base of an id -> the last number tried
    std::set<std::string> repeated_;
    std::vector<std::string> empty_, withoutFiles_;
    std::set<std::string> conclusions_;
    bool customize_ = true, inScript_ = false, mustClose_ = false, customLocation_ = false;
};

} // namespace

OtherPackage readOtherPackage(const PackageArchive& p, const std::string& fileName) { return Reader(p, fileName).read(); }

std::string installRoot(const std::string& location) {
    std::string out;
    for (auto& part : split(location, '/')) {
        if (part.empty() || part == ".") continue;
        if (part == ".." || part.find('\0') != std::string::npos) throw std::runtime_error("a bad install-location: " + location);
        out += "/" + part;
    }
    return out.empty() ? "/" : out;
}

std::map<std::string, std::string> readAnyStringsFile(const std::string& bytes) {
    if (startsWith(bytes, "bplist") || startsWith(bytes, "<?xml")) throw std::runtime_error("Localizable.strings is a property list");
    const std::string text = decoded(bytes);
    size_t i = 0;
    auto damaged = [] { return std::runtime_error("Localizable.strings is damaged"); };
    auto space = [&] {
        while (i < text.size()) {
            if (text[i] == ' ' || text[i] == '\t' || text[i] == '\r' || text[i] == '\n') {
                ++i;
            } else if (text.compare(i, 2, "//") == 0) {
                i = std::min(text.find('\n', i), text.size());
            } else if (text.compare(i, 2, "/*") == 0) {
                const auto end = text.find("*/", i + 2);
                if (end == std::string::npos) throw damaged();
                i = end + 2;
            } else {
                break;
            }
        }
        return i < text.size();
    };
    auto word = [&] {
        std::string out;
        if (text[i] != '"') {
            const auto end = std::min(text.find_first_of(" \t\r\n=;\"", i), text.size());
            if (end == i) throw damaged();
            out = text.substr(i, end - i);
            i = end;
            return out;
        }
        for (++i; i < text.size() && text[i] != '"'; ++i) {
            if (text[i] != '\\') {
                out += text[i];
                continue;
            }
            if (++i == text.size()) throw damaged();
            if (text[i] == 'U' || text[i] == 'u') {
                uint32_t c = 0;
                int digits = 0;
                for (; digits < 4 && i + 1 < text.size(); ++digits, ++i) {
                    const char x = text[i + 1];
                    const int v = x >= '0' && x <= '9' ? x - '0' : x >= 'a' && x <= 'f' ? x - 'a' + 10 : x >= 'A' && x <= 'F' ? x - 'A' + 10 : -1;
                    if (v < 0) break;
                    c = c << 4 | uint32_t(v);
                }
                if (!digits) throw damaged();
                appendUtf8(out, c);
            } else {
                out += text[i] == 'n' ? '\n' : text[i] == 't' ? '\t' : text[i] == 'r' ? '\r' : text[i];
            }
        }
        if (i >= text.size()) throw damaged();
        ++i;
        return out;
    };
    std::map<std::string, std::string> out;
    while (space()) {
        const std::string key = word();
        std::string value = key;  // "key;" alone
        if (!space()) throw damaged();
        if (text[i] == '=') {
            ++i;
            if (!space()) throw damaged();
            value = word();
            if (!space()) throw damaged();
        }
        if (text[i++] != ';') throw damaged();
        out[key] = value;
    }
    return out;
}

} // namespace kompou::pkg
