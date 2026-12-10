// Win32 compatibility layer: <bcrypt.h> (SHA-1 for UUID v5 and random bytes for UUID v4; core/Uuid.cpp).
#pragma once

#include "winapi_base.h"

typedef void* BCRYPT_ALG_HANDLE;
typedef void* BCRYPT_HASH_HANDLE;

// The pseudo-handle Windows defines for SHA-1 (BCRYPT_SHA1_ALG_HANDLE = 0x31). Only this algorithm is implemented.
#define BCRYPT_SHA1_ALG_HANDLE (reinterpret_cast<BCRYPT_ALG_HANDLE>(static_cast<ULONG_PTR>(0x00000031)))
#define BCRYPT_USE_SYSTEM_PREFERRED_RNG 0x00000002u

#define STATUS_SUCCESS (static_cast<NTSTATUS>(0x00000000L))
#define STATUS_INVALID_PARAMETER (static_cast<NTSTATUS>(0xC000000DL))
#define STATUS_NOT_SUPPORTED (static_cast<NTSTATUS>(0xC00000BBL))
#define STATUS_UNSUCCESSFUL (static_cast<NTSTATUS>(0xC0000001L))

extern "C" {
NTSTATUS WINAPI BCryptHash(BCRYPT_ALG_HANDLE algorithm, PUCHAR secret, ULONG secretLength, PUCHAR input,
                           ULONG inputLength, PUCHAR output, ULONG outputLength);
NTSTATUS WINAPI BCryptGenRandom(BCRYPT_ALG_HANDLE algorithm, PUCHAR buffer, ULONG length, ULONG flags);
}
