#include "core/Inflate.h"

#include "core/Compress.h"

#include <miniz.h>

#include <algorithm>
#include <stdexcept>
#include <string>

namespace kompou {

struct Inflater::Impl {
    enum class State { Header, Data, Trailer, Done };
    Format format;
    Sink sink;
    State state;
    tinfl_decompressor inflator;
    std::string window = std::string(TINFL_LZ_DICT_SIZE, '\0');
    size_t windowPos = 0;
    std::string pending;  // the gzip header or trailer, while it is incomplete
    uint32_t crc = 0;
    uint32_t size = 0;  // of the data, modulo 2^32 as the gzip trailer has it
    uint64_t trailing = 0;

    /// The length of the gzip header at the start of `pending`; 0 while it is incomplete.
    size_t gzipHeader() const {
        const std::string& b = pending;
        auto byte = [&](size_t i) { return uint8_t(b[i]); };
        if (b.size() < 10) return 0;
        if (byte(0) != 0x1f || byte(1) != 0x8b || byte(2) != 8 || (byte(3) & 0xE0)) throw std::runtime_error("not gzip data");
        if (b.size() > (size_t(1) << 18)) throw std::runtime_error("a gzip header without an end");
        size_t pos = 10;
        if (byte(3) & 0x04) {  // FEXTRA
            if (b.size() < pos + 2) return 0;
            pos += 2 + (size_t(byte(pos)) | size_t(byte(pos + 1)) << 8);
        }
        for (uint8_t bit : {uint8_t(0x08), uint8_t(0x10)}) {  // FNAME, FCOMMENT: end with a zero byte
            if (!(byte(3) & bit)) continue;
            auto end = b.find('\0', pos);
            if (end == std::string::npos) return 0;
            pos = end + 1;
        }
        if (byte(3) & 0x02) pos += 2;  // FHCRC
        return b.size() >= pos ? pos : 0;
    }

    /// Decompresses `data`; returns how much of it belongs to the compressed data.
    size_t inflate(const char* data, size_t length) {
        const mz_uint32 flags = TINFL_FLAG_HAS_MORE_INPUT |
                                (format == Format::Zlib ? TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_COMPUTE_ADLER32 : 0);
        auto window8 = reinterpret_cast<mz_uint8*>(window.data());
        size_t used = 0;
        for (;;) {
            size_t in = length - used, out = TINFL_LZ_DICT_SIZE - windowPos;
            tinfl_status status = tinfl_decompress(&inflator, reinterpret_cast<const mz_uint8*>(data + used), &in, window8,
                                                   window8 + windowPos, &out, flags);
            used += in;
            if (out) {
                const char* piece = window.data() + windowPos;
                if (format == Format::Gzip) crc = crc32(piece, out, crc);
                size += uint32_t(out);
                windowPos = (windowPos + out) & (TINFL_LZ_DICT_SIZE - 1);
                sink(piece, out);
            }
            if (status == TINFL_STATUS_DONE) {
                state = format == Format::Gzip ? State::Trailer : State::Done;
                return used;
            }
            if (status == TINFL_STATUS_NEEDS_MORE_INPUT) return used;
            if (status == TINFL_STATUS_ADLER32_MISMATCH) throw std::runtime_error("the checksum of the compressed data does not match");
            if (status != TINFL_STATUS_HAS_MORE_OUTPUT) throw std::runtime_error("the compressed data is damaged");
        }
    }
};

Inflater::Inflater(Format format, Sink sink) : impl_(std::make_unique<Impl>()) {
    impl_->format = format;
    impl_->sink = std::move(sink);
    impl_->state = format == Format::Gzip ? Impl::State::Header : Impl::State::Data;
    tinfl_init(&impl_->inflator);
}

Inflater::~Inflater() = default;

void Inflater::write(const void* data, size_t size) {
    auto& m = *impl_;
    auto p = static_cast<const char*>(data);
    auto skip = [&](size_t n) { p += n, size -= n; };
    while (size > 0) {
        switch (m.state) {
        case Impl::State::Header: {
            const size_t before = m.pending.size(), take = std::min<size_t>(size, 1024);
            m.pending.append(p, take);
            const size_t header = m.gzipHeader();
            if (!header) {
                skip(take);
                break;
            }
            skip(header - before);  // what `pending` has after the header is read again, as data
            m.pending.clear();
            m.state = Impl::State::Data;
            break;
        }
        case Impl::State::Data:
            skip(m.inflate(p, size));
            break;
        case Impl::State::Trailer: {
            const size_t take = std::min<size_t>(size, 8 - m.pending.size());
            m.pending.append(p, take);
            skip(take);
            if (m.pending.size() < 8) break;
            auto number = [&](size_t at) {
                uint32_t v = 0;
                for (size_t i = 4; i-- > 0;) v = v << 8 | uint8_t(m.pending[at + i]);
                return v;
            };
            if (number(0) != m.crc || number(4) != m.size) throw std::runtime_error("the checksum of the compressed data does not match");
            m.state = Impl::State::Done;
            break;
        }
        case Impl::State::Done:
            m.trailing += size;
            return;
        }
    }
}

void Inflater::finish() const {
    if (impl_->state != Impl::State::Done) throw std::runtime_error("the compressed data ends early");
}

uint64_t Inflater::trailing() const { return impl_->trailing; }

} // namespace kompou
