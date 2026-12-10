// A tool of the Linux build (porting/linux/common/Gui.cmake): writes the PNG images of an ICO (the root's
// src/res/kompou.ico) as <out dir>/<size>.png, the icons of kompou-gui's desktop file.
//
//   kompou_ico_png <ico> <out dir> <size>...
//
// Fails when one of the sizes asked for is not in the ICO as a PNG.
#include "IcoPng.h"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

int main(int argc, char** argv) {
    if (argc < 4) {
        std::fprintf(stderr, "usage: kompou_ico_png <ico> <out dir> <size>...\n");
        return 2;
    }
    std::ifstream in(argv[1], std::ios::binary);
    std::vector<unsigned char> ico((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (!in.good() && !in.eof()) {
        std::fprintf(stderr, "kompou_ico_png: cannot read %s\n", argv[1]);
        return 1;
    }
    auto images = kompou::gui::icoPngImages(ico.data(), ico.size());
    for (int i = 3; i < argc; ++i) {
        int size = std::atoi(argv[i]);
        const kompou::gui::IcoPng* found = nullptr;
        for (const auto& image : images)
            if (image.size == size) found = &image;
        if (!found) {
            std::fprintf(stderr, "kompou_ico_png: %s has no %dx%d PNG image\n", argv[1], size, size);
            return 1;
        }
        std::string path = std::string(argv[2]) + "/" + std::to_string(size) + ".png";
        std::ofstream out(path, std::ios::binary);
        out.write(reinterpret_cast<const char*>(found->data), std::streamsize(found->length));
        if (!out) {
            std::fprintf(stderr, "kompou_ico_png: cannot write %s\n", path.c_str());
            return 1;
        }
    }
    return 0;
}
