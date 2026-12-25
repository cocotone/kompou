#include "pkg/Languages.h"

#include "core/Text.h"
#include "pkg/Check.h"

#include <algorithm>
#include <functional>
#include <map>
#include <stdexcept>
#include <string_view>

namespace kompou::pkg {

namespace {

/// Whether a loc() text at `where` ("definition.features.Main.title") may differ between the languages: Installer shows it,
/// or a .pkg does not have it.
bool mayDiffer(const std::string& where) {
    for (auto prefix : {"definition.directories.", "definition.components."})
        if (startsWith(where, prefix)) return false;
    const std::string mac = "definition.macos.pkg.";
    if (!startsWith(where, mac)) return true;
    const auto key = where.substr(mac.size());
    for (auto shown : {"welcome", "readme", "license", "conclusion", "background", "background.file", "background.dark"})
        if (key == shown) return true;
    return false;
}

/// Whether `text` can be its own key: XML changes line breaks and spaces at the ends.
bool canBeKey(const std::string& text) {
    if (text.empty() || text.front() == ' ' || text.back() == ' ') return false;
    return std::none_of(text.begin(), text.end(), [](char c) { return uint8_t(c) < 0x20; });
}

} // namespace

std::string languageName(const std::string& culture, const std::vector<Language>& taken) {
    auto parts = split(culture, '-');
    std::string name = toLowerAscii(parts[0]), script;
    for (size_t i = 1; i < parts.size(); ++i)
        if (parts[i].size() == 4) script = parts[i];
    if (name == "zh" && script.empty()) {
        const auto& region = parts.back();
        script = region == "TW" || region == "HK" || region == "MO" ? "Hant" : "Hans";
    }
    if (!script.empty()) name += "-" + script;
    const bool used = std::any_of(taken.begin(), taken.end(), [&](auto& l) { return l.name == name; });
    return used ? culture : name;
}

std::vector<std::string> culturesOf(const std::vector<std::string>& names) {
    // Where the first sublanguage of Windows is not the usual region.
    static const std::map<std::string, std::string> kUsual = {{"es", "es-ES"}, {"sr-Cyrl", "sr-Cyrl-RS"}, {"sr-Latn", "sr-Latn-RS"}};
    std::vector<Language> taken;
    std::vector<std::string> out;
    for (auto& name : names) {
        ir::Culture c;
        auto fits = [&] {
            const bool other = c.name != name && std::find(names.begin(), names.end(), c.name) != names.end();
            return !other && c.name.find('_') == std::string::npos && languageName(c.name, taken) == name;  // not es-ES_tradnl
        };
        bool found = ir::cultureFromName(name, c) && fits();
        if (auto it = kUsual.find(name); !found && it != kUsual.end()) found = ir::cultureFromName(it->second, c) && fits();
        for (int sub = 1; sub < 0x40 && !found; ++sub)
            for (int primary = 1; primary < 0x100 && !found; ++primary) found = ir::cultureFromLcid(sub << 10 | primary, c) && fits();
        if (!found) throw std::runtime_error("no culture is known for the language " + name);
        taken.push_back({name, c.name, {}});
        out.push_back(c.name);
    }
    return out;
}

std::string stringsFile(const Language& language) {
    auto quoted = [](const std::string& s) {
        std::string out = "\"";
        for (char c : s) {
            switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': break;
            default: out += c;
            }
        }
        return out + "\"";
    };
    std::string out;
    for (auto& [key, text] : language.texts) out += quoted(key) + " = " + quoted(text) + ";\n";
    return out;
}

std::map<std::string, std::string> readStringsFile(const std::string& text) {
    size_t i = 0;
    auto expect = [&](std::string_view s) {
        if (text.compare(i, s.size(), s) != 0) throw std::runtime_error("a Localizable.strings is not as Kompou writes it");
        i += s.size();
    };
    auto quoted = [&] {
        expect("\"");
        std::string out;
        for (; i < text.size() && text[i] != '"'; ++i) {
            if (text[i] == '\\' && i + 1 < text.size()) out += text[++i] == 'n' ? '\n' : text[i];
            else out += text[i];
        }
        expect("\"");
        return out;
    };
    std::map<std::string, std::string> out;
    while (i < text.size()) {
        auto key = quoted();
        expect(" = ");
        out[key] = quoted();
        expect(";\n");
    }
    return out;
}

void localize(Product& p, const ir::Package& pkg, const std::vector<ir::LocUse>& uses, const std::vector<ir::Translation>& others,
              Diagnostics& d) {
    if (others.empty()) return;
    for (auto& other : others)
        for (size_t i = 0; i < std::min(uses.size(), other.uses.size()); ++i) {
            auto& a = uses[i];
            auto& b = other.uses[i];
            if (a.text == b.text || mayDiffer(a.where)) continue;
            d.error("KOMPOU1718", a.where, "'" + a.id + "' is \"" + a.text + "\" in " + pkg.product.culture + " and \"" + b.text + "\" in " +
                                               other.culture.name + ", but a .pkg installs the same in every language",
                    "Use one text for all languages of the package, or install the files of each language under names of their own\n"
                    "(docs/macos.md#several-languages).");
        }

    std::vector<const ir::Package*> packages{&pkg};
    for (auto& other : others) packages.push_back(&other.pkg);
    for (auto* one : packages) p.languages.push_back({languageName(one->product.culture, p.languages), one->product.culture, {}});

    // The texts: `shown` is what the Distribution has, and becomes the key; `id` is the key when that text has another
    // translation already.
    auto translate = [&](std::string& shown, const std::string& id, const std::function<std::string(const ir::Package&)>& textOf) {
        std::vector<std::string> texts;
        for (auto* one : packages) texts.push_back(textOf(*one));
        if (std::all_of(texts.begin(), texts.end(), [](auto& t) { return t.empty(); })) return;
        auto same = [&] {
            for (size_t i = 0; i < texts.size(); ++i)
                if (auto it = p.languages[i].texts.find(shown); it != p.languages[i].texts.end() && it->second != texts[i]) return false;
            return true;
        };
        if (!canBeKey(shown) || !same()) shown = id;
        for (size_t i = 0; i < texts.size(); ++i) p.languages[i].texts[shown] = texts[i];
    };
    translate(p.title, p.identifier + ".title", [](auto& one) { return one.product.name; });
    if (!p.newerMessage.empty()) translate(p.newerMessage, p.identifier + ".newer", [](auto& one) { return newerMessage(one); });
    std::function<void(std::vector<Choice>&)> choices = [&](std::vector<Choice>& list) {
        for (auto& c : list) {
            for (size_t i = 0; i < pkg.features.size(); ++i) {
                const auto& id = pkg.features[i].id;
                if (c.id != p.identifier + "." + toLowerAscii(id)) continue;
                translate(c.title, c.id + ".title", [&](auto& one) {
                    auto& f = one.features[i];
                    return f.title.empty() ? f.id : f.title;
                });
                translate(c.description, c.id + ".description", [&](auto& one) { return one.features[i].description; });
            }
            choices(c.children);
        }
    };
    choices(p.choices);

    // The pages and pictures.
    std::vector<std::vector<Page>> pagesOf;
    for (auto* one : packages) pagesOf.push_back(pages(*one));
    for (size_t i = 1; i < packages.size(); ++i) checkPages(*packages[i], &pkg, d);
    p.resources.clear();
    for (size_t n = 0; n < pagesOf[0].size(); ++n) {
        const auto& first = pagesOf[0][n];
        bool same = true;
        for (size_t i = 1; i < pagesOf.size(); ++i) {
            const auto& page = pagesOf[i][n];
            same = same && page.source == first.source;
            if (page.resource == first.resource) continue;  // the same type, and both there or not
            auto what = [](const Page& one, const Language& l) {
                return (one.source.empty() ? "no file" : one.source) + (" in " + l.culture);
            };
            d.error("KOMPOU1719", first.key, what(first, p.languages[0]) + ", " + what(page, p.languages[i]) +
                                                 ": the page needs a file of the same type in every language",
                    "Installer looks for one file name in the folder of the language. Give a file for each culture, all of them\n"
                    ".rtfd, .rtf, .html or .txt.");
        }
        if (first.source.empty()) continue;
        for (size_t i = 0; i < (same ? 1 : pagesOf.size()); ++i)
            p.resources.push_back({first.element, pagesOf[i][n].source, first.resource, {}, same ? std::string() : p.languages[i].name});
    }
}

} // namespace kompou::pkg
