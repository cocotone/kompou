#include "linuxpkg/RpmReader.h"

#include "linuxpkg/Output.h"
#include "linuxpkg/RpmTags.h"
#include "sign/Sha256.h"

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

constexpr size_t kLeadSize = 96;
// The tags of the signature structure (rpm's rpmtag.h). Those of signatures: of the header (DSA, RSA, and the list of rpm 6), and
// of the header with the payload (PGP, GPG), from old versions of rpm.
constexpr uint32_t kDsaHeader = 267, kRsaHeader = 268, kHeaderSha256 = 273, kOpenPgp = 278, kPgp = 1002, kGpg = 1005;

std::string readBytes(std::istream& in, uint64_t size) {
    // In pieces, so that a size that is not true takes no memory.
    std::string out;
    while (out.size() < size) {
        const size_t had = out.size(), piece = size_t(std::min<uint64_t>(size - had, 1u << 20));
        out.resize(had + piece);
        in.read(out.data() + had, std::streamsize(piece));
        if (size_t(in.gcount()) != piece) throw std::runtime_error("it ends too early");
    }
    return out;
}

/// The next header structure.
std::string readStructure(std::istream& in, uint64_t limit) {
    auto out = readBytes(in, RpmHeader::kIntro);
    auto size = RpmHeader::sizeOf(out);
    if (!size || *size > limit) throw std::runtime_error("it has no valid header");
    return out + readBytes(in, *size - out.size());
}

} // namespace

bool RpmFile::isSigned() const {
    for (auto tag : {kDsaHeader, kRsaHeader, kOpenPgp, kPgp, kGpg})
        if (signature.has(tag)) return true;
    return false;
}

RpmFile readRpm(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("it cannot be read");
    RpmFile rpm;
    rpm.lead = readBytes(in, kLeadSize);
    if (rpm.lead.compare(0, 4, "\xED\xAB\xEE\xDB") != 0) throw std::runtime_error("it does not start as an .rpm");
    // The limits of rpm: 64 MiB for the signature, 256 MiB for the header.
    auto bytes = readStructure(in, 64u << 20);
    auto signature = RpmHeader::parse(bytes, kSignatureRegion);
    if (!signature) throw std::runtime_error("its signature structure is damaged");
    rpm.signature = std::move(*signature);
    readBytes(in, (8 - bytes.size() % 8) % 8);
    rpm.header = readStructure(in, 256u << 20);
    rpm.payload = uint64_t(in.tellg());
    if (auto digest = rpm.signature.stringValue(kHeaderSha256); digest && *digest != sign::sha256Hex(rpm.header))
        throw std::runtime_error("its header does not match its SHA-256");
    return rpm;
}

PayloadDigests readRpmPayload(const std::string& path, const RpmFile& rpm, const CpioReader::OnEntry& onEntry, const CpioReader::OnData& onData,
                              const CpioReader::OnEnd& onEnd) {
    sign::Sha256 compressed, archive;
    CpioReader cpio(onEntry, onData, onEnd, true);
    const uint64_t size = fs::file_size(fs::u8path(path));
    if (size < rpm.payload) throw std::runtime_error("it ends too early");
    const auto compression = unpack(path, rpm.payload, size - rpm.payload, "the payload", &compressed, [&](const char* p, size_t n) {
        archive.update(p, n);
        cpio.write(p, n);
    });
    cpio.finish();
    return {compressed.hex(), archive.hex(), compression};
}

void checkRpmPayload(const RpmHeader& h, const PayloadDigests& digests) {
    const auto compressor = h.stringValues(rpmtag::kPayloadCompressor), digest = h.stringValues(rpmtag::kPayloadDigest);
    if (!compressor.empty() && !compressor[0].empty() && compressor[0] != compressionName(digests.compression))
        throw std::runtime_error("the payload is compressed with " + std::string(compressionName(digests.compression)) + ", and not as the header says");
    if (h.numbers(rpmtag::kPayloadDigestAlgo) == std::vector<uint64_t>{8} && !digest.empty() && digest[0] != digests.compressed)
        throw std::runtime_error("the payload does not match its SHA-256");
}

} // namespace kompou::linuxpkg
