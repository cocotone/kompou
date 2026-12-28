// Decompressing a part of a .deb or .rpm, for their readers.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace kompou::sign {
class Sha256;
}

namespace kompou::linuxpkg {

/// Passes `size` bytes of the file `path`, from `offset`, on to `sink`, decompressed from gzip; `digest`, if given, gets them as they
/// are. Throws std::runtime_error, which names another compression that packages have, and `what` was read.
void unpackGzip(const std::string& path, uint64_t offset, uint64_t size, const std::string& what, sign::Sha256* digest,
                const std::function<void(const char*, size_t)>& sink);

} // namespace kompou::linuxpkg
