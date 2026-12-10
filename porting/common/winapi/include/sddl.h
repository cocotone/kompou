// Win32 compatibility layer: <sddl.h> (msi/Lower.cpp checks SDDL text of permissions).
#pragma once

#include "windows.h"

typedef void* PSECURITY_DESCRIPTOR;
#define SDDL_REVISION_1 1

extern "C" {
BOOL WINAPI ConvertStringSecurityDescriptorToSecurityDescriptorW(LPCWSTR stringSecurityDescriptor, DWORD revision,
                                                                PSECURITY_DESCRIPTOR* securityDescriptor,
                                                                ULONG* securityDescriptorSize);
}
