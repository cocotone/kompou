// Win32 compatibility layer: the kernel32 functions that map directly to POSIX (errors, time, environment, files,
// console).
#include "Internal.h"

#include <objbase.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>
#include <ctime>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace {

thread_local DWORD t_lastError = ERROR_SUCCESS;

// FILETIME: 100 ns intervals since 1601-01-01 UTC.
constexpr int64_t kUnixEpochIn100ns = 116444736000000000LL;

int64_t fileTimeValue(const FILETIME* ft) {
    return int64_t((uint64_t(ft->dwHighDateTime) << 32) | ft->dwLowDateTime);
}

void setFileTime(int64_t v, FILETIME* ft) {
    ft->dwLowDateTime = DWORD(uint64_t(v) & 0xFFFFFFFFu);
    ft->dwHighDateTime = DWORD(uint64_t(v) >> 32);
}

void toFileTime(const timespec& ts, FILETIME* ft) {
    setFileTime(kUnixEpochIn100ns + int64_t(ts.tv_sec) * 10000000 + ts.tv_nsec / 100, ft);
}

/// Days since 1970-01-01 -> civil date (proleptic Gregorian; H. Hinnant's days_from_civil inverse).
void civilFromDays(int64_t z, int& y, unsigned& m, unsigned& d) {
    z += 719468;
    const int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = unsigned(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const int64_t yy = int64_t(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y = int(yy + (m <= 2));
}

/// Splits a FILETIME value (UTC or already local) into its calendar fields.
bool splitFileTime(int64_t v, SYSTEMTIME& st) {
    if (v < 0) return false;
    int64_t sinceUnix = v - kUnixEpochIn100ns;
    int64_t secs = sinceUnix >= 0 ? sinceUnix / 10000000 : -((-sinceUnix + 9999999) / 10000000);
    int64_t rem100ns = sinceUnix - secs * 10000000;
    int64_t days = secs >= 0 ? secs / 86400 : -((-secs + 86399) / 86400);
    int64_t sod = secs - days * 86400;
    int y = 0;
    unsigned m = 0, d = 0;
    civilFromDays(days, y, m, d);
    if (y < 1601 || y > 30827) return false;
    st.wYear = WORD(y);
    st.wMonth = WORD(m);
    st.wDay = WORD(d);
    st.wDayOfWeek = WORD(((days % 7) + 11) % 7);  // 1970-01-01 was a Thursday (4)
    st.wHour = WORD(sod / 3600);
    st.wMinute = WORD((sod / 60) % 60);
    st.wSecond = WORD(sod % 60);
    st.wMilliseconds = WORD(rem100ns / 10000);
    return true;
}

int fdOf(HANDLE h) { return int(reinterpret_cast<intptr_t>(h)) - 1; }
HANDLE handleOf(int fd) { return reinterpret_cast<HANDLE>(intptr_t(fd) + 1); }
bool isFileHandle(HANDLE h) { return h && h != INVALID_HANDLE_VALUE && fdOf(h) >= 0; }

} // namespace

namespace winapi {

void setLastErrorFromErrno(int err) {
    DWORD code = ERROR_GEN_FAILURE;
    switch (err) {
    case 0: code = ERROR_SUCCESS; break;
    case ENOENT: code = ERROR_FILE_NOT_FOUND; break;
    case ENOTDIR: code = ERROR_PATH_NOT_FOUND; break;
    case EACCES:
    case EPERM:
    case EISDIR:
    case EROFS: code = ERROR_ACCESS_DENIED; break;
    case EEXIST: code = ERROR_FILE_EXISTS; break;
    case EBADF: code = ERROR_INVALID_HANDLE; break;
    case ENOMEM: code = ERROR_NOT_ENOUGH_MEMORY; break;
    case ENOSPC: code = ERROR_DISK_FULL; break;
    case EINVAL: code = ERROR_INVALID_PARAMETER; break;
    default: break;
    }
    SetLastError(code);
}

DWORD copyOut(std::wstring_view value, LPWSTR buffer, DWORD size) {
    if (!buffer || value.size() + 1 > size) return DWORD(value.size() + 1);
    value.copy(buffer, value.size());
    buffer[value.size()] = L'\0';
    return DWORD(value.size());
}

} // namespace winapi

extern "C" {

// --- errors, process, time -----------------------------------------------------------------------------------------

DWORD WINAPI GetLastError(void) { return t_lastError; }
void WINAPI SetLastError(DWORD error) { t_lastError = error; }

DWORD WINAPI GetCurrentProcessId(void) { return DWORD(getpid()); }

// The pseudo-handle Windows returns ((HANDLE)-1). Functions of this layer that take a process handle accept only it.
HANDLE WINAPI GetCurrentProcess(void) { return INVALID_HANDLE_VALUE; }

ULONGLONG WINAPI GetTickCount64(void) {
    timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ULONGLONG(ts.tv_sec) * 1000 + ULONGLONG(ts.tv_nsec) / 1000000;
}

void WINAPI GetSystemTimeAsFileTime(LPFILETIME time) {
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    toFileTime(ts, time);
}

BOOL WINAPI FileTimeToSystemTime(const FILETIME* fileTime, LPSYSTEMTIME systemTime) {
    if (!fileTime || !systemTime || !splitFileTime(fileTimeValue(fileTime), *systemTime)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

// Like Windows, applies the current offset from UTC (including daylight saving time now), not the offset in effect
// at the given time.
BOOL WINAPI FileTimeToLocalFileTime(const FILETIME* fileTime, LPFILETIME localFileTime) {
    if (!fileTime || !localFileTime) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    time_t now = ::time(nullptr);
    tm local{};
    localtime_r(&now, &local);
    setFileTime(fileTimeValue(fileTime) + int64_t(local.tm_gmtoff) * 10000000, localFileTime);
    return TRUE;
}

BOOL WINAPI FileTimeToDosDateTime(const FILETIME* fileTime, WORD* fatDate, WORD* fatTime) {
    SYSTEMTIME st{};
    if (!fileTime || !fatDate || !fatTime || !splitFileTime(fileTimeValue(fileTime), st) || st.wYear < 1980 ||
        st.wYear > 2107) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    *fatDate = WORD(((st.wYear - 1980) << 9) | (st.wMonth << 5) | st.wDay);
    *fatTime = WORD((st.wHour << 11) | (st.wMinute << 5) | (st.wSecond / 2));
    return TRUE;
}

int WINAPI MulDiv(int number, int numerator, int denominator) {
    if (denominator == 0) return -1;
    // Rounds half away from zero, as Windows does.
    int64_t p = int64_t(number) * numerator;
    int64_t d = denominator;
    bool negative = (p < 0) != (d < 0);
    uint64_t ap = p < 0 ? uint64_t(-p) : uint64_t(p), ad = d < 0 ? uint64_t(-d) : uint64_t(d);
    int64_t q = int64_t((ap + ad / 2) / ad);
    if (negative) q = -q;
    if (q > INT32_MAX || q < INT32_MIN) return -1;
    return int(q);
}

// --- environment, folders, console ---------------------------------------------------------------------------------

DWORD WINAPI GetEnvironmentVariableW(LPCWSTR name, LPWSTR buffer, DWORD size) {
    if (!name) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    const char* value = std::getenv(winapi::pathToUtf8(name).c_str());
    if (!value) {
        SetLastError(ERROR_ENVVAR_NOT_FOUND);
        return 0;
    }
    return winapi::copyOut(winapi::toWide(value), buffer, size);
}

// $TMPDIR (or /tmp) with a trailing '/', as GetTempPathW ends with '\'.
DWORD WINAPI GetTempPathW(DWORD size, LPWSTR buffer) {
    const char* dir = std::getenv("TMPDIR");
    std::string path = dir && *dir ? dir : "/tmp";
    if (path.back() != '/') path += '/';
    return winapi::copyOut(winapi::toWide(path), buffer, size);
}

// The console of macOS / Linux takes UTF-8 already.
BOOL WINAPI SetConsoleOutputCP(UINT codePage) {
    if (codePage != CP_UTF8) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    return TRUE;
}

// Memory that this layer hands out with LocalAlloc semantics comes from malloc.
HLOCAL WINAPI LocalFree(HLOCAL mem) {
    std::free(mem);
    return nullptr;
}

// --- files: a HANDLE is a file descriptor + 1 (so that 0 and INVALID_HANDLE_VALUE are never valid) ----------------

HANDLE WINAPI CreateFileW(LPCWSTR fileName, DWORD desiredAccess, DWORD shareMode, LPSECURITY_ATTRIBUTES security,
                          DWORD creationDisposition, DWORD flagsAndAttributes, HANDLE templateFile) {
    (void)shareMode;  // POSIX has no share modes
    const DWORD rw = GENERIC_READ | GENERIC_WRITE;
    if (!fileName || security || templateFile || (desiredAccess & ~rw) || desiredAccess == 0 ||
        (flagsAndAttributes != 0 && flagsAndAttributes != FILE_ATTRIBUTE_NORMAL)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_HANDLE_VALUE;
    }
    int flags = O_CLOEXEC;
    if ((desiredAccess & rw) == rw) flags |= O_RDWR;
    else if (desiredAccess & GENERIC_WRITE) flags |= O_WRONLY;
    else flags |= O_RDONLY;
    auto path = winapi::pathToUtf8(fileName);
    int fd = -1;
    DWORD error = ERROR_SUCCESS;
    switch (creationDisposition) {
    case CREATE_NEW: fd = ::open(path.c_str(), flags | O_CREAT | O_EXCL, 0666); break;
    case CREATE_ALWAYS:
    case OPEN_ALWAYS:
        // Windows reports ERROR_ALREADY_EXISTS (with success) when the file was there.
        fd = ::open(path.c_str(), flags | O_CREAT | O_EXCL, 0666);
        if (fd < 0 && errno == EEXIST) {
            fd = ::open(path.c_str(), flags | (creationDisposition == CREATE_ALWAYS ? O_TRUNC : 0));
            if (fd >= 0) error = ERROR_ALREADY_EXISTS;
        }
        break;
    case OPEN_EXISTING: fd = ::open(path.c_str(), flags); break;
    case TRUNCATE_EXISTING:
        if (!(desiredAccess & GENERIC_WRITE)) {
            SetLastError(ERROR_INVALID_PARAMETER);
            return INVALID_HANDLE_VALUE;
        }
        fd = ::open(path.c_str(), flags | O_TRUNC);
        break;
    default: SetLastError(ERROR_INVALID_PARAMETER); return INVALID_HANDLE_VALUE;
    }
    if (fd < 0) {
        winapi::setLastErrorFromErrno(errno);
        return INVALID_HANDLE_VALUE;
    }
    struct stat st{};
    if (::fstat(fd, &st) == 0 && S_ISDIR(st.st_mode)) {  // CreateFileW opens directories only with a flag
        ::close(fd);
        SetLastError(ERROR_ACCESS_DENIED);
        return INVALID_HANDLE_VALUE;
    }
    SetLastError(error);
    return handleOf(fd);
}

BOOL WINAPI ReadFile(HANDLE file, LPVOID buffer, DWORD toRead, LPDWORD read, LPOVERLAPPED overlapped) {
    if (read) *read = 0;
    if (!isFileHandle(file) || overlapped || !read || (toRead && !buffer)) {
        SetLastError(isFileHandle(file) ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE);
        return FALSE;
    }
    auto* p = static_cast<char*>(buffer);
    DWORD done = 0;
    while (done < toRead) {  // a file read stops short only at the end of the file
        ssize_t n = ::read(fdOf(file), p + done, toRead - done);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            winapi::setLastErrorFromErrno(errno);
            *read = done;
            return FALSE;
        }
        if (n == 0) break;
        done += DWORD(n);
    }
    *read = done;
    return TRUE;
}

BOOL WINAPI WriteFile(HANDLE file, LPCVOID buffer, DWORD toWrite, LPDWORD written, LPOVERLAPPED overlapped) {
    if (written) *written = 0;
    if (!isFileHandle(file) || overlapped || !written || (toWrite && !buffer)) {
        SetLastError(isFileHandle(file) ? ERROR_INVALID_PARAMETER : ERROR_INVALID_HANDLE);
        return FALSE;
    }
    auto* p = static_cast<const char*>(buffer);
    DWORD done = 0;
    while (done < toWrite) {
        ssize_t n = ::write(fdOf(file), p + done, toWrite - done);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            winapi::setLastErrorFromErrno(errno);
            *written = done;
            return FALSE;
        }
        done += DWORD(n);
    }
    *written = done;
    return TRUE;
}

DWORD WINAPI SetFilePointer(HANDLE file, LONG distance, PLONG distanceHigh, DWORD moveMethod) {
    if (!isFileHandle(file)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return INVALID_SET_FILE_POINTER;
    }
    int whence = moveMethod == FILE_BEGIN ? SEEK_SET : moveMethod == FILE_CURRENT ? SEEK_CUR : moveMethod == FILE_END ? SEEK_END : -1;
    if (whence < 0) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    int64_t move = distanceHigh ? int64_t((uint64_t(uint32_t(*distanceHigh)) << 32) | uint32_t(distance)) : int64_t(distance);
    off_t pos = ::lseek(fdOf(file), off_t(move), whence);
    if (pos < 0) {
        SetLastError(errno == EINVAL ? ERROR_NEGATIVE_SEEK : ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    if (!distanceHigh && pos > 0xFFFFFFFELL) {  // the position does not fit in the 32-bit result
        SetLastError(ERROR_INVALID_PARAMETER);
        return INVALID_SET_FILE_POINTER;
    }
    if (distanceHigh) *distanceHigh = LONG(uint64_t(pos) >> 32);
    SetLastError(ERROR_SUCCESS);  // callers tell a real 0xFFFFFFFF position from an error by the last error
    return DWORD(uint64_t(pos) & 0xFFFFFFFFu);
}

BOOL WINAPI GetFileInformationByHandle(HANDLE file, LPBY_HANDLE_FILE_INFORMATION info) {
    struct stat st{};
    if (!isFileHandle(file) || !info) {
        SetLastError(info ? ERROR_INVALID_HANDLE : ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    if (::fstat(fdOf(file), &st) != 0) {
        winapi::setLastErrorFromErrno(errno);
        return FALSE;
    }
    *info = {};
    // Windows marks files it writes with the archive attribute; read-only is the owner's missing write permission.
    if (S_ISDIR(st.st_mode)) info->dwFileAttributes = FILE_ATTRIBUTE_DIRECTORY;
    else info->dwFileAttributes = FILE_ATTRIBUTE_ARCHIVE;
    if (!(st.st_mode & S_IWUSR)) info->dwFileAttributes |= FILE_ATTRIBUTE_READONLY;
#if defined(__APPLE__)
    toFileTime(st.st_birthtimespec, &info->ftCreationTime);
    toFileTime(st.st_atimespec, &info->ftLastAccessTime);
    toFileTime(st.st_mtimespec, &info->ftLastWriteTime);
#else
    toFileTime(st.st_ctim, &info->ftCreationTime);  // no creation time in struct stat: the status change time
    toFileTime(st.st_atim, &info->ftLastAccessTime);
    toFileTime(st.st_mtim, &info->ftLastWriteTime);
#endif
    info->dwVolumeSerialNumber = DWORD(st.st_dev);
    info->nFileSizeHigh = DWORD(uint64_t(st.st_size) >> 32);
    info->nFileSizeLow = DWORD(uint64_t(st.st_size) & 0xFFFFFFFFu);
    info->nNumberOfLinks = DWORD(st.st_nlink);
    info->nFileIndexHigh = DWORD(uint64_t(st.st_ino) >> 32);
    info->nFileIndexLow = DWORD(uint64_t(st.st_ino) & 0xFFFFFFFFu);
    return TRUE;
}

BOOL WINAPI CloseHandle(HANDLE object) {
    if (object == GetCurrentProcess()) return TRUE;  // closing the pseudo-handle does nothing
    if (!isFileHandle(object)) {
        SetLastError(ERROR_INVALID_HANDLE);
        return FALSE;
    }
    if (::close(fdOf(object)) != 0 && errno != EINTR) {
        winapi::setLastErrorFromErrno(errno);
        return FALSE;
    }
    return TRUE;
}

BOOL WINAPI DeleteFileW(LPCWSTR fileName) {
    if (!fileName) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    auto path = winapi::pathToUtf8(fileName);
    struct stat st{};
    if (::lstat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    if (::unlink(path.c_str()) != 0) {
        winapi::setLastErrorFromErrno(errno);
        return FALSE;
    }
    return TRUE;
}

// --- COM: this layer has no apartments; initialization always succeeds -------------------------------------------

HRESULT WINAPI CoInitializeEx(LPVOID reserved, DWORD coInit) {
    if (reserved || (coInit != COINIT_APARTMENTTHREADED && coInit != COINIT_MULTITHREADED)) return E_INVALIDARG;
    return S_OK;
}

void WINAPI CoUninitialize(void) {}

void WINAPI CoTaskMemFree(LPVOID mem) { std::free(mem); }

} // extern "C"
