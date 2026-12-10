#include "msi/Ui.h"

#include "core/Text.h"
#include "msi/UiStrings.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace fs = std::filesystem;

namespace kompou::msi {

namespace {

// Control attribute bits (reference: "Control Attributes").
constexpr int kVisible = 0x1, kEnabled = 0x2, kSunken = 0x4, kIndirect = 0x8;
constexpr int kTransparent = 0x10000, kNoPrefix = 0x20000;
constexpr int kSorted = 0x10000;        // ListBox
constexpr int kComboList = 0x20000;     // ComboBox: pick from the list only
constexpr int kPassword = 0x200000;     // Edit
constexpr int kProgress95 = 0x10000;    // ProgressBar
constexpr int kFixedVolume = 0x20000, kRemoteVolume = 0x40000;
constexpr int kShowRollbackCost = 0x400000;
constexpr int kElevationShield = 0x800000;
// Dialog attribute bits (reference: "Dialog Style Bits").
constexpr int kDlgVisible = 0x1, kDlgModal = 0x2, kDlgTrackDiskSpace = 0x20, kDlgError = 0x10000;
constexpr int kDlgStd = kDlgVisible | kDlgModal;

// Layout (dialog units) of the 370x270 wizard pages.
constexpr int kW = 370, kH = 270, kButtonY = 243, kButtonW = 56, kButtonH = 17;
constexpr int kBackX = 180, kNextX = 236, kCancelX = 304;

// Layout of the controls of ui.pages: a column below the banner.
constexpr int kPageX = 20, kPageW = 330, kPageTop = 52, kPageBottom = 228;

const std::set<std::string> kBuiltInDialogs = {
    "WelcomeDlg",  "WelcomeLicenseDlg", "LicenseDlg",    "ScopeDlg",          "FolderDlg",         "SetupTypeDlg",
    "CustomizeDlg", "BrowseDlg",        "DiskCostDlg",   "VerifyReadyDlg",    "PrepareDlg",        "ProgressDlg",
    "ExitDlg",     "UserExitDlg",       "FatalErrorDlg", "MaintenanceWelcomeDlg", "MaintenanceTypeDlg", "ResumeDlg",
    "CancelDlg",   "ErrorDlg",          "WaitForCostingDlg", "FilesInUse",    "MsiRMFilesInUse",   "OutOfDiskDlg",
    "OutOfRbDiskDlg"};

/// Lines a text needs in a column `width` dialog units wide (a rough measure: an average Latin
/// letter is 4 units wide, a CJK character about twice that).
int estimateLines(const std::string& text, int width) {
    int lines = 0;
    double line = 0;
    bool any = false;
    for (size_t i = 0; i < text.size();) {
        unsigned char ch = (unsigned char)text[i];
        if (ch == '\n') {
            lines += 1 + int(line / width);
            line = 0;
            ++i;
            continue;
        }
        size_t len = ch < 0x80 ? 1 : ch < 0xE0 ? 2 : ch < 0xF0 ? 3 : 4;
        if (ch != '&') line += len >= 3 ? 8.5 : 4.4;
        any = true;
        i += len;
    }
    if (!any && lines == 0) return 1;
    return lines + 1 + int(line * 1.1 / width);
}

const std::string kBannerBmp = "KompouUIBanner";
const std::string kDialogBmp = "KompouUIDialog";
const std::string kBrowseProp = "_KompouBrowseProperty";
const std::string kFontNormal = "KompouUI_Font_Normal";
const std::string kFontTitle = "KompouUI_Font_Title";
const std::string kFontBigger = "KompouUI_Font_Bigger";
// The texts drawn over the banner and dialog bitmaps. Their styles give the text colour (black, as
// Windows draws text anyway): a contrast theme makes the default text colour light, and transparent
// text over the light bitmaps would disappear. Windows Installer keeps the colour of a style.
const std::string kFontOnBitmap = "KompouUI_Font_OnBitmap";

std::string styled(const std::string& style, const std::string& text) { return "{\\" + style + "}" + text; }
std::string both(const std::string& a, const std::string& b) { return a.empty() ? b : b.empty() ? a : "(" + a + ") AND " + b; }

bool focusable(const std::string& type) {
    static const std::set<std::string> t = {"PushButton", "CheckBox", "Edit", "PathEdit", "RadioButtonGroup", "ScrollableText",
                                            "SelectionTree", "DirectoryCombo", "DirectoryList", "ListBox", "ComboBox",
                                            "VolumeCostList", "MaskedEdit", "ListView"};
    return t.count(type) != 0;
}

size_t editDistance(const std::string& a, const std::string& b) {
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j)
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + (tolower(a[i - 1]) == tolower(b[j - 1]) ? 0 : 1)});
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

// ------------------------------------------------------------------ bitmaps

struct Rgb {
    double r, g, b;
};

Rgb mix(Rgb a, Rgb b, double t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }

template <class Fn>
void writeBmp(const std::string& path, int w, int h, Fn&& pixel) {
    int stride = (w * 3 + 3) & ~3;
    uint32_t dataSize = uint32_t(stride * h), fileSize = 54 + dataSize;
    std::vector<uint8_t> buf(fileSize, 0);
    auto put16 = [&](size_t o, uint16_t v) { buf[o] = uint8_t(v); buf[o + 1] = uint8_t(v >> 8); };
    auto put32 = [&](size_t o, uint32_t v) { for (int i = 0; i < 4; ++i) buf[o + i] = uint8_t(v >> (8 * i)); };
    buf[0] = 'B';
    buf[1] = 'M';
    put32(2, fileSize);
    put32(10, 54);
    put32(14, 40);
    put32(18, uint32_t(w));
    put32(22, uint32_t(h));
    put16(26, 1);
    put16(28, 24);
    put32(34, dataSize);
    put32(38, 2835);
    put32(42, 2835);
    for (int y = 0; y < h; ++y) {
        size_t row = 54 + size_t(stride) * size_t(h - 1 - y);  // bottom-up
        for (int x = 0; x < w; ++x) {
            Rgb c = pixel(x, y);
            auto clamp = [](double v) { return uint8_t(std::lround(std::clamp(v, 0.0, 255.0))); };
            buf[row + size_t(x) * 3 + 0] = clamp(c.b);
            buf[row + size_t(x) * 3 + 1] = clamp(c.g);
            buf[row + size_t(x) * 3 + 2] = clamp(c.r);
        }
    }
    std::ofstream f(fs::u8path(path), std::ios::binary);
    f.write(reinterpret_cast<const char*>(buf.data()), std::streamsize(buf.size()));
}

/// Soft-edged disc: coverage 0..1 at (x, y).
double disc(double x, double y, double cx, double cy, double r) {
    double d = std::hypot(x - cx, y - cy);
    return std::clamp(r - d + 0.5, 0.0, 1.0);
}

const Rgb kWhite{255, 255, 255};
const Rgb kNavy{15, 42, 74};
const Rgb kBlue{38, 103, 168};
const Rgb kSky{63, 167, 214};
const Rgb kMint{124, 198, 164};

} // namespace

void writeDefaultBannerBitmap(const std::string& path) {
    // White, with overlapping translucent discs at the right end (the title text sits on the left).
    writeBmp(path, 493, 58, [](int x, int y) {
        Rgb c = kWhite;
        c = mix(c, kSky, 0.30 * disc(x, y, 470, 8, 38));
        c = mix(c, kBlue, 0.22 * disc(x, y, 432, 52, 30));
        c = mix(c, kMint, 0.35 * disc(x, y, 488, 50, 22));
        c = mix(c, kBlue, 0.55 * disc(x, y, 452, 22, 6));
        return c;
    });
}

void writeDefaultDialogBitmap(const std::string& path) {
    // A 164 px panel on the left (gradient with translucent discs), white elsewhere for the text.
    writeBmp(path, 493, 312, [](int x, int y) {
        if (x >= 164) return kWhite;
        Rgb c = mix(kNavy, kBlue, double(y) / 311.0);
        c = mix(c, kWhite, 0.10 * disc(x, y, 40, 250, 95));
        c = mix(c, kSky, 0.30 * disc(x, y, 140, 70, 60));
        c = mix(c, kMint, 0.40 * disc(x, y, 60, 120, 18));
        c = mix(c, kWhite, 0.65 * disc(x, y, 108, 182, 7));
        if (x >= 160) c = mix(c, kSky, 0.8);  // edge highlight
        return c;
    });
}

std::vector<std::string> uiStringIds() {
    std::vector<std::string> ids;
    for (size_t i = 0; i < kUiStringCount; ++i) ids.emplace_back(kUiStrings[i].id);
    return ids;
}

namespace {

/// RTF \fcharset of an ANSI code page.
int rtfCharset(int codepage) {
    switch (codepage) {
        case 874: return 222;
        case 932: return 128;
        case 936: return 134;
        case 949: return 129;
        case 950: return 136;
        case 1250: return 238;
        case 1251: return 204;
        case 1253: return 161;
        case 1254: return 162;
        case 1255: return 177;
        case 1256: return 178;
        case 1257: return 186;
        case 1258: return 163;
        default: return 0;
    }
}

/// Plain text (UTF-8) -> RTF for the ScrollableText control, in the dialog font.
std::string textToRtf(const std::string& utf8In, int codepage, const std::string& face, int size) {
    std::string utf8 = utf8In;
    if (startsWith(utf8, "\xEF\xBB\xBF")) utf8 = utf8.substr(3);
    std::wstring w = widen(utf8);
    int cp = codepage > 0 && codepage != 65001 ? codepage : 1252;
    std::string out = "{\\rtf1\\ansi\\ansicpg" + std::to_string(cp) + "\\deff0{\\fonttbl{\\f0\\fnil\\fcharset" +
                      std::to_string(rtfCharset(cp)) + " " + face + ";}}";
    out += "\\viewkind4\\uc1\\pard\\f0\\fs" + std::to_string(size * 2) + " ";
    for (wchar_t ch : w) {
        if (ch == L'\r') continue;
        if (ch == L'\n') out += "\\par\n";
        else if (ch == L'\t') out += "\\tab ";
        else if (ch == L'\\' || ch == L'{' || ch == L'}') {
            out += '\\';
            out += char(ch);
        } else if (ch < 128) out += char(ch);
        else out += "\\u" + std::to_string(int(int16_t(ch))) + "?";
    }
    return out + "\\par\n}";
}

struct Ctl {
    std::string name, type;
    int x, y, w, h, attrs;
    std::string property, text;
};

struct Dlg {
    std::string name;
    int w, h, attrs;
    std::string title, first, def, cancel;
    std::vector<Ctl> ctls;
};

class Generator {
public:
    explicit Generator(UiContext& c) : ctx(c), u(c.pkg.ui) {}

    void run() {
        if (u.dialogs.empty()) return;
        set = u.dialogs;
        ja = u.builtinTexts == "ja";
        dual = ctx.pkg.product.scope == ir::InstallScope::PerUserOrMachine;
        perMachine = ctx.pkg.product.scope == ir::InstallScope::PerMachine;
        hasTree = set == "features" || set == "setupType" || set == "scope";
        hasInstallDir = set == "folder" || set == "scope";
        if (!prepare()) return;

        textStyles();
        uiText();
        commonDialogs();
        wizard();
        maintenance();
        emit();
        sequences();
        properties();
    }

private:
    UiContext& ctx;
    const ir::Ui& u;
    std::string set;
    bool ja = false, dual = false, perMachine = false, hasTree = false, hasInstallDir = false;
    std::map<std::string, std::string> strings, uiTexts;
    std::string fontFace;
    int fontSize = 8;
    std::string installDir, licenseRtf, relativeInstallPath;
    std::vector<std::string> chain;
    std::deque<Dlg> dialogs;
    std::map<std::string, int> eventOrder;
    std::map<std::string, const ir::UiPage*> pageById;  // ui.pages placed in the wizard

    // ------------------------------------------------------------ inputs
    const std::string& S(const std::string& id) {
        auto it = strings.find(id);
        if (it == strings.end()) throw std::logic_error("missing UI string " + id);
        return it->second;
    }

    bool prepare() {
        auto& d = ctx.diags;
        const std::string w = u.where;
        // Texts, lowest priority first: built in (en, ja), the strings file of the culture,
        // ui.strings of the definition. `source` remembers where each text came from.
        const bool builtin = !u.builtinTexts.empty();
        const std::string sfName = u.stringsFile.empty() ? std::string("the strings file") : u.stringsFile;
        std::map<std::string, std::string> source;
        std::set<std::string> known, knownUiText;
        for (size_t i = 0; i < kUiStringCount; ++i) {
            known.insert(kUiStrings[i].id);
            if (builtin) strings[kUiStrings[i].id] = ja ? kUiStrings[i].ja : kUiStrings[i].en, source[kUiStrings[i].id] = "built-in";
        }
        for (size_t i = 0; i < kUiTextRowCount; ++i) {
            knownUiText.insert(kUiTextRows[i].id);
            if (builtin) uiTexts[kUiTextRows[i].id] = ja ? kUiTextRows[i].ja : kUiTextRows[i].en;
        }
        auto unknown = [&](const std::string& where, const std::string& id, const std::set<std::string>& ids, const char* list) {
            std::string best;
            size_t bestD = 99;
            for (auto& k : ids)
                if (auto dd = editDistance(id, k); dd < bestD) bestD = dd, best = k;
            d.error("KOMPOU1205", where, std::string("unknown ") + list + " id '" + id + "'",
                    bestD <= 4 ? "Did you mean '" + best + "'? (All ids are listed in docs/ui.md.)"
                               : "Use one of the ids listed in docs/ui.md, e.g. WelcomeTitle or ExitText.");
        };
        // Ids renamed in v0.4.1, accepted for now.
        static const std::map<std::string, std::string> renamed = {{"WelcomeEulaTitle", "WelcomeLicenseTitle"},
                                                                   {"InstallDirTitle", "FolderTitle"},
                                                                   {"InstallDirDescription", "FolderDescription"},
                                                                   {"InstallDirLabel", "FolderLabel"}};
        auto current = [&](const std::string& id, const std::string& where) {
            auto r = renamed.find(id);
            if (r == renamed.end()) return id;
            d.warning("KOMPOU1212", where, "text id '" + id + "' is now called '" + r->second + "'",
                      "Rename it to " + r->second + " (the old id will be removed).");
            return r->second;
        };
        for (auto& [oldId, text] : u.cultureUi) {
            auto id = current(oldId, sfName + ": ui." + oldId);
            if (!known.count(id)) unknown(sfName + ": ui." + id, id, known, "UI string");
            else strings[id] = text, source[id] = sfName + ": ui." + id;
        }
        for (auto& [id, text] : u.cultureUiText) {
            if (!knownUiText.count(id)) unknown(sfName + ": uiText." + id, id, knownUiText, "UIText");
            else uiTexts[id] = text;
        }
        for (auto& [oldId, text] : u.strings) {
            auto id = current(oldId, w + ".strings." + oldId);
            if (!known.count(id)) unknown(w + ".strings." + id, id, known, "UI string");
            else strings[id] = text, source[id] = w + ".strings." + id;
        }

        // A culture without built-in texts needs every text from its strings file.
        std::vector<std::string> missing;
        for (auto& id : known)
            if (!strings.count(id)) missing.push_back(id);
        for (auto& id : knownUiText)
            if (!uiTexts.count(id)) missing.push_back("uiText." + id);
        if (!missing.empty()) {
            const std::string& culture = ctx.pkg.product.culture;
            std::string list;
            for (size_t i = 0; i < missing.size() && i < 5; ++i) list += (i ? ", " : "") + missing[i];
            if (missing.size() > 5) list += ", ...";
            d.error("KOMPOU1211", u.stringsFile.empty() ? w : u.stringsFile,
                    std::to_string(missing.size()) + " dialog text(s) of " + (culture.empty() ? "this culture" : culture) +
                        " are missing (" + list + ")",
                    u.stringsFile.empty()
                        ? "Dialog texts are built in for English and Japanese only. Write the strings file and translate it:\n"
                          "  kompou strings " + culture + " -o strings/" + culture + ".json"
                        : "Add the missing ids (kompou strings " + culture + " -o " + u.stringsFile + " adds them).");
            return false;
        }

        // Every text is stored in the database code page.
        const int cp = ctx.pkg.product.codepage;
        for (auto& [id, text] : strings)
            if (!representable(text, cp)) {
                d.error("KOMPOU1206", source[id], "dialog text '" + id + "' cannot be written in code page " + std::to_string(cp),
                        "Use the code page of the texts' language (leave product.codepage out to follow the culture),\n"
                        "or change the text.");
                break;
            }
        for (auto& [id, text] : uiTexts)
            if (!representable(text, cp)) {
                d.error("KOMPOU1206", (u.cultureUiText.count(id) ? sfName + ": uiText." : std::string("built-in uiText.")) + id,
                        "UIText '" + id + "' cannot be written in code page " + std::to_string(cp),
                        "Use the code page of the texts' language (leave product.codepage out to follow the culture).");
                break;
            }

        // Font: the definition, else the strings file, else the built-in default.
        fontFace = !u.fontFace.empty() ? u.fontFace : !u.cultureFontFace.empty() ? u.cultureFontFace : ja ? "MS UI Gothic" : "Tahoma";
        fontSize = u.fontSize > 0 ? u.fontSize : u.cultureFontSize > 0 ? u.cultureFontSize : ja ? 9 : 8;

        // The directory users can change.
        if (hasInstallDir || hasTree) {
            installDir = u.installDirectory;
            std::set<std::string> ids;
            for (auto& dir : ctx.pkg.directories) ids.insert(dir.id);
            if (installDir.empty()) {
                if (ids.count("INSTALLFOLDER")) installDir = "INSTALLFOLDER";
                else {
                    std::vector<std::string> top;
                    for (auto& dir : ctx.pkg.directories)
                        if (!ids.count(dir.parent)) top.push_back(dir.id);
                    if (top.size() == 1) installDir = top[0];
                }
            }
            if (installDir.empty() && hasInstallDir)
                d.error("KOMPOU1201", w + ".installDirectory", "cannot tell which directory the user may change",
                        "Set ui.installDirectory to one of your directory ids, e.g. installDirectory: \"INSTALLFOLDER\".");
            else if (!installDir.empty() && !ids.count(installDir))
                d.error("KOMPOU1201", w + ".installDirectory", "directory '" + installDir + "' is not defined",
                        "Use an id from `directories`.");
            else if (!installDir.empty() && toUpperAscii(installDir) != installDir)
                d.error("KOMPOU1202", w + ".installDirectory", "directory id '" + installDir + "' is not a public property",
                        "Only UPPERCASE directory ids can be changed by the user; rename it, e.g. INSTALLFOLDER.");
        }
        if (set == "scope") {
            if (!dual)
                d.error("KOMPOU1203", w + ".dialogs", "the scope dialogs let the user choose per-user or per-machine",
                        "Set product.scope: \"perUserOrMachine\" (a dual-purpose package).");
            // Path of the install directory below Program Files, for switching the scope in the UI.
            std::map<std::string, const ir::Directory*> byId;
            for (auto& dir : ctx.pkg.directories) byId[dir.id] = &dir;
            std::vector<std::string> parts;
            std::string cur = installDir, root;
            for (int guard = 0; guard < 64 && byId.count(cur); ++guard) {
                auto* dir = byId[cur];
                if (dir->name != ".") parts.insert(parts.begin(), dir->name);
                cur = dir->parent;
            }
            root = cur;
            relativeInstallPath = join(parts, "\\");
            bool x86 = ctx.pkg.product.platform == ir::Platform::X86;
            if (!installDir.empty() && root != (x86 ? "ProgramFilesFolder" : "ProgramFiles64Folder"))
                d.error("KOMPOU1204", w + ".installDirectory",
                        "the scope dialogs need the install directory below " +
                            std::string(x86 ? "ProgramFilesFolder" : "ProgramFiles64Folder") + " (it is below " + root + ")",
                        "Windows Installer redirects Program Files to %LOCALAPPDATA%\\Programs for per-user installs;\n"
                        "other folders cannot follow the scope the user chooses.");
        }

        if (!u.license.empty()) {
            std::ifstream f(fs::u8path(u.license), std::ios::binary);
            if (!f) {
                d.error("KOMPOU1208", w + ".license", "license file '" + u.license + "' not found",
                        "Give a path relative to installer.ts, e.g. license: \"LICENSE.rtf\" or \"LICENSE.txt\".");
            } else {
                std::stringstream ss;
                ss << f.rdbuf();
                std::string content = ss.str();
                if (toLowerAscii(fs::u8path(u.license).extension().u8string()) == ".rtf") {
                    if (!startsWith(content, "{\\rtf"))
                        d.error("KOMPOU1208", w + ".license", "'" + u.license + "' is not an RTF document",
                                "Save it as Rich Text Format, or give a .txt file (converted to RTF for you).");
                    else if (std::any_of(content.begin(), content.end(), [](char c) { return (unsigned char)c >= 0x80; }))
                        d.error("KOMPOU1208", w + ".license", "'" + u.license + "' contains non-ASCII bytes",
                                "Save the RTF with escaped characters (WordPad and Word do), or use a UTF-8 .txt file.");
                    licenseRtf = content;
                } else {
                    licenseRtf = textToRtf(content, ctx.pkg.product.codepage, fontFace, fontSize);
                }
            }
        }
        for (auto [file, key] : {std::pair{u.bannerBitmap, "bannerBitmap"}, std::pair{u.dialogBitmap, "dialogBitmap"}}) {
            if (file.empty()) continue;
            std::ifstream f(fs::u8path(file), std::ios::binary);
            char magic[2] = {};
            if (!f || !f.read(magic, 2) || magic[0] != 'B' || magic[1] != 'M')
                d.error("KOMPOU1209", w + "." + key, "'" + file + "' is not a .bmp file",
                        std::string("Give a Windows bitmap (.bmp), ") +
                            (std::string(key) == "bannerBitmap" ? "493 x 58 pixels." : "493 x 312 pixels (text starts 180 px from the left)."));
        }
        if (!u.launchFile.empty() && ctx.fileName(u.launchFile).empty())
            d.error("KOMPOU1207", w + ".launch.file", "file '" + u.launchFile + "' is not installed by this package",
                    "Give the id of a file (set `id` on the file, or use the component id of a single-file component).");
        checkPages();
        return !d.hasErrors();
    }

    /// ui.pages: ids, properties, default values and the code page of the texts. The place in the
    /// wizard (`after`) is checked when the wizard is put together.
    void checkPages() {
        auto& d = ctx.diags;
        const int cp = ctx.pkg.product.codepage;
        std::set<std::string> props;
        for (auto& p : u.pages) {
            if (kBuiltInDialogs.count(p.id) || p.id.size() > 72 || p.id.empty() ||
                !std::all_of(p.id.begin(), p.id.end(), [](char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '.'; }) ||
                std::isdigit((unsigned char)p.id[0]))
                d.error("KOMPOU1213", p.where,
                        kBuiltInDialogs.count(p.id) ? "'" + p.id + "' is the id of a built-in dialog" : "'" + p.id + "' is not a valid dialog id",
                        "Give the page an id of letters, digits and \"_\" (up to 72 characters), e.g. ServerDlg.");
            auto text = [&](const std::string& t, const std::string& where) {
                if (!representable(t, cp))
                    d.error("KOMPOU1206", where, "the text cannot be written in code page " + std::to_string(cp),
                            "Use the code page of the texts' language (leave product.codepage out to follow the culture),\n"
                            "or change the text.");
            };
            text(p.title, p.where + ".title");
            text(p.description, p.where + ".description");
            for (auto& c : p.controls) {
                text(c.text, c.where + ".text");
                text(c.label, c.where + ".label");
                for (auto& [value, t] : c.choices) text(t, c.where + ".choices");
                if (c.type == "text") continue;
                if (c.property.empty()) continue;  // reported by the parser
                if (toUpperAscii(c.property) != c.property) {
                    d.error("KOMPOU1214", c.where + ".property", "property '" + c.property + "' is not a public property",
                            "Use an UPPERCASE name (e.g. " + toUpperAscii(c.property) +
                                "): only public properties reach the installation.");
                    continue;
                }
                if (!props.insert(c.property).second) {
                    d.error("KOMPOU1214", c.where + ".property", "property '" + c.property + "' is already set by another control",
                            "Give every control of ui.pages its own property.");
                    continue;
                }
                std::string value = c.value;
                if (!c.choices.empty()) {
                    if (value.empty() && ctx.property(c.property).empty()) value = c.choices.front().first;
                    auto known = !value.empty() ? value : ctx.property(c.property);
                    if (std::none_of(c.choices.begin(), c.choices.end(), [&](auto& ch) { return ch.first == known; }))
                        d.error("KOMPOU1214", c.where + ".value", "'" + known + "' is not one of the choices of " + c.property,
                                "Use the value of one of the choices.");
                }
                if (!value.empty()) {
                    if (!ctx.property(c.property).empty())
                        d.error("KOMPOU1214", c.where + ".value",
                                "property " + c.property + " also has a value in `properties`",
                                "Give the starting value in one place: here, or in `properties`.");
                    else
                        ctx.setProperty(c.property, value);
                }
                // Values chosen in the wizard are passed on to the (elevated) installation.
                if (std::find(ctx.secureProperties.begin(), ctx.secureProperties.end(), c.property) == ctx.secureProperties.end())
                    ctx.secureProperties.push_back(c.property);
                if (c.password &&
                    std::find(ctx.hiddenProperties.begin(), ctx.hiddenProperties.end(), c.property) == ctx.hiddenProperties.end())
                    ctx.hiddenProperties.push_back(c.property);
            }
        }
    }

    // ------------------------------------------------------------ builder
    Dlg& dialog(const std::string& name, int w = kW, int h = kH, int attrs = kDlgStd) {
        dialogs.push_back({name, w, h, attrs, S("Title"), {}, {}, {}, {}});
        return dialogs.back();
    }
    void ctl(Dlg& d, const std::string& name, const std::string& type, int x, int y, int w, int h, int attrs,
             const std::string& text = {}, const std::string& prop = {}) {
        // Static controls are created disabled (greyed text) unless Enabled is set; they never take focus anyway.
        if (type == "Text" || type == "Bitmap" || type == "Icon" || type == "Line" || type == "GroupBox" ||
            type == "ProgressBar")
            attrs |= kEnabled;
        d.ctls.push_back({name, type, x, y, w, h, attrs, prop, text});
    }
    void ev(const Dlg& d, const std::string& c, const std::string& event, const std::string& arg, const std::string& cond = "1") {
        int order = ++eventOrder[d.name + "/" + c];
        ctx.db.table("ControlEvent").add({{"Dialog_", d.name}, {"Control_", c}, {"Event", event}, {"Argument", arg},
                                          {"Condition", cond}, {"Ordering", order}});
    }
    void sub(const Dlg& d, const std::string& c, const std::string& event, const std::string& attribute) {
        ctx.db.table("EventMapping").add({{"Dialog_", d.name}, {"Control_", c}, {"Event", event}, {"Attribute", attribute}});
    }
    void cc(const Dlg& d, const std::string& c, const std::string& action, const std::string& cond) {
        ctx.db.table("ControlCondition").add({{"Dialog_", d.name}, {"Control_", c}, {"Action", action}, {"Condition", cond}});
    }
    /// Shown only while `cond` is true.
    void showIf(const Dlg& d, const std::string& c, const std::string& cond) {
        cc(d, c, "Show", cond);
        cc(d, c, "Hide", "NOT (" + cond + ")");
    }

    // ------------------------------------------------------------ building blocks
    void banner(Dlg& d, const std::string& titleId, const std::string& descId) {
        ctl(d, "BannerBitmap", "Bitmap", 0, 0, kW, 44, kVisible, kBannerBmp);
        ctl(d, "BannerLine", "Line", 0, 44, kW, 0, kVisible);
        if (!titleId.empty())
            ctl(d, "Title", "Text", 15, 6, 280, 15, kVisible | kTransparent | kNoPrefix, styled(kFontTitle, S(titleId)));
        if (!descId.empty())
            ctl(d, "Description", "Text", 25, 23, 280, 15, kVisible | kTransparent | kNoPrefix, styled(kFontOnBitmap, S(descId)));
        ctl(d, "BottomLine", "Line", 0, 234, kW, 0, kVisible);
    }
    void exterior(Dlg& d, const std::string& titleId, const std::string& textId) {
        ctl(d, "Bitmap", "Bitmap", 0, 0, kW, 234, kVisible, kDialogBmp);
        ctl(d, "Title", "Text", 135, 20, 220, 60, kVisible | kTransparent | kNoPrefix, styled(kFontBigger, S(titleId)));
        ctl(d, "Description", "Text", 135, 80, 220, 60, kVisible | kTransparent | kNoPrefix, styled(kFontOnBitmap, S(textId)));
        ctl(d, "BottomLine", "Line", 0, 234, kW, 0, kVisible);
    }
    /// Back button; `targets` are (dialog, condition); empty = disabled.
    void back(Dlg& d, const std::vector<std::pair<std::string, std::string>>& targets) {
        ctl(d, "Back", "PushButton", kBackX, kButtonY, kButtonW, kButtonH, targets.empty() ? kVisible : kVisible | kEnabled, S("Back"));
        for (auto& [target, cond] : targets) ev(d, "Back", "NewDialog", target, cond.empty() ? "1" : cond);
    }
    void back(Dlg& d, const std::string& target) {
        if (target.empty()) back(d, std::vector<std::pair<std::string, std::string>>{});
        else back(d, {{target, "1"}});
    }
    /// Next button that opens `target` (empty = disabled). `enableCond` gates it (e.g. license accepted).
    void next(Dlg& d, const std::string& target, const std::string& enableCond = {},
              const std::vector<std::array<std::string, 3>>& before = {}, const std::string& when = {}) {
        int attrs = kVisible | (target.empty() || !enableCond.empty() ? 0 : kEnabled);
        ctl(d, "Next", "PushButton", kNextX, kButtonY, kButtonW, kButtonH, attrs, S("Next"));
        if (target.empty()) return;
        d.def = "Next";
        if (!enableCond.empty()) {
            cc(d, "Next", "Enable", enableCond);
            cc(d, "Next", "Disable", "NOT (" + enableCond + ")");
        }
        for (auto& e : before) ev(d, "Next", e[0], e[1], e[2]);
        std::string cond = both(enableCond, when);
        ev(d, "Next", "NewDialog", target, cond.empty() ? "1" : cond);
    }
    void cancel(Dlg& d, bool enabled = true) {
        ctl(d, "Cancel", "PushButton", kCancelX, kButtonY, kButtonW, kButtonH, enabled ? kVisible | kEnabled : kVisible, S("Cancel"));
        if (enabled) {
            ev(d, "Cancel", "SpawnDialog", "CancelDlg");
            d.cancel = "Cancel";
        }
    }
    /// Events that end the wizard and start the installation, with the disk space checks.
    void installEvents(const Dlg& d, const std::string& c) {
        const std::string rbPrompt = "OutOfDiskSpace = 1 AND OutOfNoRbDiskSpace = 0 AND (PROMPTROLLBACKCOST=\"P\" OR NOT PROMPTROLLBACKCOST)";
        const std::string rbDisable = "OutOfDiskSpace = 1 AND OutOfNoRbDiskSpace = 0 AND PROMPTROLLBACKCOST=\"D\"";
        const std::string fail = "(OutOfDiskSpace = 1 AND OutOfNoRbDiskSpace = 1) OR (OutOfDiskSpace = 1 AND PROMPTROLLBACKCOST=\"F\")";
        ev(d, c, "SpawnWaitDialog", "WaitForCostingDlg", "CostingComplete = 1");
        ev(d, c, "EndDialog", "Return", "OutOfDiskSpace <> 1");
        ev(d, c, "SpawnDialog", "OutOfRbDiskDlg", rbPrompt);
        ev(d, c, "EnableRollback", "False", rbDisable);
        ev(d, c, "EndDialog", "Return", rbDisable);
        ev(d, c, "SpawnDialog", "OutOfDiskDlg", fail);
    }
    /// The button(s) at the Next position that start the installation or the chosen maintenance
    /// operation. A dual-purpose package gets a second Install button with the UAC shield, shown
    /// when the per-machine scope is selected.
    void actionButton(Dlg& d, const std::string& name, const std::string& textId, const std::string& showCond,
                      const std::vector<std::pair<std::string, std::string>>& pre, const std::string& enableCond = {}) {
        struct Variant {
            std::string ctl, cond;
            bool shield;
        };
        std::vector<Variant> variants;
        if (dual && name == "Install") {
            variants.push_back({name, both(showCond, "MSIINSTALLPERUSER = 1"), false});
            variants.push_back({name + "Elevated", both(showCond, "NOT (MSIINSTALLPERUSER = 1)"), true});
        } else {
            variants.push_back({name, showCond, perMachine});
        }
        for (auto& v : variants) {
            bool always = v.cond.empty();
            // Created visible even with a condition: Windows Installer gives the focus before it applies the
            // conditions, so a hidden first control would pass the focus to Cancel. Hiding the variants that
            // do not apply then moves the focus on to the one that is shown.
            int attrs = kVisible | (enableCond.empty() ? kEnabled : 0) | (v.shield ? kElevationShield : 0);
            ctl(d, v.ctl, "PushButton", kNextX, kButtonY, kButtonW, kButtonH, attrs, S(textId));
            if (always) d.def = v.ctl;
            else {
                showIf(d, v.ctl, v.cond);
                cc(d, v.ctl, "Default", v.cond);
            }
            if (!enableCond.empty()) {
                cc(d, v.ctl, "Enable", enableCond);
                cc(d, v.ctl, "Disable", "NOT (" + enableCond + ")");
            }
            for (auto& [e, a] : pre) ev(d, v.ctl, e, a);
            installEvents(d, v.ctl);
        }
    }
    std::string prevOf(const std::string& name) const {
        auto it = std::find(chain.begin(), chain.end(), name);
        return it == chain.end() || it == chain.begin() ? std::string() : *(it - 1);
    }
    std::string nextOf(const std::string& name) const {
        auto it = std::find(chain.begin(), chain.end(), name);
        return it == chain.end() || it + 1 == chain.end() ? std::string() : *(it + 1);
    }

    // ------------------------------------------------------------ tables
    void textStyles() {
        const std::string& face = fontFace;
        const int size = fontSize;
        auto& t = ctx.db.table("TextStyle");
        t.add({{"TextStyle", kFontNormal}, {"FaceName", face}, {"Size", size}});
        // Title and Bigger are only used over the bitmaps (see kFontOnBitmap).
        t.add({{"TextStyle", kFontTitle}, {"FaceName", face}, {"Size", size + 1}, {"Color", 0}, {"StyleBits", 1}});
        t.add({{"TextStyle", kFontBigger}, {"FaceName", face}, {"Size", size + 4}, {"Color", 0}, {"StyleBits", 1}});
        t.add({{"TextStyle", kFontOnBitmap}, {"FaceName", face}, {"Size", size}, {"Color", 0}});
    }

    void uiText() {
        auto& t = ctx.db.table("UIText");
        for (size_t i = 0; i < kUiTextRowCount; ++i) {
            const std::string& text = uiTexts[kUiTextRows[i].id];
            Row& r = t.add({{"Key", std::string(kUiTextRows[i].id)}});
            if (!text.empty()) r[1] = text;
        }
    }

    // ------------------------------------------------------------ dialogs used by every set
    void commonDialogs() {
        {   // Error dialog (ErrorDialog property): Windows Installer shows the buttons it needs.
            auto& d = dialog("ErrorDlg", 270, 105, kDlgStd | kDlgError);
            ctl(d, "ErrorText", "Text", 48, 15, 205, 60, kVisible | kNoPrefix, "Information text");
            // The buttons must be named A, C, I, N, O, R, Y (ICE20, "Error Dialog").
            for (auto [c, id, result] : {std::tuple{"A", "Abort", "ErrorAbort"}, {"C", "Cancel", "ErrorCancel"},
                                         {"I", "Ignore", "ErrorIgnore"}, {"N", "No", "ErrorNo"}, {"O", "OK", "ErrorOk"},
                                         {"R", "Retry", "ErrorRetry"}, {"Y", "Yes", "ErrorYes"}}) {
                ctl(d, c, "PushButton", 100, 80, 56, 17, kVisible | kEnabled, S(id));
                ev(d, c, "EndDialog", result);
            }
            d.first = "ErrorText";  // ICE20
        }
        {
            auto& d = dialog("CancelDlg", 260, 85);
            ctl(d, "Text", "Text", 48, 15, 194, 30, kVisible | kNoPrefix, S("CancelText"));
            ctl(d, "Yes", "PushButton", 72, 57, 56, 17, kVisible | kEnabled, S("Yes"));
            ctl(d, "No", "PushButton", 132, 57, 56, 17, kVisible | kEnabled, S("No"));
            ev(d, "Yes", "EndDialog", "Exit");
            ev(d, "No", "EndDialog", "Return");
            d.first = d.def = d.cancel = "No";
        }
        {
            auto& d = dialog("WaitForCostingDlg", 260, 85);
            ctl(d, "Text", "Text", 48, 15, 194, 30, kVisible | kNoPrefix, S("WaitForCostingText"));
            ctl(d, "Return", "PushButton", 102, 57, 56, 17, kVisible | kEnabled, S("Return"));
            ev(d, "Return", "EndDialog", "Exit");
            d.first = d.def = d.cancel = "Return";
        }
        {   // Windows Installer looks these two up by name. ICE20 wants a ListBox table (it may be empty:
            // the installer fills FileInUseProcess itself).
            ctx.db.table("ListBox");
            auto& d = dialog("FilesInUse");
            banner(d, "FilesInUseTitle", "FilesInUseDescription");
            ctl(d, "Text", "Text", 20, 55, 330, 30, kVisible | kNoPrefix, S("FilesInUseText"));
            ctl(d, "List", "ListBox", 20, 87, 330, 130, kVisible | kEnabled | kSunken | kSorted, {}, "FileInUseProcess");
            ctl(d, "Ignore", "PushButton", 168, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Ignore"));
            ctl(d, "Retry", "PushButton", kNextX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Retry"));
            ctl(d, "Exit", "PushButton", kCancelX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Exit"));
            ev(d, "Ignore", "EndDialog", "Ignore");
            ev(d, "Retry", "EndDialog", "Retry");
            ev(d, "Exit", "EndDialog", "Exit");
            d.first = d.def = "Retry";
            d.cancel = "Exit";
        }
        {
            auto& d = dialog("MsiRMFilesInUse");
            banner(d, "FilesInUseTitle", "FilesInUseDescription");
            ctl(d, "Text", "Text", 20, 55, 330, 30, kVisible | kNoPrefix, S("RMFilesInUseText"));
            ctl(d, "List", "ListBox", 20, 87, 330, 95, kVisible | kEnabled | kSunken | kSorted, {}, "FileInUseProcess");
            ctl(d, "ShutdownOption", "RadioButtonGroup", 26, 188, 305, 40, kVisible | kEnabled, {}, "KompouUIRMOption");
            auto& rb = ctx.db.table("RadioButton");
            rb.add({{"Property", std::string("KompouUIRMOption")}, {"Order", 1}, {"Value", std::string("UseRM")}, {"X", 0}, {"Y", 0},
                    {"Width", 295}, {"Height", 16}, {"Text", S("RMClose")}});
            rb.add({{"Property", std::string("KompouUIRMOption")}, {"Order", 2}, {"Value", std::string("DontUseRM")}, {"X", 0},
                    {"Y", 20}, {"Width", 295}, {"Height", 16}, {"Text", S("RMDontClose")}});
            ctl(d, "OK", "PushButton", kNextX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("OK"));
            ctl(d, "Cancel", "PushButton", kCancelX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Cancel"));
            ev(d, "OK", "RMShutdownAndRestart", "0", "KompouUIRMOption~=\"UseRM\"");
            ev(d, "OK", "EndDialog", "Return");
            ev(d, "Cancel", "EndDialog", "Exit");
            d.first = d.def = "OK";
            d.cancel = "Cancel";
        }
        diskDialog("DiskCostDlg", "DiskCostTitle", "DiskCostDescription", "DiskCostText", false);
        diskDialog("OutOfDiskDlg", "OutOfDiskTitle", "OutOfDiskDescription", "OutOfDiskText", false);
        diskDialog("OutOfRbDiskDlg", "OutOfDiskTitle", "OutOfDiskDescription", "OutOfDiskText", true);
        {
            auto& d = dialog("PrepareDlg", kW, kH, kDlgVisible);  // modeless
            exterior(d, "WelcomeTitle", "PrepareText");
            ctl(d, "ActionText", "Text", 135, 110, 220, 20, kVisible | kTransparent | kNoPrefix);
            ctl(d, "ActionData", "Text", 135, 135, 220, 30, kVisible | kTransparent | kNoPrefix);
            sub(d, "ActionText", "ActionText", "Text");
            sub(d, "ActionData", "ActionData", "Text");
            back(d, "");
            next(d, "");
            cancel(d);
            d.first = "Cancel";
        }
        progressDialog();
        exitDialog("ExitDlg", "ExitTitle", "ExitText", true);
        exitDialog("UserExitDlg", "UserExitTitle", "UserExitText", false);
        exitDialog("FatalErrorDlg", "FatalErrorTitle", "FatalErrorText", false);
        if (hasInstallDir || hasTree) browseDialog();
    }

    void diskDialog(const std::string& name, const std::string& titleId, const std::string& descId, const std::string& textId,
                    bool rollback) {
        auto& d = dialog(name);
        banner(d, titleId, descId);
        int volumeY = 100, volumeH = 120;
        ctl(d, "Text", "Text", 20, 53, 330, rollback ? 40 : 45, kVisible | kNoPrefix, S(textId));
        if (rollback) {
            ctl(d, "Text2", "Text", 20, 95, 330, 30, kVisible | kNoPrefix, S("OutOfRbDiskText"));
            volumeY = 128;
            volumeH = 98;
        }
        ctl(d, "VolumeList", "VolumeCostList", 20, volumeY, 330, volumeH,
            kVisible | kSunken | kFixedVolume | kRemoteVolume | (rollback ? kShowRollbackCost : 0), "{120}{70}{70}{70}{70}");
        if (rollback) {
            ctl(d, "Yes", "PushButton", kNextX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Yes"));
            ctl(d, "No", "PushButton", kCancelX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("No"));
            ev(d, "Yes", "EnableRollback", "False");
            ev(d, "Yes", "EndDialog", "Return");
            ev(d, "No", "EndDialog", "Return");
            d.first = d.def = d.cancel = "No";
        } else {
            ctl(d, "OK", "PushButton", kCancelX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("OK"));
            ev(d, "OK", "EndDialog", "Return");
            d.first = d.def = d.cancel = "OK";
        }
    }

    void progressDialog() {
        auto& d = dialog("ProgressDlg", kW, kH, kDlgVisible);  // modeless: stays up while the script runs
        banner(d, "", "");
        const std::vector<std::array<std::string, 3>> modes = {
            {"Installing", "NOT Installed OR KompouUIMode = \"Install\"", ""},
            {"Changing", "KompouUIMode = \"Change\"", ""},
            {"Repairing", "KompouUIMode = \"Repair\" OR (Installed AND REINSTALL AND NOT KompouUIMode)", ""},
            {"Removing", "KompouUIMode = \"Remove\" OR (Installed AND REMOVE = \"ALL\" AND NOT KompouUIMode)", ""},
        };
        for (auto& m : modes) {
            std::string title = "Title" + m[0], text = "Text" + m[0];
            ctl(d, title, "Text", 15, 6, 280, 15, kTransparent | kNoPrefix, styled(kFontTitle, S("Progress" + m[0] + "Title")));
            ctl(d, text, "Text", 35, 65, 300, 30, kNoPrefix, S("Progress" + m[0] + "Text"));
            showIf(d, title, m[1]);
            showIf(d, text, m[1]);
        }
        ctl(d, "StatusLabel", "Text", 35, 100, 35, 10, kVisible | kNoPrefix, S("ProgressStatus"));
        ctl(d, "ActionText", "Text", 70, 100, 265, 10, kVisible | kNoPrefix);
        ctl(d, "ProgressBar", "ProgressBar", 35, 115, 300, 10, kVisible | kProgress95, "Progress done");
        sub(d, "ActionText", "ActionText", "Text");
        sub(d, "ProgressBar", "SetProgress", "Progress");
        back(d, "");
        next(d, "");
        cancel(d);
        d.first = "Cancel";
    }

    void exitDialog(const std::string& name, const std::string& titleId, const std::string& textId, bool success) {
        auto& d = dialog(name);
        exterior(d, titleId, textId);
        if (success && !u.exitText.empty())
            ctl(d, "OptionalText", "Text", 135, 140, 220, 40, kVisible | kTransparent | kNoPrefix, styled(kFontOnBitmap, u.exitText));
        if (success && !u.launchFile.empty()) {
            ctl(d, "LaunchCheckBox", "CheckBox", 135, 190, 220, 17, kEnabled,
                u.launchText.empty() ? S("LaunchText") : u.launchText, "KompouUILaunch");
            showIf(d, "LaunchCheckBox", "NOT Installed");
        }
        back(d, "");
        ctl(d, "Finish", "PushButton", kNextX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Finish"));
        if (success && !u.launchFile.empty())
            ev(d, "Finish", "DoAction", "KompouUILaunchApp", "KompouUILaunch = 1 AND NOT Installed");
        ev(d, "Finish", "EndDialog", "Return");
        cancel(d, false);
        d.first = d.def = d.cancel = "Finish";
    }

    void browseDialog() {
        auto& d = dialog("BrowseDlg");
        banner(d, "BrowseTitle", "BrowseDescription");
        ctl(d, "ComboLabel", "Text", 25, 58, 44, 10, kVisible, S("BrowseLookIn"));
        ctl(d, "DirectoryCombo", "DirectoryCombo", 70, 55, 200, 80, kVisible | kEnabled | kIndirect | kFixedVolume | kRemoteVolume, {},
            kBrowseProp);
        ctl(d, "Up", "PushButton", 274, 55, 41, 17, kVisible | kEnabled, S("Up"));
        ctl(d, "NewFolder", "PushButton", 319, 55, 41, 17, kVisible | kEnabled, S("NewFolder"));
        ctl(d, "DirectoryList", "DirectoryList", 25, 83, 335, 98, kVisible | kEnabled | kSunken | kIndirect, {}, kBrowseProp);
        ctl(d, "PathLabel", "Text", 25, 190, 320, 10, kVisible, S("BrowseFolderName"));
        ctl(d, "PathEdit", "PathEdit", 25, 202, 335, 18, kVisible | kEnabled | kSunken | kIndirect, {}, kBrowseProp);
        ctl(d, "OK", "PushButton", kNextX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("OK"));
        ctl(d, "Cancel", "PushButton", kCancelX, kButtonY, kButtonW, kButtonH, kVisible | kEnabled, S("Cancel"));
        ev(d, "Up", "DirectoryListUp", "0");
        ev(d, "NewFolder", "DirectoryListNew", "0");
        ev(d, "OK", "SetTargetPath", "[" + kBrowseProp + "]");
        ev(d, "OK", "EndDialog", "Return");
        ev(d, "Cancel", "Reset", "0");
        ev(d, "Cancel", "EndDialog", "Return");
        d.first = "PathEdit";
        d.def = "OK";
        d.cancel = "Cancel";
    }

    // ------------------------------------------------------------ the install wizard
    void wizard() {
        bool license = !licenseRtf.empty();
        chain.push_back(set == "simple" && license ? "WelcomeLicenseDlg" : "WelcomeDlg");
        if (set != "simple" && license) chain.push_back("LicenseDlg");
        if (set == "scope") chain.push_back("ScopeDlg");
        if (hasInstallDir) chain.push_back("FolderDlg");
        if (set == "setupType") chain.push_back("SetupTypeDlg");
        if (hasTree) chain.push_back("CustomizeDlg");
        if (set != "simple") chain.push_back("VerifyReadyDlg");
        insertPages();

        for (auto& name : chain) {
            if (pageById.count(name)) page(*pageById[name]);
            else if (name == "WelcomeDlg") welcome();
            else if (name == "WelcomeLicenseDlg") welcomeLicense();
            else if (name == "LicenseDlg") licenseDialog();
            else if (name == "ScopeDlg") scopeDialog();
            else if (name == "FolderDlg") folderDialog();
            else if (name == "SetupTypeDlg") setupTypeDialog();
            else if (name == "CustomizeDlg") customizeDialog();
        }
        verifyReadyDialog();
    }

    /// Puts the pages of ui.pages into the wizard: after the page named by `after`, else in front
    /// of the ready page (at the end of the "simple" set). Pages with the same place keep their order.
    void insertPages() {
        auto& d = ctx.diags;
        std::vector<std::string> builtIn(chain.begin(), chain.end());
        builtIn.erase(std::remove(builtIn.begin(), builtIn.end(), "VerifyReadyDlg"), builtIn.end());
        std::map<std::string, std::string> placedAfter;  // page -> its anchor
        for (auto& p : u.pages) {
            std::string anchor = p.after.empty() ? builtIn.back() : p.after;
            // A page of the set, or one of ours placed before this one.
            bool known = anchor != "VerifyReadyDlg" && std::find(chain.begin(), chain.end(), anchor) != chain.end();
            if (!known || anchor == "SetupTypeDlg") {
                std::string pages = join(builtIn, ", ");
                d.error("KOMPOU1213", p.where + ".after",
                        anchor == "SetupTypeDlg"
                            ? std::string("a page cannot follow SetupTypeDlg: its buttons go on to the feature tree or the ready page")
                            : "'" + anchor + "' is not a page of the \"" + set + "\" wizard" +
                                  (u.license.empty() && anchor.rfind("License", 0) == 0 ? " (there is no license page without ui.license)" : ""),
                        "Use one of: " + pages + (u.pages.size() > 1 ? ", or a page listed before this one" : "") +
                            ". Leave `after` out to put the page in front of the ready page.");
                continue;
            }
            // Behind the pages placed after the same anchor before this one.
            auto at = std::find(chain.begin(), chain.end(), anchor) + 1;
            auto follows = [&](std::string x) {  // x was placed after anchor, directly or through our pages
                for (auto it = placedAfter.find(x); it != placedAfter.end(); it = placedAfter.find(x)) {
                    if (it->second == anchor) return true;
                    x = it->second;
                }
                return false;
            };
            while (at != chain.end() && follows(*at)) ++at;
            placedAfter[p.id] = anchor;
            pageById[p.id] = &p;
            chain.insert(at, p.id);
        }
    }

    /// Back targets of a page of the install wizard. After the feature tree of the "setupType" set,
    /// Back returns to the feature tree only when the user chose Custom.
    std::vector<std::pair<std::string, std::string>> installBack(const std::string& name, const std::string& when = {}) {
        std::string prev = prevOf(name);
        if (prev.empty()) return {};
        if (set == "setupType" && prev == "CustomizeDlg")
            return {{"CustomizeDlg", both(when, "KompouUISetupType = \"Custom\"")},
                    {"SetupTypeDlg", both(when, "KompouUISetupType <> \"Custom\"")}};
        return {{prev, when.empty() ? "1" : when}};
    }

    /// The Next button, or Install on the last page (the "simple" set has no ready page).
    void forward(Dlg& d, const std::string& enableCond = {}) {
        std::string target = nextOf(d.name);
        if (target.empty()) actionButton(d, "Install", "Install", "", {}, enableCond);
        else next(d, target, enableCond);
    }

    void page(const ir::UiPage& p) {
        auto& d = dialog(p.id);
        banner(d, "", "");
        ctl(d, "Title", "Text", 15, 6, 280, 15, kVisible | kTransparent | kNoPrefix, styled(kFontTitle, p.title));
        if (!p.description.empty())
            ctl(d, "Description", "Text", 25, 23, 280, 15, kVisible | kTransparent | kNoPrefix, styled(kFontOnBitmap, p.description));
        int y = kPageTop, texts = 0;
        auto label = [&](const ir::UiPageControl& c) {
            if (c.label.empty()) return;
            ctl(d, c.property + "Label", "Text", kPageX, y, kPageW, 10, kVisible, c.label);
            y += 13;
        };
        for (auto& c : p.controls) {
            if (c.type == "text") {
                int h = 11 * (c.lines > 0 ? c.lines : estimateLines(c.text, kPageW));
                ctl(d, "Text" + std::to_string(++texts), "Text", kPageX, y, kPageW, h, kVisible | kNoPrefix, c.text);
                y += h + 6;
            } else if (c.type == "edit") {
                label(c);
                ctl(d, c.property, "Edit", kPageX, y, kPageW, 18, kVisible | kEnabled | kSunken | (c.password ? kPassword : 0),
                    c.maxLength > 0 ? "{" + std::to_string(c.maxLength) + "}" : std::string(), c.property);
                y += 18 + 8;
            } else if (c.type == "checkBox") {
                ctl(d, c.property, "CheckBox", kPageX, y, kPageW, 18, kVisible | kEnabled, c.text, c.property);
                ctx.db.table("CheckBox").add({{"Property", c.property}, {"Value", std::string("1")}});
                y += 18 + 4;
            } else if (c.type == "radioButtons") {
                int n = int(c.choices.size());
                int h = 20 * n - 4;
                ctl(d, c.property, "RadioButtonGroup", kPageX, y, kPageW, h, kVisible | kEnabled, {}, c.property);
                auto& rb = ctx.db.table("RadioButton");
                for (int i = 0; i < n; ++i)
                    rb.add({{"Property", c.property}, {"Order", i + 1}, {"Value", c.choices[size_t(i)].first}, {"X", 0},
                            {"Y", 20 * i}, {"Width", kPageW}, {"Height", 16}, {"Text", c.choices[size_t(i)].second}});
                y += h + 8;
            } else if (c.type == "comboBox") {
                label(c);
                ctl(d, c.property, "ComboBox", kPageX, y, kPageW, 16, kVisible | kEnabled | kSunken | kComboList, {}, c.property);
                auto& cb = ctx.db.table("ComboBox");
                int order = 0;
                for (auto& [value, text] : c.choices)
                    cb.add({{"Property", c.property}, {"Order", ++order}, {"Value", value}, {"Text", text}});
                y += 16 + 8;
            }
        }
        if (y - 6 > kPageBottom)
            ctx.diags.error("KOMPOU1215", p.where + ".controls",
                            "the controls of page " + p.id + " do not fit (" + std::to_string(y - 6 - kPageTop) + " of " +
                                std::to_string(kPageBottom - kPageTop) + " dialog units)",
                            "Use fewer or shorter controls, or split them over two pages.");
        back(d, installBack(p.id));
        forward(d, p.nextCondition);
        cancel(d);
    }

    void welcome() {
        auto& d = dialog("WelcomeDlg");
        exterior(d, "WelcomeTitle", nextOf("WelcomeDlg").empty() ? "WelcomeInstallText" : "WelcomeText");
        if (ctx.pkg.majorUpgrade.enabled) {
            ctl(d, "UpgradeText", "Text", 135, 150, 220, 40, kTransparent | kNoPrefix, styled(kFontOnBitmap, S("UpgradeText")));
            showIf(d, "UpgradeText", "KOMPOU_UPGRADE_DETECTED");
        }
        back(d, "");
        forward(d);
        cancel(d);
    }

    void licenseControls(Dlg& d) {
        ctl(d, "LicenseText", "ScrollableText", 20, 60, 330, 140, kVisible | kEnabled | kSunken, licenseRtf);
        ctl(d, "LicenseAcceptedCheckBox", "CheckBox", 20, 207, 330, 18, kVisible | kEnabled, S("LicenseAccept"), "LicenseAccepted");
    }

    void welcomeLicense() {
        auto& d = dialog("WelcomeLicenseDlg");
        banner(d, "WelcomeLicenseTitle", "LicenseDescription");
        licenseControls(d);
        back(d, "");
        forward(d, "LicenseAccepted = \"1\"");
        cancel(d);
    }

    void licenseDialog() {
        auto& d = dialog("LicenseDlg");
        banner(d, "LicenseTitle", "LicenseDescription");
        licenseControls(d);
        back(d, prevOf("LicenseDlg"));
        next(d, nextOf("LicenseDlg"), "LicenseAccepted = \"1\"");
        cancel(d);
    }

    void scopeDialog() {
        auto& d = dialog("ScopeDlg");
        banner(d, "ScopeTitle", "ScopeDescription");
        ctl(d, "Scope", "RadioButtonGroup", 20, 55, 330, 130, kVisible | kEnabled, {}, "KompouUIScope");
        auto& rb = ctx.db.table("RadioButton");
        rb.add({{"Property", std::string("KompouUIScope")}, {"Order", 1}, {"Value", std::string("perUser")}, {"X", 0}, {"Y", 0},
                {"Width", 330}, {"Height", 16}, {"Text", S("ScopePerUser")}});
        rb.add({{"Property", std::string("KompouUIScope")}, {"Order", 2}, {"Value", std::string("perMachine")}, {"X", 0}, {"Y", 60},
                {"Width", 330}, {"Height", 16}, {"Text", S("ScopePerMachine")}});
        ctl(d, "PerUserText", "Text", 33, 73, 317, 30, kVisible | kNoPrefix, S("ScopePerUserText"));
        ctl(d, "PerMachineText", "Text", 33, 133, 317, 30, kVisible | kNoPrefix, S("ScopePerMachineText"));
        back(d, prevOf("ScopeDlg"));
        const std::string user = "KompouUIScope = \"perUser\"", machine = "KompouUIScope = \"perMachine\"";
        next(d, nextOf("ScopeDlg"), {},
             {{{"[MSIINSTALLPERUSER]", "1", user}},
              {{"[MSIINSTALLPERUSER]", "{}", machine}},
              {{"[" + installDir + "]", "[KompouUIPerUserDir]", user}},
              {{"[" + installDir + "]", "[KompouUIPerMachineDir]", machine}}});
        cancel(d);
    }

    void folderDialog() {
        auto& d = dialog("FolderDlg");
        banner(d, "FolderTitle", "FolderDescription");
        ctl(d, "FolderLabel", "Text", 20, 60, 290, 30, kVisible | kNoPrefix, S("FolderLabel"));
        ctl(d, "Folder", "PathEdit", 20, 100, 320, 18, kVisible | kEnabled | kSunken | kIndirect, {}, "KompouUIInstallDir");
        ctl(d, "ChangeFolder", "PushButton", 20, 122, 56, 17, kVisible | kEnabled, S("ChangeFolder"));
        ev(d, "ChangeFolder", "[" + kBrowseProp + "]", "[KompouUIInstallDir]");
        ev(d, "ChangeFolder", "SpawnDialog", "BrowseDlg");
        back(d, prevOf("FolderDlg"));
        next(d, nextOf("FolderDlg"), {}, {{{"SetTargetPath", "[KompouUIInstallDir]", "1"}}});
        cancel(d);
    }

    void setupTypeDialog() {
        auto& d = dialog("SetupTypeDlg");
        banner(d, "SetupTypeTitle", "SetupTypeDescription");
        std::string typical = "1";
        for (auto& [k, v] : ctx.pkg.msi.properties)
            if (k == "INSTALLLEVEL") typical = v;
        struct Choice {
            const char* ctl;
            const char* textId;
            const char* descId;
            const char* type;
            std::string level;
            std::string target;
        };
        // Typical and Complete skip the feature tree (and go on to our pages placed after it, if any).
        const std::string skip = nextOf("CustomizeDlg");
        const Choice choices[] = {{"TypicalButton", "Typical", "TypicalText", "Typical", typical, skip},
                                  {"CustomButton", "Custom", "CustomText", "Custom", "", "CustomizeDlg"},
                                  {"CompleteButton", "Complete", "CompleteText", "Complete", "32767", skip}};
        int y = 65;
        for (auto& c : choices) {
            ctl(d, c.ctl, "PushButton", 40, y, 80, 17, kVisible | kEnabled, S(c.textId));
            ctl(d, std::string(c.ctl) + "Text", "Text", 60, y + 20, 280, 30, kVisible | kNoPrefix, S(c.descId));
            ev(d, c.ctl, "[KompouUISetupType]", c.type);
            if (!c.level.empty()) ev(d, c.ctl, "SetInstallLevel", c.level);
            ev(d, c.ctl, "NewDialog", c.target);
            y += 53;
        }
        back(d, prevOf("SetupTypeDlg"));
        next(d, "");
        cancel(d);
        d.first = "TypicalButton";
    }

    void customizeDialog() {
        auto& d = dialog("CustomizeDlg", kW, kH, kDlgStd | kDlgTrackDiskSpace);
        banner(d, "CustomizeTitle", "CustomizeDescription");
        ctl(d, "Text", "Text", 25, 52, 320, 20, kVisible | kNoPrefix, S("CustomizeText"));
        ctl(d, "Tree", "SelectionTree", 25, 75, 175, 115, kVisible | kEnabled | kSunken, {}, kBrowseProp);
        ctl(d, "Box", "GroupBox", 210, 71, 150, 119, kVisible);
        ctl(d, "ItemDescription", "Text", 215, 80, 140, 50, kVisible | kNoPrefix);
        ctl(d, "ItemSize", "Text", 215, 132, 140, 55, kVisible | kNoPrefix);
        ctl(d, "LocationLabel", "Text", 25, 200, 50, 10, kVisible | kNoPrefix, S("CustomizeLocation"));
        ctl(d, "Location", "Text", 75, 200, 215, 20, kVisible | kNoPrefix);
        ctl(d, "Browse", "PushButton", 304, 198, 56, 17, kVisible | kEnabled, S("Browse"));
        ctl(d, "Reset", "PushButton", 42, kButtonY, 56, 17, kVisible | kEnabled, S("Reset"));
        ctl(d, "DiskCost", "PushButton", 104, kButtonY, 70, 17, kVisible | kEnabled, S("DiskUsage"));
        sub(d, "ItemDescription", "SelectionDescription", "Text");
        sub(d, "ItemSize", "SelectionSize", "Text");
        sub(d, "Location", "SelectionPath", "Text");
        sub(d, "Location", "SelectionPathOn", "Visible");
        sub(d, "LocationLabel", "SelectionPathOn", "Visible");
        sub(d, "Browse", "SelectionNoItems", "Enabled");
        sub(d, "DiskCost", "SelectionNoItems", "Enabled");
        ev(d, "Browse", "SelectionBrowse", "BrowseDlg");
        ev(d, "Reset", "Reset", "0");
        ev(d, "DiskCost", "SpawnDialog", "DiskCostDlg");
        back(d, {{prevOf("CustomizeDlg"), "NOT Installed"}, {"MaintenanceTypeDlg", "Installed"}});
        // Change (maintenance) goes straight to the ready page; an install passes our pages first.
        if (nextOf("CustomizeDlg") == "VerifyReadyDlg") {
            next(d, "VerifyReadyDlg");
        } else {
            next(d, nextOf("CustomizeDlg"), {}, {}, "NOT Installed");
            ev(d, "Next", "NewDialog", "VerifyReadyDlg", "Installed");
        }
        cancel(d);
        d.first = "Tree";
    }

    void verifyReadyDialog() {
        auto& d = dialog("VerifyReadyDlg", kW, kH, kDlgStd | kDlgTrackDiskSpace);
        banner(d, "", "");
        const std::vector<std::array<std::string, 2>> modes = {{"Install", "NOT Installed"},
                                                               {"Change", "KompouUIMode = \"Change\""},
                                                               {"Repair", "KompouUIMode = \"Repair\""},
                                                               {"Remove", "KompouUIMode = \"Remove\""}};
        for (auto& m : modes) {
            if (m[0] == "Change" && !hasTree) continue;
            ctl(d, m[0] + "Title", "Text", 15, 6, 280, 15, kTransparent | kNoPrefix, styled(kFontTitle, S("Verify" + m[0] + "Title")));
            ctl(d, m[0] + "Text", "Text", 25, 70, 320, 80, kNoPrefix, S("Verify" + m[0] + "Text"));
            showIf(d, m[0] + "Title", m[1]);
            showIf(d, m[0] + "Text", m[1]);
        }
        std::vector<std::pair<std::string, std::string>> backs;
        if (set != "simple") backs = installBack("VerifyReadyDlg", "NOT Installed");
        if (hasTree) backs.push_back({"CustomizeDlg", "Installed AND KompouUIMode = \"Change\""});
        backs.push_back({"MaintenanceTypeDlg", "Installed AND (KompouUIMode = \"Repair\" OR KompouUIMode = \"Remove\")"});
        back(d, backs);
        if (set != "simple") actionButton(d, "Install", "Install", "NOT Installed", {});
        if (hasTree) actionButton(d, "Change", "Change", "KompouUIMode = \"Change\"", {});
        actionButton(d, "Repair", "Repair", "KompouUIMode = \"Repair\"", {{"ReinstallMode", "ecmus"}, {"Reinstall", "ALL"}});
        actionButton(d, "Remove", "Remove", "KompouUIMode = \"Remove\"", {{"Remove", "ALL"}});
        cancel(d);
        d.first = set != "simple" ? "Install" : hasTree ? "Change" : "Repair";
    }

    // ------------------------------------------------------------ maintenance and resume
    void maintenance() {
        bool change = hasTree;
        {
            auto& d = dialog("MaintenanceWelcomeDlg");
            exterior(d, "WelcomeTitle", change ? "MaintenanceWelcomeText" : "MaintenanceWelcomeTextNoChange");
            back(d, "");
            next(d, "MaintenanceTypeDlg");
            cancel(d);
        }
        {
            auto& d = dialog("MaintenanceTypeDlg");
            banner(d, "MaintenanceTypeTitle", "MaintenanceTypeDescription");
            struct Op {
                const char* name;
                const char* textId;
                const char* descId;
                const char* disableIf;
                const char* target;
            };
            std::vector<Op> ops;
            if (change) ops.push_back({"Change", "Change", "MaintenanceChangeText", "ARPNOMODIFY", "CustomizeDlg"});
            ops.push_back({"Repair", "Repair", "MaintenanceRepairText", "ARPNOREPAIR", "VerifyReadyDlg"});
            ops.push_back({"Remove", "Remove", "MaintenanceRemoveText", "ARPNOREMOVE", "VerifyReadyDlg"});
            int y = 65;
            for (auto& op : ops) {
                std::string button = std::string(op.name) + "Button";
                ctl(d, button, "PushButton", 40, y, 80, 17, kVisible | kEnabled, S(op.textId));
                ctl(d, std::string(op.name) + "Text", "Text", 60, y + 20, 280, 30, kVisible | kNoPrefix, S(op.descId));
                cc(d, button, "Disable", op.disableIf);
                ev(d, button, "[KompouUIMode]", op.name);
                ev(d, button, "NewDialog", op.target);
                y += 53;
            }
            back(d, "MaintenanceWelcomeDlg");
            next(d, "");
            cancel(d);
            d.first = std::string(ops.front().name) + "Button";
        }
        {
            auto& d = dialog("ResumeDlg");
            exterior(d, "ResumeTitle", "ResumeText");
            back(d, "");
            actionButton(d, "Install", "Install", "", {{"[KompouUIMode]", "Install"}});
            cancel(d);
        }
    }

    // ------------------------------------------------------------ output
    void emit() {
        auto& dt = ctx.db.table("Dialog");
        auto& ct = ctx.db.table("Control");
        for (auto& d : dialogs) {
            std::vector<size_t> tab;
            for (size_t i = 0; i < d.ctls.size(); ++i)
                if (focusable(d.ctls[i].type)) tab.push_back(i);
            // Windows Installer creates the controls in tab order, and a bitmap created after a control on
            // top of it paints over that control (a check box on the exterior picture stayed invisible). So
            // such a bitmap joins the tab cycle just in front of the first control it lies under.
            for (size_t b = 0; b < d.ctls.size(); ++b) {
                auto& bm = d.ctls[b];
                if (bm.type != "Bitmap") continue;
                auto under = std::find_if(tab.begin(), tab.end(), [&](size_t i) {
                    auto& c = d.ctls[i];
                    return c.x < bm.x + bm.w && bm.x < c.x + c.w && c.y < bm.y + bm.h && bm.y < c.y + c.h;
                });
                if (under != tab.end()) tab.insert(under, b);
            }
            std::string first = !d.first.empty() ? d.first : !tab.empty() ? d.ctls[tab[0]].name : d.ctls[0].name;
            // The first control is always part of the tab cycle (ICE23).
            for (size_t i = 0; i < d.ctls.size(); ++i)
                if (d.ctls[i].name == first && std::find(tab.begin(), tab.end(), i) == tab.end()) tab.insert(tab.begin(), i);
            Row& r = dt.add({{"Dialog", d.name}, {"HCentering", 50}, {"VCentering", 50}, {"Width", d.w}, {"Height", d.h},
                             {"Attributes", d.attrs}, {"Title", d.title}, {"Control_First", first}},
                            u.where);
            if (!d.def.empty()) r[8] = d.def;
            if (!d.cancel.empty()) r[9] = d.cancel;
            for (size_t i = 0; i < d.ctls.size(); ++i) {
                auto& c = d.ctls[i];
                Row& cr = ct.add({{"Dialog_", d.name}, {"Control", c.name}, {"Type", c.type}, {"X", c.x}, {"Y", c.y},
                                  {"Width", c.w}, {"Height", c.h}, {"Attributes", c.attrs}},
                                 u.where);
                if (!c.property.empty()) cr[8] = c.property;
                if (!c.text.empty()) cr[9] = c.text;
                auto pos = std::find(tab.begin(), tab.end(), i);
                if (pos != tab.end() && tab.size() > 1) cr[10] = d.ctls[pos + 1 == tab.end() ? tab[0] : *(pos + 1)].name;
            }
        }
        auto& cb = ctx.db.table("CheckBox");
        cb.add({{"Property", std::string("LicenseAccepted")}, {"Value", std::string("1")}});
        if (!u.launchFile.empty()) cb.add({{"Property", std::string("KompouUILaunch")}, {"Value", std::string("1")}});

        // Bitmaps
        auto bitmap = [&](const std::string& name, const std::string& userFile, void (*gen)(const std::string&)) {
            std::string path = userFile;
            if (path.empty()) {
                path = (fs::u8path(ctx.workDir) / (name + ".bmp")).u8string();
                gen(path);
            }
            ctx.db.table("Binary").add({{"Name", name}, {"Data", StreamSource{path}}}, u.where);
        };
        bitmap(kBannerBmp, u.bannerBitmap, writeDefaultBannerBitmap);
        bitmap(kDialogBmp, u.dialogBitmap, writeDefaultDialogBitmap);

        // Custom actions
        auto& ca = ctx.db.table("CustomAction");
        if (!u.launchFile.empty()) {
            // Run from the finish page (UI sequence, as the user), asynchronous without waiting (0xC0).
            if (endsWith(toLowerAscii(ctx.fileName(u.launchFile)), ".exe")) {
                // Type 18: an EXE installed with the product; Target = arguments.
                Row& r = ca.add({{"Action", std::string("KompouUILaunchApp")}, {"Type", 18 | 0xC0}, {"Source", u.launchFile}}, u.where);
                if (!u.launchArguments.empty()) r[3] = u.launchArguments;
            } else {
                // Type 34 (EXE with a working directory): explorer.exe opens a document with its default program.
                ca.add({{"Action", std::string("KompouUILaunchApp")}, {"Type", 34 | 0xC0}, {"Source", std::string("TARGETDIR")},
                        {"Target", "\"[WindowsFolder]explorer.exe\" \"[#" + u.launchFile + "]\""}},
                       u.where);
            }
        }
        if (set == "scope") {
            const std::string rel = relativeInstallPath.empty() ? std::string() : relativeInstallPath + "\\";
            // Type 51: set a property. Per-user Program Files is %LOCALAPPDATA%\Programs for both bitnesses.
            ca.add({{"Action", std::string("KompouUISetPerUserDir")}, {"Type", 51}, {"Source", std::string("KompouUIPerUserDir")},
                    {"Target", "[LocalAppDataFolder]Programs\\" + rel}});
            if (ctx.pkg.product.platform == ir::Platform::X86) {
                ca.add({{"Action", std::string("KompouUISetPerMachineDir64")}, {"Type", 51}, {"Source", std::string("KompouUIPerMachineDir")},
                        {"Target", "[%ProgramFiles(x86)]\\" + rel}});
                ca.add({{"Action", std::string("KompouUISetPerMachineDir32")}, {"Type", 51}, {"Source", std::string("KompouUIPerMachineDir")},
                        {"Target", "[%ProgramFiles]\\" + rel}});
            } else {
                ca.add({{"Action", std::string("KompouUISetPerMachineDir")}, {"Type", 51}, {"Source", std::string("KompouUIPerMachineDir")},
                        {"Target", "[%ProgramW6432]\\" + rel}});
            }
            ca.add({{"Action", std::string("KompouUISetScope")}, {"Type", 51}, {"Source", std::string("KompouUIScope")},
                    {"Target", std::string("perMachine")}});
        }
    }

    void sequence(const std::string& table, const std::string& action, int seq, const std::string& condition = {}) {
        ir::SequenceEntry e;
        e.action = action;
        e.ref.table = table;
        e.ref.sequence = seq;
        e.ref.condition = condition;
        e.where = u.where;
        ctx.sequenceEntries.push_back(e);
    }

    void sequences() {
        for (const std::string t : {"InstallUISequence", "AdminUISequence"}) {
            sequence(t, "PrepareDlg", 15);
            sequence(t, "ProgressDlg", 1290);
            sequence(t, "ExitDlg", -1);
            sequence(t, "UserExitDlg", -2);
            sequence(t, "FatalErrorDlg", -3);
        }
        const std::string ui = "InstallUISequence";
        sequence(ui, chain.front(), 1230, "NOT Installed");
        sequence(ui, "ResumeDlg", 1240, "Installed AND (RESUME OR Preselected)");
        sequence(ui, "MaintenanceWelcomeDlg", 1250, "Installed AND NOT RESUME AND NOT Preselected");
        if (set == "scope") {
            sequence(ui, "KompouUISetPerUserDir", 1010);
            if (ctx.pkg.product.platform == ir::Platform::X86) {
                sequence(ui, "KompouUISetPerMachineDir64", 1011, "VersionNT64");
                sequence(ui, "KompouUISetPerMachineDir32", 1012, "NOT VersionNT64");
            } else {
                sequence(ui, "KompouUISetPerMachineDir", 1011);
            }
            sequence(ui, "KompouUISetScope", 1013, "NOT MSIINSTALLPERUSER");
        }
    }

    void properties() {
        ctx.setProperty("DefaultUIFont", kFontNormal);
        ctx.setProperty("ErrorDialog", "ErrorDlg");
        ctx.setProperty("KompouUIRMOption", "UseRM");
        if (hasInstallDir) ctx.setProperty("KompouUIInstallDir", installDir);
        if (set == "scope") ctx.setProperty("KompouUIScope", "perUser");
        if (!u.launchFile.empty() && u.launchChecked) ctx.setProperty("KompouUILaunch", "1");
        // Directories the user can change must reach the elevated (server) side of the install.
        auto addSecure = [&](const std::string& p) {
            if (std::find(ctx.secureProperties.begin(), ctx.secureProperties.end(), p) == ctx.secureProperties.end())
                ctx.secureProperties.push_back(p);
        };
        if (!installDir.empty()) addSecure(installDir);
        for (auto& f : ctx.pkg.features)
            if (!f.configurableDirectory.empty()) addSecure(f.configurableDirectory);
    }
};

} // namespace

void addUi(UiContext& ctx) { Generator(ctx).run(); }

} // namespace kompou::msi
