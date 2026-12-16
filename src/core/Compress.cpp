#include "core/Compress.h"

#include <miniz.h>

#include <algorithm>
#include <stdexcept>

namespace kompou {

namespace {

/// Raw deflate or zlib output of miniz's tdefl.
std::string deflate(const std::string& bytes, int level, bool zlibHeader) {
    level = std::clamp(level, 0, 10);
    mz_uint flags = tdefl_create_comp_flags_from_zip_params(level, zlibHeader ? MZ_DEFAULT_WINDOW_BITS : -MZ_DEFAULT_WINDOW_BITS,
                                                            MZ_DEFAULT_STRATEGY);
    size_t outLen = 0;
    void* out = tdefl_compress_mem_to_heap(bytes.data(), bytes.size(), &outLen, int(flags));
    if (!out) throw std::runtime_error("deflate failed (out of memory)");
    std::string result(static_cast<const char*>(out), outLen);
    mz_free(out);
    return result;
}

std::optional<std::string> inflate(const char* data, size_t size, bool zlibHeader, size_t* consumed = nullptr) {
    // tinfl_decompress_mem_to_heap does not report how much input it read: decompress with a
    // decompressor of our own so that the gzip trailer can be found after the deflate data.
    tinfl_decompressor inflator;
    tinfl_init(&inflator);
    std::string out;
    std::string window(TINFL_LZ_DICT_SIZE, '\0');
    size_t inPos = 0, dictPos = 0;
    mz_uint32 flags = zlibHeader ? TINFL_FLAG_PARSE_ZLIB_HEADER : 0;
    for (;;) {
        size_t inBytes = size - inPos;
        size_t outBytes = TINFL_LZ_DICT_SIZE - dictPos;
        auto window8 = reinterpret_cast<mz_uint8*>(window.data());
        tinfl_status status = tinfl_decompress(&inflator, reinterpret_cast<const mz_uint8*>(data + inPos), &inBytes, window8,
                                               window8 + dictPos, &outBytes, flags);
        inPos += inBytes;
        out.append(window.data() + dictPos, outBytes);
        dictPos = (dictPos + outBytes) & (TINFL_LZ_DICT_SIZE - 1);
        if (status == TINFL_STATUS_DONE) break;
        if (status != TINFL_STATUS_HAS_MORE_OUTPUT) return std::nullopt;  // truncated or corrupt
    }
    if (consumed) *consumed = inPos;
    return out;
}

void putLe32(std::string& out, uint32_t v) {
    for (int i = 0; i < 4; ++i) out += char(uint8_t(v >> (8 * i)));
}

uint32_t getLe32(const char* p) {
    return uint32_t(uint8_t(p[0])) | uint32_t(uint8_t(p[1])) << 8 | uint32_t(uint8_t(p[2])) << 16 | uint32_t(uint8_t(p[3])) << 24;
}

} // namespace

uint32_t crc32(const void* data, size_t size, uint32_t crc) {
    return uint32_t(mz_crc32(crc, static_cast<const unsigned char*>(data), size));
}

std::string zlibCompress(const std::string& bytes, int level) { return deflate(bytes, level, true); }

std::string gzipCompress(const std::string& bytes, int level) {
    // ID1 ID2 CM=8 (deflate) FLG=0 MTIME=0 XFL OS=3 (Unix)
    std::string out = {'\x1f', '\x8b', '\x08', '\x00', '\x00', '\x00', '\x00', '\x00'};
    out += char(level >= 9 ? 2 : level <= 1 ? 4 : 0);
    out += '\x03';
    out += deflate(bytes, level, false);
    putLe32(out, crc32(bytes));
    putLe32(out, uint32_t(bytes.size()));
    return out;
}

struct GzipWriter::Impl {
    Sink sink;
    tdefl_compressor deflator;
};

namespace {
mz_bool putToSink(const void* data, int len, void* user) {
    (*static_cast<GzipWriter::Sink*>(user))(static_cast<const char*>(data), size_t(len));
    return MZ_TRUE;
}
} // namespace

GzipWriter::GzipWriter(Sink sink, int level) : impl_(std::make_unique<Impl>()) {
    impl_->sink = std::move(sink);
    level = std::clamp(level, 0, 10);
    mz_uint flags = tdefl_create_comp_flags_from_zip_params(level, -MZ_DEFAULT_WINDOW_BITS, MZ_DEFAULT_STRATEGY);
    if (tdefl_init(&impl_->deflator, putToSink, &impl_->sink, int(flags)) != TDEFL_STATUS_OKAY)
        throw std::runtime_error("deflate failed (init)");
    const char header[] = {'\x1f', '\x8b', '\x08', '\x00', '\x00', '\x00', '\x00', '\x00',
                           char(level >= 9 ? 2 : level <= 1 ? 4 : 0), '\x03'};
    impl_->sink(header, sizeof header);
}

GzipWriter::~GzipWriter() = default;

void GzipWriter::write(const void* data, size_t size) {
    if (finished_) throw std::logic_error("GzipWriter: write after finish");
    // tdefl takes at most what fits in an int at a time.
    auto p = static_cast<const char*>(data);
    while (size > 0) {
        size_t n = std::min<size_t>(size, 1u << 30);
        if (tdefl_compress_buffer(&impl_->deflator, p, n, TDEFL_NO_FLUSH) != TDEFL_STATUS_OKAY)
            throw std::runtime_error("deflate failed");
        crc_ = crc32(p, n, crc_);
        size_ += n;
        p += n;
        size -= n;
    }
}

void GzipWriter::finish() {
    if (finished_) return;
    finished_ = true;
    if (tdefl_compress_buffer(&impl_->deflator, nullptr, 0, TDEFL_FINISH) != TDEFL_STATUS_DONE)
        throw std::runtime_error("deflate failed");
    std::string trailer;
    putLe32(trailer, crc_);
    putLe32(trailer, uint32_t(size_));
    impl_->sink(trailer.data(), trailer.size());
}

std::optional<std::string> zlibDecompress(const std::string& bytes) { return inflate(bytes.data(), bytes.size(), true); }

std::optional<std::string> gzipDecompress(const std::string& bytes) {
    if (bytes.size() < 18 || uint8_t(bytes[0]) != 0x1f || uint8_t(bytes[1]) != 0x8b || bytes[2] != 8) return std::nullopt;
    uint8_t flg = uint8_t(bytes[3]);
    size_t pos = 10;
    auto need = [&](size_t n) { return pos + n <= bytes.size(); };
    if (flg & 0x04) {  // FEXTRA
        if (!need(2)) return std::nullopt;
        size_t xlen = uint8_t(bytes[pos]) | size_t(uint8_t(bytes[pos + 1])) << 8;
        pos += 2 + xlen;
    }
    for (uint8_t bit : {uint8_t(0x08), uint8_t(0x10)})  // FNAME, FCOMMENT: zero-terminated
        if (flg & bit) {
            auto end = bytes.find('\0', pos);
            if (end == std::string::npos) return std::nullopt;
            pos = end + 1;
        }
    if (flg & 0x02) pos += 2;  // FHCRC
    if (!need(8)) return std::nullopt;
    size_t used = 0;
    auto data = inflate(bytes.data() + pos, bytes.size() - pos, false, &used);
    if (!data) return std::nullopt;
    pos += used;
    if (!need(8)) return std::nullopt;
    if (getLe32(bytes.data() + pos) != crc32(*data) || getLe32(bytes.data() + pos + 4) != uint32_t(data->size()))
        return std::nullopt;
    return data;
}

} // namespace kompou
