// A minimal in-process COM server for docs/cookbook/com-server.ts: one class that implements only
// IUnknown. Windows Installer writes its registration (Class and ProgId tables), so the DLL has no
// DllRegisterServer: self-registration should not be used in an .msi.
#include <windows.h>
#include <objbase.h>
#include <unknwn.h>

#include <new>

namespace {

// {6E0F2B4A-93D1-4C57-8A2E-5B1D7C3F9E60}, the clsid in docs/cookbook/com-server.ts.
const CLSID kGreeterClsid = {0x6e0f2b4a, 0x93d1, 0x4c57, {0x8a, 0x2e, 0x5b, 0x1d, 0x7c, 0x3f, 0x9e, 0x60}};

LONG g_objects = 0;
LONG g_locks = 0;

class Greeter final : public IUnknown {
public:
    Greeter() { InterlockedIncrement(&g_objects); }
    ~Greeter() { InterlockedDecrement(&g_objects); }

    STDMETHODIMP QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown) {
            *object = static_cast<IUnknown*>(this);
            AddRef();
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return static_cast<ULONG>(InterlockedIncrement(&refs_)); }
    STDMETHODIMP_(ULONG) Release() override {
        const LONG left = InterlockedDecrement(&refs_);
        if (left == 0) delete this;
        return static_cast<ULONG>(left);
    }

private:
    LONG refs_ = 1;
};

// One static factory; its reference count does not matter.
class Factory final : public IClassFactory {
public:
    STDMETHODIMP QueryInterface(REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        if (riid == IID_IUnknown || riid == IID_IClassFactory) {
            *object = static_cast<IClassFactory*>(this);
            return S_OK;
        }
        *object = nullptr;
        return E_NOINTERFACE;
    }
    STDMETHODIMP_(ULONG) AddRef() override { return 2; }
    STDMETHODIMP_(ULONG) Release() override { return 1; }

    STDMETHODIMP CreateInstance(IUnknown* outer, REFIID riid, void** object) override {
        if (!object) return E_POINTER;
        *object = nullptr;
        if (outer) return CLASS_E_NOAGGREGATION;
        auto* greeter = new (std::nothrow) Greeter();
        if (!greeter) return E_OUTOFMEMORY;
        const HRESULT hr = greeter->QueryInterface(riid, object);
        greeter->Release();
        return hr;
    }
    STDMETHODIMP LockServer(BOOL lock) override {
        if (lock) InterlockedIncrement(&g_locks);
        else InterlockedDecrement(&g_locks);
        return S_OK;
    }
};

Factory g_factory;

} // namespace

STDAPI DllGetClassObject(REFCLSID clsid, REFIID riid, LPVOID* object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (clsid != kGreeterClsid) return CLASS_E_CLASSNOTAVAILABLE;
    return g_factory.QueryInterface(riid, object);
}

STDAPI DllCanUnloadNow() {
    return g_objects == 0 && g_locks == 0 ? S_OK : S_FALSE;
}
