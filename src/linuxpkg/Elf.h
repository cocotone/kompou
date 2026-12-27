// What a Linux package needs to know of an ELF file (System V ABI, "Object Files" and "Dynamic Linking"): the processor it
// is for and the shared libraries that it loads. Plain file reading, so that every platform can build the package.
#pragma once

#include <cstdint>
#include <istream>
#include <optional>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

constexpr uint16_t kElf386 = 3, kElfX64 = 62, kElfArm64 = 183;  // e_machine

struct Elf {
    uint16_t machine = 0;
    std::string soname;               // DT_SONAME; "" for programs
    std::vector<std::string> needed;  // DT_NEEDED, in the order of the file
};

/// The ELF file in `in`, or nullopt when it is none. A damaged one, or one without a dynamic section, has no libraries.
std::optional<Elf> readElf(std::istream& in);

} // namespace kompou::linuxpkg
