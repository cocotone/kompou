// porting/common/winapi/src/Sddl.cpp against Windows: each case through the real
// ConvertStringSecurityDescriptorToSecurityDescriptorW and through Sddl.cpp (built here with MSVC). Both succeed and
// the descriptors mean the same (ConvertSecurityDescriptorToStringSecurityDescriptorW gives the same text for both,
// and Windows takes ours as valid; or the bytes are the same, for what Windows converts but cannot read back, such as
// a SID of revision 2), or both fail with the same error. Whether the bytes are the same too is printed:
// Windows may lay the parts out in another order, which is no difference to a reader of the descriptor.
//
// The cases Sddl.cpp leaves out of its range on purpose (Sddl.h: the aliases of the domain or the machine) are
// "known": a difference there is printed and does not fail.
//
//   sddl_compare
#include "../../winapi/src/Sddl.h"

#include <windows.h>
#include <sddl.h>

#include <cstdio>
#include <cstring>
#include <cwchar>
#include <iterator>
#include <string>

namespace {

struct Case {
    const wchar_t* text;
    bool known;  // a difference is expected (out of Sddl.cpp's range)
};

// The root's samples and tests, then the components, the flags and the failures of porting/common/tests/sddl_tests.cpp.
const Case kCases[] = {
    {L"D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)", false},
    {L"D:P(A;;FA;;;SY)(A;;FA;;;BA)", false},
    {L"D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)", false},
    {L"D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)", false},
    {L"D:P(A;;FA;;;BA)", false},
    {L"D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)"
     L"(A;;LCRPWP;;;BU)",
     false},
    {L"D:(A;OICI;FA;;;Users)", false},
    {L"O:BAG:SYD:(A;;GA;;;WD)", false},
    {L"G:SYO:BA", false},
    {L"O:S-1-5-32-544D:", false},
    {L"D:NO_ACCESS_CONTROL", false},
    {L"S:(AU;SAFA;FA;;;WD)", false},
    {L"S:(ML;;NW;;;HI)", false},
    {L"D:(D;OICIIO;GW;;;S-1-5-21-1-2-3-1001)", false},
    {L"D: (A; ;2032127; ; ;SY) (A;;0777;;;BA)", false},
    {L"D:(OA;;RP;12345678-1234-1234-1234-123456789abc;;BU)", false},
    {L"D:(A;;FR;;;AU)(A;;FX;;;NS)(A;;FW;;;PU)(A;;KX;;;RD)(A;;GRGX;;;AN)", false},
    {L"D:ARAI(A;ID;FA;;;SY)", false},
    {L"D:(A;;FA;;;SY", false},
    {L"D:(A;;FA;;SY)", false},
    {L"D:(A;;QQ;;;SY)", false},
    {L"D:(A;XX;FA;;;SY)", false},
    {L"D:(B;;FA;;;SY)", false},
    {L"D:(A;;FA;12345678-1234-1234-1234-123456789abc;;SY)", false},
    {L"D:Q(A;;FA;;;SY)", false},
    {L"D:(A;;FA;;;SY)D:(A;;FA;;;BA)", false},
    {L"X:(A;;FA;;;SY)", false},
    {L"", false},
    {L"O:S-2-5-18", false},
    {L"O:S-0-5-18", false},
    {L"O:S-255-5-18", false},
    {L"O:S-256-5-18", false},
    // Out of Sddl.cpp's range: domain and machine aliases (fail there with ERROR_NONE_MAPPED), conditional ACEs.
    {L"D:(A;;FA;;;DA)", true},
    {L"D:(A;;FA;;;LA)", true},
    {L"D:(XA;;FA;;;WD;(Title==\"x\"))", true},
    // Lower case: what Windows does is recorded here, Sddl.cpp is case-sensitive.
    {L"d:(a;;fa;;;sy)", true},
};

std::wstring toText(PSECURITY_DESCRIPTOR sd) {
    LPWSTR s = nullptr;
    const SECURITY_INFORMATION all = OWNER_SECURITY_INFORMATION | GROUP_SECURITY_INFORMATION |
                                     DACL_SECURITY_INFORMATION | SACL_SECURITY_INFORMATION |
                                     LABEL_SECURITY_INFORMATION;
    if (!ConvertSecurityDescriptorToStringSecurityDescriptorW(sd, SDDL_REVISION_1, all, &s, nullptr))
        return L"<ConvertSecurityDescriptorToStringSecurityDescriptorW failed: " + std::to_wstring(GetLastError()) +
               L">";
    std::wstring r(s);
    LocalFree(s);
    return r;
}

} // namespace

int main() {
    int differences = 0, known = 0;
    for (const Case& c : kCases) {
        PSECURITY_DESCRIPTOR real = nullptr;
        ULONG realSize = 0;
        BOOL realOk = ConvertStringSecurityDescriptorToSecurityDescriptorW(c.text, SDDL_REVISION_1, &real, &realSize);
        DWORD realError = realOk ? 0 : GetLastError();

        std::string ours;
        uint32_t oursError = 0;
        std::u16string text(c.text, c.text + wcslen(c.text));
        bool oursOk = winapi::sddl::toSecurityDescriptor(text, ours, oursError);

        bool same = false;
        std::wstring detail;
        if (realOk && oursOk) {
            PSECURITY_DESCRIPTOR mine = const_cast<char*>(ours.data());
            std::wstring a = toText(real), b = toText(mine);
            bool valid = IsValidSecurityDescriptor(mine) != FALSE;
            bool bytes = realSize == ours.size() && memcmp(real, ours.data(), ours.size()) == 0;
            same = (valid && a == b) || bytes;
            detail = L"windows \"" + a + L"\", ours \"" + b + L"\"" + (valid ? L"" : L", ours is NOT valid") +
                     (bytes ? L", same bytes" : L", other bytes (" + std::to_wstring(realSize) + L" / " +
                                                    std::to_wstring(ours.size()) + L")");
        } else if (!realOk && !oursOk) {
            same = realError == oursError;
            detail = L"both fail: windows " + std::to_wstring(realError) + L", ours " + std::to_wstring(oursError);
        } else if (realOk) {
            detail = L"windows succeeds (\"" + toText(real) + L"\"), ours fails with " + std::to_wstring(oursError);
        } else {
            detail = L"windows fails with " + std::to_wstring(realError) + L", ours succeeds";
        }
        if (real) LocalFree(real);

        const wchar_t* verdict = same ? L"SAME " : c.known ? L"KNOWN" : L"DIFF ";
        if (!same) {
            if (c.known) ++known;
            else ++differences;
        }
        std::wprintf(L"%ls  %ls\n       %ls\n", verdict, c.text, detail.c_str());
    }
    std::wprintf(L"\n%zu cases, %d differences, %d known differences\n", std::size(kCases), differences, known);
    return differences ? 1 : 0;
}
