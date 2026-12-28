// Decompressing a part of a .deb or .rpm, for their readers: gzip, which Kompou writes, and xz and zstd, which the tools of the
// distributions write.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace kompou::sign {
class Sha256;
}

namespace kompou::linuxpkg {

enum class Compression { None, Gzip, Xz, Zstd };
/// As the header of an .rpm calls it: "gzip", "xz", "zstd"; "nothing" for None, which unpack() never returns.
const char* compressionName(Compression c);

/// Passes `size` bytes of the file `path`, from `offset`, on to `sink`, decompressed; `digest`, if given, gets them as they are. How
/// they are compressed is found from their start, and returned. The caller stops at its own limit of the data, by an exception from
/// `sink`; the decoders take up to 128 MB of memory. Throws std::runtime_error, which says what was read (`what`), and names another
/// compression that packages have.
Compression unpack(const std::string& path, uint64_t offset, uint64_t size, const std::string& what, sign::Sha256* digest,
                   const std::function<void(const char*, size_t)>& sink);

} // namespace kompou::linuxpkg
