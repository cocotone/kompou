#include "msi/Preview.h"

#include "core/Diagnostics.h"
#include "core/Paths.h"
#include "core/Text.h"
#include "msi/Dump.h"
#include "msi/MsiHandle.h"

#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace kompou::msi {

// =================================================================== conditions
namespace {

/// Recursive-descent evaluator for the condition syntax (reference: "Conditional Statement Syntax").
class ConditionParser {
public:
    ConditionParser(const std::string& text, const std::map<std::string, std::string>& props, const ConditionStates& st)
        : s(text), p(props), states(st) {}

    bool parse() {
        if (trim(s).empty()) return true;
        bool v = imp();
        return v;
    }

private:
    struct Value {
        bool isString = false;  // string literal or property (vs integer literal)
        std::string text;
        bool known = true;      // false for an absent property
    };

    const std::string& s;
    const std::map<std::string, std::string>& p;
    const ConditionStates& states;
    size_t i = 0;
    int depth = 0;  // of parentheses

    static std::string trim(const std::string& x) {
        size_t a = x.find_first_not_of(" \t\r\n"), b = x.find_last_not_of(" \t\r\n");
        return a == std::string::npos ? std::string() : x.substr(a, b - a + 1);
    }
    void ws() {
        while (i < s.size() && isspace((unsigned char)s[i])) ++i;
    }
    bool keyword(const char* k) {
        ws();
        size_t n = strlen(k);
        if (s.size() - i < n || !iequals(s.substr(i, n), k)) return false;
        if (i + n < s.size() && (isalnum((unsigned char)s[i + n]) || s[i + n] == '_' || s[i + n] == '.')) return false;
        i += n;
        return true;
    }
    bool imp() {
        bool a = eqv();
        while (keyword("IMP")) a = !a || eqv();
        return a;
    }
    bool eqv() {
        bool a = xorExpr();
        while (keyword("EQV")) a = a == xorExpr();
        return a;
    }
    bool xorExpr() {
        bool a = orExpr();
        while (keyword("XOR")) a = a != orExpr();
        return a;
    }
    bool orExpr() {
        bool a = andExpr();
        while (keyword("OR")) {
            bool b = andExpr();
            a = a || b;
        }
        return a;
    }
    bool andExpr() {
        bool a = notExpr();
        while (keyword("AND")) {
            bool b = notExpr();
            a = a && b;
        }
        return a;
    }
    bool notExpr() {
        bool negate = false;
        while (keyword("NOT")) negate = !negate;
        return comparison() != negate;
    }
    Value value() {
        ws();
        Value v;
        if (i < s.size() && s[i] == '"') {
            size_t j = s.find('"', i + 1);
            if (j == std::string::npos) j = s.size();
            v.isString = true;
            v.text = s.substr(i + 1, j - i - 1);
            i = std::min(s.size(), j + 1);
            return v;
        }
        size_t start = i;
        if (i < s.size() && (s[i] == '-' || isdigit((unsigned char)s[i]))) {
            ++i;
            while (i < s.size() && isdigit((unsigned char)s[i])) ++i;
            v.text = s.substr(start, i - start);
            return v;
        }
        // property, %ENV, $component, ?component, &feature, !feature
        if (i < s.size() && strchr("%$?&!", s[i])) ++i;
        while (i < s.size() && (isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '.')) ++i;
        std::string name = s.substr(start, i - start);
        v.isString = true;
        if (name.empty()) {
            if (i < s.size()) ++i;  // skip an unexpected character
            v.known = false;
            return v;
        }
        if (name[0] == '$' || name[0] == '?' || name[0] == '&' || name[0] == '!') {
            v.isString = false;
            v.text = std::to_string(name[0] == '&' || name[0] == '$' ? states.action : states.installed);
            return v;
        }
        auto it = p.find(name[0] == '%' ? name : name);
        if (it == p.end() || it->second.empty()) v.known = false;
        else v.text = it->second;
        return v;
    }
    static bool isInt(const std::string& t, long long& out) {
        if (t.empty() || t.size() > 18) return false;
        size_t k = t[0] == '-' ? 1 : 0;
        if (k == t.size()) return false;
        for (size_t j = k; j < t.size(); ++j)
            if (!isdigit((unsigned char)t[j])) return false;
        out = std::stoll(t);
        return true;
    }
    bool comparison() {
        ws();
        if (i < s.size() && s[i] == '(') {
            ++i;
            if (depth == 200) {  // no condition of a real package: its rest is not evaluated, so that the stack holds
                i = s.size();
                return false;
            }
            ++depth;
            bool v = imp();
            --depth;
            ws();
            if (i < s.size() && s[i] == ')') ++i;
            return v;
        }
        Value a = value();
        ws();
        static const char* ops[] = {"<>", "<=", ">=", "><", "<<", ">>", "=", "<", ">"};
        bool icase = false;
        if (i < s.size() && s[i] == '~') {
            icase = true;
            ++i;
        }
        std::string op;
        for (auto o : ops)
            if (s.compare(i, strlen(o), o) == 0) {
                op = o;
                break;
            }
        if (op.empty()) return a.known && !a.text.empty();  // a value alone: true when set
        i += op.size();
        Value b = value();
        std::string x = a.text, y = b.text;
        long long xi = 0, yi = 0;
        bool xInt = isInt(x, xi), yInt = isInt(y, yi);
        if (xInt && yInt && !(a.isString && !a.known) && !(b.isString && !b.known)) {
            if (op == "=") return xi == yi;
            if (op == "<>") return xi != yi;
            if (op == "<") return xi < yi;
            if (op == ">") return xi > yi;
            if (op == "<=") return xi <= yi;
            if (op == ">=") return xi >= yi;
            if (op == "><") return (xi & yi) != 0;
            return false;
        }
        // An integer compared with a non-integer string: only <> is true.
        if ((!a.isString && !yInt && b.known) || (!b.isString && !xInt && a.known)) return op == "<>";
        if (icase) {
            x = toLowerAscii(x);
            y = toLowerAscii(y);
        }
        if (op == "=") return x == y;
        if (op == "<>") return x != y;
        if (op == "<") return x < y;
        if (op == ">") return x > y;
        if (op == "<=") return x <= y;
        if (op == ">=") return x >= y;
        if (op == "><") return x.find(y) != std::string::npos;
        if (op == "<<") return startsWith(x, y);
        if (op == ">>") return endsWith(x, y);
        return false;
    }
};

} // namespace

bool evaluateCondition(const std::string& condition, const std::map<std::string, std::string>& props) {
    return ConditionParser(condition, props, ConditionStates{}).parse();
}

bool evaluateCondition(const std::string& condition, const std::map<std::string, std::string>& props,
                       const ConditionStates& states) {
    return ConditionParser(condition, props, states).parse();
}

bool previewStateProperties(const std::string& state, std::map<std::string, std::string>& props) {
    if (state == "change") props = {{"Installed", "1"}, {"KompouUIMode", "Change"}};
    else if (state == "repair") props = {{"Installed", "1"}, {"KompouUIMode", "Repair"}};
    else if (state == "remove") props = {{"Installed", "1"}, {"KompouUIMode", "Remove"}, {"REMOVE", "ALL"}};
    else if (state == "resume") props = {{"Installed", "1"}, {"RESUME", "1"}};
    else if (state == "install") props.clear();
    else return false;
    return true;
}

// =================================================================== rendering
namespace {

constexpr double kTitleBar = 30;
/// The 1 px window frame to the left of the client area: the controls start inside it, so a bitmap at
/// X 0 (a banner, the side picture of the welcome page) does not cover the frame.
constexpr double kFrame = 1;

/// The display scale the dialogs are laid out for. An installer unit is 1/12 of the height of the
/// 10-point MS Sans Serif font: 16 / 12 = 4/3 px at 96 DPI. At another DPI the controls and fonts are
/// laid out in the pixels of that DPI, and the picture is drawn at the 96 DPI size (`k`).
struct DpiScale {
    int dpi = 96;
    double unit = 4.0 / 3.0;  // px per installer unit at `dpi`
    double k = 1;             // px at `dpi` -> px of the picture
};
thread_local DpiScale g_scale;

DpiScale dpiScale(int dpi) {
    DpiScale s;
    s.dpi = dpi;
    if (dpi == 96) return s;
    s.unit = 4.0 / 3.0 * dpi / 96.0;
    if (HDC dc = CreateCompatibleDC(nullptr)) {
        LOGFONTW lf{};
        lf.lfHeight = -MulDiv(10, dpi, 72);
        lf.lfCharSet = DEFAULT_CHARSET;
        wcsncpy_s(lf.lfFaceName, L"MS Sans Serif", _TRUNCATE);
        if (HFONT f = CreateFontIndirectW(&lf)) {
            HGDIOBJ old = SelectObject(dc, f);
            TEXTMETRICW tm{};
            if (GetTextMetricsW(dc, &tm) && tm.tmHeight > 0) s.unit = tm.tmHeight / 12.0;
            SelectObject(dc, old);
            DeleteObject(f);
        }
        DeleteDC(dc);
    }
    s.k = (4.0 / 3.0) / s.unit;
    return s;
}

/// Installer units -> pixels of the picture: rounded down for every position and size separately,
/// as Windows Installer places the controls (at the DPI of g_scale).
double du(const std::string& v) { return std::floor(std::atof(v.c_str()) * g_scale.unit + 1e-6) * g_scale.k; }

/// Sets g_scale for the lifetime of the object.
struct ScaleFor {
    DpiScale saved = g_scale;
    explicit ScaleFor(int dpi) { g_scale = dpiScale(dpi); }
    ~ScaleFor() { g_scale = saved; }
};

std::string esc(const std::string& t) {
    std::string o;
    for (char c : t) {
        if (c == '&') o += "&amp;";
        else if (c == '<') o += "&lt;";
        else if (c == '>') o += "&gt;";
        else if (c == '"') o += "&quot;";
        else o += c;
    }
    return o;
}

std::string num(double v) {
    char b[32];
    snprintf(b, sizeof b, "%.1f", v);
    std::string s = b;
    if (endsWith(s, ".0")) s.resize(s.size() - 2);
    return s;
}

std::string base64(const std::string& in) {
    static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    for (; i + 2 < in.size(); i += 3) {
        unsigned v = (unsigned char)in[i] << 16 | (unsigned char)in[i + 1] << 8 | (unsigned char)in[i + 2];
        out += t[v >> 18];
        out += t[(v >> 12) & 63];
        out += t[(v >> 6) & 63];
        out += t[v & 63];
    }
    if (i < in.size()) {
        unsigned v = (unsigned char)in[i] << 16 | (i + 1 < in.size() ? (unsigned char)in[i + 1] << 8 : 0);
        out += t[v >> 18];
        out += t[(v >> 12) & 63];
        out += i + 1 < in.size() ? t[(v >> 6) & 63] : '=';
        out += '=';
    }
    return out;
}

template <class T>
struct Com {
    T* p = nullptr;
    ~Com() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
};

/// BMP (or any WIC-readable image) -> data: URI, PNG-encoded when WIC is available.
std::string imageDataUri(const std::string& bytes) {
    HRESULT init = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    std::string png;
    do {
        Com<IWICImagingFactory> f;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put())))) break;
        Com<IWICStream> in;
        if (FAILED(f->CreateStream(in.put())) ||
            FAILED(in->InitializeFromMemory((BYTE*)bytes.data(), DWORD(bytes.size()))))
            break;
        Com<IWICBitmapDecoder> dec;
        if (FAILED(f->CreateDecoderFromStream(in.p, nullptr, WICDecodeMetadataCacheOnDemand, dec.put()))) break;
        Com<IWICBitmapFrameDecode> frame;
        if (FAILED(dec->GetFrame(0, frame.put()))) break;
        Com<IStream> out;
        if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, out.put()))) break;
        Com<IWICBitmapEncoder> enc;
        if (FAILED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.put())) ||
            FAILED(enc->Initialize(out.p, WICBitmapEncoderNoCache)))
            break;
        Com<IWICBitmapFrameEncode> fe;
        if (FAILED(enc->CreateNewFrame(fe.put(), nullptr)) || FAILED(fe->Initialize(nullptr))) break;
        UINT w = 0, h = 0;
        frame->GetSize(&w, &h);
        fe->SetSize(w, h);
        WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
        fe->SetPixelFormat(&fmt);
        if (FAILED(fe->WriteSource(frame.p, nullptr)) || FAILED(fe->Commit()) || FAILED(enc->Commit())) break;
        STATSTG st{};
        out->Stat(&st, STATFLAG_NONAME);
        LARGE_INTEGER zero{};
        out->Seek(zero, STREAM_SEEK_SET, nullptr);
        png.resize(size_t(st.cbSize.QuadPart));
        ULONG read = 0;
        out->Read(png.data(), ULONG(png.size()), &read);
        png.resize(read);
    } while (false);
    if (SUCCEEDED(init)) CoUninitialize();
    if (!png.empty()) return "data:image/png;base64," + base64(png);
    return "data:image/bmp;base64," + base64(bytes);
}

struct Style {
    std::string face = "Tahoma";
    double size = 8;  // points
    bool bold = false, italic = false, underline = false;
    std::string color;  // "#rrggbb" or empty

    bool operator==(const Style& o) const {
        return face == o.face && size == o.size && bold == o.bold && italic == o.italic && underline == o.underline &&
               color == o.color;
    }
};

/// Pixel height of a font at the DPI of g_scale, rounded as Windows Installer creates its fonts
/// (8 pt -> 11 px at 96 DPI).
int fontPx(double points) { return int(std::lround(points * g_scale.dpi / 72.0)); }

/// Fonts and text measurement as Windows draws the dialogs: GDI at 96 DPI. With the fonts of the package
/// installed, line heights and line breaks come out as on the real dialog.
class Gdi {
public:
    /// Metrics in px of the picture (g_scale.k); `px` is the height the font is created with.
    struct Font {
        HFONT handle = nullptr;
        int px = 11;
        double ascent = 11, height = 13;
        bool cjk = false;  // a Chinese, Japanese or Korean font
    };

    Gdi() : dc(CreateCompatibleDC(nullptr)) {}
    ~Gdi() {
        for (auto& [key, f] : fonts)
            if (f.handle) DeleteObject(f.handle);
        if (dc) DeleteDC(dc);
    }
    Gdi(const Gdi&) = delete;
    Gdi& operator=(const Gdi&) = delete;

    const Font& font(const Style& st) {
        int px = fontPx(st.size);
        std::string key = st.face + "|" + std::to_string(px) + (st.bold ? "b" : "") + (st.italic ? "i" : "") +
                          (st.underline ? "u" : "");
        if (auto it = fonts.find(key); it != fonts.end()) return it->second;
        LOGFONTW lf{};
        lf.lfHeight = -px;
        lf.lfWeight = st.bold ? FW_BOLD : FW_NORMAL;
        lf.lfItalic = st.italic;
        lf.lfUnderline = st.underline;
        lf.lfCharSet = DEFAULT_CHARSET;
        wcsncpy_s(lf.lfFaceName, widen(st.face).c_str(), _TRUNCATE);
        Font f;
        f.px = px;
        f.ascent = px * g_scale.k;
        f.height = (px + (px + 4) / 5) * g_scale.k;
        f.handle = CreateFontIndirectW(&lf);
        if (dc && f.handle) {
            HGDIOBJ old = SelectObject(dc, f.handle);
            TEXTMETRICW tm{};
            if (GetTextMetricsW(dc, &tm)) {
                f.ascent = tm.tmAscent * g_scale.k;
                f.height = tm.tmHeight * g_scale.k;
                // A CJK font has the ideographs itself (tmCharSet follows the system locale, and font linking
                // draws them with Latin fonts too).
                wchar_t probe = 0x4E00;
                WORD glyph = 0xFFFF;
                f.cjk = GetGlyphIndicesW(dc, &probe, 1, &glyph, GGI_MARK_NONEXISTING_GLYPHS) != GDI_ERROR && glyph != 0xFFFF;
            }
            SelectObject(dc, old);
        }
        return fonts.emplace(key, f).first->second;
    }

    /// Advance width (px of the picture) of each UTF-16 unit of `s`.
    std::vector<double> advances(const Font& f, const std::wstring& s) {
        std::vector<double> adv(s.size(), 0);
        if (s.empty()) return adv;
        if (!dc || !f.handle) {
            for (size_t i = 0; i < s.size(); ++i) adv[i] = (s[i] >= 0x2E80 ? f.px : f.px * 11 / 20) * g_scale.k;
            return adv;
        }
        std::vector<INT> cum(s.size(), 0);
        SIZE size{};
        HGDIOBJ old = SelectObject(dc, f.handle);
        GetTextExtentExPointW(dc, s.c_str(), int(s.size()), 0, nullptr, cum.data(), &size);
        SelectObject(dc, old);
        for (size_t i = 0; i < s.size(); ++i) adv[i] = (cum[i] - (i ? cum[i - 1] : 0)) * g_scale.k;
        return adv;
    }

    double width(const Font& f, const std::wstring& s) {
        double w = 0;
        for (double a : advances(f, s)) w += a;
        return w;
    }

private:
    HDC dc;
    std::map<std::string, Font> fonts;
};

/// A run of text in one style (an index into the style list of the text).
struct Piece {
    std::wstring text;
    int style = 0;
};

/// One laid-out line: pieces without the trailing spaces, their widths, and the line metrics.
struct Line {
    std::vector<Piece> pieces;
    std::vector<double> widths;
    double width = 0, ascent = 0, height = 0;
};

bool isCjk(wchar_t c) {
    return (c >= 0x2E80 && c <= 0x9FFF) || (c >= 0xAC00 && c <= 0xD7AF) || (c >= 0xF900 && c <= 0xFAFF) ||
           (c >= 0xFF00 && c <= 0xFFEF);
}

/// Line breaking as DrawText (DT_WORDBREAK) does it: after spaces, and between CJK characters except
/// before closing punctuation or after an opening bracket.
bool canBreakBefore(const std::wstring& s, size_t k) {
    wchar_t a = s[k - 1], b = s[k];
    if (b == L' ') return false;
    if (a == L' ') return true;
    if (b >= 0xDC00 && b <= 0xDFFF) return false;  // inside a surrogate pair
    if (!isCjk(a) && !isCjk(b)) return false;
    static const wchar_t* noStart = L"\x3001\x3002\xFF0C\xFF0E\x30FB\xFF1A\xFF1B\xFF1F\xFF01\x300D\x300F\xFF09\x3011\x3015"
                                    L"\x3009\x300B\xFF3D\xFF5D,.)]}!?:;";
    static const wchar_t* noEnd = L"\x300C\x300E\xFF08\x3010\x3014\x3008\x300A\xFF3B\xFF5B([{";
    return !wcschr(noStart, b) && !wcschr(noEnd, a);
}

/// Lays out styled text: paragraphs at '\n', and (with `wrap`) greedy line breaking within `maxWidth` px.
/// `richEdit`: lines as the rich edit control spaces them, which gives CJK fonts 4/3 of their height.
std::vector<Line> layout(Gdi& gdi, const std::vector<Style>& styles, const std::vector<Piece>& input, double maxWidth,
                         bool wrap, bool richEdit = false) {
    std::wstring s;
    std::vector<int> st;
    for (auto& p : input)
        for (wchar_t c : p.text)
            if (c != L'\r') {
                s += c == L'\t' ? L' ' : c;
                st.push_back(p.style);
            }
    std::vector<double> adv(s.size(), 0);
    for (size_t i = 0; i < s.size();) {
        size_t j = i;
        while (j < s.size() && st[j] == st[i] && s[j] != L'\n') ++j;
        if (j == i) {
            ++i;
            continue;
        }
        auto a = gdi.advances(gdi.font(styles[st[i]]), s.substr(i, j - i));
        std::copy(a.begin(), a.end(), adv.begin() + long(i));
        i = j;
    }

    std::vector<Line> lines;
    auto emit = [&](size_t from, size_t to, int paragraphStyle) {
        while (to > from && s[to - 1] == L' ') --to;
        Line line;
        double descent = 0;
        auto use = [&](int k) {
            auto& f = gdi.font(styles[size_t(k)]);
            // In px of the DPI: the rich edit control rounds the CJK line height.
            int height = int(std::lround(f.height / g_scale.k));
            int extra = richEdit && f.cjk ? (height * 4 + 1) / 3 - height : 0;
            line.ascent = std::max(line.ascent, f.ascent + (extra / 2) * g_scale.k);
            descent = std::max(descent, f.height - f.ascent + (extra - extra / 2) * g_scale.k);
        };
        if (from == to) use(paragraphStyle);
        for (size_t i = from; i < to;) {
            size_t j = i;
            double w = 0;
            while (j < to && st[j] == st[i]) w += adv[j++];
            line.pieces.push_back({s.substr(i, j - i), st[i]});
            line.widths.push_back(w);
            line.width += w;
            use(st[i]);
            i = j;
        }
        line.height = line.ascent + descent;
        lines.push_back(std::move(line));
    };

    size_t p = 0;
    for (;;) {
        size_t e = s.find(L'\n', p);
        if (e == std::wstring::npos) e = s.size();
        int paragraphStyle = p < st.size() ? st[p] : (st.empty() ? 0 : st.back());
        if (!wrap || e == p) emit(p, e, paragraphStyle);
        else
            for (size_t pos = p; pos < e;) {
                size_t best = 0;
                double w = 0, trimmed = 0;
                for (size_t i = pos; i < e; ++i) {
                    w += adv[i];
                    if (s[i] != L' ') trimmed = w;
                    if (trimmed > maxWidth + 1e-6) break;
                    if (i + 1 == e || canBreakBefore(s, i + 1)) best = i + 1;
                }
                if (best == 0) {  // a word wider than the line is broken between characters
                    best = pos + 1;
                    double ww = adv[pos];
                    while (best < e && (ww + adv[best] <= maxWidth + 1e-6 || (s[best] >= 0xDC00 && s[best] <= 0xDFFF)))
                        ww += adv[best++];
                }
                emit(pos, best, st[pos]);
                pos = best;
            }
        if (e >= s.size()) break;
        p = e + 1;
    }
    return lines;
}

/// RTF -> styled pieces (fonts, sizes, bold, italic, underline, paragraphs): enough for license texts.
struct RichText {
    std::vector<Piece> pieces;
    std::vector<Style> styles;
};

RichText rtfToPieces(const std::string& rtf, const Style& base) {
    struct State {
        int font = 0, uc = 1;
        double size = 12;
        bool bold = false, italic = false, underline = false;
        bool skip = false, fontTable = false;
    };
    RichText out;
    std::map<int, std::string> faces;
    std::map<int, int> charsets;
    int ansiCodePage = 1252, defaultFont = 0, tableFont = 0, skipChars = 0;
    std::string tableName, bytes;
    std::vector<State> stack;
    State cur;

    auto styleIndex = [&]() {
        Style s = base;
        if (auto it = faces.find(cur.font); it != faces.end() && !it->second.empty()) s.face = it->second;
        s.size = cur.size;
        s.bold = cur.bold;
        s.italic = cur.italic;
        s.underline = cur.underline;
        s.color.clear();
        for (size_t i = 0; i < out.styles.size(); ++i)
            if (out.styles[i] == s) return int(i);
        out.styles.push_back(s);
        return int(out.styles.size() - 1);
    };
    auto put = [&](const std::wstring& w) {
        if (cur.skip || w.empty()) return;
        int k = styleIndex();
        if (!out.pieces.empty() && out.pieces.back().style == k) out.pieces.back().text += w;
        else out.pieces.push_back({w, k});
    };
    auto codePage = [&]() {
        auto it = charsets.find(cur.font);
        int cs = it == charsets.end() ? 0 : it->second;
        switch (cs) {
        case 128: return 932;
        case 129: return 949;
        case 134: return 936;
        case 136: return 950;
        case 161: return 1253;
        case 162: return 1254;
        case 177: return 1255;
        case 178: return 1256;
        case 186: return 1257;
        case 204: return 1251;
        case 222: return 874;
        case 238: return 1250;
        default: return ansiCodePage;
        }
    };
    auto flushBytes = [&]() {
        if (bytes.empty()) return;
        int cp = codePage();
        int n = MultiByteToWideChar(UINT(cp), 0, bytes.data(), int(bytes.size()), nullptr, 0);
        std::wstring w(size_t(std::max(n, 0)), L'\0');
        if (n > 0) MultiByteToWideChar(UINT(cp), 0, bytes.data(), int(bytes.size()), w.data(), n);
        bytes.clear();
        put(w);
    };

    for (size_t i = 0; i < rtf.size(); ++i) {
        char c = rtf[i];
        bool hexByte = c == '\\' && i + 1 < rtf.size() && rtf[i + 1] == '\'';
        bool rawByte = (unsigned char)c >= 0x80;  // 8-bit text in the code page of the font
        if (!hexByte && !rawByte) flushBytes();
        if (c == '{') {
            stack.push_back(cur);
            continue;
        }
        if (c == '}') {
            if (cur.fontTable && !tableName.empty()) faces[tableFont] = tableName;
            tableName.clear();
            if (!stack.empty()) {
                cur = stack.back();
                stack.pop_back();
            }
            continue;
        }
        if (c == '\r' || c == '\n') continue;
        if (c != '\\') {
            if (skipChars > 0) {
                --skipChars;
                continue;
            }
            if (cur.fontTable) {
                if (c == ';') {
                    { auto a = tableName.find_first_not_of(" "), b = tableName.find_last_not_of(" "); faces[tableFont] = a == std::string::npos ? "" : tableName.substr(a, b - a + 1); }
                    tableName.clear();
                } else tableName += c;
                continue;
            }
            if (rawByte) {
                bytes += c;
                if (bytes.size() == 1 && IsDBCSLeadByteEx(UINT(codePage()), BYTE(c))) continue;
                flushBytes();
                continue;
            }
            put(std::wstring(1, wchar_t(c)));
            continue;
        }
        if (i + 1 >= rtf.size()) break;
        char n = rtf[i + 1];
        if (hexByte) {
            int v = 0;
            sscanf(rtf.substr(i + 2, 2).c_str(), "%2x", &v);
            i += 3;
            if (skipChars > 0) {
                --skipChars;
                continue;
            }
            if (cur.fontTable) continue;
            bytes += char(v);
            if (bytes.size() == 1 && IsDBCSLeadByteEx(UINT(codePage()), BYTE(v))) continue;  // wait for the trail byte
            flushBytes();
            continue;
        }
        if (!isalpha((unsigned char)n)) {  // control symbol
            ++i;
            if (n == '*') cur.skip = true;
            else if (n == '~') put(L"\x00A0");
            else if (n == '_') put(L"-");
            else if (n == '\\' || n == '{' || n == '}') put(widen(std::string(1, n)));
            continue;
        }
        size_t j = i + 1;
        while (j < rtf.size() && isalpha((unsigned char)rtf[j])) ++j;
        std::string word = rtf.substr(i + 1, j - i - 1);
        size_t k = j;
        if (k < rtf.size() && (rtf[k] == '-' || isdigit((unsigned char)rtf[k]))) {
            ++k;
            while (k < rtf.size() && isdigit((unsigned char)rtf[k])) ++k;
        }
        std::string arg = rtf.substr(j, k - j);
        bool hasArg = !arg.empty();
        int value = hasArg ? std::atoi(arg.c_str()) : 1;
        if (k < rtf.size() && rtf[k] == ' ') ++k;
        i = k - 1;

        if (word == "fonttbl") cur.fontTable = true;
        else if (word == "colortbl" || word == "stylesheet" || word == "info" || word == "pict" || word == "header" ||
                 word == "footer" || word == "listtable" || word == "listoverridetable")
            cur.skip = true;
        else if (cur.fontTable) {
            if (word == "f") tableFont = value;
            else if (word == "fcharset") charsets[tableFont] = value;
        } else if (word == "ansicpg") ansiCodePage = value;
        else if (word == "deff") defaultFont = cur.font = value;
        else if (word == "f") cur.font = value;
        else if (word == "fs") cur.size = value / 2.0;
        else if (word == "b") cur.bold = !hasArg || value != 0;
        else if (word == "i") cur.italic = !hasArg || value != 0;
        else if (word == "ul") cur.underline = !hasArg || value != 0;
        else if (word == "ulnone") cur.underline = false;
        else if (word == "plain") {
            cur.bold = cur.italic = cur.underline = false;
            cur.size = 12;
            cur.font = defaultFont;
        } else if (word == "uc") cur.uc = value;
        else if (word == "u") {
            put(std::wstring(1, wchar_t(value < 0 ? value + 65536 : value)));
            skipChars = cur.uc;
        } else if (word == "par" || word == "line") put(L"\n");
        else if (word == "tab") put(L"    ");
        else if (word == "emdash") put(L"\x2014");
        else if (word == "endash") put(L"\x2013");
        else if (word == "bullet") put(L"\x2022");
        else if (word == "lquote") put(L"\x2018");
        else if (word == "rquote") put(L"\x2019");
        else if (word == "ldblquote") put(L"\x201C");
        else if (word == "rdblquote") put(L"\x201D");
    }
    flushBytes();
    if (out.styles.empty()) out.styles.push_back(base);
    return out;
}

class Renderer {
public:
    Renderer(const Snapshot& s, const std::map<std::string, std::string>& bins, const PreviewOptions& o)
        : snap(s), opt(o) {
        for (auto& [name, data] : bins) images[name] = imageDataUri(data);
        initProperties();
        if (auto t = snap.table("TextStyle"))
            for (auto& [key, cells] : t->rows) {
                Style st;
                st.face = t->get(key, "FaceName");
                st.size = std::atof(t->get(key, "Size").c_str());
                int bits = std::atoi(t->get(key, "StyleBits").c_str());
                st.bold = bits & 1;
                st.italic = bits & 2;
                st.underline = bits & 4;
                auto color = t->get(key, "Color");
                if (!color.empty()) {
                    long v = std::atol(color.c_str());
                    char b[8];
                    snprintf(b, sizeof b, "#%02x%02x%02x", int(v & 255), int((v >> 8) & 255), int((v >> 16) & 255));
                    st.color = b;
                }
                styles[key] = st;
            }
        std::string def = prop("DefaultUIFont");
        if (styles.count(def)) defaultStyle = styles[def];
    }

    std::string render(const std::string& dialog) {
        auto dt = snap.table("Dialog");
        double w = du(dt->get(dialog, "Width"));
        double h = du(dt->get(dialog, "Height"));
        std::string title = format(dt->get(dialog, "Title"));
        defaultButton = dt->get(dialog, "Control_Default");
        cjk = std::any_of(title.begin(), title.end(), [](char c) { return (unsigned char)c >= 0x80; }) ||
              defaultStyle.face.find("Gothic") != std::string::npos || defaultStyle.face.find("Meiryo") != std::string::npos;

        // Controls of this dialog with their state after ControlCondition.
        struct C {
            std::string name, type, text, property, next;
            double x, y, w, h;
            int attrs;
            bool visible, enabled;
        };
        std::vector<C> ctls;
        if (auto ct = snap.table("Control"))
            for (auto& [key, cells] : ct->rows) {
                if (ct->get(key, "Dialog_") != dialog) continue;
                C c;
                c.name = ct->get(key, "Control");
                c.type = ct->get(key, "Type");
                c.x = du(ct->get(key, "X")) + kFrame;
                c.y = du(ct->get(key, "Y")) + kTitleBar;
                c.w = du(ct->get(key, "Width"));
                c.h = du(ct->get(key, "Height"));
                c.attrs = std::atoi(ct->get(key, "Attributes").c_str());
                c.text = ct->get(key, "Text");
                c.property = ct->get(key, "Property");
                c.next = ct->get(key, "Control_Next");
                c.visible = c.attrs & 1;
                c.enabled = c.attrs & 2;
                ctls.push_back(c);
            }
        if (auto cc = snap.table("ControlCondition"))
            for (auto& [key, cells] : cc->rows) {
                if (cc->get(key, "Dialog_") != dialog) continue;
                if (!evaluateCondition(cc->get(key, "Condition"), props)) continue;
                std::string name = cc->get(key, "Control_"), action = cc->get(key, "Action");
                for (auto& c : ctls)
                    if (c.name == name) {
                        if (action == "Show") c.visible = true;
                        else if (action == "Hide") c.visible = false;
                        else if (action == "Enable") c.enabled = true;
                        else if (action == "Disable") c.enabled = false;
                        else if (action == "Default") defaultButton = name;
                    }
            }
        subscriptions.clear();
        if (auto em = snap.table("EventMapping"))
            for (auto& [key, cells] : em->rows)
                if (em->get(key, "Dialog_") == dialog)
                    subscriptions[em->get(key, "Control_")].insert(em->get(key, "Event"));

        // With a feature tree, Location and Browse follow the selected (first) feature: they are shown and
        // enabled only for a feature whose folder can be changed.
        if (std::any_of(ctls.begin(), ctls.end(), [](const C& c) { return c.type == "SelectionTree"; })) {
            auto list = features();
            bool hasPath = !list.empty() && !list[0].directory.empty();
            std::set<std::string> browse;
            if (auto ce = snap.table("ControlEvent"))
                for (auto& [key, cells] : ce->rows)
                    if (ce->get(key, "Dialog_") == dialog && ce->get(key, "Event") == "SelectionBrowse")
                        browse.insert(ce->get(key, "Control_"));
            for (auto& c : ctls) {
                if (subscriptions[c.name].count("SelectionPathOn")) c.visible = c.visible && hasPath;
                if (browse.count(c.name)) c.enabled = c.enabled && hasPath;
            }
        }

        // The focus: Windows Installer gives it before applying the conditions, to the first control of the
        // tab cycle (from Control_First) that can take it as created; a condition that then hides or disables
        // that control moves the focus on along the cycle.
        {
            static const std::set<std::string> tabStops = {
                "PushButton", "CheckBox", "Edit", "PathEdit", "RadioButtonGroup", "ScrollableText", "SelectionTree",
                "DirectoryCombo", "DirectoryList", "ListBox", "ComboBox", "VolumeCostList", "MaskedEdit", "ListView"};
            auto find = [&](const std::string& n) -> const C* {
                for (auto& c : ctls)
                    if (c.name == n) return &c;
                return nullptr;
            };
            auto walk = [&](const std::string& from, bool created) -> const C* {
                std::set<std::string> seen;
                for (const C* c = find(from); c && seen.insert(c->name).second; c = find(c->next)) {
                    bool on = created ? (c->attrs & 3) == 3 : c->visible && c->enabled;
                    if (on && tabStops.count(c->type)) return c;
                }
                return nullptr;
            };
            const C* f = walk(dt->get(dialog, "Control_First"), true);
            if (f && !(f->visible && f->enabled)) f = walk(f->name, false);
            focusName = f ? f->name : "";
            focusIsButton = f && f->type == "PushButton";
        }

        // Paint order: pictures, frames, controls, then text on top.
        auto rank = [](const std::string& t) {
            if (t == "Bitmap" || t == "Icon") return 0;
            if (t == "Line" || t == "GroupBox") return 1;
            if (t == "Text") return 3;
            return 2;
        };
        std::stable_sort(ctls.begin(), ctls.end(), [&](const C& a, const C& b) { return rank(a.type) < rank(b.type); });

        out.clear();
        double W = w + 2 * kFrame, H = h + kTitleBar + kFrame;
        out += "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"" + num(W) + "\" height=\"" + num(H) + "\" viewBox=\"0 0 " +
               num(W) + " " + num(H) + "\" font-family=\"" + esc(fontFamily(defaultStyle.face)) + "\">\n";
        out += "<style>text{white-space:pre}</style>\n";
        out += "<title>" + esc(dialog + " - " + title) + "</title>\n";
        out += "<defs><linearGradient id=\"pb\" x1=\"0\" y1=\"0\" x2=\"0\" y2=\"1\"><stop offset=\"0\" stop-color=\"#3ec94a\"/>"
               "<stop offset=\"1\" stop-color=\"#06b025\"/></linearGradient></defs>\n";
        // window frame and title bar
        out += "<rect x=\"0.5\" y=\"0.5\" width=\"" + num(W - 1) + "\" height=\"" + num(H - 1) +
               "\" fill=\"#f0f0f0\" stroke=\"#7a7a7a\"/>\n";
        out += "<rect x=\"1\" y=\"1\" width=\"" + num(W - 2) + "\" height=\"" + num(kTitleBar - 1) + "\" fill=\"#ffffff\"/>\n";
        out += "<text x=\"10\" y=\"20\" font-size=\"12\" fill=\"#000\" font-family=\"Segoe UI, sans-serif\">" + esc(title) +
               "</text>\n";
        out += "<path d=\"M" + num(W - 25) + " 10 l10 10 M" + num(W - 15) + " 10 l-10 10\" stroke=\"#333\" stroke-width=\"1\"/>\n";

        for (auto& c : ctls) {
            if (!c.visible) continue;
            // Texts that an event fills in at run time get sample texts here: they are not checked.
            checking = checkTexts && subscriptions[c.name].empty() ? c.name : std::string();
            control(c.name, c.type, c.text, c.property, c.x, c.y, c.w, c.h, c.attrs, c.enabled);
        }
        checking.clear();
        out += "</svg>\n";
        return out;
    }

    /// With checkTexts, render() lists the texts that do not fit their control in `overflows`
    /// (control, what): wrapped text with more lines than the control shows, or a single line
    /// (button, check box, radio button) wider than the control.
    bool checkTexts = false;
    std::vector<std::pair<std::string, std::string>> overflows;

private:
    const Snapshot& snap;
    const PreviewOptions& opt;
    std::map<std::string, std::string> props, images;
    std::map<std::string, Style> styles;
    std::map<std::string, std::set<std::string>> subscriptions;
    Style defaultStyle;
    std::string defaultButton, out;
    std::string focusName;      // the control that has the focus when the dialog opens
    bool focusIsButton = false;
    bool cjk = false;
    std::string checking;  // the control being drawn, while checking texts

    std::string prop(const std::string& n) const {
        auto it = props.find(n);
        return it == props.end() ? std::string() : it->second;
    }

    std::string fontFamily(const std::string& face) const {
        std::string f = "'" + face + "'";
        if (cjk) f += ", 'Yu Gothic UI', 'Meiryo UI', 'Hiragino Sans', 'Noto Sans JP'";
        return f + ", Tahoma, 'Segoe UI', Verdana, sans-serif";
    }

    // ------------------------------------------------------------ properties and formatting
    void initProperties() {
        if (auto t = snap.table("Property"))
            for (auto& [key, cells] : t->rows) props[key] = t->get(key, "Value");
        props["LogonUser"] = "user";
        props["UserLanguageID"] = props["ProductLanguage"];
        props["VersionNT"] = "1000";
        props["VersionNT64"] = "1000";
        props["CostingComplete"] = "1";
        props["OutOfDiskSpace"] = "0";
        props["OutOfNoRbDiskSpace"] = "0";
        props["Privileged"] = "1";
        props["WindowsFolder"] = "C:\\Windows\\";
        for (auto& [k, v] : opt.properties) props[k] = v;

        bool perUser = prop("ALLUSERS") == "2" && prop("MSIINSTALLPERUSER") == "1";
        const std::string profile = "C:\\Users\\user\\";
        std::map<std::string, std::string> known = {
            {"TARGETDIR", "C:\\"},
            {"ProgramFiles64Folder", perUser ? profile + "AppData\\Local\\Programs\\" : "C:\\Program Files\\"},
            {"ProgramFilesFolder", perUser ? profile + "AppData\\Local\\Programs\\" : "C:\\Program Files (x86)\\"},
            {"CommonFiles64Folder", perUser ? profile + "AppData\\Local\\Programs\\Common\\" : "C:\\Program Files\\Common Files\\"},
            {"CommonFilesFolder", perUser ? profile + "AppData\\Local\\Programs\\Common\\" : "C:\\Program Files (x86)\\Common Files\\"},
            {"LocalAppDataFolder", profile + "AppData\\Local\\"},
            {"AppDataFolder", profile + "AppData\\Roaming\\"},
            {"CommonAppDataFolder", "C:\\ProgramData\\"},
            {"DesktopFolder", profile + "Desktop\\"},
            {"PersonalFolder", profile + "Documents\\"},
            {"ProgramMenuFolder", profile + "AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\Programs\\"},
            {"StartMenuFolder", profile + "AppData\\Roaming\\Microsoft\\Windows\\Start Menu\\"},
            {"SystemFolder", "C:\\Windows\\SysWOW64\\"},
            {"System64Folder", "C:\\Windows\\System32\\"},
            {"WindowsFolder", "C:\\Windows\\"},
        };
        auto dir = snap.table("Directory");
        std::function<std::string(const std::string&, int)> resolve = [&](const std::string& id, int depth) -> std::string {
            if (depth > 64) return "C:\\";
            if (auto it = known.find(id); it != known.end()) return it->second;
            if (!dir) return "C:\\";
            std::string parent = dir->get(id, "Directory_Parent");
            if (parent.empty() || parent == id) return "C:\\";
            std::string dd = dir->get(id, "DefaultDir");
            if (auto colon = dd.find(':'); colon != std::string::npos) dd = dd.substr(0, colon);
            if (auto bar = dd.find('|'); bar != std::string::npos) dd = dd.substr(bar + 1);
            std::string base = resolve(parent, depth + 1);
            return dd == "." ? base : base + dd + "\\";
        };
        if (dir)
            for (auto& [key, cells] : dir->rows)
                if (!opt.properties.count(key)) props[key] = resolve(key, 0);
        // BrowseDlg edits the property named by _KompouBrowseProperty (set by the button that opens it).
        if (prop("_KompouBrowseProperty").empty() && !prop("KompouUIInstallDir").empty())
            props["_KompouBrowseProperty"] = prop("KompouUIInstallDir");
    }

    /// Formatted text: [Property], [#File], [\x] escapes; drops the {\Style} prefix (returned separately).
    std::string format(const std::string& in, Style* style = nullptr) {
        std::string s = in;
        if (style) *style = defaultStyle;
        while (startsWith(s, "{\\") || startsWith(s, "{&")) {
            size_t close = s.find('}');
            if (close == std::string::npos) break;
            std::string name = s.substr(2, close - 2);
            if (style && styles.count(name)) *style = styles[name];
            s = s.substr(close + 1);
        }
        std::string outText;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] != '[') {
                outText += s[i];
                continue;
            }
            size_t close = s.find(']', i);
            if (close == std::string::npos) {
                outText += s.substr(i);
                break;
            }
            std::string ref = s.substr(i + 1, close - i - 1);
            if (startsWith(ref, "\\") && ref.size() == 2) outText += ref[1];
            else if (ref == "~") {
            } else if (startsWith(ref, "#") || startsWith(ref, "!")) {
                auto file = snap.table("File");
                std::string name = file ? file->get(ref.substr(1), "FileName") : "";
                if (auto bar = name.find('|'); bar != std::string::npos) name = name.substr(bar + 1);
                outText += "C:\\...\\" + name;
            } else if (startsWith(ref, "%")) {
                outText += "%" + ref.substr(1) + "%";
            } else outText += prop(ref);
            i = close;
        }
        return outText;
    }

    static std::string stripMnemonic(const std::string& s) {
        std::string o;
        for (size_t i = 0; i < s.size(); ++i) {
            if (s[i] == '&') {
                if (i + 1 < s.size() && s[i + 1] == '&') {
                    o += '&';
                    ++i;
                }
                continue;
            }
            o += s[i];
        }
        return o;
    }

    // ------------------------------------------------------------ drawing
    // Sizes and colours follow the controls as Windows 11 draws them at 96 DPI (measured from screenshots
    // of the real dialogs, see tests/tools/dialogshot.cpp).
    Gdi gdi;

    /// Draws laid-out lines from `top`; lines starting at or below `bottom` are clipped as the control does.
    void drawLines(const std::vector<Line>& lines, const std::vector<Style>& lineStyles, double x, double top, double w,
                   double bottom, const std::string& color, const std::string& align = "start") {
        double ly = top;
        for (auto& line : lines) {
            if (ly >= bottom) break;
            double lx = x;
            if (align == "middle") lx = x + std::floor((w - line.width) / 2);
            else if (align == "end") lx = x + w - line.width;
            for (size_t i = 0; i < line.pieces.size(); ++i) {
                const Style& st = lineStyles[size_t(line.pieces[i].style)];
                double pw = line.widths[i];
                std::string attrs = " font-size=\"" + num(fontPx(st.size) * g_scale.k) + "\"";
                if (st.bold) attrs += " font-weight=\"bold\"";
                if (st.italic) attrs += " font-style=\"italic\"";
                if (st.underline) attrs += " text-decoration=\"underline\"";
                if (st.face != defaultStyle.face) attrs += " font-family=\"" + esc(fontFamily(st.face)) + "\"";
                // The width GDI measured, so that the line breaks fit even where another font is drawn.
                if (pw > 0) attrs += " textLength=\"" + num(pw) + "\" lengthAdjust=\"spacingAndGlyphs\"";
                out += "<text x=\"" + num(lx) + "\" y=\"" + num(ly + line.ascent) + "\"" + attrs + " fill=\"" +
                       (st.color.empty() ? color : st.color) + "\">" + esc(narrow(line.pieces[i].text)) + "</text>\n";
                lx += pw;
            }
            ly += line.height;
        }
    }

    static double totalHeight(const std::vector<Line>& lines) {
        double h = 0;
        for (auto& l : lines) h += l.height;
        return h;
    }

    /// Text in one style as a static control draws it (DrawText): wrapped unless `wrapText` is false,
    /// vertically centred when `vcenter` (buttons, check boxes).
    void text(double x, double y, double w, double h, const std::string& t, const Style& st, const std::string& color,
              const std::string& align = "start", bool wrapText = true, bool vcenter = false) {
        std::vector<Style> one{st};
        std::wstring s = widen(t);
        auto lines = layout(gdi, one, {{s, 0}}, w, wrapText);
        if (!checking.empty() && !lines.empty()) {
            if (!wrapText) {
                double widest = 0;
                for (auto& l : lines) widest = std::max(widest, l.width);
                if (widest > w + 0.5 * g_scale.k)  // in px of the DPI
                    overflows.push_back({checking, "is " + std::to_string(std::lround(widest / g_scale.k)) +
                                                       " px wide, the control " + std::to_string(std::lround(w / g_scale.k)) +
                                                       " px"});
            } else if (!vcenter) {
                size_t fit = std::max<size_t>(1, size_t(h / std::max(1.0, lines[0].height) + 1e-6));
                if (lines.size() > fit)
                    overflows.push_back({checking, "needs " + std::to_string(lines.size()) + " lines, the control shows " +
                                                       std::to_string(fit)});
            }
        }
        if (wrapText && !vcenter && !lines.empty()) {
            // Only whole lines are shown; when the text goes on, the last of them takes the rest of its
            // paragraph, cut between characters and ended with "..." (DT_EDITCONTROL | DT_END_ELLIPSIS).
            size_t fit = std::max<size_t>(1, size_t(h / std::max(1.0, lines[0].height) + 1e-6));
            if (lines.size() > fit) {
                std::wstring flat;
                for (wchar_t c : s)
                    if (c != L'\r') flat += c == L'\t' ? L' ' : c;
                size_t pos = 0;  // where the last shown line starts in `flat`
                for (size_t i = 0; i + 1 < fit; ++i) {
                    for (auto& piece : lines[i].pieces) pos += piece.text.size();
                    while (pos < flat.size() && flat[pos] == L' ') ++pos;
                    if (pos < flat.size() && flat[pos] == L'\n') ++pos;
                }
                size_t end = flat.find(L'\n', pos);
                std::wstring rest = flat.substr(pos, end == std::wstring::npos ? std::wstring::npos : end - pos);
                auto& f = gdi.font(st);
                // The longest start that fits.
                size_t fits = 0, over = rest.size() + 1;
                while (over - fits > 1) {
                    size_t n = fits + (over - fits) / 2;
                    if (gdi.width(f, rest.substr(0, n) + L"...") > w) over = n;
                    else fits = n;
                }
                std::wstring cut = rest.substr(0, fits) + L"...";
                lines.resize(fit);
                lines[fit - 1] = layout(gdi, one, {{cut, 0}}, w, false)[0];
            }
        }
        double top = vcenter ? y + std::floor((h - totalHeight(lines)) / 2) : y;
        drawLines(lines, one, x, top, w, y + h, color, align);
    }

    double textWidth(const std::string& t, const Style& st) { return gdi.width(gdi.font(st), widen(t)); }

    void rect(double x, double y, double w, double h, const std::string& fill, const std::string& stroke, double sw = 1,
              double r = 0) {
        out += "<rect x=\"" + num(x + 0.5) + "\" y=\"" + num(y + 0.5) + "\" width=\"" + num(std::max(0.0, w - 1)) + "\" height=\"" +
               num(std::max(0.0, h - 1)) + "\"" + (r > 0 ? " rx=\"" + num(r) + "\"" : "") + " fill=\"" + fill + "\" stroke=\"" +
               stroke + "\" stroke-width=\"" + num(sw) + "\"/>\n";
    }

    void fillRect(double x, double y, double w, double h, const std::string& fill) {
        out += "<rect x=\"" + num(x) + "\" y=\"" + num(y) + "\" width=\"" + num(std::max(0.0, w)) + "\" height=\"" +
               num(std::max(0.0, h)) + "\" fill=\"" + fill + "\"/>\n";
    }

    void line(double x1, double y1, double x2, double y2, const std::string& color, const std::string& extra = "") {
        out += "<line x1=\"" + num(x1) + "\" y1=\"" + num(y1) + "\" x2=\"" + num(x2) + "\" y2=\"" + num(y2) + "\" stroke=\"" +
               color + "\"" + extra + "/>\n";
    }

    /// The classic sunken edge of the rich edit controls (license text, folder name), filled with `fill`.
    void sunken(double x, double y, double w, double h, const std::string& fill) {
        fillRect(x, y, w, h, fill);
        line(x, y + 0.5, x + w - 1, y + 0.5, "#a0a0a0");
        line(x + 0.5, y, x + 0.5, y + h - 1, "#a0a0a0");
        line(x, y + h - 0.5, x + w, y + h - 0.5, "#ffffff");
        line(x + w - 0.5, y, x + w - 0.5, y + h, "#ffffff");
        line(x + 1, y + 1.5, x + w - 2, y + 1.5, "#696969");
        line(x + 1.5, y + 1, x + 1.5, y + h - 2, "#696969");
        line(x + 1, y + h - 1.5, x + w - 1, y + h - 1.5, "#e3e3e3");
        line(x + w - 1.5, y + 1, x + w - 1.5, y + h - 1, "#e3e3e3");
    }

    /// List and tree views: a 1 px frame around the sunken inner edge.
    void listFrame(double x, double y, double w, double h, const std::string& fill) {
        rect(x, y, w, h, fill, "#828790");
        line(x + 2, y + 2.5, x + w - 3, y + 2.5, "#696969");
        line(x + 2.5, y + 2, x + 2.5, y + h - 3, "#696969");
        line(x + 2, y + h - 2.5, x + w - 2, y + h - 2.5, "#e3e3e3");
        line(x + w - 2.5, y + 2, x + w - 2.5, y + h - 2, "#e3e3e3");
    }

    void beginClip(const std::string& id, double x, double y, double w, double h) {
        out += "<clipPath id=\"" + esc(id) + "\"><rect x=\"" + num(x) + "\" y=\"" + num(y) + "\" width=\"" + num(w) +
               "\" height=\"" + num(h) + "\"/></clipPath><g clip-path=\"url(#" + esc(id) + ")\">\n";
    }
    void endClip() { out += "</g>\n"; }

    /// A thin scroll bar thumb (Windows 11 shows the scroll bars of lists as a line until hovered).
    void thinScrollBar(double x, double y, double length, bool vertical) {
        if (vertical) out += "<rect x=\"" + num(x) + "\" y=\"" + num(y) + "\" width=\"2\" height=\"" + num(length) + "\" rx=\"1\" fill=\"#858585\"/>\n";
        else out += "<rect x=\"" + num(x) + "\" y=\"" + num(y) + "\" width=\"" + num(length) + "\" height=\"2\" rx=\"1\" fill=\"#858585\"/>\n";
    }

    std::string sampleText(const std::string& controlName, const std::string& own) {
        auto it = subscriptions.find(controlName);
        if (it == subscriptions.end()) return own;
        auto& ev = it->second;
        if (ev.count("ActionText")) return "Copying new files";
        if (ev.count("ActionData")) return "File: README.txt";
        if (ev.count("SelectionDescription")) return firstFeature("Description");
        if (ev.count("SelectionSize")) return selectionSize();
        if (ev.count("SelectionPath")) {
            auto f = features();
            std::string dir = !f.empty() && !f[0].directory.empty() ? f[0].directory
                              : prop("KompouUIInstallDir").empty()   ? "INSTALLFOLDER"
                                                                    : prop("KompouUIInstallDir");
            return prop(dir);
        }
        return own;
    }

    std::string uiText(const std::string& key) const {
        auto t = snap.table("UIText");
        return t ? t->get(key, "Text") : key;
    }

    struct FeatureRow {
        std::string id, parent, title, description, directory;
        int display = 0, level = 1;
    };
    std::vector<FeatureRow> features() const {
        std::vector<FeatureRow> v;
        auto t = snap.table("Feature");
        if (!t) return v;
        for (auto& [key, cells] : t->rows) {
            int d = std::atoi(t->get(key, "Display").c_str());
            if (d == 0) continue;
            FeatureRow f;
            f.id = key;
            f.parent = t->get(key, "Feature_Parent");
            f.title = t->get(key, "Title");
            f.description = t->get(key, "Description");
            f.directory = t->get(key, "Directory_");
            f.display = d;
            f.level = std::atoi(t->get(key, "Level").c_str());
            // Condition table: CostFinalize sets the level of the feature when a condition is true.
            if (auto ct = snap.table("Condition"))
                for (auto& [ckey, ccells] : ct->rows)
                    if (ct->get(ckey, "Feature_") == key && evaluateCondition(ct->get(ckey, "Condition"), props))
                        f.level = std::atoi(ct->get(ckey, "Level").c_str());
            if (f.level == 0) continue;  // disabled features are not shown in the tree
            v.push_back(f);
        }
        std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.display < b.display; });
        return v;
    }
    std::string firstFeature(const char* column) const {
        auto f = features();
        if (f.empty()) return {};
        return std::string(column) == "Description" ? f[0].description : f[0].title;
    }
    /// Whether a feature is selected for installation by default (its level against INSTALLLEVEL).
    bool selected(const FeatureRow& f) const {
        int installLevel = prop("INSTALLLEVEL").empty() ? 1 : std::atoi(prop("INSTALLLEVEL").c_str());
        return f.level > 0 && f.level <= installLevel;
    }
    /// The size text of the first feature, as Windows Installer composes it from UIText.
    std::string selectionSize() const {
        auto list = features();
        int children = 0, chosen = 0;
        if (!list.empty())
            for (auto& f : list)
                if (f.parent == list[0].id) {
                    ++children;
                    if (selected(f)) ++chosen;
                }
        if (children == 0) return replaceAll(uiText("SelChildCostPos"), "[1]", "4KB");
        std::string s = uiText("SelParentCostPosPos");
        s = replaceAll(s, "[1]", "4KB");
        s = replaceAll(s, "[2]", std::to_string(chosen));
        s = replaceAll(s, "[3]", std::to_string(children));
        return replaceAll(s, "[4]", "4KB");
    }

    void control(const std::string& name, const std::string& type, const std::string& rawText, const std::string& property,
                 double x, double y, double w, double h, int attrs, bool enabled) {
        const std::string fg = enabled ? "#000000" : "#6d6d6d";
        Style st;
        std::string t = format(rawText, &st);
        if (!(attrs & 0x20000)) t = stripMnemonic(t);  // NoPrefix
        auto value = [&]() {
            std::string p = property;
            if (attrs & 8) p = prop(property);  // Indirect
            return prop(p);
        };

        if (type == "Bitmap" || type == "Icon") {
            auto it = images.find(rawText);
            if (it != images.end())
                out += "<image x=\"" + num(x) + "\" y=\"" + num(y) + "\" width=\"" + num(w) + "\" height=\"" + num(h) +
                       "\" preserveAspectRatio=\"none\" href=\"" + it->second + "\"/>\n";
            else rect(x, y, w, h, "#dfe6ee", "#b0b8c0");
        } else if (type == "Line") {
            line(x, y + 0.5, x + w - 2, y + 0.5, "#a0a0a0");
            line(x, y + 1.5, x + w - 2, y + 1.5, "#ffffff");
        } else if (type == "Text") {
            // RightAligned (0x40), NoWrap (0x40000)
            text(x, y, w, h, sampleText(name, t), st, fg, (attrs & 0x40) ? "end" : "start", !(attrs & 0x40000));
        } else if (type == "PushButton") {
            // A focused push button takes over the default look.
            bool isDefault = name == (focusIsButton ? focusName : defaultButton) && enabled;
            rect(x + 1, y + 1, w - 2, h - 2, enabled ? "#fdfdfd" : "#f9f9f9",
                 isDefault ? "#0078d4" : enabled ? "#d0d0d0" : "#e9e9e9", 1, 3.5);
            if (enabled) line(x + 4, y + h - 1.5, x + w - 4, y + h - 1.5, isDefault ? "#006bbe" : "#bababa");
            std::string color = enabled ? "#000000" : "#838383";
            double ty = y + (gdi.font(st).cjk ? 1 : 0);  // buttons draw CJK fonts 1 px lower
            if (attrs & 0x800000) {  // ElevationShield: a 16 px icon and the text, centred together
                double tw = textWidth(t, st);
                double sx = x + std::floor((w - (tw + 16)) / 2), sy = y + std::floor((h - 16) / 2) + 1;
                // The shield in quarters (blue, yellow / yellow, blue), paler when the button is disabled.
                std::string blue1 = enabled ? "#1fa2e5" : "#8cceef", yellow1 = enabled ? "#ffd300" : "#fce77d";
                std::string yellow2 = enabled ? "#ffc901" : "#fbe07c", blue2 = enabled ? "#0f8ddc" : "#82c1ea";
                auto P = [&](double dx, double dy) { return num(sx + dx) + " " + num(sy + dy); };
                out += "<path d=\"M" + P(0, 2) + " L" + P(7, 0) + " V" + num(sy + 7) + " H" + num(sx) + " z\" fill=\"" + blue1 + "\"/>\n";
                out += "<path d=\"M" + P(7, 0) + " L" + P(14, 2) + " V" + num(sy + 7) + " H" + num(sx + 7) + " z\" fill=\"" + yellow1 +
                       "\"/>\n";
                out += "<path d=\"M" + P(0, 7) + " V" + num(sy + 8) + " C" + P(0, 11) + " " + P(4, 13) + " " + P(7, 14) + " V" +
                       num(sy + 7) + " z\" fill=\"" + yellow2 + "\"/>\n";
                out += "<path d=\"M" + P(7, 7) + " H" + num(sx + 14) + " V" + num(sy + 8) + " C" + P(14, 11) + " " + P(10, 13) + " " +
                       P(7, 14) + " z\" fill=\"" + blue2 + "\"/>\n";
                text(sx + 16, ty, tw + 1, h, t, st, color, "start", false, true);
            } else text(x, ty, w, h, t, st, color, "middle", false, true);
        } else if (type == "CheckBox") {
            fillRect(x, y, w, h, "#f0f0f0");  // the control paints its own background, also over a picture
            double by = y + std::floor((h - 13) / 2);
            auto cb = snap.table("CheckBox");
            std::string want = cb ? cb->get(property, "Value") : "1";
            bool checked = !prop(property).empty() && (want.empty() || prop(property) == want);
            if (checked) {
                rect(x, by, 13, 13, enabled ? "#005fb8" : "#c5c5c5", enabled ? "#005fb8" : "#c5c5c5", 1, 2.5);
                out += "<path d=\"M" + num(x + 3) + " " + num(by + 6.5) + " l2.5 2.5 l4.5 -5\" fill=\"none\" stroke=\"#ffffff\" "
                       "stroke-width=\"1.4\"/>\n";
            } else rect(x, by, 13, 13, enabled ? "#f3f3f3" : "#f9f9f9", enabled ? "#626262" : "#c5c5c5", 1, 2.5);
            text(x + 16, y, w - 16, h, t, st, fg, "start", false, true);
        } else if (type == "RadioButtonGroup") {
            if (attrs & 0x1000000) rect(x, y, w, h, "none", "#dcdcdc");
            if (auto rb = snap.table("RadioButton"))
                for (auto& [key, cells] : rb->rows) {
                    if (rb->get(key, "Property") != property) continue;
                    double rx = x + du(rb->get(key, "X")), ry = y + du(rb->get(key, "Y"));
                    double rw = du(rb->get(key, "Width")), rh = du(rb->get(key, "Height"));
                    double cx = rx + 6.5, cy = ry + std::floor((rh - 13) / 2) + 6.5;
                    if (prop(property) == rb->get(key, "Value")) {
                        out += "<circle cx=\"" + num(cx) + "\" cy=\"" + num(cy) + "\" r=\"6.5\" fill=\"" +
                               (enabled ? "#005fb8" : "#c5c5c5") + "\"/>\n";
                        out += "<circle cx=\"" + num(cx) + "\" cy=\"" + num(cy) + "\" r=\"3\" fill=\"#ffffff\"/>\n";
                    } else
                        out += "<circle cx=\"" + num(cx) + "\" cy=\"" + num(cy) + "\" r=\"6\" fill=\"#f3f3f3\" stroke=\"" +
                               (enabled ? "#626262" : "#c5c5c5") + "\"/>\n";
                    std::string label = stripMnemonic(format(rb->get(key, "Text")));
                    text(rx + 16, ry, rw - 16, rh, label, defaultStyle, fg, "start", false, true);
                }
        } else if (type == "ScrollableText") {
            sunken(x, y, w, h, "#ffffff");
            RichText rt;
            if (startsWith(rawText, "{\\rtf")) rt = rtfToPieces(rawText, defaultStyle);
            else rt = RichText{{{widen(t), 0}}, {defaultStyle}};
            // The rich edit control keeps 1 px inside its edge; a scroll bar appears only when needed.
            double ix = x + 3, iy = y + 3, iw = w - 6, ih = h - 5;
            auto lines = layout(gdi, rt.styles, rt.pieces, iw, true, true);
            double total = totalHeight(lines);
            bool scroll = total > ih;
            if (scroll) lines = layout(gdi, rt.styles, rt.pieces, iw - 17, true, true), total = totalHeight(lines);
            beginClip("clip-" + name, x + 2, y + 2, w - 4, h - 4);
            drawLines(lines, rt.styles, ix, iy, iw, y + h - 2, "#000000");
            endClip();
            if (scroll) thinScrollBar(x + w - 8, y + 4, std::max(12.0, (h - 8) * ih / std::max(1.0, total)), true);
        } else if (type == "PathEdit" || type == "Edit" || type == "MaskedEdit") {
            sunken(x + 1, y + 1, w - 2, h - 2, enabled ? "#ffffff" : "#f0f0f0");
            beginClip("clip-" + name, x + 3, y + 3, w - 6, h - 6);
            std::string v = value();
            if (name == focusName && !v.empty()) {  // the focused edit starts with all of its text selected
                double fh = gdi.font(defaultStyle).height;
                fillRect(x + 4, y + 3 + std::floor((h - 6 - fh) / 2), textWidth(v, defaultStyle), fh, "#0078d7");
                text(x + 4, y + 3, w - 8, h - 6, v, defaultStyle, "#ffffff", "start", false, true);
            } else text(x + 4, y + 3, w - 8, h - 6, v, defaultStyle, fg, "start", false, true);
            endClip();
        } else if (type == "DirectoryCombo" || type == "ComboBox") {
            bool dirCombo = type == "DirectoryCombo";
            double ch = dirCombo ? 26 : std::min(h, double(gdi.font(defaultStyle).height + 9));
            rect(x, y, w, ch, enabled ? "#ffffff" : "#f0f0f0", "#8d8d8d", 1, 2);
            std::string v = value();
            // A combo box shows the text of the item whose value the property holds.
            if (auto cbt = !dirCombo ? snap.table("ComboBox") : nullptr)
                for (auto& [key, cells] : cbt->rows)
                    if (cbt->get(key, "Property") == property && cbt->get(key, "Value") == v) {
                        std::string itemText = cbt->get(key, "Text");
                        if (!itemText.empty()) v = format(itemText);
                        break;
                    }
            if (dirCombo && v.size() > 3) {
                auto parts = split(v, '\\');
                while (!parts.empty() && parts.back().empty()) parts.pop_back();
                if (!parts.empty()) v = parts.back();
            }
            double tx = dirCombo ? x + 30 : x + 4;
            if (dirCombo) out += folderIcon(x + 9, y + std::floor(ch / 2) - 7);
            beginClip("clip-" + name, x + 1, y + 1, w - 22, ch - 2);
            text(tx, y, w - (tx - x) - 20, ch, v, defaultStyle, fg, "start", false, true);
            endClip();
            out += "<path d=\"M" + num(x + w - 13) + " " + num(y + std::floor(ch / 2) - 1.5) +
                   " l3.5 3.5 l3.5 -3.5\" fill=\"none\" stroke=\"#5f5f5f\"/>\n";
        } else if (type == "DirectoryList" || type == "ListBox" || type == "ListView") {
            listFrame(x, y, w, h, "#ffffff");
            std::vector<std::string> items;
            if (property == "FileInUseProcess") items = {"Example App (process 4242)"};
            else if (auto lb = snap.table("ListBox"))
                for (auto& [key, cells] : lb->rows)
                    if (lb->get(key, "Property") == property) items.push_back(lb->get(key, "Text"));
            double rowH = gdi.font(defaultStyle).height + 3;
            double iy = y + 4;
            for (auto& item : items) {
                if (iy + rowH > y + h - 3) break;
                text(x + 6, iy, w - 12, rowH, item, defaultStyle, "#000000", "start", false, true);
                iy += rowH;
            }
        } else if (type == "SelectionTree") {
            selectionTree(name, x, y, w, h);
        } else if (type == "GroupBox") {
            double top = y + std::floor(gdi.font(st).height / 2.0);
            rect(x, top, w, h - 1 - (top - y), "none", "#dcdcdc", 1, 2);
            if (!t.empty()) {
                fillRect(x + 6, y, textWidth(t, st) + 6, gdi.font(st).height, "#f0f0f0");
                text(x + 9, y, w - 18, h, t, st, fg, "start", false);
            }
        } else if (type == "ProgressBar") {
            rect(x, y, w, h, "#e6e6e6", "#bcbcbc");
            fillRect(x + 1, y + 1, std::floor((w - 2) * 0.45), h - 2, "url(#pb)");
        } else if (type == "VolumeCostList") {
            volumeCostList(name, rawText, x, y, w, h);
        } else {
            rect(x, y, w, h, "#f8f8f8", "#c0c0c0");
            text(x + 3, y, w - 6, h, type, defaultStyle, "#808080");
        }
    }

    /// The feature tree: rows of 16 px, a 32 x 16 icon button per feature (drive, or a red cross for a
    /// feature that is not installed) and dotted lines; the first feature is selected.
    void selectionTree(const std::string& name, double x, double y, double w, double h) {
        listFrame(x, y, w, h, "#ffffff");
        auto list = features();
        std::map<std::string, int> level, children;
        for (auto& f : list)
            if (!f.parent.empty()) children[f.parent]++;
        struct Row {
            const FeatureRow* f;
            int level;
            double top;
        };
        std::vector<Row> rows;
        double top = y + 3;
        for (auto& f : list) {
            int lv = f.parent.empty() || !level.count(f.parent) ? 0 : level[f.parent] + 1;
            level[f.id] = lv;
            rows.push_back({&f, lv, top});
            top += 16;
        }
        auto iconX = [&](int lv) { return x + 41 + lv * 35; };
        auto lineX = [&](int lv) { return lv == 0 ? x + 22.5 : iconX(lv - 1) + 17.5; };
        const std::string dots = " stroke-dasharray=\"1 1\"";
        beginClip("clip-" + name, x + 3, y + 3, w - 6, h - 6);
        // dotted lines: between the roots, from each parent to its children, and to every icon
        double firstRoot = -1, lastRoot = -1;
        for (size_t i = 0; i < rows.size(); ++i) {
            auto& r = rows[i];
            double cy = r.top + 8.5;
            line(lineX(r.level), cy, iconX(r.level), cy, "#a0a0a0", dots);
            if (r.level == 0) {
                if (firstRoot < 0) firstRoot = cy;
                lastRoot = cy;
            }
            double lastChild = -1;
            for (size_t j = i + 1; j < rows.size() && rows[j].level > r.level; ++j)
                if (rows[j].level == r.level + 1) lastChild = rows[j].top + 8.5;
            if (lastChild > 0) line(iconX(r.level) + 17.5, r.top + 16, iconX(r.level) + 17.5, lastChild, "#a0a0a0", dots);
        }
        if (lastRoot > firstRoot) line(x + 22.5, firstRoot, x + 22.5, lastRoot, "#a0a0a0", dots);
        for (size_t i = 0; i < rows.size(); ++i) {
            auto& r = rows[i];
            double ix = iconX(r.level), cy = r.top + 8;
            if (children.count(r.f->id)) {  // expanded: a box with a minus
                rect(lineX(r.level) - 4.5, cy - 4, 9, 9, "#ffffff", "#919191");
                line(lineX(r.level) - 2, cy + 0.5, lineX(r.level) + 3, cy + 0.5, "#3f3f3f");
            }
            bool first = i == 0;
            // icon button: sunken when selected
            if (first) {
                fillRect(ix, r.top, 32, 16, "#c0c0c0");
                line(ix, r.top + 0.5, ix + 32, r.top + 0.5, "#808080");
                line(ix + 0.5, r.top, ix + 0.5, r.top + 16, "#808080");
                line(ix, r.top + 14.5, ix + 32, r.top + 14.5, "#808080");
                line(ix + 30.5, r.top, ix + 30.5, r.top + 16, "#808080");
            } else {
                line(ix, r.top + 15.5, ix + 32, r.top + 15.5, "#808080");
                line(ix + 31.5, r.top, ix + 31.5, r.top + 16, "#808080");
            }
            if (selected(*r.f)) {  // a drive
                rect(ix + 3, r.top + 4, 15, 9, "#c0c0c0", "#808080", 1, 1.5);
                line(ix + 5, r.top + 6.5, ix + 16, r.top + 6.5, "#ffffff");
                line(ix + 4, r.top + 12.5, ix + 17, r.top + 12.5, "#000000");
                fillRect(ix + 14, r.top + 7, 1, 1, "#008000");
            } else {  // will not be installed
                out += "<path d=\"M" + num(ix + 6) + " " + num(r.top + 4) + " l8 8 M" + num(ix + 14) + " " + num(r.top + 4) +
                       " l-8 8\" stroke=\"#a00000\" stroke-width=\"2\"/>\n";
            }
            out += "<path d=\"M" + num(ix + 22) + " " + num(r.top + 7) + " h5 l-2.5 3 z\" fill=\"#000000\"/>\n";
            double tw = textWidth(r.f->title, defaultStyle);
            if (first) fillRect(ix + 35, r.top, tw + 4, 15, "#0078d7");
            text(ix + 37, r.top, w, 15, r.f->title, defaultStyle, first ? "#ffffff" : "#000000", "start", false, true);
        }
        endClip();
    }

    /// Disk usage: a report list with a 24 px header; the volume column is left-aligned, the sizes right-aligned.
    void volumeCostList(const std::string& name, const std::string& rawText, double x, double y, double w, double h) {
        listFrame(x, y, w, h, "#f0f0f0");
        std::vector<double> widths;
        for (size_t i = 0; i < rawText.size(); ++i)
            if (rawText[i] == '{') widths.push_back(du(rawText.substr(i + 1)));
        const char* heads[] = {"VolumeCostVolume", "VolumeCostSize", "VolumeCostAvailable", "VolumeCostRequired",
                               "VolumeCostDifference"};
        const char* sample[] = {"C:", "475GB", "211GB", "36KB", "211GB"};
        double total = 0;
        for (double cw : widths) total += cw;
        double headerTop = y + 3, headerH = 24, rowTop = headerTop + headerH;
        double fh = gdi.font(defaultStyle).height;
        beginClip("clip-" + name, x + 3, y + 3, w - 6, h - 6);
        fillRect(x + 3, headerTop, w - 6, headerH, "#ffffff");
        double cx = x + 2;
        for (size_t i = 0; i < 5 && i < widths.size(); ++i) {
            double end = cx + widths[i];
            line(end + 0.5, headerTop, end + 0.5, headerTop + headerH, "#e5e5e5");
            std::string head = uiText(heads[i]), cell = sample[i];
            if (i == 0) {
                text(cx + 6, headerTop, widths[i] - 12, headerH, head, defaultStyle, "#000000", "start", false, true);
                // a small drive icon before the volume
                rect(cx + 6, rowTop + 6, 13, 7, "#c0c0c0", "#808080", 1, 1.5);
                fillRect(cx + 16, rowTop + 8, 1, 1, "#008000");
                text(cx + 21, rowTop, widths[i] - 25, fh + 4, cell, defaultStyle, "#000000", "start", false, true);
            } else {
                text(cx + 6, headerTop, widths[i] - 12, headerH, head, defaultStyle, "#000000", "end", false, true);
                text(cx + 6, rowTop, widths[i] - 12, fh + 4, cell, defaultStyle, "#000000", "end", false, true);
            }
            cx = end;
        }
        endClip();
        double inner = w - 6;
        if (total > inner) {  // the columns are wider than the list: horizontal scroll bar
            double track = inner - 34;
            thinScrollBar(x + 3 + 16, y + h - 12, std::max(12.0, track * inner / total), false);
        }
    }

    std::string folderIcon(double x, double y) {
        return "<path d=\"M" + num(x + 0.5) + " " + num(y + 1.5) + " h5 l2 2 h7.5 v9 h-14.5 z\" fill=\"#f8d775\" stroke=\"#c9a23a\"/>\n";
    }
};

} // namespace

std::vector<DialogPreview> renderDialogPreviews(const std::string& msiPath, const PreviewOptions& opt) {
    Snapshot snap = readSnapshot(msiPath);
    auto dt = snap.table("Dialog");
    if (!dt || dt->rows.empty())
        throw FatalError("KOMPOU7001", "the package has no dialogs",
                         "Add `ui: { dialogs: \"simple\" }` (or another dialog set) to the definition and rebuild.");
    std::set<std::string> bitmapNames;
    if (auto ct = snap.table("Control"))
        for (auto& [key, cells] : ct->rows) {
            auto type = ct->get(key, "Type");
            if (type == "Bitmap" || type == "Icon") bitmapNames.insert(ct->get(key, "Text"));
        }
    auto bins = readBinaryStreams(msiPath, bitmapNames);
    if (opt.dpi < 72 || opt.dpi > 480)
        throw FatalError("KOMPOU7003", "--dpi " + std::to_string(opt.dpi) + " is out of range",
                         "Give a DPI from 72 to 480, e.g. that of a display scale: 96 (100%), 120 (125%), 144 (150%) or 192 (200%).");
    ScaleFor scale(opt.dpi);
    Renderer r(snap, bins, opt);

    std::vector<std::string> names = opt.dialogs;
    if (names.empty()) {
        // Wizard order for the generated dialogs, then any other dialog alphabetically.
        static const char* order[] = {"WelcomeDlg",      "WelcomeLicenseDlg",   "LicenseDlg",     "ScopeDlg",
                                      "FolderDlg",   "SetupTypeDlg",     "CustomizeDlg",   "BrowseDlg",
                                      "DiskCostDlg",     "VerifyReadyDlg",   "PrepareDlg",     "ProgressDlg",
                                      "ExitDlg",         "MaintenanceWelcomeDlg", "MaintenanceTypeDlg", "ResumeDlg",
                                      "UserExitDlg",     "FatalErrorDlg",    "CancelDlg",      "ErrorDlg",
                                      "WaitForCostingDlg", "FilesInUse",     "MsiRMFilesInUse", "OutOfDiskDlg",
                                      "OutOfRbDiskDlg"};
        // Other wizard pages (ui.pages) follow the page their Back button returns to.
        std::multimap<std::string, std::string> after;
        std::set<std::string> known(std::begin(order), std::end(order));
        if (auto ce = snap.table("ControlEvent")) {
            std::map<std::string, std::pair<int, std::string>> back;  // dialog -> (ordering, target)
            for (auto& [key, cells] : ce->rows) {
                if (ce->get(key, "Control_") != "Back" || ce->get(key, "Event") != "NewDialog") continue;
                auto dlg = ce->get(key, "Dialog_");
                int ordering = std::atoi(ce->get(key, "Ordering").c_str());
                auto it = back.find(dlg);
                if (it == back.end() || ordering < it->second.first) back[dlg] = {ordering, ce->get(key, "Argument")};
            }
            for (auto& [dlg, b] : back)
                if (!known.count(dlg)) after.emplace(b.second, dlg);
        }
        std::set<std::string> seen;
        auto add = [&](const std::string& first) {
            std::vector<std::string> next{first};  // the last one comes first
            while (!next.empty()) {
                auto n = std::move(next.back());
                next.pop_back();
                if (!dt->rows.count(n) || !seen.insert(n).second) continue;
                names.push_back(n);
                auto [b, e] = after.equal_range(n);
                for (auto it = e; it != b;) next.push_back((--it)->second);
            }
        };
        for (auto n : order) add(n);
        for (auto& [key, cells] : dt->rows)
            if (seen.insert(key).second) names.push_back(key);
    }
    std::vector<DialogPreview> out;
    for (auto& n : names) {
        if (!dt->rows.count(n))
            throw FatalError("KOMPOU7002", "dialog '" + n + "' does not exist",
                             "Run `kompou preview` without --dialog to render all dialogs, or check the name in the Dialog table.");
        out.push_back({n, r.render(n)});
    }
    return out;
}

std::vector<DialogIssue> checkDialogs(const std::string& msiPath) {
    std::vector<DialogIssue> issues;
    Snapshot snap = readSnapshot(msiPath);
    auto dt = snap.table("Dialog");
    auto ct = snap.table("Control");
    if (!dt || !ct || dt->rows.empty()) return issues;

    static const std::set<std::string> tabStops = {"PushButton", "CheckBox", "Edit", "PathEdit", "RadioButtonGroup",
                                                   "ScrollableText", "SelectionTree", "DirectoryCombo", "DirectoryList",
                                                   "ListBox", "ComboBox", "VolumeCostList", "MaskedEdit", "ListView"};
    struct C {
        std::string name, type, next;
        int x, y, w, h, attrs;
        std::string text;
    };
    auto styles = snap.table("TextStyle");
    auto hasColor = [&](const std::string& style) {
        if (!styles) return false;
        for (auto& [key, cells] : styles->rows)
            if (key == style) return !styles->get(key, "Color").empty();
        return false;
    };
    const std::string defaultUIFont = snap.property("DefaultUIFont");
    for (auto& [dialog, dcells] : dt->rows) {
        std::vector<C> ctls;
        for (auto& [key, cells] : ct->rows)
            if (ct->get(key, "Dialog_") == dialog)
                ctls.push_back({ct->get(key, "Control"), ct->get(key, "Type"), ct->get(key, "Control_Next"),
                                std::atoi(ct->get(key, "X").c_str()), std::atoi(ct->get(key, "Y").c_str()),
                                std::atoi(ct->get(key, "Width").c_str()), std::atoi(ct->get(key, "Height").c_str()),
                                std::atoi(ct->get(key, "Attributes").c_str()), ct->get(key, "Text")});
        auto find = [&](const std::string& n) -> const C* {
            for (auto& c : ctls)
                if (c.name == n) return &c;
            return nullptr;
        };
        std::string first = dt->get(dialog, "Control_First");
        if (auto f = find(first); f && !(f->attrs & 1))
            issues.push_back({"KOMPOU1220", dialog, first,
                              "the first control is created hidden, so the dialog opens with the focus elsewhere "
                              "(usually on Cancel) even when a condition shows it",
                              "Create it visible and hide it with a ControlCondition (Hide) instead, or start the tab "
                              "order (Control_First) at a control that is always shown."});

        // Windows Installer creates the controls in tab order (from Control_First), then the others. A
        // bitmap created after a control it lies under paints over that control.
        std::vector<const C*> created;
        std::set<std::string> seen;
        for (const C* c = find(first); c && seen.insert(c->name).second; c = find(c->next)) created.push_back(c);
        for (auto& c : ctls)
            if (!seen.count(c.name)) created.push_back(&c);
        for (size_t b = 0; b < created.size(); ++b) {
            const C& bm = *created[b];
            if (bm.type != "Bitmap" || !(bm.attrs & 1)) continue;
            for (size_t i = 0; i < b; ++i) {
                const C& c = *created[i];
                if (!tabStops.count(c.type)) continue;
                if (c.x < bm.x + bm.w && bm.x < c.x + c.w && c.y < bm.y + bm.h && bm.y < c.y + c.h) {
                    issues.push_back({"KOMPOU1221", dialog, c.name,
                                      "bitmap '" + bm.name + "' is created after this control and paints over it",
                                      "Put the bitmap into the tab order (Control_Next) in front of the controls on "
                                      "top of it, or move it so that it does not overlap them."});
                    break;
                }
            }
        }

        // A contrast theme turns the default text colour light (white in "High Contrast Black"); a
        // transparent text over a bitmap (drawn as it is) then disappears unless its style sets a colour.
        for (auto& c : ctls) {
            if (c.type != "Text" || !(c.attrs & 0x10000)) continue;
            const std::string& text = c.text;
            if (text.empty()) continue;  // filled in by an event at run time
            bool colored = hasColor(defaultUIFont);
            // Leading {\Style} / {&Style} tags choose the style of the text.
            for (size_t i = 0; i + 2 < text.size() && text[i] == '{' && (text[i + 1] == '\\' || text[i + 1] == '&');) {
                size_t end = text.find('}', i);
                if (end == std::string::npos) break;
                colored = hasColor(text.substr(i + 2, end - i - 2));
                i = end + 1;
            }
            if (colored) continue;
            for (auto& bm : ctls)
                if (bm.type == "Bitmap" && c.x < bm.x + bm.w && bm.x < c.x + c.w && c.y < bm.y + bm.h && bm.y < c.y + c.h) {
                    issues.push_back({"KOMPOU1223", dialog, c.name,
                                      "the transparent text over bitmap '" + bm.name +
                                          "' has no colour of its own: with a contrast theme it is drawn in the theme's "
                                          "text colour (white with High Contrast Black) and may disappear",
                                      "Give the text a TextStyle with a Color that reads on the bitmap ({\\Style} at the "
                                      "start of the text)."});
                    break;
                }
        }
    }

    // Texts, laid out as the preview does, in each state the dialogs are shown in, at the usual display
    // scales: fonts do not grow exactly in step with the controls.
    std::map<std::pair<std::string, std::string>, std::string> texts;  // (dialog, control) -> what
    for (int dpi : {96, 120, 144, 192}) {
        ScaleFor scale(dpi);
        std::string at = dpi == 96 ? std::string() : " (at " + std::to_string(dpi * 100 / 96) + "% display scale)";
        for (const char* state : {"install", "change", "repair", "remove"}) {
            PreviewOptions opt;
            previewStateProperties(state, opt.properties);
            Renderer r(snap, {}, opt);
            r.checkTexts = true;
            for (auto& [dialog, cells] : dt->rows) {
                r.overflows.clear();
                r.render(dialog);
                for (auto& [control, what] : r.overflows) texts.emplace(std::pair{dialog, control}, what + at);
            }
        }
    }
    for (auto& [at, what] : texts)
        issues.push_back({"KOMPOU1222", at.first, at.second, "the text " + what,
                          "Shorten the text (ui.strings, the strings file or ui.pages), or make the control larger."});
    return issues;
}

std::string previewIndexHtml(const std::string& packageName, const std::string& state,
                             const std::vector<DialogPreview>& previews) {
    std::string h = "<!DOCTYPE html>\n<html lang=\"en\"><head><meta charset=\"utf-8\">\n<title>" + esc(packageName) +
                    " - dialog preview</title>\n<style>\n"
                    "body{font-family:'Segoe UI',system-ui,sans-serif;margin:24px;background:#fafafa;color:#1b1b1b}\n"
                    "h1{font-size:20px;margin:0 0 4px}p.note{color:#555;margin:0 0 20px;font-size:13px}\n"
                    "nav{margin:0 0 20px;font-size:13px;line-height:1.9}nav a{margin-right:10px;color:#0a5bb5}\n"
                    "figure{display:inline-block;vertical-align:top;margin:0 20px 28px 0}\n"
                    "figcaption{font-size:13px;margin:6px 0 0;color:#333}figcaption code{font-size:12px}\n"
                    "img{display:block;box-shadow:0 4px 14px rgba(0,0,0,.14)}\n</style></head><body>\n";
    h += "<h1>" + esc(packageName) + "</h1>\n<p class=\"note\">state: <b>" + esc(state) +
         "</b> &middot; rendered by <code>kompou preview</code> from the Dialog and Control tables. "
         "Text is measured with the Windows fonts; anti-aliasing and sample values differ from a real run.</p>\n<nav>";
    for (auto& p : previews) h += "<a href=\"#" + esc(p.name) + "\">" + esc(p.name) + "</a>";
    h += "</nav>\n";
    for (auto& p : previews)
        h += "<figure id=\"" + esc(p.name) + "\"><img src=\"" + esc(p.name) + ".svg\" alt=\"" + esc(p.name) +
             "\"><figcaption><code>" + esc(p.name) + "</code></figcaption></figure>\n";
    h += "</body></html>\n";
    return h;
}

void writePreviews(const std::string& dir, const std::string& packageName, const std::string& state,
                   const std::vector<DialogPreview>& previews) {
    // By the rules of Windows on every system: the name is also a relative URL in index.html.
    for (auto& p : previews)
        if (p.name.find('/') != std::string::npos || !isPathBelow(p.name, true))
            throw FatalError("KOMPOU7004", "cannot write the preview of the dialog '" + p.name + "': this is not the name of a file",
                             "The package is damaged, or made to write elsewhere: do not trust it if it is not yours. --dialog renders\n"
                             "only the dialogs it names.");
    const fs::path folder = fs::u8path(dir);
    std::error_code ec;
    fs::create_directories(folder, ec);
    auto write = [&](const std::string& name, const std::string& text) {
        const auto path = folder / fs::u8path(name);
        if (hasLinkBelow(folder, fs::u8path(name)))
            throw FatalError("KOMPOU7004", "cannot write " + path.u8string() + ": it is a link", "Delete the link, or choose another folder with -o.");
        std::ofstream f(path, std::ios::binary);
        f << text;
        f.close();
        if (!f) throw FatalError("KOMPOU7004", "cannot write " + path.u8string(), "Check the output folder (-o).");
    };
    for (auto& p : previews) write(p.name + ".svg", p.svg);
    write("index.html", previewIndexHtml(packageName, state, previews));
}

} // namespace kompou::msi
