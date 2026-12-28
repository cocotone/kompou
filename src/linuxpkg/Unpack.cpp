#include "linuxpkg/Unpack.h"

#include "core/Inflate.h"
#include "core/Text.h"
#include "linuxpkg/Output.h"
#include "sign/Sha256.h"

#include <xz.h>
#include <zstd.h>
#include <zstd_errors.h>

#include <algorithm>
#include <memory>
#include <mutex>
#include <stdexcept>

namespace kompou::linuxpkg {

namespace {

using Sink = std::function<void(const char*, size_t)>;

// The memory that the data may ask for: what `xz -9` needs, and what the zstd program allows without an option.
constexpr uint32_t kMaxXzDictionary = 64u << 20;
constexpr int kMaxZstdWindowLog = 27;  // 128 MB
constexpr size_t kPiece = 1u << 16;

class Decoder {
public:
    virtual ~Decoder() = default;
    virtual void write(const char* p, size_t n) = 0;
    virtual void finish() = 0;  // throws when the data ends early
};

class GzipDecoder : public Decoder {
public:
    explicit GzipDecoder(const Sink& sink) : gzip_(Inflater::Format::Gzip, sink) {}
    void write(const char* p, size_t n) override { gzip_.write(p, n); }
    void finish() override {
        gzip_.finish();
        if (gzip_.trailing()) throw std::runtime_error("data after the end of the compressed archive");
    }

private:
    Inflater gzip_;
};

/// One or more .xz streams, through XZ Embedded.
class XzDecoder : public Decoder {
public:
    explicit XzDecoder(const Sink& sink) : sink_(sink), out_(kPiece, '\0') {
        static std::once_flag tables;
        std::call_once(tables, [] {
            xz_crc32_init();
            xz_crc64_init();
        });
        xz_.reset(xz_dec_init(XZ_DYNALLOC, kMaxXzDictionary));
        if (!xz_) throw std::runtime_error("not enough memory to decompress it");
    }
    void write(const char* p, size_t n) override {
        xz_buf b = start(p, n);
        do {
            run(b, false);
        } while (b.in_pos < b.in_size || b.out_pos == b.out_size);
    }
    void finish() override {
        xz_buf b = start("", 0);
        while (!run(b, true)) {
        }
    }

private:
    struct End {
        void operator()(xz_dec* d) const { xz_dec_end(d); }
    };

    static xz_buf start(const char* p, size_t n) {
        xz_buf b{};
        b.in = reinterpret_cast<const uint8_t*>(p);
        b.in_size = n;
        return b;
    }

    /// Returns true at the end of the data, which only `last` can find.
    bool run(xz_buf& b, bool last) {
        b.out = reinterpret_cast<uint8_t*>(out_.data());
        b.out_pos = 0;
        b.out_size = out_.size();
        const auto result = xz_dec_catrun(xz_.get(), &b, last);
        if (b.out_pos) sink_(out_.data(), b.out_pos);
        switch (result) {
        case XZ_OK: return false;
        case XZ_STREAM_END: return true;
        case XZ_BUF_ERROR:  // no progress: more data is needed
            if (!last && b.in_pos == b.in_size) return false;
            throw std::runtime_error(last ? "the compressed data ends early" : "the compressed data is damaged");
        case XZ_MEM_ERROR: throw std::runtime_error("not enough memory to decompress it");
        case XZ_MEMLIMIT_ERROR: throw std::runtime_error("it needs more than " + std::to_string(kMaxXzDictionary >> 20) + " MB of memory to decompress");
        case XZ_OPTIONS_ERROR: throw std::runtime_error("it is compressed with options of xz that Kompou does not read");
        default: throw std::runtime_error("the compressed data is damaged");
        }
    }

    Sink sink_;
    std::string out_;
    std::unique_ptr<xz_dec, End> xz_;
};

/// One or more zstd frames.
class ZstdDecoder : public Decoder {
public:
    explicit ZstdDecoder(const Sink& sink) : sink_(sink), out_(ZSTD_DStreamOutSize(), '\0'), zstd_(ZSTD_createDCtx()) {
        if (!zstd_) throw std::runtime_error("not enough memory to decompress it");
        check(ZSTD_DCtx_setParameter(zstd_.get(), ZSTD_d_windowLogMax, kMaxZstdWindowLog));
    }
    void write(const char* p, size_t n) override {
        ZSTD_inBuffer in{p, n, 0};
        bool full = false;  // there can be more of the output
        while (in.pos < in.size || full) {
            ZSTD_outBuffer out{out_.data(), out_.size(), 0};
            left_ = check(ZSTD_decompressStream(zstd_.get(), &out, &in));
            if (out.pos) sink_(out_.data(), out.pos);
            full = left_ != 0 && out.pos == out.size;
        }
    }
    void finish() override {
        if (left_) throw std::runtime_error("the compressed data ends early");
    }

private:
    struct Free {
        void operator()(ZSTD_DCtx* d) const { ZSTD_freeDCtx(d); }
    };

    static size_t check(size_t result) {
        if (!ZSTD_isError(result)) return result;
        switch (ZSTD_getErrorCode(result)) {
        case ZSTD_error_memory_allocation: throw std::runtime_error("not enough memory to decompress it");
        case ZSTD_error_frameParameter_windowTooLarge:
            throw std::runtime_error("it needs more than " + std::to_string((1u << kMaxZstdWindowLog) >> 20) + " MB of memory to decompress");
        case ZSTD_error_checksum_wrong: throw std::runtime_error("the checksum of the compressed data does not match");
        default: throw std::runtime_error("the compressed data is damaged");
        }
    }

    Sink sink_;
    std::string out_;
    std::unique_ptr<ZSTD_DCtx, Free> zstd_;
    size_t left_ = 1;  // 0 at the end of a frame
};

} // namespace

const char* compressionName(Compression c) {
    return c == Compression::None ? "nothing" : c == Compression::Gzip ? "gzip" : c == Compression::Xz ? "xz" : "zstd";
}

Compression unpack(const std::string& path, uint64_t offset, uint64_t size, const std::string& what, sign::Sha256* digest,
                   const std::function<void(const char*, size_t)>& sink) {
    std::string start;
    copyFile(path, std::min<uint64_t>(size, 6), [&](const char* p, size_t n) { start.append(p, n); }, offset);
    Compression compression;
    std::unique_ptr<Decoder> decoder;
    if (startsWith(start, "\x1f\x8b")) {
        compression = Compression::Gzip;
        decoder = std::make_unique<GzipDecoder>(sink);
    } else if (startsWith(start, "\xFD" "7zXZ")) {
        compression = Compression::Xz;
        decoder = std::make_unique<XzDecoder>(sink);
    } else if (startsWith(start, "\x28\xB5\x2F\xFD")) {
        compression = Compression::Zstd;
        decoder = std::make_unique<ZstdDecoder>(sink);
    } else {
        const char* other = startsWith(start, "BZh") ? "bzip2" : startsWith(start, std::string("\x5D\0\0", 3)) ? "lzma" : nullptr;
        throw std::runtime_error(what + " is " + (other ? std::string("compressed with ") + other + ", which Kompou does not read" : "not compressed with gzip, xz or zstd"));
    }
    try {
        copyFile(path, size, [&](const char* p, size_t n) {
            if (digest) digest->update(p, n);
            decoder->write(p, n);
        }, offset);
        decoder->finish();
    } catch (const std::runtime_error& e) {
        throw std::runtime_error(what + ": " + e.what());
    }
    return compression;
}

} // namespace kompou::linuxpkg
