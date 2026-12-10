// RAII wrapper for MSIHANDLE plus error helpers for msi.dll calls.
#pragma once

#include "core/Diagnostics.h"
#include "core/Text.h"

#include <windows.h>
#include <msi.h>
#include <msiquery.h>

#include <string>

namespace kompou::msi {

class Handle {
public:
    Handle() = default;
    explicit Handle(MSIHANDLE h) : h_(h) {}
    ~Handle() { reset(); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    Handle(Handle&& o) noexcept : h_(o.h_) { o.h_ = 0; }
    Handle& operator=(Handle&& o) noexcept {
        if (this != &o) { reset(); h_ = o.h_; o.h_ = 0; }
        return *this;
    }
    void reset() { if (h_) { MsiCloseHandle(h_); h_ = 0; } }
    MSIHANDLE get() const { return h_; }
    MSIHANDLE* put() { reset(); return &h_; }
    explicit operator bool() const { return h_ != 0; }

private:
    MSIHANDLE h_ = 0;
};

/// Text of the last Windows Installer error record (MsiGetLastErrorRecord), if any.
std::string lastMsiError();

/// Throws FatalError when rc != ERROR_SUCCESS.
void check(UINT rc, const std::string& what);

/// Reads a string field from a record.
std::string recordString(MSIHANDLE rec, unsigned field);

} // namespace kompou::msi
