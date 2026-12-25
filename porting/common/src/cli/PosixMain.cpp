// The entry point of kompou on macOS / Linux: converts the arguments to wide strings and calls the root's wmain()
// (src/cli/main.cpp, compiled unchanged).
//
// The arguments are taken as UTF-8, which is what macOS and Linux terminals pass; invalid sequences become U+FFFD,
// as MultiByteToWideChar does.
//
// `kompou inspect --target <profile>` (or `--target=<profile>`, anywhere after the command) selects the target environment
// profile the layer answers the system questions of `inspect` from (kompou_target.h) and is taken out before
// wmain() sees the arguments: the root's parser does not know it. win11-x64 is the default.
// The --target of the other commands (msi, pkg or dmg) is the root's.
#include "core/Text.h"

#include <kompou_target.h>

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv);

namespace {

int unknownTarget(const char* name) {
    size_t count = 0;
    auto names = winapi_target_profiles(&count);
    std::string list;
    for (size_t i = 0; i < count; ++i) list += std::string(i ? ", " : "") + names[i];
    std::fprintf(stderr, "kompou inspect: --target: %s (the profiles: %s)\n",
                 name ? (std::string("unknown profile '") + name + "'").c_str() : "a profile name is needed", list.c_str());
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    std::vector<std::wstring> wide;
    wide.reserve(size_t(argc));
    const bool inspect = argc > 1 && std::strcmp(argv[1], "inspect") == 0;
    for (int i = 0; i < argc; ++i) {
        if (inspect && std::strcmp(argv[i], "--target") == 0) {
            if (i + 1 >= argc) return unknownTarget(nullptr);
            if (!winapi_set_target_profile(argv[++i])) return unknownTarget(argv[i]);
            continue;
        }
        if (inspect && std::strncmp(argv[i], "--target=", 9) == 0) {
            if (!winapi_set_target_profile(argv[i] + 9)) return unknownTarget(argv[i] + 9);
            continue;
        }
        wide.push_back(kompou::widen(argv[i]));
    }
    argc = int(wide.size());
    std::vector<wchar_t*> pointers;
    pointers.reserve(size_t(argc) + 1);
    for (auto& w : wide) pointers.push_back(w.data());
    pointers.push_back(nullptr);
    return wmain(argc, pointers.data());
}
