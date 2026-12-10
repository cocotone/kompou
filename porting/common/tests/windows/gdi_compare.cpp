// The font width tables against GDI: every text of gdi-strings.txt
// measured with the real GetTextExtentExPointW, as msi/Preview.cpp measures (a memory DC, CreateFontIndirectW with
// lfHeight = -px), and through the tables with porting/common/winapi/src/FontTable.cpp (built here with MSVC). The
// advances of every character must be the same, so the line breaks of the dialogs are; so must the text metrics
// Preview.cpp uses (tmHeight, tmAscent). A text GDI measures with the font's kerning pairs (GetKerningPairsW) applied
// to the table's advances counts as a known difference: the tables do not have the pairs (GDI applied them in 4 of
// the 16 texts mixing Japanese and Latin they change, Segoe UI Bold's "xe" at 32 and 35 px, and in none of the 2490
// Latin ones); the counts at the end tell when GDI applies them.
//
// The heights are those of the dialogs' fonts (8, 9, 10, 12 and 13 pt: the dialog font, the title one point bigger,
// the big title four points bigger) at the display scales Preview.cpp lays them out for (96, 120, 144 and 192 DPI).
//
//   gdi_compare <tables dir> <gdi-strings.txt>
#include "../../winapi/src/FontTable.h"

#include <windows.h>

#include <cmath>
#include <cstdio>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace {

std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string read(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 3) {
        std::fprintf(stderr, "usage: gdi_compare <tables dir> <gdi-strings.txt>\n");
        return 2;
    }
    std::vector<std::wstring> texts;
    {
        std::istringstream in(read(argv[2]));
        std::string line;
        while (std::getline(in, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (!line.empty() && line[0] != '#') texts.push_back(widen(line));
        }
    }
    std::set<int> heights;
    for (int pt : {8, 9, 10, 12, 13})
        for (int dpi : {96, 120, 144, 192}) heights.insert(int(std::lround(pt * dpi / 72.0)));

    HDC dc = CreateCompatibleDC(nullptr);
    int failures = 0, compared = 0, known = 0;
    // The texts the kerning pairs would change, by whether they have only characters below U+0100: GDI measured
    // them without kerning (plain), with it (kerned), or neither.
    struct Kerning { int plain = 0, kerned = 0, neither = 0; } kernings[2];
    for (const char* key : {"tahoma", "ms-ui-gothic", "segoe-ui", "ms-sans-serif"}) {
        std::string path = std::string(argv[1]) + "\\" + key + ".txt";
        std::string error;
        auto face = winapi::fonts::Face::parse(read(path), error);
        if (!face) {
            std::printf("%s: %s\n", path.c_str(), error.c_str());
            ++failures;
            continue;
        }
        std::wstring name = widen(face->name());
        for (int style : {winapi::fonts::kRegular, winapi::fonts::kBold})
            for (int px : heights) {
                LOGFONTW lf{};
                lf.lfHeight = -px;
                lf.lfWeight = style == winapi::fonts::kBold ? FW_BOLD : FW_NORMAL;
                lf.lfCharSet = DEFAULT_CHARSET;
                wcsncpy_s(lf.lfFaceName, name.c_str(), _TRUNCATE);
                HFONT font = CreateFontIndirectW(&lf);
                HGDIOBJ old = SelectObject(dc, font);
                TEXTMETRICW tm{};
                GetTextMetricsW(dc, &tm);
                auto& m = face->metrics(winapi::fonts::Style(style), px);
                if (tm.tmHeight != m[0] || tm.tmAscent != m[1]) {
                    std::printf("%s %s %d px: tmHeight / tmAscent %ld / %ld, the table %ld / %ld\n", key,
                                winapi::fonts::styleName(winapi::fonts::Style(style)), px, tm.tmHeight, tm.tmAscent,
                                m[0], m[1]);
                    ++failures;
                }
                // The font's kerning pairs at this height (GetKerningPairsW): GDI applies them in some texts mixing
                // Japanese and Latin, which the tables do not model.
                std::map<std::pair<WCHAR, WCHAR>, int> kerning;
                {
                    DWORD count = GetKerningPairsW(dc, 0, nullptr);
                    std::vector<KERNINGPAIR> pairs(count);
                    if (count) GetKerningPairsW(dc, count, pairs.data());
                    for (auto& k : pairs)
                        if (k.iKernAmount) kerning[{WCHAR(k.wFirst), WCHAR(k.wSecond)}] = k.iKernAmount;
                }
                int differing = 0;
                for (auto& text : texts) {
                    int n = int(text.size());
                    // static_cast, not size_t(n): `real(size_t(n))` would declare a function (the most vexing parse).
                    std::vector<INT> real(static_cast<size_t>(n)), ours(static_cast<size_t>(n));
                    SIZE size{};
                    GetTextExtentExPointW(dc, text.c_str(), n, 0, nullptr, real.data(), &size);
                    bool beyond = false;
                    face->extents(winapi::fonts::Style(style), px, text.c_str(), n, ours.data(), beyond);
                    ++compared;
                    // The table's advances with the kerning pairs applied.
                    std::vector<INT> kerned = ours;
                    int shift = 0;
                    for (int i = 0; i < n; ++i) {
                        if (i + 1 < n) {
                            auto k = kerning.find({text[size_t(i)], text[size_t(i + 1)]});
                            if (k != kerning.end()) shift += k->second;
                        }
                        kerned[size_t(i)] += shift;
                    }
                    bool latin = true;  // only characters below U+0100
                    for (wchar_t c : text) latin = latin && c < 0x100;
                    if (kerned != ours) {
                        Kerning& k = kernings[latin ? 0 : 1];
                        ++(real == ours ? k.plain : real == kerned ? k.kerned : k.neither);
                    }
                    if (real == ours) continue;
                    if (real == kerned) {
                        if (++known <= 6)
                            std::printf("KNOWN %s %s %d px: text %zu: GDI applies the kerning pairs\n", key,
                                        winapi::fonts::styleName(winapi::fonts::Style(style)), px,
                                        size_t(&text - texts.data()) + 1);
                        continue;
                    }
                    if (++differing <= 3) {
                        int at = 0;
                        while (at < n && real[size_t(at)] == ours[size_t(at)]) ++at;
                        std::printf("%s %s %d px: text %zu differs at unit %d (U+%04X): GDI %d, the table %d\n", key,
                                    winapi::fonts::styleName(winapi::fonts::Style(style)), px,
                                    size_t(&text - texts.data()) + 1, at, unsigned(text[size_t(at)]), real[size_t(at)],
                                    ours[size_t(at)]);
                        auto advance = [](const std::vector<INT>& dx, int i) {
                            return dx[size_t(i)] - (i ? dx[size_t(i - 1)] : 0);
                        };
                        for (int i = at; i < n; ++i)
                            if (advance(real, i) != advance(ours, i))
                                std::printf("    unit %d (U+%04X): advance GDI %d, the table %d, kerned %d\n", i,
                                            unsigned(text[size_t(i)]), advance(real, i), advance(ours, i),
                                            advance(kerned, i));
                    }
                }
                if (differing) {
                    std::printf("%s %s %d px: %d of %zu texts differ\n", key,
                                winapi::fonts::styleName(winapi::fonts::Style(style)), px, differing, texts.size());
                    failures += differing;
                }
                SelectObject(dc, old);
                DeleteObject(font);
            }
    }
    DeleteDC(dc);
    const char* kinds[] = {"Latin only", "mixed"};
    for (int i = 0; i < 2; ++i)
        std::printf("texts the kerning pairs change, %s: GDI without kerning %d, with it %d, neither %d\n", kinds[i],
                    kernings[i].plain, kernings[i].kerned, kernings[i].neither);
    std::printf("%d measurements compared, %d differences, %d known (kerning)\n", compared, failures, known);
    return failures == 0 ? 0 : 1;
}
