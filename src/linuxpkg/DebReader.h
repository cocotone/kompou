// Reading a .deb (linuxpkg/Deb.h has its parts), for `kompou import`. The file can be of anyone: the sizes in it are checked, and there
// are limits. Nothing is written to the disk here, and the names are those of the package: who writes files checks them.
#pragma once

#include "linuxpkg/TarReader.h"

#include <cstdint>
#include <map>
#include <string>

namespace kompou::linuxpkg {

struct DebFile {
    struct Member {
        std::string name;  // "data.tar.gz"
        uint64_t offset = 0, size = 0;
    };
    int64_t time = 0;  // of the member debian-binary
    Member control, data;
    std::string controlTar;                        // the control archive, decompressed
    std::map<std::string, std::string> controls;   // its files: "control", "postinst"
};

/// Reads everything but the files. Throws std::runtime_error when it is no .deb, is damaged there or compressed with something other
/// than gzip.
DebFile readDeb(const std::string& path);

/// Reads the archive of the files, compressed with gzip, as TarReader does; `raw` gets its bytes. Throws std::runtime_error.
void readDebData(const std::string& path, const DebFile& deb, const TarReader::OnEntry& onEntry, const TarReader::OnData& onData,
                 const TarReader::OnEnd& onEnd, const TarReader::OnData& raw = {});

} // namespace kompou::linuxpkg
