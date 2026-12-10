// Win32 compatibility layer: the WIC calls of msi/Preview.cpp and CreateStreamOnHGlobal:
// an image of the Binary table (a Bitmap or Icon control) decoded and
// written as PNG for the SVG.
//
// The range is what Preview.cpp does: CoCreateInstance of CLSID_WICImagingFactory; a WIC stream on memory; a decoder
// for Windows bitmaps (.bmp: the core and the info headers up to V5, 1, 4, 8, 16, 24 and 32 bits per pixel, BI_RGB
// and BI_BITFIELDS); frame 0; a PNG encoder (no options) of one frame in 24bppBGR written from that frame; a
// growable memory stream (CreateStreamOnHGlobal(NULL, TRUE)). The PNG has the pixels WIC would write (8-bit RGB);
// its bytes differ from WIC's (another deflate). Other images (icons, PNG, JPEG, RLE bitmaps) fail as WIC fails on a
// format it has no decoder for, and Preview.cpp embeds the bytes as they are; the layer notes it once on stderr.
#include "Internal.h"

#include <objbase.h>
#include <wincodec.h>

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#include <choc/containers/choc_zlib.h>
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace {

constexpr HRESULT kClassNotRegistered = static_cast<HRESULT>(0x80040154L);    // REGDB_E_CLASSNOTREG
constexpr HRESULT kNoAggregation = static_cast<HRESULT>(0x80040110L);         // CLASS_E_NOAGGREGATION
constexpr HRESULT kAccessDenied = static_cast<HRESULT>(0x80030005L);          // STG_E_ACCESSDENIED
constexpr HRESULT kInvalidFunction = static_cast<HRESULT>(0x80030001L);       // STG_E_INVALIDFUNCTION
constexpr HRESULT kWrongState = static_cast<HRESULT>(0x88982F04L);            // WINCODEC_ERR_WRONGSTATE
constexpr HRESULT kNotInitialized = static_cast<HRESULT>(0x88982F0CL);        // WINCODEC_ERR_NOTINITIALIZED
constexpr HRESULT kComponentNotFound = static_cast<HRESULT>(0x88982F50L);     // WINCODEC_ERR_COMPONENTNOTFOUND
constexpr HRESULT kBadHeader = static_cast<HRESULT>(0x88982F61L);             // WINCODEC_ERR_BADHEADER
constexpr HRESULT kFrameMissing = static_cast<HRESULT>(0x88982F62L);          // WINCODEC_ERR_FRAMEMISSING
constexpr HRESULT kUnsupportedOperation = static_cast<HRESULT>(0x88982F81L);  // WINCODEC_ERR_UNSUPPORTEDOPERATION

/// AddRef / Release / QueryInterface for an object with the interfaces Is... (the first is the one handed out).
template <class Primary, class... Also>
class Object : public Primary {
public:
    HRESULT QueryInterface(REFIID iid, void** out) override {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (hides(iid)) return E_NOINTERFACE;
        if (iid == IUnknown::iid || iid == Primary::iid || ((iid == Also::iid) || ...)) {
            *out = static_cast<Primary*>(this);
            AddRef();
            return S_OK;
        }
        return E_NOINTERFACE;
    }
    ULONG AddRef() override { return ++refs_; }
    ULONG Release() override {
        ULONG n = --refs_;
        if (n == 0) delete this;
        return n;
    }

protected:
    /// An interface of Primary's chain this object does not answer for.
    virtual bool hides(REFIID) { return false; }
    ~Object() override = default;

private:
    std::atomic<ULONG> refs_{1};
};

// --- Streams --------------------------------------------------------------------------------------------------------

/// A WIC stream on memory it does not own (InitializeFromMemory, read-only), or a growable stream of its own
/// (CreateStreamOnHGlobal).
class MemoryStream final : public Object<IWICStream, IStream> {
public:
    explicit MemoryStream(bool own) : own_(own), ready_(own) {}

    HRESULT InitializeFromMemory(BYTE* buffer, DWORD size) override {
        if (own_ || ready_) return kWrongState;
        if (!buffer && size) return E_INVALIDARG;
        external_ = buffer;
        size_ = size;
        ready_ = true;
        return S_OK;
    }
    HRESULT Read(void* data, ULONG size, ULONG* read) override {
        if (!ready_) return kNotInitialized;
        if (!data && size) return E_POINTER;
        uint64_t n = position_ < length() ? std::min<uint64_t>(size, length() - position_) : 0;
        if (n) std::memcpy(data, bytes() + position_, size_t(n));
        position_ += n;
        if (read) *read = ULONG(n);
        return n == size ? S_OK : S_FALSE;
    }
    HRESULT Write(const void* data, ULONG size, ULONG* written) override {
        if (!ready_) return kNotInitialized;
        if (!own_) return kAccessDenied;
        if (!data && size) return E_POINTER;
        if (position_ + size > own_bytes_.size()) own_bytes_.resize(size_t(position_ + size));
        if (size) std::memcpy(own_bytes_.data() + position_, data, size);
        position_ += size;
        if (written) *written = size;
        return S_OK;
    }
    HRESULT Seek(LARGE_INTEGER move, DWORD origin, ULARGE_INTEGER* newPosition) override {
        if (!ready_) return kNotInitialized;
        int64_t base = origin == STREAM_SEEK_SET ? 0 : origin == STREAM_SEEK_CUR ? int64_t(position_) :
                       origin == STREAM_SEEK_END ? int64_t(length()) : -1;
        if (base < 0) return kInvalidFunction;
        int64_t to = base + move.QuadPart;
        if (to < 0) return kInvalidFunction;
        position_ = uint64_t(to);
        if (newPosition) newPosition->QuadPart = position_;
        return S_OK;
    }
    HRESULT Stat(STATSTG* stat, DWORD flags) override {
        if (!stat) return E_POINTER;
        if (flags != STATFLAG_NONAME) return E_INVALIDARG;  // a name is never asked for
        if (!ready_) return kNotInitialized;
        *stat = STATSTG{};
        stat->type = 2;  // STGTY_STREAM
        stat->cbSize.QuadPart = length();
        return S_OK;
    }

    /// The whole content (for the decoder).
    std::string content() const { return std::string(reinterpret_cast<const char*>(bytes()), size_t(length())); }

protected:
    // A stream of CreateStreamOnHGlobal is no WIC stream.
    bool hides(REFIID iid) override { return own_ && iid == IWICStream::iid; }

private:
    const BYTE* bytes() const { return own_ ? own_bytes_.data() : external_; }
    uint64_t length() const { return own_ ? own_bytes_.size() : size_; }

    bool own_, ready_;
    const BYTE* external_ = nullptr;
    uint64_t size_ = 0;
    std::vector<BYTE> own_bytes_;
    uint64_t position_ = 0;
};

// --- The decoded image ----------------------------------------------------------------------------------------------

struct Pixels {
    UINT width = 0, height = 0;
    std::vector<uint8_t> bgr;  // top-down rows of B, G, R
};

uint32_t le(const std::string& b, size_t at, int n) {
    uint32_t v = 0;
    for (int i = n - 1; i >= 0; --i) v = v << 8 | uint8_t(b[at + size_t(i)]);
    return v;
}

/// The 8-bit value of a masked channel (bit replication, as WIC widens 5 and 6 bits).
uint8_t channel(uint32_t pixel, uint32_t mask) {
    if (!mask) return 0;
    int shift = 0;
    while (!(mask >> shift & 1)) ++shift;
    int bits = 0;
    while (shift + bits < 32 && (mask >> (shift + bits) & 1)) ++bits;
    uint32_t v = (pixel & mask) >> shift;
    if (bits >= 8) return uint8_t(v >> (bits - 8));
    uint32_t out = 0;
    for (int filled = 0; filled < 8; filled += bits) out = out << bits | v;
    int total = ((8 + bits - 1) / bits) * bits;
    return uint8_t(out >> (total - 8));
}

/// A Windows bitmap file -> pixels. S_OK, or the HRESULT WIC gives (kComponentNotFound for another format).
HRESULT decodeBmp(const std::string& b, Pixels& out) {
    if (b.size() < 2 || b[0] != 'B' || b[1] != 'M') return kComponentNotFound;
    if (b.size() < 14 + 12) return kBadHeader;
    uint32_t offBits = le(b, 10, 4);
    uint32_t headerSize = le(b, 14, 4);
    int64_t width = 0, height = 0;
    uint32_t bpp = 0, compression = 0, colorsUsed = 0;
    uint32_t masks[3] = {0, 0, 0};
    size_t paletteEntry = 4;
    if (headerSize == 12) {
        width = int16_t(le(b, 18, 2));
        height = int16_t(le(b, 20, 2));
        bpp = le(b, 24, 2);
        paletteEntry = 3;
    } else if (headerSize >= 40 && headerSize <= 124 && b.size() >= 14 + size_t(headerSize)) {
        width = int32_t(le(b, 18, 4));
        height = int32_t(le(b, 22, 4));
        bpp = le(b, 28, 2);
        compression = le(b, 30, 4);
        colorsUsed = le(b, 46, 4);
        if (compression == 3) {  // BI_BITFIELDS: in the header from V2, after it otherwise
            size_t at = 14 + 40;
            if (b.size() < at + 12) return kBadHeader;
            for (int i = 0; i < 3; ++i) masks[i] = le(b, at + size_t(i) * 4, 4);
        }
    } else {
        return kBadHeader;
    }
    if (compression == 1 || compression == 2) {
        winapi::noteOnce("RLE-compressed bitmaps are not converted to PNG: the preview embeds them as BMP");
        return kUnsupportedOperation;
    }
    bool bitfields = compression == 3;
    if ((compression != 0 && !bitfields) || (bitfields && bpp != 16 && bpp != 32) ||
        (bpp != 1 && bpp != 4 && bpp != 8 && bpp != 16 && bpp != 24 && bpp != 32))
        return kBadHeader;
    if (!bitfields && bpp == 16) masks[0] = 0x7C00, masks[1] = 0x03E0, masks[2] = 0x001F;
    if (!bitfields && bpp == 32) masks[0] = 0xFF0000, masks[1] = 0xFF00, masks[2] = 0xFF;
    bool topDown = height < 0;
    if (topDown) height = -height;
    if (width <= 0 || height <= 0 || width > 0x8000 || height > 0x8000) return kBadHeader;

    std::vector<uint8_t> palette;  // B, G, R per entry
    if (bpp <= 8) {
        size_t count = colorsUsed && colorsUsed <= (1u << bpp) ? colorsUsed : (1u << bpp);
        size_t at = 14 + headerSize + (bitfields ? 12 : 0);
        if (b.size() < at + count * paletteEntry) return kBadHeader;
        for (size_t i = 0; i < count; ++i)
            for (size_t c = 0; c < 3; ++c) palette.push_back(uint8_t(b[at + i * paletteEntry + c]));
    }
    size_t stride = (size_t(width) * bpp + 31) / 32 * 4;
    if (offBits > b.size() || b.size() - offBits < stride * size_t(height)) return kBadHeader;

    out.width = UINT(width);
    out.height = UINT(height);
    out.bgr.assign(size_t(width) * size_t(height) * 3, 0);
    for (int64_t row = 0; row < height; ++row) {
        const uint8_t* src = reinterpret_cast<const uint8_t*>(b.data()) + offBits +
                             size_t(topDown ? row : height - 1 - row) * stride;
        uint8_t* dst = out.bgr.data() + size_t(row) * size_t(width) * 3;
        for (int64_t x = 0; x < width; ++x, dst += 3) {
            if (bpp <= 8) {
                size_t bit = size_t(x) * bpp;
                uint32_t index = (src[bit / 8] >> (8 - bpp - bit % 8)) & ((1u << bpp) - 1);
                if (index * 3 + 2 >= palette.size()) return kBadHeader;
                std::memcpy(dst, palette.data() + index * 3, 3);
            } else if (bpp == 24) {
                std::memcpy(dst, src + x * 3, 3);
            } else {
                uint32_t pixel = bpp == 16 ? uint32_t(src[x * 2] | src[x * 2 + 1] << 8)
                                           : uint32_t(src[x * 4] | src[x * 4 + 1] << 8 | src[x * 4 + 2] << 16 |
                                                      uint32_t(src[x * 4 + 3]) << 24);
                dst[0] = channel(pixel, masks[2]);
                dst[1] = channel(pixel, masks[1]);
                dst[2] = channel(pixel, masks[0]);
            }
        }
    }
    return S_OK;
}

class FrameDecode final : public Object<IWICBitmapFrameDecode, IWICBitmapSource> {
public:
    explicit FrameDecode(std::shared_ptr<const Pixels> pixels) : pixels(std::move(pixels)) {}
    HRESULT GetSize(UINT* width, UINT* height) override {
        if (!width || !height) return E_INVALIDARG;
        *width = pixels->width;
        *height = pixels->height;
        return S_OK;
    }
    std::shared_ptr<const Pixels> pixels;
};

class Decoder final : public Object<IWICBitmapDecoder> {
public:
    explicit Decoder(std::shared_ptr<const Pixels> pixels) : pixels_(std::move(pixels)) {}
    HRESULT GetFrame(UINT index, IWICBitmapFrameDecode** frame) override {
        if (!frame) return E_INVALIDARG;
        *frame = nullptr;
        if (index != 0) return kFrameMissing;
        *frame = new FrameDecode(pixels_);
        return S_OK;
    }

private:
    std::shared_ptr<const Pixels> pixels_;
};

// --- PNG ------------------------------------------------------------------------------------------------------------

uint32_t crc32(const uint8_t* data, size_t size, uint32_t crc = 0) {
    static const auto table = [] {
        std::vector<uint32_t> t(256);
        for (uint32_t n = 0; n < 256; ++n) {
            uint32_t c = n;
            for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[n] = c;
        }
        return t;
    }();
    crc = ~crc;
    for (size_t i = 0; i < size; ++i) crc = table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return ~crc;
}

void be32(std::string& out, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out += char(v >> s & 0xFF);
}

void chunk(std::string& out, const char* type, const std::string& data) {
    be32(out, uint32_t(data.size()));
    std::string body = std::string(type, 4) + data;
    out += body;
    be32(out, crc32(reinterpret_cast<const uint8_t*>(body.data()), body.size()));
}

uint8_t paeth(int a, int b, int c) {
    int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
    return uint8_t(pa <= pb && pa <= pc ? a : pb <= pc ? b : c);
}

/// 8-bit RGB PNG of the pixels; each row with the filter of the smallest sum of absolute differences (as libpng).
std::string encodePng(const Pixels& px) {
    size_t rowBytes = size_t(px.width) * 3;
    std::string raw;
    raw.reserve((rowBytes + 1) * px.height);
    std::vector<uint8_t> prev(rowBytes, 0), cur(rowBytes), best, trial(rowBytes);
    for (UINT y = 0; y < px.height; ++y) {
        const uint8_t* s = px.bgr.data() + size_t(y) * rowBytes;
        for (size_t x = 0; x < px.width; ++x) {
            cur[x * 3] = s[x * 3 + 2];
            cur[x * 3 + 1] = s[x * 3 + 1];
            cur[x * 3 + 2] = s[x * 3];
        }
        uint64_t bestSum = UINT64_MAX;
        int bestFilter = 0;
        for (int filter = 0; filter < 5; ++filter) {
            uint64_t sum = 0;
            for (size_t i = 0; i < rowBytes; ++i) {
                int a = i >= 3 ? cur[i - 3] : 0, b = prev[i], c = i >= 3 ? prev[i - 3] : 0;
                int predictor = filter == 0 ? 0 : filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 : paeth(a, b, c);
                trial[i] = uint8_t(cur[i] - predictor);
                sum += trial[i] < 128 ? trial[i] : 256 - trial[i];
            }
            if (sum < bestSum) bestSum = sum, bestFilter = filter, best = trial;
        }
        raw += char(bestFilter);
        raw.append(reinterpret_cast<const char*>(best.data()), best.size());
        prev = cur;
    }
    auto sink = std::make_shared<std::ostringstream>();
    {
        choc::zlib::DeflaterStream deflater(sink, choc::zlib::DeflaterStream::best, 15);
        deflater.write(raw.data(), std::streamsize(raw.size()));
    }
    std::string ihdr;
    be32(ihdr, px.width);
    be32(ihdr, px.height);
    ihdr += std::string("\x08\x02\x00\x00\x00", 5);  // 8 bits, RGB, deflate, adaptive filtering, no interlace
    std::string png("\x89PNG\r\n\x1a\n", 8);
    chunk(png, "IHDR", ihdr);
    chunk(png, "IDAT", sink->str());
    chunk(png, "IEND", "");
    return png;
}

class FrameEncode final : public Object<IWICBitmapFrameEncode> {
public:
    HRESULT Initialize(IPropertyBag2* options) override {
        if (options) return E_INVALIDARG;  // no encoder options here
        if (initialized_) return kWrongState;
        initialized_ = true;
        return S_OK;
    }
    HRESULT SetSize(UINT width, UINT height) override {
        if (!initialized_ || pixels_) return kWrongState;
        if (!width || !height) return E_INVALIDARG;
        width_ = width;
        height_ = height;
        return S_OK;
    }
    HRESULT SetPixelFormat(WICPixelFormatGUID* format) override {
        if (!initialized_ || pixels_) return kWrongState;
        if (!format) return E_INVALIDARG;
        *format = GUID_WICPixelFormat24bppBGR;  // the format the encoder writes, as WIC answers with the closest
        return S_OK;
    }
    HRESULT WriteSource(IWICBitmapSource* source, const void* rect) override {
        if (!initialized_ || pixels_) return kWrongState;
        auto frame = dynamic_cast<FrameDecode*>(source);
        if (!frame || rect) return E_INVALIDARG;  // a frame of this layer's decoder, whole
        if ((width_ || height_) && (width_ != frame->pixels->width || height_ != frame->pixels->height))
            return E_INVALIDARG;
        pixels_ = frame->pixels;
        return S_OK;
    }
    HRESULT Commit() override {
        if (!pixels_ || committed_) return kWrongState;
        committed_ = true;
        return S_OK;
    }
    std::shared_ptr<const Pixels> committedPixels() const { return committed_ ? pixels_ : nullptr; }

private:
    bool initialized_ = false, committed_ = false;
    UINT width_ = 0, height_ = 0;
    std::shared_ptr<const Pixels> pixels_;
};

class Encoder final : public Object<IWICBitmapEncoder> {
public:
    HRESULT Initialize(IStream* stream, WICBitmapEncoderCacheOption option) override {
        if (stream_) return kWrongState;
        if (!stream || option != WICBitmapEncoderNoCache) return E_INVALIDARG;
        stream->AddRef();
        stream_ = stream;
        return S_OK;
    }
    HRESULT CreateNewFrame(IWICBitmapFrameEncode** frame, IPropertyBag2** options) override {
        if (!frame) return E_INVALIDARG;
        *frame = nullptr;
        if (options) return E_INVALIDARG;  // no encoder options here
        if (!stream_ || frame_ || committed_) return kWrongState;
        frame_ = new FrameEncode;
        frame_->AddRef();  // one for the caller, one kept
        *frame = frame_;
        return S_OK;
    }
    HRESULT Commit() override {
        if (!frame_ || committed_) return kWrongState;
        auto pixels = frame_->committedPixels();
        if (!pixels) return kWrongState;
        std::string png = encodePng(*pixels);
        ULONG written = 0;
        HRESULT hr = stream_->Write(png.data(), ULONG(png.size()), &written);
        if (FAILED(hr)) return hr;
        committed_ = true;
        return S_OK;
    }

protected:
    ~Encoder() override {
        if (frame_) frame_->Release();
        if (stream_) stream_->Release();
    }

private:
    IStream* stream_ = nullptr;
    FrameEncode* frame_ = nullptr;
    bool committed_ = false;
};

class Factory final : public Object<IWICImagingFactory> {
public:
    HRESULT CreateDecoderFromStream(IStream* stream, const GUID* vendor, WICDecodeOptions options,
                                    IWICBitmapDecoder** decoder) override {
        if (!decoder) return E_INVALIDARG;
        *decoder = nullptr;
        if (!stream || vendor || (options != WICDecodeMetadataCacheOnDemand && options != WICDecodeMetadataCacheOnLoad))
            return E_INVALIDARG;
        auto memory = dynamic_cast<MemoryStream*>(stream);
        if (!memory) return E_INVALIDARG;  // a stream of this layer
        auto pixels = std::make_shared<Pixels>();
        HRESULT hr = decodeBmp(memory->content(), *pixels);
        if (hr == kComponentNotFound)
            winapi::noteOnce("only Windows bitmaps (.bmp) are converted to PNG: the preview embeds other images as "
                             "they are");
        if (FAILED(hr)) return hr;
        *decoder = new Decoder(std::move(pixels));
        return S_OK;
    }
    HRESULT CreateEncoder(REFGUID containerFormat, const GUID* vendor, IWICBitmapEncoder** encoder) override {
        if (!encoder) return E_INVALIDARG;
        *encoder = nullptr;
        if (vendor) return E_INVALIDARG;
        if (containerFormat != GUID_ContainerFormatPng) return kComponentNotFound;
        *encoder = new Encoder;
        return S_OK;
    }
    HRESULT CreateStream(IWICStream** stream) override {
        if (!stream) return E_INVALIDARG;
        *stream = new MemoryStream(false);
        return S_OK;
    }
};

} // namespace

extern "C" HRESULT WINAPI CreateStreamOnHGlobal(HGLOBAL global, BOOL deleteOnRelease, IStream** stream) {
    if (!stream) return E_INVALIDARG;
    *stream = nullptr;
    if (global || !deleteOnRelease) return E_INVALIDARG;  // only a new stream of its own memory
    *stream = new MemoryStream(true);
    return S_OK;
}

HRESULT WINAPI CoCreateInstance(REFCLSID clsid, IUnknown* outer, DWORD context, REFIID iid, LPVOID* object) {
    if (!object) return E_POINTER;
    *object = nullptr;
    if (clsid != CLSID_WICImagingFactory) return kClassNotRegistered;
    if (outer) return kNoAggregation;
    if (!(context & CLSCTX_INPROC_SERVER)) return kClassNotRegistered;
    auto factory = new Factory;
    HRESULT hr = factory->QueryInterface(iid, object);
    factory->Release();
    return hr;
}
