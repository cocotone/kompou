// The demo program of extras/vcredist: one source, built four ways (tests/CMakeLists.txt):
//
//   vcrt-demo-md.exe     /MD     needs the VC++ runtime DLLs (vcruntime140.dll, msvcp140.dll, ...)
//   vcrt-demo-mt.exe     /MT     the runtime is linked into the program
//   vcrt-demo-omp.exe    /MD /openmp   needs vcomp140.dll too
//   vcrt-demo-debug.exe  /MDd    needs the debug DLLs, which may not be redistributed
//
// It prints how it was built and, for each VC++ runtime DLL it loaded, the DLL's path and file
// version, so a run shows whether the runtime came from System32 (the redistributable) or from the
// program's folder (app-local DLLs):
//
//   vcrt-demo: built with 14.52 (/MD), x64
//   runtime: vcruntime140.dll C:\Windows\System32\vcruntime140.dll 14.52.37029.0
//
// --self-test also uses std::string, an exception and std::mutex, and exits with 0 when they work.
// A program that cannot find its runtime DLLs does not start at all: Windows ends it with
// 0xC0000135 (STATUS_DLL_NOT_FOUND).
#include <windows.h>

#include <cstdio>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string>
#ifdef _OPENMP
#include <omp.h>
#endif

#pragma comment(lib, "version.lib")

namespace {

const char* RuntimeKind() {
#if defined(_DLL) && defined(_DEBUG)
  return "/MDd";
#elif defined(_DLL)
  return "/MD";
#elif defined(_DEBUG)
  return "/MTd";
#else
  return "/MT";
#endif
}

const char* Architecture() {
#if defined(_M_ARM64EC)
  return "arm64ec";
#elif defined(_M_ARM64)
  return "arm64";
#elif defined(_M_X64)
  return "x64";
#elif defined(_M_IX86)
  return "x86";
#else
  return "unknown";
#endif
}

std::string Utf8(const wchar_t* text) {
  int n = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  std::string s(n > 0 ? n - 1 : 0, '\0');
  if (n > 1) WideCharToMultiByte(CP_UTF8, 0, text, -1, s.data(), n, nullptr, nullptr);
  return s;
}

std::string FileVersion(const wchar_t* path) {
  DWORD ignored = 0;
  DWORD size = GetFileVersionInfoSizeW(path, &ignored);
  if (size == 0) return "?";
  std::string data(size, '\0');
  if (!GetFileVersionInfoW(path, 0, size, data.data())) return "?";
  VS_FIXEDFILEINFO* info = nullptr;
  UINT len = 0;
  if (!VerQueryValueW(data.data(), L"\\", reinterpret_cast<void**>(&info), &len) || !info) return "?";
  char text[64];
  std::snprintf(text, sizeof text, "%u.%u.%u.%u", HIWORD(info->dwFileVersionMS), LOWORD(info->dwFileVersionMS),
                HIWORD(info->dwFileVersionLS), LOWORD(info->dwFileVersionLS));
  return text;
}

void PrintRuntime() {
  const wchar_t* dlls[] = {L"vcruntime140.dll", L"vcruntime140_1.dll", L"msvcp140.dll", L"vcomp140.dll",
                           L"vcruntime140d.dll", L"vcruntime140_1d.dll", L"msvcp140d.dll", L"vcomp140d.dll"};
  int loaded = 0;
  for (const wchar_t* dll : dlls) {
    HMODULE module = GetModuleHandleW(dll);
    if (!module) continue;
    wchar_t path[MAX_PATH * 2] = {};
    GetModuleFileNameW(module, path, static_cast<DWORD>(sizeof path / sizeof path[0]));
    std::printf("runtime: %s %s %s\n", Utf8(dll).c_str(), Utf8(path).c_str(), FileVersion(path).c_str());
    loaded++;
  }
  if (loaded == 0) std::printf("runtime: none loaded (statically linked)\n");
}

int SelfTest() {
  int failures = 0;
  // std::string (msvcp140.dll with /MD)
  std::string text = "Kompou";
  text += " vcredist";
  if (text.find("vcredist") != 7) { std::printf("self-test: std::string FAILED\n"); failures++; }
  // C++ exceptions (vcruntime140.dll, and vcruntime140_1.dll on x64 and ARM64)
  try {
    throw std::runtime_error("expected");
  } catch (const std::exception& e) {
    if (std::strcmp(e.what(), "expected") != 0) { std::printf("self-test: exception FAILED\n"); failures++; }
  }
  // std::mutex: programs built with 14.40 or later need a runtime of 14.40 or later here.
  static std::mutex m;
  {
    std::lock_guard<std::mutex> lock(m);
  }
#ifdef _OPENMP
  long sum = 0;
#pragma omp parallel for reduction(+ : sum)
  for (int i = 1; i <= 1000; i++) sum += i;
  if (sum != 500500) { std::printf("self-test: OpenMP FAILED\n"); failures++; }
  std::printf("self-test: OpenMP with up to %d threads\n", omp_get_max_threads());
#endif
  std::printf("self-test: %s\n", failures ? "FAILED" : "passed");
  return failures ? 1 : 0;
}

}  // namespace

int main(int argc, char** argv) {
  std::printf("vcrt-demo: built with 14.%d (%s), %s\n", _MSC_VER % 100, RuntimeKind(), Architecture());
  PrintRuntime();
  if (argc > 1 && std::strcmp(argv[1], "--self-test") == 0) return SelfTest();
  return 0;
}
