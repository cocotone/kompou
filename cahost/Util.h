// Kompou custom action host (0BSD, see cahost/LICENSE): helpers shared by the script and the
// native actions.
#pragma once

#include <windows.h>
#include <msi.h>
#include <msiquery.h>

#include <string>

namespace kompou::cahost {

inline std::wstring widen(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

inline std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

struct Handle {
    MSIHANDLE h = 0;
    Handle() = default;
    explicit Handle(MSIHANDLE x) : h(x) {}
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    ~Handle() { if (h) MsiCloseHandle(h); }
};

/// Writes "kompou: <message>" to the install log.
inline void log(MSIHANDLE install, const std::string& message) {
    Handle rec{MsiCreateRecord(1)};
    MsiRecordSetStringW(rec.h, 0, L"kompou: [1]");
    MsiRecordSetStringW(rec.h, 1, widen(message).c_str());
    MsiProcessMessage(install, INSTALLMESSAGE_INFO, rec.h);
}

inline std::string getProperty(MSIHANDLE install, const std::string& name) {
    std::wstring wname = widen(name);
    DWORD len = 0;
    WCHAR empty[1] = {};
    UINT rc = MsiGetPropertyW(install, wname.c_str(), empty, &len);
    if (rc != ERROR_MORE_DATA && rc != ERROR_SUCCESS) return {};
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    MsiGetPropertyW(install, wname.c_str(), buf.data(), &len);
    buf.resize(len);
    return narrow(buf);
}

inline std::string recordString(MSIHANDLE rec, UINT field) {
    DWORD len = 0;
    WCHAR empty[1] = {};
    UINT rc = MsiRecordGetStringW(rec, field, empty, &len);
    if (rc != ERROR_MORE_DATA && rc != ERROR_SUCCESS) return {};
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    MsiRecordGetStringW(rec, field, buf.data(), &len);
    buf.resize(len);
    return narrow(buf);
}

/// Resolves [Property], [#File], [$Component], ... in `text` (MsiFormatRecord).
inline std::string formatText(MSIHANDLE install, const std::string& text) {
    Handle rec{MsiCreateRecord(0)};
    MsiRecordSetStringW(rec.h, 0, widen(text).c_str());
    DWORD len = 0;
    WCHAR empty[1] = {};
    UINT rc = MsiFormatRecordW(install, rec.h, empty, &len);
    if (rc != ERROR_MORE_DATA && rc != ERROR_SUCCESS) return text;
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    MsiFormatRecordW(install, rec.h, buf.data(), &len);
    buf.resize(len);
    return narrow(buf);
}

/// An RCDATA resource of this DLL (empty if missing).
std::string resourceText(const wchar_t* name);

} // namespace kompou::cahost
