// Win32 compatibility layer: the font width tables (FontTable.h).
#include "FontTable.h"

#include <cstdlib>

namespace winapi::fonts {

namespace {

const char* const kStyleNames[] = {"regular", "bold", "italic", "bold-italic"};

/// The space-separated words of a line.
std::vector<std::string_view> words(std::string_view line) {
    std::vector<std::string_view> out;
    size_t i = 0;
    while (i < line.size()) {
        while (i < line.size() && line[i] == ' ') ++i;
        size_t start = i;
        while (i < line.size() && line[i] != ' ') ++i;
        if (i > start) out.push_back(line.substr(start, i - start));
    }
    return out;
}

bool number(std::string_view word, int base, long& out) {
    if (word.empty() || word.size() > 15) return false;
    std::string s(word);
    char* end = nullptr;
    out = std::strtol(s.c_str(), &end, base);
    return end && *end == 0;
}

int styleOf(std::string_view name) {
    for (int i = 0; i < 4; ++i)
        if (name == kStyleNames[i]) return i;
    return -1;
}

} // namespace

const char* styleName(Style style) { return kStyleNames[style]; }

std::unique_ptr<Face> Face::parse(std::string_view text, std::string& error) {
    auto face = std::make_unique<Face>();
    int lineNumber = 0;
    auto fail = [&](const std::string& why) {
        error = "line " + std::to_string(lineNumber) + ": " + why;
        return nullptr;
    };
    bool header = false, ended = false;
    int style = -1;
    Widths* widths = nullptr;  // of the current style, while its lists are read
    std::vector<std::pair<uint32_t, int>> runs;
    int pxCount = 0;

    // Checks and expands the lists of the current style when the next one starts or the table ends.
    auto finishStyle = [&]() -> bool {
        if (style < 0) return true;
        auto& s = face->styles_[size_t(style)];
        if (int(s.metrics.size()) != pxCount) {
            error = std::string("style ") + kStyleNames[style] + ": not one tm line per px";
            return false;
        }
        if (widths) {
            if (runs.empty() || runs.front().first != 0) {
                error = std::string("style ") + kStyleNames[style] + ": the runs do not start at 0";
                return false;
            }
            for (int plane : {1, 2})
                if (int(widths->high[size_t(plane)].size()) != pxCount || int(widths->low[size_t(plane)].size()) != pxCount) {
                    error = std::string("style ") + kStyleNames[style] + ": no high / low of plane " + std::to_string(plane);
                    return false;
                }
            widths->classOf.assign(0x10000, 0);
            for (size_t i = 0; i < runs.size(); ++i) {
                uint32_t end = i + 1 < runs.size() ? runs[i + 1].first : 0x10000;
                for (uint32_t u = runs[i].first; u < end; ++u) widths->classOf[u] = uint16_t(runs[i].second);
            }
        }
        if (s.widths < 0) {
            error = std::string("style ") + kStyleNames[style] + ": no widths";
            return false;
        }
        runs.clear();
        widths = nullptr;
        return true;
    };

    // Widths per px, checked.
    auto list = [&](const std::vector<std::string_view>& w, size_t from, std::vector<int>& out) -> bool {
        if (w.size() - from != size_t(pxCount)) return false;
        out.clear();
        for (size_t i = from; i < w.size(); ++i) {
            long v = 0;
            if (!number(w[i], 10, v) || v < 0 || v > 4096) return false;
            out.push_back(int(v));
        }
        return true;
    };

    size_t pos = 0;
    while (pos < text.size()) {
        size_t eol = text.find('\n', pos);
        if (eol == std::string_view::npos) eol = text.size();
        std::string_view line = text.substr(pos, eol - pos);
        pos = eol + 1;
        ++lineNumber;
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (line.empty() || line[0] == '#') continue;
        if (ended) return fail("text after end");
        auto w = words(line);
        std::string_view key = w[0];
        if (!header) {
            if (w.size() != 2 || key != "kompou-font-widths" || w[1] != "1") return fail("not a font width table (version 1)");
            header = true;
        } else if (key == "face") {
            if (!face->name_.empty() || line.size() <= 5) return fail("bad face line");
            face->name_ = std::string(line.substr(5));
        } else if (key == "px") {
            long a = 0, b = 0;
            if (pxCount || w.size() != 3 || !number(w[1], 10, a) || !number(w[2], 10, b) || a < 1 || b < a || b > 1000)
                return fail("bad px line");
            face->minPx_ = int(a);
            face->maxPx_ = int(b);
            pxCount = int(b - a + 1);
        } else if (key == "probe") {
            long cp = 0, glyph = 0;
            if (w.size() != 3 || !number(w[1], 16, cp) || !number(w[2], 16, glyph) || cp < 0 || cp > 0x10FFFF ||
                glyph < 0 || glyph > 0xFFFF)
                return fail("bad probe line");
            face->probes_.emplace_back(uint32_t(cp), uint16_t(glyph));
        } else if (key == "style") {
            if (!finishStyle()) return nullptr;
            style = w.size() == 2 ? styleOf(w[1]) : -1;
            if (style < 0 || face->styles_[size_t(style)].present || !pxCount || face->name_.empty())
                return fail("bad style line (or before face and px)");
            face->styles_[size_t(style)].present = true;
        } else if (style < 0) {
            return fail("'" + std::string(key) + "' before style");
        } else if (key == "tm") {
            auto& s = face->styles_[size_t(style)];
            long px = 0;
            if (w.size() != 22 || !number(w[1], 10, px) || px != face->minPx_ + long(s.metrics.size()))
                return fail("bad tm line (20 numbers, px in order)");
            Metrics m{};
            for (size_t i = 0; i < 20; ++i)
                if (!number(w[i + 2], 10, m[i])) return fail("bad tm number");
            s.metrics.push_back(m);
        } else if (key == "same") {
            int other = w.size() == 2 ? styleOf(w[1]) : -1;
            auto& s = face->styles_[size_t(style)];
            if (other < 0 || other == style || face->styles_[size_t(other)].widths < 0 || s.widths >= 0)
                return fail("bad same line");
            s.widths = face->styles_[size_t(other)].widths;
        } else if (key == "class" || key == "run" || key == "high" || key == "low") {
            auto& s = face->styles_[size_t(style)];
            if (!widths) {
                if (s.widths >= 0) return fail("widths after same");
                face->widths_.emplace_back();
                s.widths = int(face->widths_.size()) - 1;
                widths = &face->widths_.back();
            }
            if (key == "class") {
                long id = 0;
                std::vector<int> v;
                if (w.size() < 2 || !number(w[1], 10, id) || id != long(widths->classes.size()) || !list(w, 2, v))
                    return fail("bad class line (ids in order, one width per px)");
                widths->classes.push_back(std::move(v));
            } else if (key == "run") {
                long first = 0, id = 0;
                if (w.size() != 3 || !number(w[1], 16, first) || !number(w[2], 10, id) || first < 0 || first > 0xFFFF ||
                    id < 0 || id >= long(widths->classes.size()) || (!runs.empty() && uint32_t(first) <= runs.back().first))
                    return fail("bad run line (in order, of a known class)");
                runs.emplace_back(uint32_t(first), int(id));
            } else {
                long plane = 0;
                std::vector<int> v;
                if (w.size() < 2 || !number(w[1], 10, plane) || (plane != 1 && plane != 2) || !list(w, 2, v))
                    return fail("bad high / low line");
                (key == "high" ? widths->high : widths->low)[size_t(plane)] = std::move(v);
            }
        } else if (key == "end") {
            if (!finishStyle()) return nullptr;
            ended = true;
        } else {
            return fail("unknown line '" + std::string(key) + "'");
        }
    }
    if (!ended) return fail("no end line");
    for (int i = 0; i < 4; ++i)
        if (!face->styles_[size_t(i)].present) {
            error = std::string("no style ") + kStyleNames[i];
            return nullptr;
        }
    return face;
}

const Face::Widths& Face::widthsOf(Style style) const { return widths_[size_t(styles_[size_t(style)].widths)]; }

const Metrics& Face::metrics(Style style, int px) const { return styles_[size_t(style)].metrics[size_t(px - minPx_)]; }

int Face::advance(Style style, int px, uint32_t unit) const {
    auto& w = widthsOf(style);
    return w.classes[w.classOf[unit]][size_t(px - minPx_)];
}

namespace {
size_t planeRow(uint32_t cp) {
    uint32_t plane = cp >> 16;
    return plane == 2 || plane == 3 ? 2 : 1;
}
} // namespace

int Face::pairHigh(Style style, int px, uint32_t cp) const {
    return widthsOf(style).high[planeRow(cp)][size_t(px - minPx_)];
}

int Face::pairLow(Style style, int px, uint32_t cp) const {
    return widthsOf(style).low[planeRow(cp)][size_t(px - minPx_)];
}

bool Face::probe(uint32_t codePoint, uint16_t& glyph) const {
    for (auto& [cp, g] : probes_)
        if (cp == codePoint) {
            glyph = g;
            return true;
        }
    return false;
}

} // namespace winapi::fonts
