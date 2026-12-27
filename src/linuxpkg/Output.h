// What the writers of Linux packages share: copying the files into a package, and writing it so that a failure leaves nothing.
#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <functional>
#include <ostream>
#include <string>

namespace kompou::linuxpkg {

/// Copies `size` bytes of the file `path`, from `offset`, to `sink`. Throws std::runtime_error when it cannot be read or is shorter.
void copyFile(const std::string& path, uint64_t size, const std::function<void(const char*, size_t)>& sink, uint64_t offset = 0);

/// Writes `outPath` through `write`, first under another name. An exception of `write`, or a file that cannot be written, is
/// KOMPOU4203: then this returns false, and no partial package is left behind.
bool writePackage(const std::string& outPath, Diagnostics& d, const std::function<void(std::ostream&)>& write);

} // namespace kompou::linuxpkg
