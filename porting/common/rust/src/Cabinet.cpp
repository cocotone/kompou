// The rust backend: <fci.h> / <fdi.h> of the Win32 compatibility layer over kompou-native (the cab crate), as
// msi/Cabinet.cpp uses them.
//
// FCI collects the files of FCIAddFile (their date, time and attributes from the caller's pfnfcigoi, as cabinet.dll
// gets them) and writes the cabinet at FCIFlushCabinet. What differs from cabinet.dll, within what the root uses:
// - The cab crate writes the cabinet file itself: the caller's pfnopen / pfnwrite / temporary files are not used, and
//   pfnfcis (status) is not called. Only one cabinet (fGetNextCab = FALSE; the root splits media itself).
// - Compression: none and MSZIP. LZX (and Quantum) fail with FCIERR_BAD_COMPR_TYPE.
// - No reserved space (cbReserveCF* must be 0), no folder threshold below the whole cabinet.
// FDI reads with the cab crate and hands the files to the caller through its notification callback and pfnwrite, as
// cabinet.dll does. Quantum folders cannot be read (FDIERROR_BAD_COMPR_TYPE).
//
// Paths are UTF-8. The root passes the folder (pszCabPath / szCabPath) with a trailing '\' (fdi.h): a trailing '\' or
// '/' is the separator here.
#include "Internal.h"
#include "kompou_native.h"

#include <fci.h>
#include <fdi.h>
#include <io.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace {

constexpr USHORT A_EXEC = 0x40;

std::string joinPath(const char* folder, const char* name) {
    std::string dir = folder ? folder : "";
    if (!dir.empty() && (dir.back() == '\\' || dir.back() == '/')) dir.back() = '/';
    else if (!dir.empty()) dir += '/';
    return dir + (name ? name : "");
}

void setError(PERF erf, int oper) {
    if (!erf) return;
    erf->erfOper = oper;
    erf->erfType = 0;
    erf->fError = TRUE;
}

/// The wrapper's message for a cabinet that failed: FCI / FDI report only a code, so it goes to stderr.
void report(const char* what) { std::fprintf(stderr, "kompou: %s: %s\n", what, kompoun_last_error()); }

struct FciFile {
    std::string source;
    std::string name;
    int32_t compression;
    USHORT date, time, attributes;
};

struct Fci {
    PERF erf;
    PFNFCIFILEPLACED placed;
    PFNFCICLOSE close;
    CCAB ccab;
    void* pv;
    std::vector<FciFile> files;
};

struct Fdi {
    PFNWRITE write;
    PFNCLOSE close;
    PERF erf;
};

struct Sink {
    Fdi* fdi;
    INT_PTR hf;
};

int32_t writeToCaller(void* context, const uint8_t* data, size_t length) {
    auto* s = static_cast<Sink*>(context);
    while (length > 0) {
        UINT chunk = UINT(std::min<size_t>(length, 1u << 30));
        UINT n = s->fdi->write(s->hf, const_cast<uint8_t*>(data), chunk);
        if (n != chunk) return 1;
        data += chunk;
        length -= chunk;
    }
    return 0;
}

} // namespace

extern "C" {

// ---- FCI -------------------------------------------------------------------------------------------------------------

HFCI DIAMONDAPI FCICreate(PERF perf, PFNFCIFILEPLACED pfnfcifp, PFNFCIALLOC pfna, PFNFCIFREE pfnf, PFNFCIOPEN pfnopen,
                          PFNFCIREAD pfnread, PFNFCIWRITE pfnwrite, PFNFCICLOSE pfnclose, PFNFCISEEK pfnseek,
                          PFNFCIDELETE pfndelete, PFNFCIGETTEMPFILE pfnfcigtf, PCCAB pccab, void FAR* pv) {
    if (!perf) return nullptr;
    *perf = ERF{};
    if (!pfnfcifp || !pfna || !pfnf || !pfnopen || !pfnread || !pfnwrite || !pfnclose || !pfnseek || !pfndelete ||
        !pfnfcigtf || !pccab) {
        setError(perf, FCIERR_ALLOC_FAIL);
        return nullptr;
    }
    if (pccab->cbReserveCFHeader || pccab->cbReserveCFFolder || pccab->cbReserveCFData) {
        std::fprintf(stderr, "kompou: FCICreate: reserved space in cabinets is not supported on " KOMPOU_PORTING_OS "\n");
        setError(perf, FCIERR_CAB_FORMAT_LIMIT);
        return nullptr;
    }
    return new Fci{perf, pfnfcifp, pfnclose, *pccab, pv, {}};
}

BOOL DIAMONDAPI FCIAddFile(HFCI hfci, LPSTR pszSourceFile, LPSTR pszFileName, BOOL fExecute,
                           PFNFCIGETNEXTCABINET, PFNFCISTATUS, PFNFCIGETOPENINFO pfnfcigoi, TCOMP typeCompress) {
    auto* f = static_cast<Fci*>(hfci);
    if (!f) return FALSE;
    if (!pszSourceFile || !pszFileName || !pfnfcigoi) {
        setError(f->erf, FCIERR_OPEN_SRC);
        return FALSE;
    }
    int32_t compression;
    switch (typeCompress & tcompMASK_TYPE) {
    case tcompTYPE_NONE: compression = KOMPOUN_CAB_NONE; break;
    case tcompTYPE_MSZIP: compression = KOMPOUN_CAB_MSZIP; break;
    default: {
        static std::once_flag once;
        std::call_once(once, [] {
            std::fprintf(stderr, "kompou: LZX compression cannot be written on " KOMPOU_PORTING_OS
                                 " (rust backend, cab crate); use \"mszip\" or \"none\"\n");
        });
        setError(f->erf, FCIERR_BAD_COMPR_TYPE);
        return FALSE;
    }
    }
    FciFile file{pszSourceFile, pszFileName, compression, 0, 0, 0};
    int err = 0;
    INT_PTR hf = pfnfcigoi(pszSourceFile, &file.date, &file.time, &file.attributes, &err, f->pv);
    if (hf == -1) {
        setError(f->erf, FCIERR_OPEN_SRC);
        return FALSE;
    }
    f->close(hf, &err, f->pv);
    if (fExecute) file.attributes |= A_EXEC;
    std::error_code ec;
    auto size = std::filesystem::file_size(std::filesystem::u8path(file.source), ec);
    if (ec) {
        setError(f->erf, FCIERR_OPEN_SRC);
        return FALSE;
    }
    f->files.push_back(std::move(file));
    if (f->placed(&f->ccab, pszFileName, long(size), FALSE, f->pv) == -1) {
        setError(f->erf, FCIERR_USER_ABORT);
        return FALSE;
    }
    return TRUE;
}

BOOL DIAMONDAPI FCIFlushCabinet(HFCI hfci, BOOL fGetNextCab, PFNFCIGETNEXTCABINET, PFNFCISTATUS) {
    auto* f = static_cast<Fci*>(hfci);
    if (!f) return FALSE;
    if (fGetNextCab) {
        std::fprintf(stderr, "kompou: FCIFlushCabinet: cabinet sets are not supported on " KOMPOU_PORTING_OS "\n");
        setError(f->erf, FCIERR_CAB_FORMAT_LIMIT);
        return FALSE;
    }
    std::vector<kompoun_cab_file> files;
    for (auto& x : f->files)
        files.push_back({x.source.c_str(), x.name.c_str(), x.compression, x.date, x.time, x.attributes});
    std::string path = joinPath(f->ccab.szCabPath, f->ccab.szCab);
    int32_t st = kompoun_cab_create(path.c_str(), files.data(), files.size());
    f->files.clear();
    if (st != KOMPOUN_OK) {
        report("writing the cabinet failed");
        setError(f->erf, st == KOMPOUN_UNSUPPORTED ? FCIERR_BAD_COMPR_TYPE
                         : st == KOMPOUN_NOT_FOUND ? FCIERR_OPEN_SRC
                                                  : FCIERR_CAB_FILE);
        return FALSE;
    }
    return TRUE;
}

BOOL DIAMONDAPI FCIDestroy(HFCI hfci) {
    auto* f = static_cast<Fci*>(hfci);
    if (!f) return FALSE;
    delete f;
    return TRUE;
}

// ---- FDI -------------------------------------------------------------------------------------------------------------

HFDI FAR DIAMONDAPI FDICreate(PFNALLOC pfnalloc, PFNFREE pfnfree, PFNOPEN pfnopen, PFNREAD pfnread, PFNWRITE pfnwrite,
                              PFNCLOSE pfnclose, PFNSEEK pfnseek, int, PERF perf) {
    if (!perf) return nullptr;
    *perf = ERF{};
    if (!pfnalloc || !pfnfree || !pfnopen || !pfnread || !pfnwrite || !pfnclose || !pfnseek) {
        setError(perf, FDIERROR_ALLOC_FAIL);
        return nullptr;
    }
    return new Fdi{pfnwrite, pfnclose, perf};
}

BOOL FAR DIAMONDAPI FDICopy(HFDI hfdi, char FAR* pszCabinet, char FAR* pszCabPath, int, PFNFDINOTIFY pfnfdin,
                            PFNFDIDECRYPT, void FAR* pvUser) {
    auto* d = static_cast<Fdi*>(hfdi);
    if (!d) return FALSE;
    if (!pszCabinet || !pfnfdin) {
        setError(d->erf, FDIERROR_CABINET_NOT_FOUND);
        return FALSE;
    }
    std::string path = joinPath(pszCabPath, pszCabinet);
    kompoun_cab* cab = nullptr;
    int32_t st = kompoun_cab_open(path.c_str(), &cab);
    if (st != KOMPOUN_OK) {
        setError(d->erf, st == KOMPOUN_NOT_FOUND ? FDIERROR_CABINET_NOT_FOUND : FDIERROR_NOT_A_CABINET);
        return FALSE;
    }
    struct Closer {
        kompoun_cab* c;
        ~Closer() { kompoun_cab_close(c); }
    } closer{cab};

    char empty[1] = {};
    std::string folder = pszCabPath ? pszCabPath : "";
    FDINOTIFICATION info{};
    info.psz1 = empty;  // next cabinet: none
    info.psz2 = empty;  // next disk
    info.psz3 = folder.data();
    info.pv = pvUser;
    if (pfnfdin(fdintCABINET_INFO, &info) == -1) {
        setError(d->erf, FDIERROR_USER_ABORT);
        return FALSE;
    }
    for (size_t i = 0; i < kompoun_cab_count(cab); ++i) {
        kompoun_cab_info e{};
        kompoun_cab_entry(cab, i, &e);
        std::string name = e.name;
        FDINOTIFICATION n{};
        n.cb = long(e.size);
        n.psz1 = name.data();
        n.pv = pvUser;
        n.date = e.dos_date;
        n.time = e.dos_time;
        n.attribs = e.attributes;
        n.iFolder = e.folder;
        INT_PTR hf = pfnfdin(fdintCOPY_FILE, &n);
        if (hf == -1) {
            setError(d->erf, FDIERROR_USER_ABORT);
            return FALSE;
        }
        if (hf == 0) continue;  // skipped by the caller
        Sink sink{d, hf};
        st = kompoun_cab_read(cab, i, writeToCaller, &sink);
        if (st != KOMPOUN_OK) {
            report("reading the cabinet failed");
            d->close(hf);
            setError(d->erf, st == KOMPOUN_UNSUPPORTED ? FDIERROR_BAD_COMPR_TYPE
                             : st == KOMPOUN_IO        ? FDIERROR_TARGET_FILE
                                                      : FDIERROR_CORRUPT_CABINET);
            return FALSE;
        }
        FDINOTIFICATION c{};
        c.hf = hf;
        c.psz1 = name.data();
        c.pv = pvUser;
        c.date = e.dos_date;
        c.time = e.dos_time;
        c.attribs = e.attributes;
        c.cb = (e.attributes & A_EXEC) ? 1 : 0;  // "run after extraction"
        if (pfnfdin(fdintCLOSE_FILE_INFO, &c) != TRUE) {
            setError(d->erf, FDIERROR_USER_ABORT);
            return FALSE;
        }
    }
    return TRUE;
}

BOOL FAR DIAMONDAPI FDIDestroy(HFDI hfdi) {
    auto* d = static_cast<Fdi*>(hfdi);
    if (!d) return FALSE;
    delete d;
    return TRUE;
}

} // extern "C"
