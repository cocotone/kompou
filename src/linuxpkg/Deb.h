// Writes a .deb (deb(5)) from linuxpkg::lower's result: an ar archive with
//
//   debian-binary    "2.0"
//   control.tar.gz   control, conffiles, and the scripts (linuxpkg/Scripts.h)
//   data.tar.gz      the files, folders and links
//
// There is no md5sums: dpkg makes it while it installs a package without one, and `dpkg --verify` works.
// The same definition, sources and time give the same bytes on Windows, macOS and Linux.
#pragma once

#include "core/Diagnostics.h"
#include "linuxpkg/Lower.h"

#include <cstdint>
#include <string>

namespace kompou::linuxpkg {

/// Writes `p` to `outPath`. Returns false (with KOMPOU4203) when a file cannot be read or the package cannot be written; no
/// partial package is left behind.
bool buildDeb(const Product& p, const std::string& outPath, int64_t time, Diagnostics& d);

/// The control archive of `p`, before it is compressed. `kompou import` compares it with that of a package.
std::string debControlTar(const Product& p, int64_t time);

/// What a .deb of this control archive has before the bytes of data.tar.gz, `dataSize` of them.
std::string debStart(const std::string& controlTar, uint64_t dataSize, int64_t time);

/// The control file of `p`.
std::string debControl(const Product& p);

/// "amd64", "arm64" or "i386".
const char* debArchitecture(ir::Platform platform);

} // namespace kompou::linuxpkg
