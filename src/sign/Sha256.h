// SHA-256 (FIPS 180-4) without a crypto library, so that the same code runs on Windows and in the
// macOS / Linux build (whose bcrypt layer has SHA-1 only). Used to find payload files with the same
// content, which are signed once.
#pragma once

#include <cstdint>
#include <string>

namespace kompou::sign {

class Sha256 {
public:
    Sha256();
    void update(const void* data, size_t size);
    /// The digest as 64 lowercase hex digits. The object cannot be updated afterwards.
    std::string hex();

private:
    void block(const uint8_t* p);
    uint32_t h_[8];
    uint8_t buf_[64];
    size_t used_ = 0;
    uint64_t total_ = 0;
};

/// SHA-256 of a file's content as hex; empty when the file cannot be read.
std::string sha256File(const std::string& path);

/// SHA-256 of bytes as hex.
std::string sha256Hex(const std::string& bytes);

} // namespace kompou::sign
