#include "linuxpkg/Unpack.h"

#include "core/Inflate.h"
#include "core/Text.h"
#include "linuxpkg/Output.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <stdexcept>

namespace kompou::linuxpkg {

void unpackGzip(const std::string& path, uint64_t offset, uint64_t size, const std::string& what, sign::Sha256* digest,
                const std::function<void(const char*, size_t)>& sink) {
    std::string start;
    copyFile(path, std::min<uint64_t>(size, 6), [&](const char* p, size_t n) { start.append(p, n); }, offset);
    if (!startsWith(start, "\x1f\x8b")) {
        const char* other = startsWith(start, "\xFD" "7zXZ") ? "xz" : startsWith(start, "\x28\xB5\x2F\xFD") ? "zstd" : startsWith(start, "BZh") ? "bzip2" : nullptr;
        throw std::runtime_error(what + " is " + (other ? std::string("compressed with ") + other + ", which Kompou does not read" : "not compressed with gzip"));
    }
    Inflater gzip(Inflater::Format::Gzip, sink);
    try {
        copyFile(path, size, [&](const char* p, size_t n) {
            if (digest) digest->update(p, n);
            gzip.write(p, n);
        }, offset);
        gzip.finish();
        if (gzip.trailing()) throw std::runtime_error("data after the end of the compressed archive");
    } catch (const std::runtime_error& e) {
        throw std::runtime_error(what + ": " + e.what());
    }
}

} // namespace kompou::linuxpkg
