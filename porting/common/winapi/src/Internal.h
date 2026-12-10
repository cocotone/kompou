// Win32 compatibility layer: helpers shared by the implementation files (not part of the API the root sees).
#pragma once

#include <windows.h>

#include <string>
#include <string_view>

namespace winapi {

/// UTF-8 -> wide string (one wchar_t per code point). Invalid sequences become U+FFFD.
std::wstring toWide(std::string_view utf8);
/// Wide string -> UTF-8. A high and a low surrogate in a row are combined (callers may hand UTF-16 code units, e.g.
/// RTF \uN escapes); lone surrogates and values above U+10FFFF become U+FFFD.
std::string toUtf8(std::wstring_view wide);
/// A NUL-terminated wide path -> UTF-8 for the POSIX calls.
std::string pathToUtf8(LPCWSTR path);

/// Sets the last error from errno (the Win32 code closest to it).
void setLastErrorFromErrno(int err);

/// Copies `value` into a wide buffer with the usual Win32 contract: when it fits (with its NUL), returns its length
/// without the NUL; otherwise returns the size needed including the NUL and leaves the buffer as it was.
DWORD copyOut(std::wstring_view value, LPWSTR buffer, DWORD size);

/// Writes "kompou: <text>" to stderr, the first time only (Notes.cpp): what the layer answers differently from
/// Windows, where the root has no way to say it.
void noteOnce(const std::string& text);

/// Reports a function that cannot answer in this build (a table that is not there): sets
/// ERROR_CALL_NOT_IMPLEMENTED and notes once what is missing.
void unimplemented(const char* function, const char* phase);

} // namespace winapi

// Code page conversion for every code page but UTF-8: implemented by the backend (rust: encoding_rs, gnome: GLib's
// iconv), the converter alone; Text.cpp adds the corrections to match Windows.
// Same contracts as MultiByteToWideChar / WideCharToMultiByte; codePage is never CP_UTF8 here.
extern "C" {
int winapi_backend_multibyte_to_wide(UINT codePage, DWORD flags, LPCCH multiByte, int multiByteLength, LPWSTR wide,
                                     int wideLength);
int winapi_backend_wide_to_multibyte(UINT codePage, DWORD flags, LPCWCH wide, int wideLength, LPSTR multiByte,
                                     int multiByteLength, LPCCH defaultChar, LPBOOL usedDefaultChar);
}
