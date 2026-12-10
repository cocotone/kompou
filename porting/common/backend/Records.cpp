// Both backends: the handles and the records of <msi.h> / <msiquery.h>. See Records.h.
#include "Records.h"

#include "Internal.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

namespace kompou_backend {

namespace {

thread_local std::string g_lastError;
std::map<MSIHANDLE, std::shared_ptr<Object>> g_handles;
MSIHANDLE g_nextHandle = 1;

/// Loads a stream field's data on first read.
UINT loadStream(Field& f) {
    if (f.data) return ERROR_SUCCESS;
    if (f.kind == Field::Kind::StreamFile) {
        std::ifstream in(f.text, std::ios::binary);
        if (!in) return failWith(ERROR_OPEN_FAILED, "cannot read " + f.text);
        f.data.emplace(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
        return ERROR_SUCCESS;
    }
    std::vector<char> data;
    if (UINT rc = f.source->read(data); rc != ERROR_SUCCESS) return rc;
    f.data = std::move(data);
    return ERROR_SUCCESS;
}

std::string fieldText(const Field& f) {
    switch (f.kind) {
    case Field::Kind::Int: return std::to_string(f.integer);
    case Field::Kind::String: return f.text;
    default: return {};
    }
}

/// MsiFormatRecord without an install handle: [n] is replaced by field n; without a template, "1: v1 2: v2 ...".
std::string format(const Record& r) {
    std::string out;
    if (r.fields[0].kind != Field::Kind::Null) {
        const std::string t = fieldText(r.fields[0]);
        for (size_t i = 0; i < t.size(); ++i) {
            if (t[i] == '[') {
                size_t end = t.find(']', i);
                int n = 0;
                if (end != std::string::npos && parseInt(t.substr(i + 1, end - i - 1), n) && n >= 0) {
                    if (size_t(n) < r.fields.size()) out += fieldText(r.fields[size_t(n)]);
                    i = end;
                    continue;
                }
            }
            out += t[i];
        }
        return out;
    }
    for (size_t i = 1; i < r.fields.size(); ++i) {
        if (!out.empty()) out += ' ';
        out += std::to_string(i) + ": " + fieldText(r.fields[i]);
    }
    return out;
}

} // namespace

std::recursive_mutex& lock() {
    static std::recursive_mutex m;
    return m;
}

void clearError() { g_lastError.clear(); }

void setError(const std::string& message) { g_lastError = message; }

UINT failWith(UINT code, const std::string& message) {
    setError(message);
    return code;
}

MSIHANDLE add(std::shared_ptr<Object> object) {
    while (g_handles.count(g_nextHandle) || g_nextHandle == 0) ++g_nextHandle;
    MSIHANDLE h = g_nextHandle++;
    g_handles[h] = std::move(object);
    return h;
}

std::shared_ptr<Object> find(MSIHANDLE handle) {
    auto it = g_handles.find(handle);
    return it == g_handles.end() ? nullptr : it->second;
}

std::shared_ptr<Record> newRecord(size_t fields) {
    auto r = std::make_shared<Record>();
    r->fields.resize(fields + 1);
    return r;
}

std::string utf8(LPCWSTR s) { return s ? winapi::toUtf8(s) : std::string(); }

bool parseInt(const std::string& s, int& out) {
    if (s.empty()) return false;
    char* end = nullptr;
    long v = std::strtol(s.c_str(), &end, 10);
    if (*end != '\0' || v < INT32_MIN || v > INT32_MAX) return false;
    out = int(v);
    return true;
}

UINT copyString(const std::string& value, LPWSTR buffer, LPDWORD size) {
    if (!size) return buffer ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
    std::wstring w = winapi::toWide(value);
    if (!buffer) {
        *size = DWORD(w.size());
        return ERROR_SUCCESS;
    }
    if (*size > w.size()) {
        std::memcpy(buffer, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
        *size = DWORD(w.size());
        return ERROR_SUCCESS;
    }
    if (*size > 0) {
        std::memcpy(buffer, w.c_str(), (*size - 1) * sizeof(wchar_t));
        buffer[*size - 1] = L'\0';
    }
    *size = DWORD(w.size());
    return ERROR_MORE_DATA;
}

} // namespace kompou_backend

using namespace kompou_backend;

extern "C" {

UINT WINAPI MsiCloseHandle(MSIHANDLE handle) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    if (handle == 0) return ERROR_SUCCESS;
    std::shared_ptr<Object> object;
    auto it = g_handles.find(handle);
    if (it == g_handles.end()) return ERROR_INVALID_HANDLE;
    object = std::move(it->second);
    g_handles.erase(it);
    return ERROR_SUCCESS;  // `object` is released here, under the lock
}

MSIHANDLE WINAPI MsiGetLastErrorRecord(void) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    if (g_lastError.empty()) return 0;
    auto r = newRecord(1);
    r->fields[0].kind = Field::Kind::String;
    r->fields[0].text = "[1]";
    r->fields[1].kind = Field::Kind::String;
    r->fields[1].text = g_lastError;
    g_lastError.clear();
    return add(r);
}

MSIHANDLE WINAPI MsiCreateRecord(UINT params) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    if (params > 65535) return 0;
    return add(newRecord(params));
}

UINT WINAPI MsiRecordGetFieldCount(MSIHANDLE record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    return r ? UINT(r->fields.size() - 1) : UINT(-1);
}

BOOL WINAPI MsiRecordIsNull(MSIHANDLE record, UINT field) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r || field >= r->fields.size()) return TRUE;
    return r->fields[field].kind == Field::Kind::Null ? TRUE : FALSE;
}

int WINAPI MsiRecordGetInteger(MSIHANDLE record, UINT field) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r || field >= r->fields.size()) return MSI_NULL_INTEGER;
    const Field& f = r->fields[field];
    int value = 0;
    if (f.kind == Field::Kind::Int) return f.integer;
    if (f.kind == Field::Kind::String && parseInt(f.text, value)) return value;
    return MSI_NULL_INTEGER;
}

UINT WINAPI MsiRecordGetStringW(MSIHANDLE record, UINT field, LPWSTR value, LPDWORD valueLength) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r) return ERROR_INVALID_HANDLE;
    if (field >= r->fields.size()) return copyString({}, value, valueLength);
    const Field& f = r->fields[field];
    if (f.kind == Field::Kind::StreamFile || f.kind == Field::Kind::StreamDb) return ERROR_INVALID_DATATYPE;
    return copyString(fieldText(f), value, valueLength);
}

UINT WINAPI MsiRecordSetInteger(MSIHANDLE record, UINT field, int value) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r) return ERROR_INVALID_HANDLE;
    if (field >= r->fields.size()) return ERROR_INVALID_PARAMETER;
    Field f;
    if (value != MSI_NULL_INTEGER) {
        f.kind = Field::Kind::Int;
        f.integer = value;
    }
    r->fields[field] = std::move(f);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiRecordSetStringW(MSIHANDLE record, UINT field, LPCWSTR value) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r) return ERROR_INVALID_HANDLE;
    if (field >= r->fields.size()) return ERROR_INVALID_PARAMETER;
    Field f;
    if (value && *value) {  // an empty string is NULL, as in msi.dll
        f.kind = Field::Kind::String;
        f.text = winapi::toUtf8(value);
    }
    r->fields[field] = std::move(f);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiRecordSetStreamW(MSIHANDLE record, UINT field, LPCWSTR filePath) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r) return ERROR_INVALID_HANDLE;
    if (field >= r->fields.size()) return ERROR_INVALID_PARAMETER;
    Field& existing = r->fields[field];
    if (!filePath) {  // rewinds a stream field
        if (existing.kind != Field::Kind::StreamFile && existing.kind != Field::Kind::StreamDb) return ERROR_INVALID_PARAMETER;
        existing.offset = 0;
        return ERROR_SUCCESS;
    }
    std::string path = winapi::toUtf8(filePath);
    if (!std::ifstream(path, std::ios::binary)) return failWith(ERROR_FILE_NOT_FOUND, "cannot read " + path);
    Field f;
    f.kind = Field::Kind::StreamFile;
    f.text = path;
    r->fields[field] = std::move(f);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiRecordReadStream(MSIHANDLE record, UINT field, char* data, LPDWORD dataLength) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto r = get<Record>(record);
    if (!r) return ERROR_INVALID_HANDLE;
    if (!dataLength || field >= r->fields.size()) return ERROR_INVALID_PARAMETER;
    Field& f = r->fields[field];
    if (f.kind != Field::Kind::StreamFile && f.kind != Field::Kind::StreamDb) return ERROR_INVALID_DATATYPE;
    if (UINT rc = loadStream(f); rc != ERROR_SUCCESS) return rc;
    size_t remaining = f.data->size() - f.offset;
    if (!data) {
        *dataLength = DWORD(remaining);
        return ERROR_SUCCESS;
    }
    size_t n = std::min<size_t>(remaining, *dataLength);
    std::memcpy(data, f.data->data() + f.offset, n);
    f.offset += n;
    *dataLength = DWORD(n);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiFormatRecordW(MSIHANDLE install, MSIHANDLE record, LPWSTR result, LPDWORD resultLength) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    if (install != 0) return ERROR_INVALID_HANDLE;  // there is no installer session on macOS / Linux
    auto r = get<Record>(record);
    if (!r) return ERROR_INVALID_HANDLE;
    return copyString(format(*r), result, resultLength);
}

} // extern "C"
