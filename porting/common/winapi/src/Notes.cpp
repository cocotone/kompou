// Win32 compatibility layer: the lines the layer writes to stderr (Internal.h). Each is written once per process.
#include "Internal.h"

#include <cstdio>
#include <mutex>
#include <set>
#include <string>

namespace winapi {

void noteOnce(const std::string& text) {
    static std::mutex m;
    static std::set<std::string> written;
    std::lock_guard<std::mutex> lock(m);
    if (written.insert(text).second) std::fprintf(stderr, "kompou: %s\n", text.c_str());
}

void unimplemented(const char* function, const char* phase) {
    noteOnce(std::string(function) + " is not implemented on " KOMPOU_PORTING_OS " yet (porting, " + phase + ")");
    SetLastError(ERROR_CALL_NOT_IMPLEMENTED);
}

} // namespace winapi
