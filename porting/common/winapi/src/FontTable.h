// Win32 compatibility layer: the font width tables. Standard C++ only:
// the porting-windows job of test.yml builds it with MSVC too and compares it with GDI
// (porting/common/tests/windows/gdi_compare.cpp).
//
// A table is the text porting/common/tools/gen-font-widths.cpp writes on Windows for one face
// (porting/common/data/fonts/<face>.txt): for each style and each pixel height in its range, what GDI answers there
// for a memory DC and CreateFontIndirectW(lfHeight = -px, DEFAULT_CHARSET): the TEXTMETRICW and the advance of every
// UTF-16 code unit measured alone with GetTextExtentExPointW (font linking included). The format:
//
//   kompou-font-widths 1
//   face <name>                    the face name, as GDI matches it (case-insensitively)
//   px <min> <max>                 the pixel heights of every list below, in order
//   probe <cp> <glyph>             GetGlyphIndicesW of one code point with GGI_MARK_NONEXISTING_GLYPHS (hex)
//   style <regular|bold|italic|bold-italic>
//   tm <px> <20 numbers>           TEXTMETRICW in the order of its fields
//   class <id> <widths>            a list of advances, one per px
//   run <first> <class>            code units <first> (hex) up to the next run have the advances of <class>
//   high <plane> <widths>          the advances of the two units of a surrogate pair: plane 1 measured with
//   low <plane> <widths>           U+1F600, plane 2 with U+20000
//   same <style>                   (instead of class/run/high/low) the advances of an earlier style
//   end
#pragma once

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace winapi::fonts {

enum Style { kRegular = 0, kBold = 1, kItalic = 2, kBoldItalic = 3 };

/// TEXTMETRICW's fields, in its order (tmHeight ... tmCharSet).
using Metrics = std::array<long, 20>;

class Face {
public:
    /// Parses a table; on failure returns null and says why in `error`.
    static std::unique_ptr<Face> parse(std::string_view text, std::string& error);

    const std::string& name() const { return name_; }
    int minPx() const { return minPx_; }
    int maxPx() const { return maxPx_; }

    const Metrics& metrics(Style style, int px) const;

    /// The cumulative advances (GetTextExtentExPointW's lpDx) of `count` units at a px in the range. A unit is a
    /// code point (wchar_t of 32 bits) or a UTF-16 code unit: a high surrogate followed by a low one is measured as
    /// the pair, any other unit by itself. Code points above U+FFFF take the widths of their plane's pair (planes 2
    /// and 3 those of plane 2, the others those of plane 1); `beyondBmp` is set when there was one.
    template <class Unit>
    void extents(Style style, int px, const Unit* units, int count, int* dx, bool& beyondBmp) const {
        long total = 0;
        for (int i = 0; i < count; ++i) {
            uint32_t u = uint32_t(units[i]);
            if (u >= 0xD800 && u < 0xDC00 && i + 1 < count && uint32_t(units[i + 1]) >= 0xDC00 &&
                uint32_t(units[i + 1]) < 0xE000) {
                uint32_t cp = 0x10000 + ((u - 0xD800) << 10) + (uint32_t(units[i + 1]) - 0xDC00);
                total += pairHigh(style, px, cp);
                dx[i] = int(total);
                total += pairLow(style, px, cp);
                dx[++i] = int(total);
                beyondBmp = true;
                continue;
            }
            if (u > 0xFFFF) {
                total += pairHigh(style, px, u) + pairLow(style, px, u);
                beyondBmp = true;
            } else {
                total += advance(style, px, u);
            }
            dx[i] = int(total);
        }
    }

    /// GetGlyphIndicesW with GGI_MARK_NONEXISTING_GLYPHS for a probed code point; false for any other.
    bool probe(uint32_t codePoint, uint16_t& glyph) const;

private:
    struct Widths {
        std::vector<uint16_t> classOf;              // per BMP unit
        std::vector<std::vector<int>> classes;      // per class: per px
        std::array<std::vector<int>, 3> high, low;  // [plane]: per px (planes 1 and 2)
    };
    struct StyleData {
        bool present = false;
        std::vector<Metrics> metrics;  // per px
        int widths = -1;               // index into widths_
    };

    int advance(Style style, int px, uint32_t unit) const;
    int pairHigh(Style style, int px, uint32_t cp) const;
    int pairLow(Style style, int px, uint32_t cp) const;
    const Widths& widthsOf(Style style) const;

    std::string name_;
    int minPx_ = 0, maxPx_ = -1;
    std::vector<std::pair<uint32_t, uint16_t>> probes_;
    std::array<StyleData, 4> styles_;
    std::vector<Widths> widths_;
};

/// "regular", "bold", "italic", "bold-italic".
const char* styleName(Style style);

} // namespace winapi::fonts
