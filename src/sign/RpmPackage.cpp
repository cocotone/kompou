#include "sign/RpmPackage.h"

#include "core/Paths.h"
#include "linuxpkg/Output.h"
#include "linuxpkg/RpmHeader.h"
#include "sign/Sha256.h"
#include "sign/Stage.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

using linuxpkg::RpmHeader;

constexpr size_t kLeadSize = 96;
constexpr uint32_t kSignatureRegion = 62;
// The tags of the signature structure (rpm's rpmtag.h). Those of signatures: of the header (DSA, RSA, and the list of rpm 6), and
// of the header with the payload (PGP, GPG), from old versions of rpm.
constexpr uint32_t kDsaHeader = 267, kRsaHeader = 268, kHeaderSha256 = 273, kOpenPgp = 278, kPgp = 1002, kGpg = 1005;
constexpr uint32_t kReservedSpace = 1008;  // what rpmbuild leaves free for a signature

/// An .rpm without its payload.
struct Rpm {
    std::string lead, header;
    RpmHeader signature;
    uint64_t payload = 0;  // where the payload starts
    bool isSigned() const {
        for (auto tag : {kDsaHeader, kRsaHeader, kOpenPgp, kPgp, kGpg})
            if (signature.has(tag)) return true;
        return false;
    }
};

std::string readBytes(std::istream& in, uint64_t size) {
    std::string out(size_t(size), '\0');
    in.read(out.data(), std::streamsize(size));
    if (uint64_t(in.gcount()) != size) throw std::runtime_error("it ends too early");
    return out;
}

/// The next header structure.
std::string readStructure(std::istream& in, uint64_t limit) {
    auto out = readBytes(in, RpmHeader::kIntro);
    auto size = RpmHeader::sizeOf(out);
    if (!size || *size > limit) throw std::runtime_error("it has no valid header");
    return out + readBytes(in, *size - out.size());
}

/// Throws std::runtime_error when the file is not a whole .rpm.
Rpm readRpm(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("it cannot be read");
    Rpm rpm;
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
    if (auto digest = rpm.signature.stringValue(kHeaderSha256); digest && *digest != sha256Hex(rpm.header))
        throw std::runtime_error("its header does not match its SHA-256");
    return rpm;
}

bool embed(const std::string& path, Rpm rpm, uint32_t tag, const std::string& signature, Diagnostics& d) {
    std::error_code ec;
    const auto size = fs::file_size(fs::u8path(path), ec);
    rpm.signature.remove(kReservedSpace);
    rpm.signature.binary(tag, signature);
    return linuxpkg::writePackage(path, d, [&](std::ostream& out) {
        if (ec) throw std::runtime_error("cannot read " + path);
        out << rpm.lead << rpm.signature.paddedBytes(kSignatureRegion) << rpm.header;
        linuxpkg::copyFile(path, size - rpm.payload, [&](const char* b, size_t n) { out.write(b, std::streamsize(n)); }, rpm.payload);
    });
}

} // namespace

std::optional<uint32_t> rpmSignatureTag(const std::string& s, std::string& why) {
    auto byte = [&](size_t i) { return i < s.size() ? unsigned(uint8_t(s[i])) : 0u; };
    // The header of the packet: the old format (which gpg writes) or the new one, with the length in 1, 2 or 4 bytes (RFC 9580, 4.2).
    size_t start = 0, length = 0;
    unsigned type = 0;
    auto number = [&](size_t at, size_t bytes) {
        size_t v = 0;
        for (size_t i = 0; i < bytes; ++i) v = v << 8 | byte(at + i);
        start = at + bytes;
        return v;
    };
    if ((byte(0) & 0xC0) == 0x80) {
        type = byte(0) >> 2 & 0x0F;
        if ((byte(0) & 3) < 3) length = number(1, size_t(1) << (byte(0) & 3));
    } else if ((byte(0) & 0xC0) == 0xC0) {
        type = byte(0) & 0x3F;
        if (byte(1) < 192) length = number(1, 1);
        else if (byte(1) < 224) length = ((byte(1) - 192) << 8) + byte(2) + 192, start = 3;
        else if (byte(1) == 255) length = number(2, 4);
    }
    if (type != 2 || start == 0 || length < 4 || start + length > s.size()) {
        why = "it is not an OpenPGP signature in binary form";
        return std::nullopt;
    }
    if (start + length != s.size()) {
        why = "it has more than one signature, and an .rpm takes one";
        return std::nullopt;
    }
    const auto version = byte(start), kind = byte(start + 1), algorithm = byte(start + 2), hash = byte(start + 3);
    if (version != 4) {
        why = "it has version " + std::to_string(version) + " of the format, and rpm reads version 4";
        return std::nullopt;
    }
    if (kind != 0) {
        why = "it is not a signature of a binary file";
        return std::nullopt;
    }
    if (hash != 8 && hash != 9 && hash != 10) {
        why = "its digest is not SHA-256, SHA-384 or SHA-512";
        return std::nullopt;
    }
    switch (algorithm) {
    case 1: return kRsaHeader;
    case 17:
    case 19:
    case 22: return kDsaHeader;
    default: why = "rpm does not know the algorithm of its key (number " + std::to_string(algorithm) + ")"; return std::nullopt;
    }
}

bool rpmHasSignature(const std::string& path) {
    try {
        return readRpm(path).isSigned();
    } catch (const std::exception&) {
        return false;
    }
}

bool signRpm(const std::string& path, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d, const Log& log) {
    const auto name = fs::u8path(path).filename().u8string();
    if (auto why = unsupportedKind(config, Kind::Rpm); !why.empty()) {
        d.error("KOMPOU0421", "signing.json.signer", why, "Sign the .rpm with \"signer\": \"gpg\" (docs/linux.md#signing).");
        return false;
    }
    Rpm rpm;
    try {
        rpm = readRpm(path);
    } catch (const std::exception& e) {
        d.error("KOMPOU0428", path, name + " cannot be signed: " + e.what(), "Give an .rpm that kompou build --target rpm wrote, or build it again.");
        return false;
    }
    if (rpm.isSigned()) {
        d.error("KOMPOU0421", path, name + " is signed already", "Build it again (kompou build --target rpm) and sign that.");
        return false;
    }
    log("signing " + name + " with " + signer.name());
    if (config.signer == SignerType::Command) {
        SignContext ctx;
        ctx.kind = Kind::Rpm;
        if (!signer.sign({path}, ctx, d)) return false;
    } else {
        PrivateFolder work("rpm-sign");
        const auto header = work.path / "header", detached = work.path / "header.sig";
        {
            std::ofstream out(header, std::ios::binary);
            out << rpm.header;
            out.close();
            if (!out) {
                d.error("KOMPOU0409", "signing.json.signer", "could not write the header of the package to " + header.u8string(),
                        "Check that the temp folder can be written.");
                return false;
            }
        }
        if (!signer.signDetached(header.u8string(), detached.u8string(), d)) return false;
        std::ifstream in(detached, std::ios::binary);
        const std::string signature{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
        std::string why;
        auto tag = rpmSignatureTag(signature, why);
        if (!tag) {
            d.error("KOMPOU0429", "signing.json.gpg.key", std::string("rpm cannot read the signature that ") + signer.name() + " made: " + why,
                    "Use an RSA key of 3072 bits or more, which every rpm reads, or an Ed25519 key of version 4. Options in gpg.conf\n"
                    "can also change what gpg writes (local-user, digest-algo).");
            return false;
        }
        if (!embed(path, std::move(rpm), *tag, signature, d)) return false;
    }
    if (!rpmHasSignature(path)) {
        d.error("KOMPOU0412", path, name + " is not signed after signing",
                "The signing tool reported success but the package has no signature. Check its output above.");
        return false;
    }
    return runVerifyCommand(config, path, secrets, d, log);
}

} // namespace kompou::sign
