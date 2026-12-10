// Win32 compatibility layer: <wtypes.h> (the VARENUM values of summary information properties).
#pragma once

#include "winapi_base.h"

enum VARENUM {
    VT_EMPTY = 0,
    VT_NULL = 1,
    VT_I2 = 2,
    VT_I4 = 3,
    VT_LPSTR = 30,
    VT_FILETIME = 64,
};
