// Tests of ConvertStringSecurityDescriptorToSecurityDescriptorW of the Win32 compatibility layer (winapi/src/Sddl.cpp,
// Security.cpp): the descriptors of the root's samples and tests byte for byte (the layout of
// SECURITY_DESCRIPTOR_RELATIVE, ACL, ACE and SID), the components and flags, then what fails and with which error.
// The Windows job compares the same file with the real function (porting/common/tests/windows/sddl_compare.cpp).
#include <windows.h>
#include <sddl.h>

#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>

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

std::wstring wide(const char* s) { return std::wstring(s, s + std::strlen(s)); }

void put16(std::string& s, uint16_t v) {
    s += char(v & 0xFF);
    s += char(v >> 8);
}
void put32(std::string& s, uint32_t v) {
    for (int i = 0; i < 4; ++i) s += char((v >> (8 * i)) & 0xFF);
}

/// A binary SID: revision 1, the authority (48 bits, big-endian), the sub-authorities (little-endian).
std::string sid(uint64_t authority, std::initializer_list<uint32_t> subs) {
    std::string s;
    s += char(1);
    s += char(subs.size());
    for (int i = 5; i >= 0; --i) s += char((authority >> (8 * i)) & 0xFF);
    for (uint32_t v : subs) put32(s, v);
    return s;
}

const std::string kSystem = sid(5, {18});
const std::string kAdministrators = sid(5, {32, 544});
const std::string kUsers = sid(5, {32, 545});
const std::string kLocalService = sid(5, {19});
const std::string kEveryone = sid(1, {0});

/// ACCESS_ALLOWED_ACE and its kin: ACE_HEADER {type, flags, size}, the mask, the SID.
std::string ace(uint8_t type, uint8_t flags, uint32_t mask, const std::string& who) {
    std::string a;
    a += char(type);
    a += char(flags);
    put16(a, uint16_t(8 + who.size()));
    put32(a, mask);
    return a + who;
}

std::string acl(std::initializer_list<std::string> aces, uint8_t revision = 2) {
    std::string body;
    for (auto& a : aces) body += a;
    std::string l;
    l += char(revision);
    l += char(0);
    put16(l, uint16_t(8 + body.size()));
    put16(l, uint16_t(aces.size()));
    put16(l, 0);
    return l + body;
}

/// SECURITY_DESCRIPTOR_RELATIVE with the parts in the order Sddl.cpp writes them: SACL, DACL, owner, group.
std::string descriptor(uint16_t control, const std::string& owner, const std::string& group, const std::string& sacl,
                       const std::string& dacl) {
    std::string sd;
    sd += char(1);
    sd += char(0);
    put16(sd, control);
    uint32_t at = 20;
    uint32_t oSacl = sacl.empty() ? 0 : at;
    at += uint32_t(sacl.size());
    uint32_t oDacl = dacl.empty() ? 0 : at;
    at += uint32_t(dacl.size());
    uint32_t oOwner = owner.empty() ? 0 : at;
    at += uint32_t(owner.size());
    uint32_t oGroup = group.empty() ? 0 : at;
    put32(sd, oOwner);
    put32(sd, oGroup);
    put32(sd, oSacl);
    put32(sd, oDacl);
    return sd + sacl + dacl + owner + group;
}

// The codes Windows sets (Windows Server 2025, porting/common/tests/windows/sddl_compare.cpp); the compat headers
// define only what the root uses.
constexpr DWORD kErrorInvalidFlags = 1004, kErrorUnknownRevision = 1305, kErrorNoneMapped = 1332,
                kErrorInvalidAcl = 1336, kErrorInvalidSid = 1337, kErrorInvalidDatatype = 1804;

constexpr uint16_t kSelfRelative = 0x8000, kDaclPresent = 0x0004, kSaclPresent = 0x0010, kDaclProtected = 0x1000,
                   kDaclAutoInherited = 0x0400;

/// Converts through the Win32 function; the bytes, or "" with the error in `error`.
std::string convert(const char* text, DWORD& error) {
    PSECURITY_DESCRIPTOR sd = nullptr;
    ULONG size = 0;
    SetLastError(0);
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(wide(text).c_str(), SDDL_REVISION_1, &sd, &size)) {
        error = GetLastError();
        return {};
    }
    error = 0;
    std::string r(static_cast<const char*>(sd), size);
    LocalFree(sd);
    return r;
}

void expect(const char* text, const std::string& bytes) {
    DWORD error = 0;
    std::string got = convert(text, error);
    bool ok = error == 0 && got == bytes;
    CHECK(ok);
    if (!ok) std::fprintf(stderr, "  %s: error %u, %zu bytes (expected %zu)\n", text, unsigned(error), got.size(),
                          bytes.size());
}

void expectError(const char* text, DWORD code) {
    DWORD error = 0;
    convert(text, error);
    CHECK(error == code);
    if (error != code) std::fprintf(stderr, "  %s: error %u (expected %u)\n", text, unsigned(error), unsigned(code));
}

} // namespace

int main() {
    const uint16_t dacl = kSelfRelative | kDaclPresent;

    // --- the root's samples (docs/samples/12-permissions.ts, 09-service-file-types.ts) and tests ----------------------
    expect("D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)",
           descriptor(dacl, "", "", "",
                      acl({ace(0, 3, 0x1F01FF, kSystem), ace(0, 3, 0x1F01FF, kAdministrators),
                           ace(0, 3, 0x1301BF, kUsers)})));
    expect("D:P(A;;FA;;;SY)(A;;FA;;;BA)",
           descriptor(dacl | kDaclProtected, "", "", "",
                      acl({ace(0, 0, 0x1F01FF, kSystem), ace(0, 0, 0x1F01FF, kAdministrators)})));
    expect("D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)",
           descriptor(dacl, "", "", "",
                      acl({ace(0, 2, 0xF003F, kSystem), ace(0, 2, 0xF003F, kAdministrators),
                           ace(0, 2, 0x20019 | 0x20006, kUsers)})));
    expect("D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)",
           descriptor(dacl | kDaclProtected | kDaclAutoInherited, "", "", "",
                      acl({ace(0, 3, 0x1F01FF, kSystem), ace(0, 3, 0x1F01FF, kAdministrators),
                           ace(0, 3, 0x1301BF, kLocalService)})));
    expect("D:P(A;;FA;;;BA)", descriptor(dacl | kDaclProtected, "", "", "", acl({ace(0, 0, 0x1F01FF, kAdministrators)})));
    // CC LC SW RP WP DT LO CR RC = 0x1 0x4 0x8 0x10 0x20 0x40 0x80 0x100 0x20000
    expect("D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;LCRPWP;;;BU)",
           descriptor(dacl, "", "", "",
                      acl({ace(0, 0, 0x201FD, kSystem), ace(0, 0, 0x34, kUsers)})));

    // --- the components -----------------------------------------------------------------------------------------------
    expect("O:BAG:SYD:(A;;GA;;;WD)",
           descriptor(dacl, kAdministrators, kSystem, "", acl({ace(0, 0, 0x10000000, kEveryone)})));
    expect("G:SYO:BA", descriptor(kSelfRelative, kAdministrators, kSystem, "", ""));
    expect("O:S-1-5-32-544D:", descriptor(dacl, kAdministrators, "", "", acl({})));
    expect("D:NO_ACCESS_CONTROL", descriptor(dacl, "", "", "", ""));
    expect("S:(AU;SAFA;FA;;;WD)",
           descriptor(kSelfRelative | kSaclPresent, "", "", acl({ace(2, 0xC0, 0x1F01FF, kEveryone)}), ""));
    expect("S:(ML;;NW;;;HI)", descriptor(kSelfRelative | kSaclPresent, "", "", acl({ace(0x11, 0, 1, sid(16, {12288}))}), ""));
    expect("D:(D;OICIIO;GW;;;S-1-5-21-1-2-3-1001)",
           descriptor(dacl, "", "", "", acl({ace(1, 0x0B, 0x40000000, sid(5, {21, 1, 2, 3, 1001}))})));
    // Spaces around the parts, a number in decimal and in octal.
    expect("D: (A; ;2032127; ; ;SY) (A;;0777;;;BA)",
           descriptor(dacl, "", "", "", acl({ace(0, 0, 2032127, kSystem), ace(0, 0, 0777, kAdministrators)})));
    // An object ACE: ACL_REVISION_DS, the flags and the GUIDs.
    {
        const unsigned char g[16] = {0x78, 0x56, 0x34, 0x12, 0x34, 0x12, 0x34, 0x12,
                                     0x12, 0x34, 0x12, 0x34, 0x56, 0x78, 0x9a, 0xbc};
        std::string a;
        a += char(5);  // ACCESS_ALLOWED_OBJECT_ACE_TYPE
        a += char(0);
        put16(a, uint16_t(4 + 4 + 4 + 16 + kUsers.size()));
        put32(a, 0x10);  // RP
        put32(a, 1);     // ACE_OBJECT_TYPE_PRESENT
        a.append(reinterpret_cast<const char*>(g), 16);
        a += kUsers;
        expect("D:(OA;;RP;12345678-1234-1234-1234-123456789abc;;BU)", descriptor(dacl, "", "", "", acl({a}, 4)));
    }

    // --- what fails -----------------------------------------------------------------------------------------------------
    expectError("D:(A;OICI;FA;;;Users)", kErrorInvalidSid);   // tests/fail/permissions-sddl.ts
    expectError("D:(A;;FA;;;DA)", kErrorNoneMapped);          // Domain Admins: no domain here
    expectError("D:(A;;FA;;;LA)", kErrorNoneMapped);          // the local Administrator: a SID of the machine
    expectError("D:(XA;;FA;;;WD;(Title==\"x\"))", ERROR_INVALID_PARAMETER);  // conditional ACEs: out of range
    expectError("D:(A;;FA;;;SY", kErrorInvalidAcl);           // the ACE is not closed
    expectError("D:(A;;FA;;SY)", ERROR_INVALID_PARAMETER);    // five fields
    expectError("D:(A;;QQ;;;SY)", kErrorInvalidAcl);          // the rights
    expectError("D:(A;XX;FA;;;SY)", kErrorInvalidFlags);      // the ACE's flags
    expectError("D:(B;;FA;;;SY)", kErrorInvalidDatatype);     // the ACE's type
    expectError("D:(A;;FA;12345678-1234-1234-1234-123456789abc;;SY)", kErrorInvalidAcl);  // a GUID, not an object ACE
    expectError("D:Q(A;;FA;;;SY)", kErrorInvalidDatatype);    // the ACL's flags
    expectError("D:(A;;FA;;;SY)D:(A;;FA;;;BA)", ERROR_INVALID_PARAMETER);
    expectError("X:(A;;FA;;;SY)", ERROR_INVALID_PARAMETER);

    // --- what Windows takes although it is no use: an empty descriptor, a SID of another revision --------------------
    expect("", descriptor(kSelfRelative, "", "", "", ""));
    for (int revision : {0, 2, 255}) {
        std::string owner = sid(5, {18});
        owner[0] = char(revision);  // S-<revision>-5-18
        expect(("O:S-" + std::to_string(revision) + "-5-18").c_str(), descriptor(kSelfRelative, owner, "", "", ""));
    }
    expectError("O:S-256-5-18", kErrorInvalidSid);

    // --- the contracts of the function ----------------------------------------------------------------------------------
    {
        PSECURITY_DESCRIPTOR sd = reinterpret_cast<PSECURITY_DESCRIPTOR>(1);
        SetLastError(0);
        CHECK(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;FA;;;SY)", 2, &sd, nullptr));
        CHECK(GetLastError() == kErrorUnknownRevision);
        CHECK(sd == nullptr);
        SetLastError(0);
        CHECK(!ConvertStringSecurityDescriptorToSecurityDescriptorW(nullptr, SDDL_REVISION_1, &sd, nullptr));
        CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
        SetLastError(0);
        CHECK(!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:", SDDL_REVISION_1, nullptr, nullptr));
        CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
        // The size is optional; the memory is LocalFree's.
        CHECK(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:(A;;FA;;;SY)", SDDL_REVISION_1, &sd, nullptr));
        CHECK(sd != nullptr);
        CHECK(LocalFree(sd) == nullptr);
    }

    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
