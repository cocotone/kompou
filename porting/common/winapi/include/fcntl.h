// Win32 compatibility layer: <fcntl.h>. The system header, plus the MSVC _O_* names msi/Cabinet.cpp uses with the
// FCI / FDI callbacks. The callbacks hand these flags to CreateFileW of this layer, never to open(2), so they keep the
// MSVC values.
#pragma once

#include_next <fcntl.h>

#define _O_RDONLY 0x0000
#define _O_WRONLY 0x0001
#define _O_RDWR 0x0002
#define _O_APPEND 0x0008
#define _O_CREAT 0x0100
#define _O_TRUNC 0x0200
#define _O_EXCL 0x0400
#define _O_TEXT 0x4000
#define _O_BINARY 0x8000
