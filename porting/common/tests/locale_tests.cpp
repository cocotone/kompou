// Tests of the locale functions of the Win32 compatibility layer (winapi/src/Locale.cpp) against the table they
// are built from: every row of porting/common/data/lcid.tsv (what Windows answered, gen-lcid.py) through
// LocaleNameToLCID, LCIDToLocaleName and GetLocaleInfoEx as ir/Localization.cpp calls them, then the contracts
// (case, buffers, flags, unknown names).
//
//   kompou_locale_tests <lcid.tsv>
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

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

struct Row {
    std::string name;
    unsigned lcid = 0;
    int neutral = 0;
    std::string lcidName;
    unsigned ansi = 0;
};

std::wstring wide(const std::string& s) { return std::wstring(s.begin(), s.end()); }

std::string narrow(const wchar_t* s) {
    std::string r;
    for (; *s; ++s) r += char(*s);
    return r;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: kompou_locale_tests <lcid.tsv>\n");
        return 2;
    }
    std::ifstream in(argv[1]);
    std::string line;
    std::getline(in, line);  // header
    std::vector<Row> rows;
    while (std::getline(in, line)) {
        std::istringstream f(line);
        Row r;
        std::string lcid, neutral, ansi;
        std::getline(f, r.name, '\t');
        std::getline(f, lcid, '\t');
        std::getline(f, neutral, '\t');
        std::getline(f, r.lcidName, '\t');
        std::getline(f, ansi, '\t');
        r.lcid = unsigned(std::stoul(lcid, nullptr, 16));
        r.neutral = neutral == "1";
        r.ansi = unsigned(std::stoul(ansi));
        rows.push_back(r);
    }
    CHECK(rows.size() > 100);

    // Every row, as Localization.cpp asks.
    int mismatches = 0;
    for (auto& r : rows) {
        auto w = wide(r.name);
        bool ok = LocaleNameToLCID(w.c_str(), 0) == r.lcid;
        wchar_t neutral[4] = {};
        ok = ok && GetLocaleInfoEx(w.c_str(), LOCALE_INEUTRAL, neutral, 4) == 2 && neutral[0] == (r.neutral ? L'1' : L'0');
        DWORD cp = 0xFFFFFFFF;
        ok = ok && GetLocaleInfoEx(w.c_str(), LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER,
                                   reinterpret_cast<LPWSTR>(&cp), sizeof(cp) / sizeof(wchar_t)) > 0 &&
             cp == r.ansi;
        wchar_t back[LOCALE_NAME_MAX_LENGTH] = {};
        int n = r.lcid ? LCIDToLocaleName(r.lcid, back, LOCALE_NAME_MAX_LENGTH, 0) : 0;
        ok = ok && (r.lcidName.empty() ? n == 0 : (n == int(r.lcidName.size()) + 1 && narrow(back) == r.lcidName));
        if (!ok && ++mismatches <= 10) std::fprintf(stderr, "  differs from the table: %s\n", r.name.c_str());
    }
    CHECK(mismatches == 0);

    // The contracts.
    CHECK(LocaleNameToLCID(L"JA-jp", 0) == LocaleNameToLCID(L"ja-JP", 0));
    CHECK(LocaleNameToLCID(L"xx-YY", 0) == 0);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(LocaleNameToLCID(L"ja-JP", 1) == 0);
    CHECK(GetLastError() == ERROR_INVALID_FLAGS);
    CHECK(LCIDToLocaleName(0x0411, nullptr, 0, 0) == 6);  // "ja-JP" and the NUL
    wchar_t small[3] = {};
    CHECK(LCIDToLocaleName(0x0411, small, 3, 0) == 0);
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    wchar_t buf[16] = {};
    CHECK(GetLocaleInfoEx(L"ja-JP", LOCALE_INEUTRAL, buf, 1) == 0);
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    CHECK(GetLocaleInfoEx(L"ja-JP", 0x00000002 /* LOCALE_SLANGUAGE */, buf, 16) == 0);
    CHECK(GetLastError() == ERROR_INVALID_FLAGS);
    CHECK(GetLocaleInfoEx(L"xx-YY", LOCALE_INEUTRAL, buf, 16) == 0);

    std::printf("%zu locales, %d checks, %d failures\n", rows.size(), g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
