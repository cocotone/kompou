// kompou-gui on Linux: the PNG images of the root's src/res/kompou.ico, whose every size is stored as a PNG. Native.cpp
// gives them to the window (the ICO is embedded in kompou-gui); gui/IcoPng.cpp, a tool of the build, writes them as
// the icons of the desktop file (share/icons/hicolor/<size>/apps/kompou-gui.png).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace kompou::gui {

struct IcoPng {
    int size = 0;                          // width = height, in pixels
    const unsigned char* data = nullptr;   // the PNG file, inside the ICO
    std::size_t length = 0;
};

/// The images of an ICO that are PNG files (each one whole inside the ICO), in the ICO's order. Empty when the data is
/// not an ICO; images stored as bitmaps are left out.
inline std::vector<IcoPng> icoPngImages(const unsigned char* ico, std::size_t length) {
    auto u16 = [&](std::size_t at) { return std::uint32_t(ico[at] | ico[at + 1] << 8); };
    auto u32 = [&](std::size_t at) { return u16(at) | u16(at + 2) << 16; };
    std::vector<IcoPng> out;
    if (length < 6 || u16(0) != 0 || u16(2) != 1) return out;
    std::size_t count = u16(4);
    if (length < 6 + 16 * count) return out;
    static const unsigned char png[] = {0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n'};
    for (std::size_t i = 0; i < count; ++i) {
        std::size_t entry = 6 + 16 * i;
        std::size_t size = ico[entry] ? ico[entry] : 256;  // 0 is 256
        std::size_t bytes = u32(entry + 8), offset = u32(entry + 12);
        if (offset > length || bytes > length - offset || bytes < sizeof png) continue;
        bool isPng = true;
        for (std::size_t k = 0; k < sizeof png; ++k) isPng = isPng && ico[offset + k] == png[k];
        if (isPng) out.push_back({int(size), ico + offset, bytes});
    }
    return out;
}

} // namespace kompou::gui
