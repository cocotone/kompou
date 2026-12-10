// Win32 compatibility layer: GDI, for the text measurement of msi/Preview.cpp (`preview` and the dialog checks of
// `build`). There are no fonts here: the functions answer from the font
// width tables made on Windows (porting/common/data/fonts/, FontTable.h), embedded at configure time.
//
// The range is what Preview.cpp asks: a memory DC (CreateCompatibleDC(NULL)); fonts by a negative lfHeight (the
// character height in px), FW_NORMAL or FW_BOLD, italic or not, DEFAULT_CHARSET, nothing else set (underline and
// strike-out only change the metrics' flags); GetTextMetricsW; GetTextExtentExPointW for the advances (no
// lpnFit); GetGlyphIndicesW of the code points the tables probed. Anything else fails with ERROR_INVALID_PARAMETER.
//
// Where the tables cannot answer as Windows would, the layer measures as close as it can and notes it once on
// stderr: a face without a table (measured with Tahoma, or MS UI Gothic for a Japanese face), a height outside the
// tables' range (scaled from the nearest one), characters above U+FFFF (FontTable.h). A build without the tables
// fails CreateCompatibleDC, and Preview.cpp measures by its own estimate.
#include "FontTable.h"
#include "Internal.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <set>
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

using winapi::fonts::Face;
using winapi::fonts::Style;

struct Dc;

struct Font {
    const Face* face = nullptr;
    Style style = winapi::fonts::kRegular;
    int px = 0;       // asked for
    int tablePx = 0;  // in the table's range
    bool underline = false, strikeOut = false;
    int selected = 0;  // in how many DCs
};

struct Dc {
    Font* font = nullptr;  // null: the stock system font
};

// The stock font a new DC has selected, as SelectObject returns it (it cannot be measured here).
int g_stockFont;

std::mutex g_mutex;
std::set<Dc*> g_dcs;
std::set<Font*> g_fonts;

/// The parsed tables, by lower-case face name. Parsed on first use; a table that does not parse is a build error
/// in practice (the tests parse every table), here it is left out with a note.
const std::map<std::string, std::unique_ptr<Face>>& faces() {
    static const auto tables = [] {
        std::map<std::string, std::unique_ptr<Face>> out;
        for (size_t i = 0; i < winapi_font_table_count; ++i) {
            auto& t = winapi_font_tables[i];
            if (!t.text) continue;
            std::string error;
            auto face = Face::parse(std::string_view(t.text, t.size), error);
            if (!face) {
                winapi::noteOnce(std::string("the font width table ") + t.key + " does not parse: " + error);
                continue;
            }
            std::string key;
            for (char c : face->name()) key += char(std::tolower((unsigned char)c));
            out.emplace(key, std::move(face));
        }
        return out;
    }();
    return tables;
}

const Face* findFace(const std::string& name) {
    std::string key;
    for (char c : name) key += char(std::tolower((unsigned char)c));
    auto& all = faces();
    if (auto it = all.find(key); it != all.end()) return it->second.get();
    // No table: Japanese faces as MS UI Gothic, the others as Tahoma (a close table stands in).
    bool japanese = false;
    for (const char* word : {"gothic", "mincho", "meiryo", "yu "})
        if (key.find(word) != std::string::npos) japanese = true;
    auto it = all.find(japanese ? "ms ui gothic" : "tahoma");
    if (it == all.end()) it = all.begin();
    winapi::noteOnce("no font width table for '" + name + "': its text is measured as " + it->second->name() +
                     " (porting/README.md)");
    return it->second.get();
}

bool invalid() {
    SetLastError(ERROR_INVALID_PARAMETER);
    return false;
}

Dc* dcOf(HDC dc) {
    auto p = reinterpret_cast<Dc*>(dc);
    return g_dcs.count(p) ? p : nullptr;
}

Font* fontOf(HGDIOBJ object) {
    auto p = static_cast<Font*>(object);
    return g_fonts.count(p) ? p : nullptr;
}

/// The selected font of a DC that can be measured, or null (last error set).
Font* measurable(HDC handle) {
    Dc* dc = dcOf(handle);
    if (!dc || !dc->font) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return nullptr;
    }
    return dc->font;
}

long scaled(long v, const Font& f) {
    return f.px == f.tablePx ? v : long(std::lround(double(v) * f.px / f.tablePx));
}

} // namespace

extern "C" {

HDC WINAPI CreateCompatibleDC(HDC dc) {
    if (dc) return invalid(), nullptr;
    if (faces().empty()) {
        winapi::unimplemented("CreateCompatibleDC", "the font width tables porting/common/data/fonts/: the text "
                                                    "of the dialogs is measured by kompou's estimate");
        return nullptr;
    }
    std::lock_guard<std::mutex> lock(g_mutex);
    auto p = new Dc;
    g_dcs.insert(p);
    return reinterpret_cast<HDC>(p);
}

BOOL WINAPI DeleteDC(HDC handle) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Dc* dc = dcOf(handle);
    if (!dc) return invalid();
    if (dc->font) --dc->font->selected;
    g_dcs.erase(dc);
    delete dc;
    return TRUE;
}

HFONT WINAPI CreateFontIndirectW(const LOGFONTW* lf) {
    if (!lf || lf->lfHeight >= 0 || lf->lfWidth || lf->lfEscapement || lf->lfOrientation || lf->lfCharSet != DEFAULT_CHARSET ||
        lf->lfOutPrecision || lf->lfClipPrecision || lf->lfQuality || lf->lfPitchAndFamily ||
        (lf->lfWeight != 0 && lf->lfWeight != FW_NORMAL && lf->lfWeight != FW_BOLD) || lf->lfItalic > 1 ||
        lf->lfUnderline > 1 || lf->lfStrikeOut > 1)
        return invalid(), nullptr;
    size_t n = 0;
    while (n < LF_FACESIZE && lf->lfFaceName[n]) ++n;
    if (n == LF_FACESIZE || faces().empty()) return invalid(), nullptr;
    std::string name = winapi::toUtf8(std::wstring_view(lf->lfFaceName, n));
    auto font = std::make_unique<Font>();
    font->face = findFace(name);
    font->style = Style((lf->lfWeight == FW_BOLD ? 1 : 0) | (lf->lfItalic ? 2 : 0));
    font->px = int(-lf->lfHeight);
    font->tablePx = std::clamp(font->px, font->face->minPx(), font->face->maxPx());
    if (font->tablePx != font->px)
        winapi::noteOnce("the font width table of " + font->face->name() + " has " + std::to_string(font->face->minPx()) +
                         " to " + std::to_string(font->face->maxPx()) + " px: " + std::to_string(font->px) +
                         " px is scaled from " + std::to_string(font->tablePx) + " px (porting/README.md)");
    font->underline = lf->lfUnderline;
    font->strikeOut = lf->lfStrikeOut;
    std::lock_guard<std::mutex> lock(g_mutex);
    auto p = font.release();
    g_fonts.insert(p);
    return reinterpret_cast<HFONT>(p);
}

HGDIOBJ WINAPI SelectObject(HDC handle, HGDIOBJ object) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Dc* dc = dcOf(handle);
    Font* font = fontOf(object);
    if (!dc || (!font && object != &g_stockFont)) return invalid(), nullptr;
    HGDIOBJ previous = dc->font ? static_cast<HGDIOBJ>(dc->font) : static_cast<HGDIOBJ>(&g_stockFont);
    if (dc->font) --dc->font->selected;
    dc->font = font;
    if (font) ++font->selected;
    return previous;
}

BOOL WINAPI DeleteObject(HGDIOBJ object) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Font* font = fontOf(object);
    // Windows does not delete an object still selected into a DC.
    if (!font || font->selected) return invalid();
    g_fonts.erase(font);
    delete font;
    return TRUE;
}

BOOL WINAPI GetTextMetricsW(HDC handle, LPTEXTMETRICW tm) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!tm) return invalid();
    Font* f = measurable(handle);
    if (!f) return FALSE;
    auto& m = f->face->metrics(f->style, f->tablePx);
    tm->tmHeight = scaled(m[0], *f);
    tm->tmAscent = scaled(m[1], *f);
    tm->tmDescent = scaled(m[2], *f);
    tm->tmInternalLeading = scaled(m[3], *f);
    tm->tmExternalLeading = scaled(m[4], *f);
    tm->tmAveCharWidth = scaled(m[5], *f);
    tm->tmMaxCharWidth = scaled(m[6], *f);
    tm->tmWeight = m[7];
    tm->tmOverhang = m[8];
    tm->tmDigitizedAspectX = m[9];
    tm->tmDigitizedAspectY = m[10];
    tm->tmFirstChar = WCHAR(m[11]);
    tm->tmLastChar = WCHAR(m[12]);
    tm->tmDefaultChar = WCHAR(m[13]);
    tm->tmBreakChar = WCHAR(m[14]);
    tm->tmItalic = BYTE(m[15]);
    tm->tmUnderlined = f->underline;
    tm->tmStruckOut = f->strikeOut;
    tm->tmPitchAndFamily = BYTE(m[18]);
    tm->tmCharSet = BYTE(m[19]);
    return TRUE;
}

BOOL WINAPI GetTextExtentExPointW(HDC handle, LPCWSTR string, int count, int maxExtent, LPINT fit, LPINT dx,
                                  LPSIZE size) {
    (void)maxExtent;  // without lpnFit, Windows ignores it
    std::lock_guard<std::mutex> lock(g_mutex);
    Font* f = measurable(handle);
    if (!f) return FALSE;
    if (fit || count < 0 || (count > 0 && !string) || !size) return invalid();
    std::vector<int> cumulative(size_t(count), 0);
    bool beyondBmp = false;
    f->face->extents(f->style, f->tablePx, string, count, cumulative.data(), beyondBmp);
    if (beyondBmp)
        winapi::noteOnce("characters beyond U+FFFF are measured as U+1F600 (as U+20000 in planes 2 and 3) "
                         "(porting/README.md)");
    for (auto& v : cumulative) v = int(scaled(v, *f));
    if (dx) std::copy(cumulative.begin(), cumulative.end(), dx);
    size->cx = count ? cumulative.back() : 0;
    size->cy = scaled(f->face->metrics(f->style, f->tablePx)[0], *f);
    return TRUE;
}

DWORD WINAPI GetGlyphIndicesW(HDC handle, LPCWSTR string, int count, WORD* glyphs, DWORD flags) {
    std::lock_guard<std::mutex> lock(g_mutex);
    Font* f = measurable(handle);
    if (!f) return GDI_ERROR;
    if (flags != GGI_MARK_NONEXISTING_GLYPHS || count < 0 || (count && (!string || !glyphs)))
        return invalid(), GDI_ERROR;
    for (int i = 0; i < count; ++i) {
        uint16_t glyph = 0;
        if (!f->face->probe(uint32_t(string[i]), glyph)) return invalid(), GDI_ERROR;
        glyphs[i] = glyph;
    }
    return DWORD(count);
}

} // extern "C"
