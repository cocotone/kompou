#include "core/Process.h"

#include "core/Diagnostics.h"
#include "core/Text.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cwchar>
#include <filesystem>

namespace fs = std::filesystem;

namespace kompou {

namespace {

// Quoting rules of CommandLineToArgvW / the MSVC CRT.
std::wstring quoteArg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\"") == std::wstring::npos) return a;
    std::wstring out = L"\"";
    size_t backslashes = 0;
    for (wchar_t c : a) {
        if (c == L'\\') {
            ++backslashes;
        } else if (c == L'"') {
            out.append(backslashes * 2 + 1, L'\\');
            out += c;
            backslashes = 0;
        } else {
            out.append(backslashes, L'\\');
            out += c;
            backslashes = 0;
        }
    }
    out.append(backslashes * 2, L'\\');
    out += L'"';
    return out;
}

} // namespace

namespace {

/// The environment of this process with `overrides` applied (names compare case-insensitively, as Windows does),
/// as a CREATE_UNICODE_ENVIRONMENT block. Empty when there are no overrides (the child inherits the environment).
std::vector<wchar_t> environmentBlock(const EnvironmentOverrides& overrides) {
    std::vector<wchar_t> block;
    if (overrides.empty()) return block;
    std::vector<std::wstring> vars;
    if (wchar_t* env = GetEnvironmentStringsW()) {
        for (const wchar_t* p = env; *p; p += wcslen(p) + 1) vars.emplace_back(p);
        FreeEnvironmentStringsW(env);
    }
    for (auto& [name, value] : overrides) {
        std::wstring wname = widen(name);
        std::wstring prefix = wname + L"=";
        vars.erase(std::remove_if(vars.begin(), vars.end(),
                                  [&](const std::wstring& v) {
                                      // "=C:=C:\dir" entries start with '=': never a match.
                                      return v.size() >= prefix.size() &&
                                             CompareStringOrdinal(v.c_str(), int(prefix.size()), prefix.c_str(), int(prefix.size()), TRUE) == CSTR_EQUAL;
                                  }),
                   vars.end());
        vars.push_back(prefix + widen(value));
    }
    for (auto& v : vars) {
        block.insert(block.end(), v.begin(), v.end());
        block.push_back(0);
    }
    block.push_back(0);
    return block;
}

ProcessResult runRaw(const wchar_t* application, const std::wstring& cmd, const std::string& displayName,
                     const EnvironmentOverrides& overrides = {}) {
    SECURITY_ATTRIBUTES sa{sizeof sa, nullptr, TRUE};
    HANDLE readPipe = nullptr, writePipe = nullptr;
    if (!CreatePipe(&readPipe, &writePipe, &sa, 0))
        throw FatalError("KOMPOU0001", "CreatePipe failed", "Out of system resources?");
    SetHandleInformation(readPipe, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{sizeof si};
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = writePipe;
    si.hStdError = writePipe;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    PROCESS_INFORMATION pi{};
    std::vector<wchar_t> buf(cmd.begin(), cmd.end());
    buf.push_back(0);
    auto env = environmentBlock(overrides);
    DWORD flags = CREATE_NO_WINDOW | (env.empty() ? 0 : CREATE_UNICODE_ENVIRONMENT);
    BOOL ok = CreateProcessW(application, buf.data(), nullptr, nullptr, TRUE, flags, env.empty() ? nullptr : env.data(), nullptr,
                             &si, &pi);
    CloseHandle(writePipe);
    if (!ok) {
        CloseHandle(readPipe);
        throw FatalError("KOMPOU0002", "could not start " + displayName + " (error " + std::to_string(GetLastError()) + ")",
                         "Check that the executable exists and is not blocked.");
    }
    ProcessResult r;
    char chunk[4096];
    DWORD n = 0;
    while (ReadFile(readPipe, chunk, sizeof chunk, &n, nullptr) && n > 0) r.output.append(chunk, n);
    CloseHandle(readPipe);
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    r.exitCode = int(code);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return r;
}

} // namespace

ProcessResult runProcess(const std::string& exe, const std::vector<std::string>& args) {
    std::wstring cmd = quoteArg(widen(exe));
    for (auto& a : args) cmd += L" " + quoteArg(widen(a));
    auto app = widen(exe);
    return runRaw(app.c_str(), cmd, exe);
}

ProcessResult runProcess(const std::string& exe, const std::vector<std::string>& args, const EnvironmentOverrides& env) {
    std::wstring cmd = quoteArg(widen(exe));
    for (auto& a : args) cmd += L" " + quoteArg(widen(a));
    auto app = widen(exe);
    return runRaw(app.c_str(), cmd, exe, env);
}

std::string findOnPath(const std::string& name) {
    // Only the folders of PATH. SearchPathW and CreateProcessW also look in the current folder, which may hold files of
    // somebody else (a cloned repository): a program there is not the one the user installed.
    if (name.empty() || name.find_first_of("\\/:") != std::string::npos) return {};
    for (std::string dir : split(environmentVariable("PATH"), ';')) {
        dir = replaceAll(dir, "\"", "");
        if (dir.empty()) continue;
        auto folder = fs::u8path(dir);
        if (!folder.is_absolute()) continue;  // relative to the current folder
        auto file = folder / fs::u8path(name);
        DWORD attributes = GetFileAttributesW(file.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY)) return file.u8string();
    }
    return {};
}

std::string executableDir() {
    wchar_t buf[MAX_PATH * 4];
    DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
    return fs::path(std::wstring(buf, n)).parent_path().u8string();
}

std::string environmentVariable(const std::string& name) {
    std::wstring wname = widen(name);
    DWORD n = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (n == 0) return {};
    std::wstring value(n, L'\0');
    n = GetEnvironmentVariableW(wname.c_str(), value.data(), n);
    value.resize(n);
    return narrow(value);
}

namespace {

std::string knownFolder(const KNOWNFOLDERID& id) {
    PWSTR path = nullptr;
    std::string result;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DEFAULT, nullptr, &path)) && path) result = narrow(path);
    CoTaskMemFree(path);
    return result;
}

} // namespace

std::string documentsFolder() {
    std::string docs = knownFolder(FOLDERID_Documents);
    return docs.empty() ? knownFolder(FOLDERID_Profile) : docs;
}

std::string userSettingsFolder() {
    return knownFolder(FOLDERID_RoamingAppData);
}

} // namespace kompou
