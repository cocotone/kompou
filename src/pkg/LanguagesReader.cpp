#include "pkg/LanguagesReader.h"

#include "ir/Localization.h"
#include "pkg/Languages.h"

#include <algorithm>
#include <stdexcept>
#include <string_view>

namespace kompou::pkg {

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
        if (!out.emplace(std::move(key), quoted()).second) throw std::runtime_error("a Localizable.strings has a text twice");
        expect(";\n");
    }
    return out;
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

} // namespace kompou::pkg
