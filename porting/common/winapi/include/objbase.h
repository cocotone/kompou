// Win32 compatibility layer: <objbase.h>. COM initialization and the parts of IUnknown / IStream the root calls.
//
// The interfaces are plain C++ classes with the methods the root calls (no COM machinery): no class
// registry, no marshalling. CoCreateInstance knows only the classes this layer implements.
#pragma once

#include "windows.h"
#include "wtypes.h"

#define COINIT_APARTMENTTHREADED 0x2
#define COINIT_MULTITHREADED 0x0
#define CLSCTX_INPROC_SERVER 0x1

// IID_PPV_ARGS(pp): the interface id of *pp's type (its static member `iid`) and pp as void**.
template <class T>
inline REFIID winapi_iid_of(T**) {
    return T::iid;
}
#define IID_PPV_ARGS(pp) winapi_iid_of(pp), reinterpret_cast<void**>(pp)

struct IUnknown {
    static constexpr GUID iid{0x00000000, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    virtual HRESULT QueryInterface(REFIID riid, void** object) = 0;
    virtual ULONG AddRef() = 0;
    virtual ULONG Release() = 0;

protected:
    virtual ~IUnknown() = default;
};

enum STREAM_SEEK { STREAM_SEEK_SET = 0, STREAM_SEEK_CUR = 1, STREAM_SEEK_END = 2 };
enum STATFLAG { STATFLAG_DEFAULT = 0, STATFLAG_NONAME = 1 };

typedef struct tagSTATSTG {
    LPWSTR pwcsName;
    DWORD type;
    ULARGE_INTEGER cbSize;
    FILETIME mtime;
    FILETIME ctime;
    FILETIME atime;
    DWORD grfMode;
    DWORD grfLocksSupported;
    CLSID clsid;
    DWORD grfStateBits;
    DWORD reserved;
} STATSTG;

struct IStream : IUnknown {
    static constexpr GUID iid{0x0000000C, 0x0000, 0x0000, {0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
    virtual HRESULT Read(void* data, ULONG size, ULONG* read) = 0;
    virtual HRESULT Write(const void* data, ULONG size, ULONG* written) = 0;
    virtual HRESULT Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* newPosition) = 0;
    virtual HRESULT Stat(STATSTG* stat, DWORD flags) = 0;
};

extern "C" {
HRESULT WINAPI CoInitializeEx(LPVOID reserved, DWORD coInit);
void WINAPI CoUninitialize(void);
void WINAPI CoTaskMemFree(LPVOID mem);
HRESULT WINAPI CreateStreamOnHGlobal(HGLOBAL global, BOOL deleteOnRelease, IStream** stream);
}
// C++ linkage: an IUnknown** cannot be passed through extern "C" from every caller without casts.
HRESULT WINAPI CoCreateInstance(REFCLSID clsid, IUnknown* outer, DWORD context, REFIID iid, LPVOID* object);
