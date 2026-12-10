// Win32 compatibility layer: <fdi.h>, cabinet extraction (msi/Cabinet.cpp: import, darice.cub). The backend implements
// it: rust over the cab crate, gnome over libgcab. Neither reads Quantum.
//
// msi/Cabinet.cpp passes the cabinet's folder with a trailing '\' (pszCabPath) and expects FDI to concatenate it with
// the name, as cabinet.dll does; the implementation has to accept that separator.
#pragma once

#include "winapi_fcifdi.h"

typedef enum {
    FDIERROR_NONE,
    FDIERROR_CABINET_NOT_FOUND,
    FDIERROR_NOT_A_CABINET,
    FDIERROR_UNKNOWN_CABINET_VERSION,
    FDIERROR_CORRUPT_CABINET,
    FDIERROR_ALLOC_FAIL,
    FDIERROR_BAD_COMPR_TYPE,
    FDIERROR_MDI_FAIL,
    FDIERROR_TARGET_FILE,
    FDIERROR_RESERVE_MISMATCH,
    FDIERROR_WRONG_CABINET,
    FDIERROR_USER_ABORT,
    FDIERROR_EOF,
} FDIERROR;

enum { cpuUNKNOWN = -1, cpu80286 = 0, cpu80386 = 1 };

typedef void HUGE* HFDI;

typedef void HUGE*(FAR DIAMONDAPI* PFNALLOC)(ULONG cb);
#define FNALLOC(fn) void HUGE* FAR DIAMONDAPI fn(ULONG cb)
typedef void(FAR DIAMONDAPI* PFNFREE)(void HUGE* pv);
#define FNFREE(fn) void FAR DIAMONDAPI fn(void HUGE* pv)
typedef INT_PTR(FAR DIAMONDAPI* PFNOPEN)(char FAR* pszFile, int oflag, int pmode);
#define FNOPEN(fn) INT_PTR FAR DIAMONDAPI fn(char FAR* pszFile, int oflag, int pmode)
typedef UINT(FAR DIAMONDAPI* PFNREAD)(INT_PTR hf, void FAR* pv, UINT cb);
#define FNREAD(fn) UINT FAR DIAMONDAPI fn(INT_PTR hf, void FAR* pv, UINT cb)
typedef UINT(FAR DIAMONDAPI* PFNWRITE)(INT_PTR hf, void FAR* pv, UINT cb);
#define FNWRITE(fn) UINT FAR DIAMONDAPI fn(INT_PTR hf, void FAR* pv, UINT cb)
typedef int(FAR DIAMONDAPI* PFNCLOSE)(INT_PTR hf);
#define FNCLOSE(fn) int FAR DIAMONDAPI fn(INT_PTR hf)
typedef long(FAR DIAMONDAPI* PFNSEEK)(INT_PTR hf, long dist, int seektype);
#define FNSEEK(fn) long FAR DIAMONDAPI fn(INT_PTR hf, long dist, int seektype)

typedef enum {
    fdintCABINET_INFO,
    fdintPARTIAL_FILE,
    fdintCOPY_FILE,
    fdintCLOSE_FILE_INFO,
    fdintNEXT_CABINET,
    fdintENUMERATE,
} FDINOTIFICATIONTYPE;

typedef struct {
    long cb;
    char FAR* psz1;
    char FAR* psz2;
    char FAR* psz3;
    void FAR* pv;
    INT_PTR hf;
    USHORT date;
    USHORT time;
    USHORT attribs;
    USHORT setID;
    USHORT iCabinet;
    USHORT iFolder;
    FDIERROR fdie;
} FDINOTIFICATION, FAR* PFDINOTIFICATION;

typedef INT_PTR(FAR DIAMONDAPI* PFNFDINOTIFY)(FDINOTIFICATIONTYPE fdint, PFDINOTIFICATION pfdin);
#define FNFDINOTIFY(fn) INT_PTR FAR DIAMONDAPI fn(FDINOTIFICATIONTYPE fdint, PFDINOTIFICATION pfdin)
typedef int(FAR DIAMONDAPI* PFNFDIDECRYPT)(void* pfdid);  // decryption is never used

extern "C" {
HFDI FAR DIAMONDAPI FDICreate(PFNALLOC pfnalloc, PFNFREE pfnfree, PFNOPEN pfnopen, PFNREAD pfnread, PFNWRITE pfnwrite,
                              PFNCLOSE pfnclose, PFNSEEK pfnseek, int cpuType, PERF perf);
BOOL FAR DIAMONDAPI FDICopy(HFDI hfdi, char FAR* pszCabinet, char FAR* pszCabPath, int flags, PFNFDINOTIFY pfnfdin,
                            PFNFDIDECRYPT pfnfdid, void FAR* pvUser);
BOOL FAR DIAMONDAPI FDIDestroy(HFDI hfdi);
}
