// SHA-1 (FIPS 180-4) without a crypto library or an OS API, so that the macOS package writers
// (src/pkg, src/dmg) give the same bytes on Windows, macOS and Linux. xar archives (.pkg) carry
// SHA-1 checksums of their table of contents and of every file.
//
// SHA-1 is used here as a checksum of formats that require it, not for security.
#pragma once

#include <cstdint>
#include <string>

namespace kompou {

class Sha1 {
public:
    Sha1();
    void update(const void* data, size_t size);
    void update(const std::string& bytes) { update(bytes.data(), bytes.size()); }
    /// The 20 bytes of the digest. The object cannot be updated afterwards.
    std::string digest();
    /// The digest as 40 lowercase hex digits. The object cannot be updated afterwards.
    std::string hex();

private:
    void block(const uint8_t* p);
    void finish();
    uint32_t h_[5];
    uint8_t buf_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
    bool finished_ = false;
};

/// The 20-byte SHA-1 digest of `bytes` (core/Uuid.h has `sha1`, through Windows CNG, for the GUIDs).
std::string sha1Digest(const std::string& bytes);

/// The SHA-1 digest of `bytes` as 40 lowercase hex digits.
std::string sha1Hex(const std::string& bytes);

} // namespace kompou
