// Win32 compatibility layer: <fci.h>, cabinet creation (msi/Cabinet.cpp). The backend implements it: rust over the
// cab crate, gnome over libgcab. Neither can write LZX (FCIAddFile fails with FCIERR_BAD_COMPR_TYPE).
//
// The callbacks get the MSVC _O_* flags (fcntl.h of this layer) and UTF-8 paths, as with cabinet.dll.
#pragma once

#include "winapi_fcifdi.h"

typedef enum {
    FCIERR_NONE,
    FCIERR_OPEN_SRC,
    FCIERR_READ_SRC,
    FCIERR_ALLOC_FAIL,
    FCIERR_TEMP_FILE,
    FCIERR_BAD_COMPR_TYPE,
    FCIERR_CAB_FILE,
    FCIERR_USER_ABORT,
    FCIERR_MCI_FAIL,
    FCIERR_CAB_FORMAT_LIMIT,
} FCIERROR;

typedef struct {
    ULONG cb;
    ULONG cbFolderThresh;
    UINT cbReserveCFHeader;
    UINT cbReserveCFFolder;
    UINT cbReserveCFData;
    int iCab;
    int iDisk;
    int fFailOnIncompressible;
    USHORT setID;
    char szDisk[CB_MAX_DISK_NAME];
    char szCab[CB_MAX_CABINET_NAME];
    char szCabPath[CB_MAX_CAB_PATH];
} CCAB, *PCCAB;

typedef void* HFCI;

#define statusFile 0
#define statusFolder 1
#define statusCabinet 2

typedef void HUGE*(FAR DIAMONDAPI* PFNFCIALLOC)(ULONG cb);
#define FNFCIALLOC(fn) void HUGE* FAR DIAMONDAPI fn(ULONG cb)
typedef void(FAR DIAMONDAPI* PFNFCIFREE)(void HUGE* memory);
#define FNFCIFREE(fn) void FAR DIAMONDAPI fn(void HUGE* memory)
typedef INT_PTR(FAR DIAMONDAPI* PFNFCIOPEN)(LPSTR pszFile, int oflag, int pmode, int FAR* err, void FAR* pv);
#define FNFCIOPEN(fn) INT_PTR FAR DIAMONDAPI fn(LPSTR pszFile, int oflag, int pmode, int FAR* err, void FAR* pv)
typedef UINT(FAR DIAMONDAPI* PFNFCIREAD)(INT_PTR hf, void FAR* memory, UINT cb, int FAR* err, void FAR* pv);
#define FNFCIREAD(fn) UINT FAR DIAMONDAPI fn(INT_PTR hf, void FAR* memory, UINT cb, int FAR* err, void FAR* pv)
typedef UINT(FAR DIAMONDAPI* PFNFCIWRITE)(INT_PTR hf, void FAR* memory, UINT cb, int FAR* err, void FAR* pv);
#define FNFCIWRITE(fn) UINT FAR DIAMONDAPI fn(INT_PTR hf, void FAR* memory, UINT cb, int FAR* err, void FAR* pv)
typedef int(FAR DIAMONDAPI* PFNFCICLOSE)(INT_PTR hf, int FAR* err, void FAR* pv);
#define FNFCICLOSE(fn) int FAR DIAMONDAPI fn(INT_PTR hf, int FAR* err, void FAR* pv)
typedef long(FAR DIAMONDAPI* PFNFCISEEK)(INT_PTR hf, long dist, int seektype, int FAR* err, void FAR* pv);
#define FNFCISEEK(fn) long FAR DIAMONDAPI fn(INT_PTR hf, long dist, int seektype, int FAR* err, void FAR* pv)
typedef int(FAR DIAMONDAPI* PFNFCIDELETE)(LPSTR pszFile, int FAR* err, void FAR* pv);
#define FNFCIDELETE(fn) int FAR DIAMONDAPI fn(LPSTR pszFile, int FAR* err, void FAR* pv)
typedef BOOL(DIAMONDAPI* PFNFCIGETNEXTCABINET)(PCCAB pccab, ULONG cbPrevCab, void FAR* pv);
#define FNFCIGETNEXTCABINET(fn) BOOL DIAMONDAPI fn(PCCAB pccab, ULONG cbPrevCab, void FAR* pv)
typedef int(DIAMONDAPI* PFNFCIFILEPLACED)(PCCAB pccab, LPSTR pszFile, long cbFile, BOOL fContinuation, void FAR* pv);
#define FNFCIFILEPLACED(fn) int DIAMONDAPI fn(PCCAB pccab, LPSTR pszFile, long cbFile, BOOL fContinuation, void FAR* pv)
typedef INT_PTR(DIAMONDAPI* PFNFCIGETOPENINFO)(LPSTR pszName, USHORT* pdate, USHORT* ptime, USHORT* pattribs,
                                               int FAR* err, void FAR* pv);
#define FNFCIGETOPENINFO(fn) \
    INT_PTR DIAMONDAPI fn(LPSTR pszName, USHORT* pdate, USHORT* ptime, USHORT* pattribs, int FAR* err, void FAR* pv)
typedef long(DIAMONDAPI* PFNFCISTATUS)(UINT typeStatus, ULONG cb1, ULONG cb2, void FAR* pv);
#define FNFCISTATUS(fn) long DIAMONDAPI fn(UINT typeStatus, ULONG cb1, ULONG cb2, void FAR* pv)
typedef BOOL(DIAMONDAPI* PFNFCIGETTEMPFILE)(char* pszTempName, int cbTempName, void FAR* pv);
#define FNFCIGETTEMPFILE(fn) BOOL DIAMONDAPI fn(char* pszTempName, int cbTempName, void FAR* pv)

extern "C" {
HFCI DIAMONDAPI FCICreate(PERF perf, PFNFCIFILEPLACED pfnfcifp, PFNFCIALLOC pfna, PFNFCIFREE pfnf, PFNFCIOPEN pfnopen,
                          PFNFCIREAD pfnread, PFNFCIWRITE pfnwrite, PFNFCICLOSE pfnclose, PFNFCISEEK pfnseek,
                          PFNFCIDELETE pfndelete, PFNFCIGETTEMPFILE pfnfcigtf, PCCAB pccab, void FAR* pv);
BOOL DIAMONDAPI FCIAddFile(HFCI hfci, LPSTR pszSourceFile, LPSTR pszFileName, BOOL fExecute,
                           PFNFCIGETNEXTCABINET pfnfcignc, PFNFCISTATUS pfnfcis, PFNFCIGETOPENINFO pfnfcigoi,
                           TCOMP typeCompress);
BOOL DIAMONDAPI FCIFlushCabinet(HFCI hfci, BOOL fGetNextCab, PFNFCIGETNEXTCABINET pfnfcignc, PFNFCISTATUS pfnfcis);
BOOL DIAMONDAPI FCIDestroy(HFCI hfci);
}
