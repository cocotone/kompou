// Both backends: the handles and the records of <msi.h> / <msiquery.h>.
// The records are the layer's own (not the library's), so that MsiRecord*, MsiFormatRecordW, MsiCloseHandle and
// MsiGetLastErrorRecord behave the same on both backends; a backend adds its objects (database, view, summary
// information) to the same handle table and reads a database stream through StreamSource.
//
// - Handles: one table of objects, as MSIHANDLE values from 1. Objects keep what they need alive (a view its
//   database), as msi.dll does.
// - Errors: the backend's message is kept as the "last error record" (MsiGetLastErrorRecord), so the root's
//   diagnostics (msi::lastMsiError) show it.
// - All calls are serialized by one lock (lock()): neither library's objects are thread-safe.
#pragma once

#include <windows.h>
#include <msiquery.h>

#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace kompou_backend {

std::recursive_mutex& lock();

void clearError();
void setError(const std::string& message);
/// Records `message` as the last error and returns `code`.
UINT failWith(UINT code, const std::string& message);

struct Object {
    virtual ~Object() = default;
};

/// Where the data of a stream field read from a database comes from (read once, on first use).
struct StreamSource {
    virtual ~StreamSource() = default;
    virtual UINT read(std::vector<char>& out) = 0;
};

struct Field {
    enum class Kind { Null, Int, String, StreamFile, StreamDb } kind = Kind::Null;
    int integer = 0;
    std::string text;                      // String: UTF-8 value. StreamFile: path. StreamDb: stream name
    std::shared_ptr<StreamSource> source;  // StreamDb
    std::optional<std::vector<char>> data;
    size_t offset = 0;
};

struct Record : Object {
    std::vector<Field> fields;  // [0] is the format template
};

MSIHANDLE add(std::shared_ptr<Object> object);
std::shared_ptr<Object> find(MSIHANDLE handle);

template <class T>
std::shared_ptr<T> get(MSIHANDLE handle) {
    return std::dynamic_pointer_cast<T>(find(handle));
}

std::shared_ptr<Record> newRecord(size_t fields);

std::string utf8(LPCWSTR s);
/// A decimal integer that fits in 32 bits, the whole text.
bool parseInt(const std::string& s, int& out);
/// Copies a string out with the Windows Installer contract: on success *size is the length without the NUL; when the
/// buffer is too small, ERROR_MORE_DATA and *size is the length needed (without the NUL). A null buffer only asks for
/// the length.
UINT copyString(const std::string& value, LPWSTR buffer, LPDWORD size);

} // namespace kompou_backend
