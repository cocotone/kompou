// The patterns of signing.include / signing.exclude, matched against a payload file's source path
// relative to the folder of installer.ts ("payload/bin/app.exe", "../build/app.exe").
//
//   *    any characters except /          ?    one character except /
//   **   as a whole path segment: any number of segments, including none ("vendor/**", "**/x64/*.dll")
//   a pattern without / matches the file name in any folder ("*.dll")
//
// Matching ignores the case of ASCII letters, and \ counts as /, as Windows paths do.
#pragma once

#include <string>

namespace kompou::sign {

bool globMatch(const std::string& pattern, const std::string& path);

} // namespace kompou::sign
