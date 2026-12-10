// Tests of the layer's GDI (porting/common/winapi/src/Gdi.cpp, FontTable.cpp):
// the table format on a small fixture, then the GDI functions of Preview.cpp against the tables this build
// embeds (porting/common/data/fonts/), or, without tables, that CreateCompatibleDC says so. Whether the tables agree
// with Windows is the Windows job's comparison (porting/common/tests/windows/gdi_compare.cpp).
//
//   kompou_gdi_tests <fixtures dir>
#include "../winapi/src/FontTable.h"

#include <windows.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
struct winapi_font_table {
    const char* key;
    const char* text;
    size_t size;
};
extern const winapi_font_table winapi_font_tables[];
extern const size_t winapi_font_table_count;
}

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        ++g_checks;                                                                       \
        if (!(cond)) {                                                                    \
            ++g_failures;                                                                 \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                 \
    } while (0)

using winapi::fonts::Face;

std::vector<int> extents(const Face& face, winapi::fonts::Style style, int px, const std::u32string& s, bool* beyond = nullptr) {
    std::vector<int> dx(s.size());
    bool b = false;
    face.extents(style, px, s.data(), int(s.size()), dx.data(), b);
    if (beyond) *beyond = b;
    return dx;
}

void testFormat(const std::string& fixtures) {
    std::ifstream in(fixtures + "/font-table.txt", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    std::string text = ss.str();
    std::string error;
    auto face = Face::parse(text, error);
    CHECK(face != nullptr);
    if (!face) {
        std::fprintf(stderr, "font-table.txt: %s\n", error.c_str());
        return;
    }
    CHECK(face->name() == "Test Face");
    CHECK(face->minPx() == 10 && face->maxPx() == 11);
    CHECK(face->metrics(winapi::fonts::kRegular, 11)[0] == 13);
    CHECK(face->metrics(winapi::fonts::kBoldItalic, 10)[7] == 700);

    // "AB" are class 1, "a" class 0; cumulative.
    CHECK((extents(*face, winapi::fonts::kRegular, 10, U"aAB") == std::vector<int>{4, 10, 16}));
    CHECK((extents(*face, winapi::fonts::kRegular, 11, U"aAB") == std::vector<int>{5, 11, 17}));
    CHECK((extents(*face, winapi::fonts::kBold, 10, U"aA") == std::vector<int>{5, 12}));
    // `same`: italic has regular's advances.
    CHECK((extents(*face, winapi::fonts::kItalic, 11, U"aA") == std::vector<int>{5, 11}));
    CHECK((extents(*face, winapi::fonts::kBoldItalic, 11, U"aA") == std::vector<int>{6, 13}));
    // Ideographs (class 2 from U+3000).
    CHECK((extents(*face, winapi::fonts::kRegular, 11, U"\x4E00") == std::vector<int>{11}));

    // Beyond U+FFFF: a code point (wchar_t of 32 bits) takes its plane's pair whole; UTF-16 units of a pair take
    // one each; a lone surrogate is a unit of its own.
    bool beyond = false;
    CHECK((extents(*face, winapi::fonts::kRegular, 10, U"a\U0001F600", &beyond) == std::vector<int>{4, 11}));
    CHECK(beyond);
    CHECK((extents(*face, winapi::fonts::kRegular, 10, U"\U00020000\U0003000A") == std::vector<int>{10, 20}));
    CHECK((extents(*face, winapi::fonts::kRegular, 10, U"\U000E0001") == std::vector<int>{7}));
    std::u32string pair{0xD83D, 0xDE00};
    CHECK((extents(*face, winapi::fonts::kRegular, 11, pair, &beyond) == std::vector<int>{8, 8}));
    std::u32string lone{0xD83D, U'a'};
    CHECK((extents(*face, winapi::fonts::kRegular, 11, lone, &beyond) == std::vector<int>{5, 10}));
    CHECK(!beyond);

    uint16_t glyph = 0;
    CHECK(face->probe(0x4E00, glyph) && glyph == 0xFFFF);
    CHECK(!face->probe(0x4E01, glyph));

    // Broken tables fail with the line.
    auto broken = [&](const std::string& from, const std::string& to) {
        std::string t = text;
        size_t at = t.find(from);
        if (at == std::string::npos) return false;
        t.replace(at, from.size(), to);
        std::string why;
        return Face::parse(t, why) == nullptr && !why.empty();
    };
    CHECK(broken("kompou-font-widths 1", "kompou-font-widths 2"));
    CHECK(broken("end\n", ""));
    CHECK(broken("class 2 10 11", "class 3 10 11"));      // ids in order
    CHECK(broken("class 1 6 6", "class 1 6"));            // one width per px
    CHECK(broken("run 0 0\nrun 41 1", "run 41 1"));       // from 0
    CHECK(broken("run 41 1\nrun 5b 0", "run 5b 0\nrun 41 1"));  // in order
    CHECK(broken("run 3000 2", "run 3000 9"));            // a known class
    CHECK(broken("tm 11 13 11", "tm 12 13 11"));          // px in order
    CHECK(broken("high 2 9 10\n", ""));                    // both planes
    CHECK(broken("same bold\n", "same bold-italic\n"));   // an earlier style
    CHECK(broken("style bold-italic", "style bold"));     // each style once
}

std::wstring w(const char* s) {
    std::wstring out;
    while (*s) out += wchar_t((unsigned char)*s++);
    return out;
}

HFONT font(const std::wstring& face, int px, bool bold = false, bool italic = false) {
    LOGFONTW lf{};
    lf.lfHeight = -px;
    lf.lfWeight = bold ? FW_BOLD : FW_NORMAL;
    lf.lfItalic = italic;
    lf.lfCharSet = DEFAULT_CHARSET;
    std::wcsncpy(lf.lfFaceName, face.c_str(), LF_FACESIZE - 1);
    return CreateFontIndirectW(&lf);
}

void testWithoutTables() {
    SetLastError(0);
    CHECK(CreateCompatibleDC(nullptr) == nullptr);
    CHECK(GetLastError() == ERROR_CALL_NOT_IMPLEMENTED);
    CHECK(font(L"Tahoma", 11) == nullptr);
}

void testWithTables() {
    CHECK(CreateCompatibleDC(reinterpret_cast<HDC>(1)) == nullptr);  // only memory DCs of the screen
    HDC dc = CreateCompatibleDC(nullptr);
    CHECK(dc != nullptr);
    if (!dc) return;
    const std::u32string sample = U"Welcome to the Setup Wizard \x65E5\x672C\x8A9E \x00E9\x00DF 0123";
    std::wstring wide(sample.begin(), sample.end());

    for (size_t t = 0; t < winapi_font_table_count; ++t) {
        std::string error;
        auto face = Face::parse(std::string_view(winapi_font_tables[t].text, winapi_font_tables[t].size), error);
        CHECK(face != nullptr);
        if (!face) {
            std::fprintf(stderr, "%s: %s\n", winapi_font_tables[t].key, error.c_str());
            continue;
        }
        std::wstring name = w(face->name().c_str());
        for (int style = 0; style < 4; ++style)
            for (int px : {face->minPx(), 11, 16, face->maxPx()}) {
                auto s = winapi::fonts::Style(style);
                HFONT f = font(name, px, style & 1, style & 2);
                CHECK(f != nullptr);
                HGDIOBJ old = SelectObject(dc, f);
                CHECK(old != nullptr);
                TEXTMETRICW tm{};
                CHECK(GetTextMetricsW(dc, &tm));
                auto& m = face->metrics(s, px);
                CHECK(tm.tmHeight == m[0] && tm.tmAscent == m[1] && tm.tmDescent == m[2] && tm.tmWeight == m[7]);
                std::vector<INT> dx(wide.size());
                SIZE size{};
                CHECK(GetTextExtentExPointW(dc, wide.c_str(), int(wide.size()), 0, nullptr, dx.data(), &size));
                CHECK(std::vector<int>(dx.begin(), dx.end()) == extents(*face, s, px, sample));
                CHECK(size.cx == dx.back() && size.cy == tm.tmHeight);
                CHECK(DeleteObject(f) == FALSE);  // still selected
                CHECK(SelectObject(dc, old) == f);
                CHECK(DeleteObject(f));
            }

        // The face name is matched without case; U+4E00 is the probe Preview.cpp asks for.
        std::wstring upper;
        for (wchar_t c : name) upper += wchar_t(c >= 'a' && c <= 'z' ? c - 32 : c);
        HFONT f = font(upper, 13);
        HGDIOBJ old = SelectObject(dc, f);
        wchar_t probe = 0x4E00;
        WORD glyph = 0;
        uint16_t expected = 0;
        CHECK(face->probe(0x4E00, expected));
        CHECK(GetGlyphIndicesW(dc, &probe, 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) == 1 && glyph == expected);
        wchar_t other = L'A';
        CHECK(GetGlyphIndicesW(dc, &other, 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) == GDI_ERROR);  // not probed
        CHECK(GetGlyphIndicesW(dc, &probe, 1, &glyph, 0) == GDI_ERROR);  // only with GGI_MARK_NONEXISTING_GLYPHS

        // Above the range: scaled from the largest height.
        HFONT big = font(name, face->maxPx() * 2);
        SelectObject(dc, big);
        TEXTMETRICW tm{};
        CHECK(GetTextMetricsW(dc, &tm));
        CHECK(tm.tmHeight == face->metrics(winapi::fonts::kRegular, face->maxPx())[0] * 2);
        SelectObject(dc, old);
        DeleteObject(big);
        DeleteObject(f);
    }

    // A face without a table is measured as Tahoma (the note is on stderr).
    for (size_t t = 0; t < winapi_font_table_count; ++t) {
        if (std::strcmp(winapi_font_tables[t].key, "tahoma") != 0) continue;
        std::string error;
        auto tahoma = Face::parse(std::string_view(winapi_font_tables[t].text, winapi_font_tables[t].size), error);
        HFONT f = font(L"No Such Face", 11);
        HGDIOBJ old = SelectObject(dc, f);
        std::vector<INT> dx(wide.size());
        SIZE size{};
        CHECK(GetTextExtentExPointW(dc, wide.c_str(), int(wide.size()), 0, nullptr, dx.data(), &size));
        CHECK(tahoma && std::vector<int>(dx.begin(), dx.end()) == extents(*tahoma, winapi::fonts::kRegular, 11, sample));
        SelectObject(dc, old);
        DeleteObject(f);
    }

    // Out of the range: a positive height, other weights and character sets, lpnFit; the stock font.
    LOGFONTW lf{};
    lf.lfHeight = 11;
    lf.lfCharSet = DEFAULT_CHARSET;
    std::wcsncpy(lf.lfFaceName, L"Tahoma", LF_FACESIZE - 1);
    SetLastError(0);
    CHECK(CreateFontIndirectW(&lf) == nullptr && GetLastError() == ERROR_INVALID_PARAMETER);
    lf.lfHeight = -11;
    lf.lfWeight = 500;
    CHECK(CreateFontIndirectW(&lf) == nullptr);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = 128;  // SHIFTJIS_CHARSET
    CHECK(CreateFontIndirectW(&lf) == nullptr);
    TEXTMETRICW tm{};
    CHECK(!GetTextMetricsW(dc, &tm));  // the stock font is not measured here
    HFONT f = font(L"Tahoma", 11);
    HGDIOBJ old = SelectObject(dc, f);
    INT fit = 0;
    SIZE size{};
    CHECK(!GetTextExtentExPointW(dc, L"abc", 3, 10, &fit, nullptr, &size));
    CHECK(GetTextExtentExPointW(dc, L"", 0, 0, nullptr, nullptr, &size) && size.cx == 0 && size.cy > 0);
    CHECK(SelectObject(dc, reinterpret_cast<HGDIOBJ>(&fit)) == nullptr);  // not an object
    SelectObject(dc, old);
    DeleteObject(f);
    CHECK(DeleteDC(dc));
    CHECK(!DeleteDC(dc));
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: kompou_gdi_tests <fixtures dir>\n");
        return 2;
    }
    testFormat(argv[1]);
    if (winapi_font_table_count > 0)
        testWithTables();
    else
        testWithoutTables();
    std::printf("%d checks, %d failures (%zu font tables)\n", g_checks, g_failures, size_t(winapi_font_table_count));
    return g_failures == 0 ? 0 : 1;
}
