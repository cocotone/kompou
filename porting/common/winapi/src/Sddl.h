// Win32 compatibility layer: the Security Descriptor String Format (SDDL) to a self-relative security descriptor, for
// ConvertStringSecurityDescriptorToSecurityDescriptorW (msi/Lower.cpp checks the permissions of the definition,
// KOMPOU1170).
//
// Standard C++ only (no windows.h), so that the Windows job can build the same file with MSVC and compare it with
// the real function (porting/common/tests/windows/sddl_compare.cpp).
//
// Within what an MsiLockPermissionsEx descriptor uses: O:, G:, D: and S: with their flags (P, AI, AR,
// NO_ACCESS_CONTROL), the ACE types A, D, OA, OD, AU, AL, OU, OL and ML, the ACE flags OI, CI, NP, IO, ID, SA and FA,
// rights as codes or a number, and SIDs as strings or the aliases of well-known SIDs. Out of range, and failing:
// conditional and resource-attribute ACEs (XA, XD, ZA, XU, RA, SP), and the aliases that stand for a SID of the
// domain or of the machine (DA, DU, LA, ...), which have no meaning on the machine that builds the package.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace winapi::sddl {

// The codes are the ones Windows sets for each kind of mistake (Windows Server 2025, 26100; sddl_compare):
constexpr uint32_t kErrorInvalidParameter = 87;  // ERROR_INVALID_PARAMETER: the text's components, an ACE's fields
constexpr uint32_t kErrorInvalidFlags = 1004;    // ERROR_INVALID_FLAGS: an ACE's flags
constexpr uint32_t kErrorUnknownRevision = 1305; // ERROR_UNKNOWN_REVISION
constexpr uint32_t kErrorNoneMapped = 1332;      // ERROR_NONE_MAPPED: an alias of the domain or the machine
constexpr uint32_t kErrorInvalidAcl = 1336;      // ERROR_INVALID_ACL: an ACE's rights or GUIDs, an ACE not closed
constexpr uint32_t kErrorInvalidSid = 1337;      // ERROR_INVALID_SID
constexpr uint32_t kErrorInvalidDatatype = 1804; // ERROR_INVALID_DATATYPE: an ACE's type, an ACL's flags

/// Converts `text` (UTF-16) to a self-relative SECURITY_DESCRIPTOR in `out`. False with a Win32 error code.
bool toSecurityDescriptor(std::u16string_view text, std::string& out, uint32_t& error);

} // namespace winapi::sddl
