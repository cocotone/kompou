// Reading an .rpm (linuxpkg/Rpm.h has its parts), for `kompou import` and for signing one that was built before (sign/RpmPackage.h).
// The file can be of anyone: the sizes in it are checked, and there are limits. Nothing is written to the disk here, and the names are
// those of the package: who writes files checks them.
#pragma once

#include "core/CpioReader.h"
#include "linuxpkg/RpmHeader.h"
#include "linuxpkg/Unpack.h"

#include <cstdint>
#include <string>

namespace kompou::linuxpkg {

/// The regions of the two structures (RpmHeader::bytes).
constexpr uint32_t kSignatureRegion = 62, kHeaderRegion = 63;

/// An .rpm without its payload.
struct RpmFile {
    std::string lead;
    RpmHeader signature;
    std::string header;    // the bytes of the header structure
    uint64_t payload = 0;  // where the payload starts
    /// Whether it has an OpenPGP signature.
    bool isSigned() const;
};

/// Throws std::runtime_error when the file is no .rpm, is damaged before its payload, or has another SHA-256 of its header.
RpmFile readRpm(const std::string& path);

/// The SHA-256 of a payload as it is in the file, and decompressed; and how it is compressed.
struct PayloadDigests {
    std::string compressed, archive;
    Compression compression = Compression::Gzip;
};

/// Reads the payload as CpioReader does, which leaves the names of one file (hard links) to the caller. Throws std::runtime_error, also
/// for a compression that linuxpkg/Unpack.h does not read.
PayloadDigests readRpmPayload(const std::string& path, const RpmFile& rpm, const CpioReader::OnEntry& onEntry, const CpioReader::OnData& onData,
                              const CpioReader::OnEnd& onEnd);

/// Throws std::runtime_error when the payload is not what the header says of it: how it is compressed, and its SHA-256.
void checkRpmPayload(const RpmHeader& header, const PayloadDigests& digests);

} // namespace kompou::linuxpkg
