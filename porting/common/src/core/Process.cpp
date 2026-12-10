// Replacement of src/core/Process.cpp for macOS / Linux: the
// functions of core/Process.h with posix_spawn, the PATH search of execvp and the path of the running executable.
// Like the root, nothing here goes through a shell: the signing tools (src/sign) get their arguments as an array.
#include "core/Process.h"

#include "core/Diagnostics.h"

#include <cerrno>
#include <cstring>
#include <filesystem>
#include <string>
#include <vector>

#include <fcntl.h>
#include <spawn.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

extern char** environ;

namespace fs = std::filesystem;

namespace kompou {

namespace {

/// A pipe whose descriptors are not inherited by other processes (the child gets the write end through dup2).
void makePipe(int fds[2]) {
#if defined(__linux__)
    if (pipe2(fds, O_CLOEXEC) == 0) return;
#else
    if (pipe(fds) == 0) {
        fcntl(fds[0], F_SETFD, FD_CLOEXEC);
        fcntl(fds[1], F_SETFD, FD_CLOEXEC);
        return;
    }
#endif
    throw FatalError("KOMPOU0001", std::string("pipe failed: ") + std::strerror(errno), "Out of system resources?");
}

/// Runs `path` with `argv` (argv[0] included), its stdout and stderr in one pipe, stdin inherited, and waits for it.
ProcessResult spawnAndWait(const std::string& path, const std::vector<std::string>& argv, const std::string& displayName,
                           const EnvironmentOverrides& overrides = {}) {
    int fds[2];
    makePipe(fds);
    posix_spawn_file_actions_t actions;
    posix_spawn_file_actions_init(&actions);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDOUT_FILENO);
    posix_spawn_file_actions_adddup2(&actions, fds[1], STDERR_FILENO);

    std::vector<char*> args;
    for (auto& a : argv) args.push_back(const_cast<char*>(a.c_str()));
    args.push_back(nullptr);
    // The environment of this process with the overrides applied (names compare exactly, as POSIX does).
    std::vector<std::string> vars;
    for (char** e = environ; e && *e; ++e) {
        std::string v = *e;
        bool replaced = false;
        for (auto& o : overrides)
            if (v.compare(0, o.first.size() + 1, o.first + "=") == 0) replaced = true;
        if (!replaced) vars.push_back(std::move(v));
    }
    for (auto& o : overrides) vars.push_back(o.first + "=" + o.second);
    std::vector<char*> envp;
    for (auto& v : vars) envp.push_back(const_cast<char*>(v.c_str()));
    envp.push_back(nullptr);
    pid_t pid = 0;
    int rc = posix_spawn(&pid, path.c_str(), &actions, nullptr, args.data(), overrides.empty() ? environ : envp.data());
    posix_spawn_file_actions_destroy(&actions);
    close(fds[1]);
    if (rc != 0) {
        close(fds[0]);
        throw FatalError("KOMPOU0002", "could not start " + displayName + " (" + std::strerror(rc) + ")",
                         "Check that the executable exists and is executable.");
    }

    ProcessResult r;
    char chunk[4096];
    for (;;) {
        ssize_t n = read(fds[0], chunk, sizeof chunk);
        if (n > 0) {
            r.output.append(chunk, size_t(n));
        } else if (n == 0 || errno != EINTR) {
            break;
        }
    }
    close(fds[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    if (WIFEXITED(status)) r.exitCode = WEXITSTATUS(status);
    else if (WIFSIGNALED(status)) r.exitCode = 128 + WTERMSIG(status);  // as the shell reports it
    return r;
}

bool isExecutableFile(const std::string& path) {
    struct stat st {};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && access(path.c_str(), X_OK) == 0;
}

} // namespace

ProcessResult runProcess(const std::string& exe, const std::vector<std::string>& args) {
    // As CreateProcessW with an application name: `exe` is a path (relative to the current directory), not searched
    // on PATH.
    std::vector<std::string> argv{exe};
    argv.insert(argv.end(), args.begin(), args.end());
    return spawnAndWait(exe, argv, exe);
}

ProcessResult runProcess(const std::string& exe, const std::vector<std::string>& args, const EnvironmentOverrides& env) {
    std::vector<std::string> argv{exe};
    argv.insert(argv.end(), args.begin(), args.end());
    return spawnAndWait(exe, argv, exe, env);
}

std::string findOnPath(const std::string& name) {
    if (name.empty()) return {};
    if (name.find('/') != std::string::npos) return isExecutableFile(name) ? name : std::string();
    // execvp's search: the directories of PATH in order, an empty entry being the current directory.
    const char* env = std::getenv("PATH");
    std::string path = env ? env : "/usr/bin:/bin";
    size_t start = 0;
    for (;;) {
        size_t end = path.find(':', start);
        std::string dir = path.substr(start, end == std::string::npos ? std::string::npos : end - start);
        std::string candidate = (dir.empty() ? std::string(".") : dir) + "/" + name;
        if (isExecutableFile(candidate)) return candidate;
        if (end == std::string::npos) return {};
        start = end + 1;
    }
}

std::string executableDir() {
    std::error_code ec;
#if defined(__APPLE__)
    uint32_t size = 0;
    _NSGetExecutablePath(nullptr, &size);
    std::string buf(size, '\0');
    if (_NSGetExecutablePath(buf.data(), &size) != 0) return {};
    buf.resize(std::strlen(buf.c_str()));
    fs::path exe = fs::canonical(fs::u8path(buf), ec);
    if (ec) exe = fs::u8path(buf);
#else
    fs::path exe = fs::read_symlink("/proc/self/exe", ec);
    if (ec) return {};
#endif
    return exe.parent_path().u8string();
}

} // namespace kompou
