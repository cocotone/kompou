// Win32 compatibility layer: the types fci.h and fdi.h share (the SDK's INCLUDED_TYPES_FCI_FDI part).
#pragma once

#include "windows.h"

// <math.h> defines HUGE (a float); the SDK uses it as an empty pointer qualifier. Include <cmath> first so that a later
// include does not redefine it.
#include <cmath>
#undef HUGE

#define DIAMONDAPI
#define HUGE

typedef struct {
    int erfOper;
    int erfType;
    BOOL fError;
} ERF, *PERF;

typedef unsigned short TCOMP;
#define tcompMASK_TYPE 0x000F
#define tcompTYPE_NONE 0x0000
#define tcompTYPE_MSZIP 0x0001
#define tcompTYPE_QUANTUM 0x0002
#define tcompTYPE_LZX 0x0003
#define tcompBAD 0x000F
#define tcompMASK_LZX_WINDOW 0x1F00
#define tcompLZX_WINDOW_LO 0x0F00
#define tcompLZX_WINDOW_HI 0x1500
#define tcompSHIFT_LZX_WINDOW 8
#define TCOMPfromLZXWindow(w) (static_cast<TCOMP>(((w) << tcompSHIFT_LZX_WINDOW) | (tcompTYPE_LZX)))

#define CB_MAX_CHUNK 32768U
#define CB_MAX_DISK 0x7fffffffL
#define CB_MAX_FILENAME 256
#define CB_MAX_CABINET_NAME 256
#define CB_MAX_CAB_PATH 256
#define CB_MAX_DISK_NAME 256
