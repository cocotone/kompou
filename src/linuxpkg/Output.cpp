#include "linuxpkg/Output.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

void copyFile(const std::string& path, uint64_t size, const std::function<void(const char*, size_t)>& sink, uint64_t offset) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    in.seekg(std::streamoff(offset));
    std::string buf(1 << 20, '\0');
    while (size > 0) {
        in.read(buf.data(), std::streamsize(std::min<uint64_t>(buf.size(), size)));
        auto n = size_t(std::max<std::streamsize>(in.gcount(), 0));
        if (!n) throw std::runtime_error(path + " changed while the package was written");
        sink(buf.data(), n);
        size -= n;
    }
}

bool writePackage(const std::string& outPath, Diagnostics& d, const std::function<void(std::ostream&)>& write) {
    const auto partial = outPath + ".partial";
    try {
        std::ofstream out(fs::u8path(partial), std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + partial);
        write(out);
        out.close();
        if (!out) throw std::runtime_error("cannot write " + partial);
        fs::rename(fs::u8path(partial), fs::u8path(outPath));
    } catch (const std::exception& e) {
        d.error("KOMPOU4203", outPath, std::string("the package could not be written: ") + e.what(),
                "Check that the source files can be read and that the output folder exists and is writable.");
        std::error_code ec;
        fs::remove(fs::u8path(partial), ec);
        return false;
    }
    return true;
}

} // namespace kompou::linuxpkg
