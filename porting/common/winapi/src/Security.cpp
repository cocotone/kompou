// Win32 compatibility layer: ConvertStringSecurityDescriptorToSecurityDescriptorW, for msi/Lower.cpp (the permissions
// of the definition, KOMPOU1170). The SDDL format is in Sddl.cpp; the descriptor is allocated for LocalFree.
#include "Internal.h"
#include "Sddl.h"

#include <sddl.h>

#include <cstdlib>
#include <cstring>

extern "C" {

BOOL WINAPI ConvertStringSecurityDescriptorToSecurityDescriptorW(LPCWSTR stringSecurityDescriptor, DWORD revision,
                                                                PSECURITY_DESCRIPTOR* securityDescriptor,
                                                                ULONG* securityDescriptorSize) {
    if (!stringSecurityDescriptor || !securityDescriptor) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *securityDescriptor = nullptr;
    if (revision != SDDL_REVISION_1) {
        SetLastError(ERROR_UNKNOWN_REVISION);
        return FALSE;
    }
    std::u16string text;
    for (const wchar_t* p = stringSecurityDescriptor; *p; ++p) {
        if (uint32_t(*p) > 0xFFFF) {  // SDDL is ASCII; a code point outside UTF-16's single units is no SDDL
            SetLastError(ERROR_INVALID_PARAMETER);
            return FALSE;
        }
        text += char16_t(*p);
    }
    std::string sd;
    uint32_t error = 0;
    if (!winapi::sddl::toSecurityDescriptor(text, sd, error)) {
        SetLastError(DWORD(error));
        return FALSE;
    }
    void* mem = std::malloc(sd.size());
    if (!mem) {
        SetLastError(ERROR_NOT_ENOUGH_MEMORY);
        return FALSE;
    }
    std::memcpy(mem, sd.data(), sd.size());
    *securityDescriptor = mem;
    if (securityDescriptorSize) *securityDescriptorSize = ULONG(sd.size());
    return TRUE;
}

} // extern "C"
