// The gnome backend: <fci.h> / <fdi.h> of the Win32 compatibility layer over libgcab, as msi/Cabinet.cpp uses them.
// The same contract as the rust backend's (porting/common/rust/src/Cabinet.cpp):
//
// FCI collects the files of FCIAddFile (their date, time and attributes from the caller's pfnfcigoi, as cabinet.dll
// gets them) and writes the cabinet at FCIFlushCabinet, in the order the files were added, in one folder. What differs
// from cabinet.dll, within what the root uses:
// - libgcab writes the cabinet file itself: the caller's pfnopen / pfnwrite / temporary files are not used, and
//   pfnfcis (status) is not called. Only one cabinet (fGetNextCab = FALSE; the root splits media itself).
// - Compression: none and MSZIP. LZX (and Quantum) fail with FCIERR_BAD_COMPR_TYPE (libgcab only reads LZX).
// - No reserved space (cbReserveCF* must be 0). One compression per cabinet (libgcab writes one folder; the root uses
//   one compression per cabinet): a file with another compression fails with FCIERR_BAD_COMPR_TYPE.
// FDI reads with libgcab and hands the files to the caller through its notification callback and pfnwrite, as
// cabinet.dll does: each file the caller takes is decompressed into memory and handed over before the next one, so
// one file is open at a time. Quantum folders cannot be read (FDIERROR_BAD_COMPR_TYPE).
//
// Paths are UTF-8. The root passes the folder (pszCabPath / szCabPath) with a trailing '\' (fdi.h): a trailing '\' or
// '/' is the separator here.
#include "Internal.h"

#include <fci.h>
#include <fdi.h>
#include <io.h>

#include <libgcab.h>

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

/// libgcab's message for a cabinet that failed: FCI / FDI report only a code, so it goes to stderr.
void report(const char* what, GError* error) {
    std::fprintf(stderr, "kompou: %s: %s\n", what, error ? error->message : "unknown error");
}

template <class T>
struct Ref {  // a GObject reference
    T* p = nullptr;
    Ref() = default;
    explicit Ref(T* x) : p(x) {}
    Ref(const Ref&) = delete;
    Ref& operator=(const Ref&) = delete;
    ~Ref() {
        if (p) g_object_unref(p);
    }
    T* get() const { return p; }
};

struct ErrorHolder {
    GError* e = nullptr;
    ~ErrorHolder() {
        if (e) g_error_free(e);
    }
};

struct FciFile {
    std::string source;
    std::string name;
    int compression;  // GCAB_COMPRESSION_*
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

/// DOS date and time from libgcab's GDateTime (UTC: libgcab keeps the fields as they are in the cabinet).
void dosDateTime(GCabFile* file, USHORT& date, USHORT& time) {
    GDateTime* dt = gcab_file_get_date_time(file);
    if (!dt) {
        date = time = 0;
        return;
    }
    date = USHORT(((g_date_time_get_year(dt) - 1980) << 9) | (g_date_time_get_month(dt) << 5) |
                  g_date_time_get_day_of_month(dt));
    time = USHORT((g_date_time_get_hour(dt) << 11) | (g_date_time_get_minute(dt) << 5) | (g_date_time_get_second(dt) / 2));
    g_date_time_unref(dt);
}

/// The extraction of FDICopy: libgcab calls `accept` before each file of a folder; the file before it is complete then.
struct Extraction {
    Fdi* fdi;
    PFNFDINOTIFY notify;
    void* pv;
    GCabFile* pending = nullptr;  // taken by the caller, its data not handed over yet
    INT_PTR pendingHandle = 0;
    int failure = 0;              // FDIERROR_* once something failed

    /// Hands the pending file's data to the caller and closes it.
    void flush() {
        if (!pending) return;
        GCabFile* file = pending;
        INT_PTR hf = pendingHandle;
        pending = nullptr;
        if (failure) {
            fdi->close(hf);
            return;
        }
        GBytes* bytes = gcab_file_get_bytes(file);
        gsize size = 0;
        const auto* data = static_cast<const uint8_t*>(bytes ? g_bytes_get_data(bytes, &size) : nullptr);
        while (size > 0) {
            UINT chunk = UINT(std::min<gsize>(size, 1u << 30));
            if (fdi->write(hf, const_cast<uint8_t*>(data), chunk) != chunk) {
                fdi->close(hf);
                failure = FDIERROR_TARGET_FILE;
                return;
            }
            data += chunk;
            size -= chunk;
        }
        GBytes* empty = g_bytes_new(nullptr, 0);  // the data is not needed any more
        gcab_file_set_bytes(file, empty);
        g_bytes_unref(empty);
        std::string name = gcab_file_get_name(file);
        FDINOTIFICATION c{};
        c.hf = hf;
        c.psz1 = name.data();
        c.pv = pv;
        dosDateTime(file, c.date, c.time);
        c.attribs = USHORT(gcab_file_get_attributes(file));
        c.cb = (c.attribs & A_EXEC) ? 1 : 0;  // "run after extraction"
        if (notify(fdintCLOSE_FILE_INFO, &c) != TRUE) failure = FDIERROR_USER_ABORT;
    }

    gboolean accept(GCabFile* file) {
        flush();
        if (failure) return FALSE;
        std::string name = gcab_file_get_name(file);
        FDINOTIFICATION n{};
        n.cb = long(gcab_file_get_size(file));
        n.psz1 = name.data();
        n.pv = pv;
        dosDateTime(file, n.date, n.time);
        n.attribs = USHORT(gcab_file_get_attributes(file));
        INT_PTR hf = notify(fdintCOPY_FILE, &n);
        if (hf == -1) {
            failure = FDIERROR_USER_ABORT;
            return FALSE;
        }
        if (hf == 0) return FALSE;  // skipped by the caller
        pending = file;
        pendingHandle = hf;
        return TRUE;
    }

    static gboolean callback(GCabFile* file, gpointer self) { return static_cast<Extraction*>(self)->accept(file); }
};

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
    int compression;
    switch (typeCompress & tcompMASK_TYPE) {
    case tcompTYPE_NONE: compression = GCAB_COMPRESSION_NONE; break;
    case tcompTYPE_MSZIP: compression = GCAB_COMPRESSION_MSZIP; break;
    default: {
        static std::once_flag once;
        std::call_once(once, [] {
            std::fprintf(stderr, "kompou: LZX compression cannot be written on " KOMPOU_PORTING_OS
                                 " (gnome backend, libgcab); use \"mszip\" or \"none\"\n");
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
    std::vector<FciFile> files = std::move(f->files);
    f->files.clear();
    Ref<GCabCabinet> cab(gcab_cabinet_new());
    ErrorHolder error;
    GCabFolder* folder = nullptr;  // owned by `folders`
    std::vector<GCabFolder*> folders;
    struct FolderList {
        std::vector<GCabFolder*>& v;
        ~FolderList() {
            for (auto* x : v) g_object_unref(x);
        }
    } guard{folders};
    for (auto& x : files) {
        if (folder && gcab_folder_get_comptype(folder) != x.compression) {
            std::fprintf(stderr, "kompou: FCIFlushCabinet: one compression per cabinet on " KOMPOU_PORTING_OS "\n");
            setError(f->erf, FCIERR_BAD_COMPR_TYPE);
            return FALSE;
        }
        if (!folder) {
            folder = gcab_folder_new(x.compression);
            folders.push_back(folder);
            if (!gcab_cabinet_add_folder(cab.get(), folder, &error.e)) {
                report("writing the cabinet failed", error.e);
                setError(f->erf, FCIERR_CAB_FILE);
                return FALSE;
            }
        }
        Ref<GFile> source(g_file_new_for_path(x.source.c_str()));
        Ref<GCabFile> entry(gcab_file_new_with_file(x.name.c_str(), source.get()));
        if (!gcab_folder_add_file(folder, entry.get(), FALSE, nullptr, &error.e)) {
            report(("adding " + x.source + " to the cabinet failed").c_str(), error.e);
            setError(f->erf, FCIERR_OPEN_SRC);
            return FALSE;
        }
        // After gcab_folder_add_file, which takes the date from the file and sets the attributes to ARCH.
        unsigned y = 1980u + (x.date >> 9), mo = (x.date >> 5) & 0x0F, d = x.date & 0x1F;
        unsigned h = x.time >> 11, mi = (x.time >> 5) & 0x3F, s = (x.time & 0x1F) * 2;
        GDateTime* dt = g_date_time_new_utc(int(y), int(mo ? mo : 1), int(d ? d : 1), int(h), int(mi), double(s));
        if (dt) {
            gcab_file_set_date_time(entry.get(), dt);
            g_date_time_unref(dt);
        }
        gcab_file_set_attributes(entry.get(), x.attributes);
    }
    std::string path = joinPath(f->ccab.szCabPath, f->ccab.szCab);
    Ref<GFile> out(g_file_new_for_path(path.c_str()));
    Ref<GFileOutputStream> stream(g_file_replace(out.get(), nullptr, FALSE, G_FILE_CREATE_REPLACE_DESTINATION, nullptr,
                                                 &error.e));
    if (!stream.get()) {
        report("writing the cabinet failed", error.e);
        setError(f->erf, FCIERR_CAB_FILE);
        return FALSE;
    }
    if (!gcab_cabinet_write_simple(cab.get(), G_OUTPUT_STREAM(stream.get()), nullptr, nullptr, nullptr, &error.e) ||
        !g_output_stream_close(G_OUTPUT_STREAM(stream.get()), nullptr, error.e ? nullptr : &error.e)) {
        report("writing the cabinet failed", error.e);
        setError(f->erf, error.e && error.e->domain == G_IO_ERROR && error.e->code == G_IO_ERROR_NOT_FOUND
                             ? FCIERR_OPEN_SRC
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
    ErrorHolder error;
    Ref<GFile> file(g_file_new_for_path(path.c_str()));
    Ref<GFileInputStream> in(g_file_read(file.get(), nullptr, &error.e));
    if (!in.get()) {
        setError(d->erf, FDIERROR_CABINET_NOT_FOUND);
        return FALSE;
    }
    Ref<GCabCabinet> cab(gcab_cabinet_new());
    if (!gcab_cabinet_load(cab.get(), G_INPUT_STREAM(in.get()), nullptr, &error.e)) {
        setError(d->erf, FDIERROR_NOT_A_CABINET);
        return FALSE;
    }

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
    GPtrArray* folders = gcab_cabinet_get_folders(cab.get());
    for (guint i = 0; i < folders->len; ++i) {
        int type = gcab_folder_get_comptype(GCAB_FOLDER(g_ptr_array_index(folders, i))) & GCAB_COMPRESSION_MASK;
        if (type != GCAB_COMPRESSION_NONE && type != GCAB_COMPRESSION_MSZIP && type != GCAB_COMPRESSION_LZX) {
            std::fprintf(stderr, "kompou: reading the cabinet failed: a folder uses Quantum compression, which libgcab cannot read\n");
            setError(d->erf, FDIERROR_BAD_COMPR_TYPE);
            return FALSE;
        }
    }
    Extraction x{d, pfnfdin, pvUser};
    gboolean ok = gcab_cabinet_extract_simple(cab.get(), nullptr, Extraction::callback, &x, nullptr, &error.e);
    if (ok) x.flush();
    else if (x.pending) {
        d->close(x.pendingHandle);
        x.pending = nullptr;
    }
    if (x.failure) {
        setError(d->erf, x.failure);
        return FALSE;
    }
    if (!ok) {
        report("reading the cabinet failed", error.e);
        setError(d->erf, FDIERROR_CORRUPT_CABINET);
        return FALSE;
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
