// Reading a .deb (linuxpkg/Deb.h has its parts), for `kompou import` and `kompou diff`. The file can be of anyone: the sizes in it are checked, and there
// are limits. Nothing is written to the disk here, and the names are those of the package: who writes files checks them.
#pragma once

#include "linuxpkg/TarReader.h"
#include "linuxpkg/Unpack.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

struct DebFile {
    struct Member {
        std::string name;  // "data.tar.gz"
        uint64_t offset = 0, size = 0;
        Compression compression = Compression::Gzip;  // of `control`; readDebData finds that of `data`
    };
    int64_t time = 0;  // of the member debian-binary
    Member control, data;
    std::vector<std::string> others;               // the names of the parts that dpkg does not read, such as a signature ("_gpgorigin")
    std::string controlTar;                        // the control archive, decompressed
    std::map<std::string, std::string> controls;   // its files: "control", "postinst"
};

/// Reads everything but the files. Throws std::runtime_error when it is no .deb, is damaged there or compressed with something that
/// linuxpkg/Unpack.h does not read. An archive whose name ends with ".tar" is not compressed (deb(5)).
DebFile readDeb(const std::string& path);

/// Reads the archive of the files as TarReader does; `raw` gets its bytes. Returns how it is compressed. Throws std::runtime_error.
Compression readDebData(const std::string& path, const DebFile& deb, const TarReader::OnEntry& onEntry, const TarReader::OnData& onData,
                        const TarReader::OnEnd& onEnd, const TarReader::OnData& raw = {});

} // namespace kompou::linuxpkg
