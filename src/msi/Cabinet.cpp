#include "msi/Cabinet.h"

#include "core/Diagnostics.h"
#include "core/Text.h"

#include <windows.h>
#include <fcntl.h>
#include <fci.h>
#include <fdi.h>
#include <io.h>

#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>

#pragma comment(lib, "cabinet.lib")

namespace fs = std::filesystem;

namespace kompou::msi {

namespace {

// All char* paths handed to FCI/FDI callbacks are UTF-8; FCI/FDI only copy and
// concatenate them, so converting to UTF-16 here supports non-ASCII paths.

void* FAR DIAMONDAPI memAlloc(ULONG cb) { return std::malloc(cb); }
void FAR DIAMONDAPI memFree(void HUGE* p) { std::free(p); }

INT_PTR openFile(const char* path, int oflag, int* err) {
    DWORD access = GENERIC_READ, disp = OPEN_EXISTING;
    if (oflag & _O_RDWR) access = GENERIC_READ | GENERIC_WRITE;
    else if (oflag & _O_WRONLY) access = GENERIC_WRITE;
    if (oflag & _O_CREAT) disp = (oflag & _O_EXCL) ? CREATE_NEW : ((oflag & _O_TRUNC) ? CREATE_ALWAYS : OPEN_ALWAYS);
    else if (oflag & _O_TRUNC) disp = TRUNCATE_EXISTING;
    HANDLE h = CreateFileW(widen(path).c_str(), access, FILE_SHARE_READ, nullptr, disp, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        if (err) *err = int(GetLastError());
        return -1;
    }
    return INT_PTR(h);
}

UINT readFile(INT_PTR hf, void* mem, UINT cb, int* err) {
    DWORD n = 0;
    if (!ReadFile(HANDLE(hf), mem, cb, &n, nullptr)) {
        if (err) *err = int(GetLastError());
        return UINT(-1);
    }
    return n;
}

UINT writeFile(INT_PTR hf, void* mem, UINT cb, int* err) {
    DWORD n = 0;
    if (!WriteFile(HANDLE(hf), mem, cb, &n, nullptr)) {
        if (err) *err = int(GetLastError());
        return UINT(-1);
    }
    return n;
}

int closeFile(INT_PTR hf, int* err) {
    if (!CloseHandle(HANDLE(hf))) {
        if (err) *err = int(GetLastError());
        return -1;
    }
    return 0;
}

long seekFile(INT_PTR hf, long dist, int seektype, int* err) {
    DWORD method = seektype == SEEK_SET ? FILE_BEGIN : seektype == SEEK_CUR ? FILE_CURRENT : FILE_END;
    DWORD r = SetFilePointer(HANDLE(hf), dist, nullptr, method);
    if (r == INVALID_SET_FILE_POINTER) {
        if (err) *err = int(GetLastError());
        return -1;
    }
    return long(r);
}

// ---- FCI callbacks ----
FNFCIFILEPLACED(fciFilePlaced) { return 0; }
FNFCIOPEN(fciOpen) { return openFile(pszFile, oflag, err); }
FNFCIREAD(fciRead) { return readFile(hf, memory, cb, err); }
FNFCIWRITE(fciWrite) { return writeFile(hf, memory, cb, err); }
FNFCICLOSE(fciClose) { return closeFile(hf, err); }
FNFCISEEK(fciSeek) { return seekFile(hf, dist, seektype, err); }
FNFCIDELETE(fciDelete) {
    if (!DeleteFileW(widen(pszFile).c_str())) {
        if (err) *err = int(GetLastError());
        return -1;
    }
    return 0;
}
FNFCIGETTEMPFILE(fciGetTempFile) {
    // Unique per process and call: cabinets are built on several threads at once, and FCI
    // creates the file itself (so GetTempFileName's create-then-delete would race).
    static std::atomic<unsigned> counter{0};
    wchar_t dir[MAX_PATH];
    GetTempPathW(MAX_PATH, dir);
    auto name = std::wstring(dir) + L"kompou-fci-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                std::to_wstring(++counter) + L".tmp";
    auto utf8 = narrow(name);
    if (int(utf8.size()) >= cbTempName) return FALSE;
    std::memcpy(pszTempName, utf8.c_str(), utf8.size() + 1);
    return TRUE;
}
FNFCIGETNEXTCABINET(fciGetNextCabinet) { return FALSE; }  // single cabinet only
FNFCISTATUS(fciStatus) { return 0; }
FNFCIGETOPENINFO(fciGetOpenInfo) {
    INT_PTR h = openFile(pszName, _O_RDONLY, err);
    if (h == -1) return -1;
    BY_HANDLE_FILE_INFORMATION info{};
    FILETIME local{};
    if (GetFileInformationByHandle(HANDLE(h), &info)) {
        FileTimeToLocalFileTime(&info.ftLastWriteTime, &local);
        FileTimeToDosDateTime(&local, pdate, ptime);
        *pattribs = USHORT(info.dwFileAttributes & (_A_RDONLY | _A_HIDDEN | _A_SYSTEM | _A_ARCH));
    }
    return h;
}

const char* fciErrorText(int code) {
    switch (code) {
    case FCIERR_OPEN_SRC: return "could not open a source file";
    case FCIERR_READ_SRC: return "could not read a source file";
    case FCIERR_ALLOC_FAIL: return "out of memory";
    case FCIERR_TEMP_FILE: return "could not create a temporary file";
    case FCIERR_BAD_COMPR_TYPE: return "unknown compression type";
    case FCIERR_CAB_FILE: return "could not create the cabinet file";
    case FCIERR_USER_ABORT: return "aborted";
    case FCIERR_MCI_FAIL: return "compression failed";
    case FCIERR_CAB_FORMAT_LIMIT: return "cabinet format limit exceeded (max 65535 files / 2 GB)";
    default: return "unknown error";
    }
}

// What to do when FCIAddFile fails (KOMPOU4004), by the reason FCI gives.
std::string fciAddFileFix(int code, const std::string& compression) {
    switch (code) {
    case FCIERR_OPEN_SRC:
    case FCIERR_READ_SRC: return "Make sure the file exists and is readable (not locked by another process).";
    case FCIERR_BAD_COMPR_TYPE:
        if (compression == "lzx")
            return "This kompou cannot write LZX: kompou on macOS and Linux writes MSZIP and none only (docs/platforms.md).\n"
                   "Set media.compression to \"mszip\" (the default) or \"none\", or build the package on Windows.";
        return "Set media.compression to \"mszip\" (the default), \"lzx\" or \"none\".";
    case FCIERR_ALLOC_FAIL:
    case FCIERR_TEMP_FILE: return "Check free memory, free disk space and the TEMP directory.";
    case FCIERR_CAB_FILE: return "Check free disk space and that the output directory is writable.";
    case FCIERR_CAB_FORMAT_LIMIT:
        return "A cabinet holds at most 65535 files and 2 GB: spread the files over more cabinets\n"
               "(media.maxCabinetSize, media.maxCabinetFiles).";
    default: return "Check free disk space and the TEMP directory, and that the file is readable.";
    }
}

} // namespace

std::vector<size_t> planCabinets(const std::vector<CabEntry>& entries, uint64_t maxBytes, size_t maxFiles) {
    std::vector<size_t> out;
    if (maxFiles == 0) maxFiles = 1;
    size_t files = 0;
    uint64_t bytes = 0;
    for (auto& e : entries) {
        if (files > 0 && (files == maxFiles || bytes + e.size > maxBytes)) {
            out.push_back(files);
            files = 0;
            bytes = 0;
        }
        ++files;
        bytes += e.size;
    }
    if (files > 0) out.push_back(files);
    return out;
}

std::string cabinetName(const std::string& name, size_t index, size_t count) {
    if (count <= 1) return name;
    auto dot = name.rfind('.');
    std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
    std::string ext = dot == std::string::npos ? "" : name.substr(dot);
    auto num = std::to_string(index);
    if (stem.size() + num.size() > 8) stem.resize(8 > num.size() ? 8 - num.size() : 0);
    return stem + num + ext;
}

void buildCabinet(const std::string& cabPath, const std::vector<CabEntry>& entries, const std::string& compression) {
    if (entries.size() > 65535)
        throw FatalError("KOMPOU4001", "too many files for one cabinet (" + std::to_string(entries.size()) + ")",
                         "A cabinet holds at most 65535 files. Split the product or reduce the file count.");

    auto p = fs::u8path(cabPath);
    std::string dir = p.parent_path().u8string() + "\\";
    std::string name = p.filename().u8string();

    CCAB ccab{};
    ccab.cb = 0x7FFFFFFF;
    ccab.cbFolderThresh = 0x7FFFFFFF;
    ccab.iCab = 1;
    ccab.iDisk = 1;
    ccab.setID = 0x4D53;  // arbitrary
    if (dir.size() >= sizeof ccab.szCabPath || name.size() >= sizeof ccab.szCab)
        throw FatalError("KOMPOU4002", "cabinet path too long: " + cabPath, "Use a shorter output directory.");
    std::strcpy(ccab.szCabPath, dir.c_str());
    std::strcpy(ccab.szCab, name.c_str());

    TCOMP comp = tcompTYPE_MSZIP;
    if (compression == "none") comp = tcompTYPE_NONE;
    else if (compression == "lzx") comp = TCOMPfromLZXWindow(21);

    ERF erf{};
    HFCI hfci = FCICreate(&erf, fciFilePlaced, memAlloc, memFree, fciOpen, fciRead, fciWrite, fciClose, fciSeek,
                          fciDelete, fciGetTempFile, &ccab, nullptr);
    if (!hfci)
        throw FatalError("KOMPOU4003", std::string("FCICreate failed: ") + fciErrorText(erf.erfOper),
                         "Check free disk space and the TEMP directory.");

    for (auto& e : entries) {
        // FCIAddFile takes non-const char*.
        std::string src = e.sourcePath, inCab = e.nameInCab;
        if (!FCIAddFile(hfci, src.data(), inCab.data(), FALSE, fciGetNextCabinet, fciStatus, fciGetOpenInfo, comp)) {
            int oper = erf.erfOper;
            FCIDestroy(hfci);
            throw FatalError("KOMPOU4004",
                             std::string("adding '") + e.sourcePath + "' to the cabinet failed: " + fciErrorText(oper),
                             fciAddFileFix(oper, compression));
        }
    }
    if (!FCIFlushCabinet(hfci, FALSE, fciGetNextCabinet, fciStatus)) {
        int oper = erf.erfOper;
        FCIDestroy(hfci);
        throw FatalError("KOMPOU4005", std::string("writing the cabinet failed: ") + fciErrorText(oper),
                         "Check free disk space and that the output directory is writable.");
    }
    FCIDestroy(hfci);
}

// ---- FDI (extraction) ----
namespace {

struct FdiContext {
    const std::map<std::string, std::string>* files = nullptr;  // name in cabinet -> destination
    size_t extracted = 0;
    ExtractLimit* limit = nullptr;
};
FdiContext* g_fdi = nullptr;  // FDI callbacks have no user pointer for open/read

FNOPEN(fdiOpen) { int err = 0; (void)pmode; return openFile(pszFile, oflag, &err); }
FNREAD(fdiRead) { int err = 0; return readFile(hf, pv, cb, &err); }
FNWRITE(fdiWrite) { int err = 0; return writeFile(hf, pv, cb, &err); }
FNCLOSE(fdiClose) { int err = 0; return closeFile(hf, &err); }
FNSEEK(fdiSeek) { int err = 0; return seekFile(hf, dist, seektype, &err); }
FNFDINOTIFY(fdiNotify) {
    switch (fdint) {
    case fdintCOPY_FILE: {
        if (!g_fdi) return 0;
        auto it = g_fdi->files->find(pfdin->psz1);
        if (it == g_fdi->files->end()) return 0;  // skip
        if (auto* limit = g_fdi->limit) {
            const uint64_t size = uint32_t(pfdin->cb);
            if (size > limit->left) {
                limit->reached = true;
                return -1;  // stop
            }
            limit->left -= size;
        }
        int err = 0;
        return openFile(it->second.c_str(), _O_WRONLY | _O_CREAT | _O_TRUNC, &err);
    }
    case fdintCLOSE_FILE_INFO:
        closeFile(pfdin->hf, nullptr);
        if (g_fdi) ++g_fdi->extracted;
        return TRUE;
    default:
        return 0;
    }
}

} // namespace

size_t extractFromCabinet(const std::string& cabPath, const std::map<std::string, std::string>& files, ExtractLimit* limit) {
    ERF erf{};
    HFDI hfdi = FDICreate(memAlloc, memFree, fdiOpen, fdiRead, fdiWrite, fdiClose, fdiSeek, cpuUNKNOWN, &erf);
    if (!hfdi) return 0;
    FdiContext ctx{&files, 0, limit};
    g_fdi = &ctx;
    auto p = fs::u8path(cabPath);
    std::string dir = p.parent_path().u8string() + "\\";
    std::string name = p.filename().u8string();
    FDICopy(hfdi, name.data(), dir.data(), 0, fdiNotify, nullptr, nullptr);
    g_fdi = nullptr;
    FDIDestroy(hfdi);
    return ctx.extracted;
}

bool extractFromCabinet(const std::string& cabPath, const std::string& nameInCab, const std::string& destPath) {
    return extractFromCabinet(cabPath, std::map<std::string, std::string>{{nameInCab, destPath}}) == 1;
}

} // namespace kompou::msi
