// Tests of the replacement of src/core/Process.cpp (porting/common/src/core/Process.cpp):
// runProcess (with and without extra environment variables), findOnPath and executableDir.
//
//   kompou_process_tests <work dir>
#include "core/Diagnostics.h"
#include "core/Process.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#include <signal.h>
#include <sys/stat.h>

namespace fs = std::filesystem;
using namespace kompou;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        ++g_checks;                                                                       \
        if (!(cond)) {                                                                    \
            ++g_failures;                                                                 \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                 \
    } while (0)

#define CHECK_EQ(a, b)                                                                                \
    do {                                                                                              \
        ++g_checks;                                                                                   \
        auto va = (a);                                                                                \
        auto vb = (b);                                                                                \
        if (!(va == vb)) {                                                                            \
            ++g_failures;                                                                             \
            std::fprintf(stderr, "%s(%d): CHECK_EQ failed: %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                                             \
    } while (0)

fs::path g_work;
std::string g_argv0;

/// An executable shell script under the work directory.
std::string script(const std::string& name, const std::string& body) {
    auto p = g_work / name;
    std::ofstream(p, std::ios::binary) << "#!/bin/sh\n" << body;
    chmod(p.c_str(), 0755);
    return p.string();
}

/// The FatalError code of `fn`, or "" when it does not throw.
template <class F>
std::string errorCode(F fn) {
    try {
        fn();
    } catch (const FatalError& e) {
        return e.diag.code;
    }
    return {};
}

// --- runProcess: CreateProcessW with an application name --------------------------------------------------------

void test_run_process() {
    // stdout and stderr in one stream, the exit code.
    auto s = script("both.sh", "echo out\necho err >&2\nexit 3\n");
    auto r = runProcess(s, {});
    CHECK_EQ(r.exitCode, 3);
    CHECK_EQ(r.output, std::string("out\nerr\n"));

    // The arguments reach the program as they are: no quoting, no splitting, no expansion.
    auto args = script("args.sh", "for a in \"$@\"; do printf '[%s]' \"$a\"; done\n");
    r = runProcess(args, {"a b", "c\"d", "$HOME", "*", "", "e\\f"});
    CHECK_EQ(r.exitCode, 0);
    CHECK_EQ(r.output, std::string("[a b][c\"d][$HOME][*][][e\\f]"));

    // More output than a pipe holds.
    auto big = script("big.sh", "i=0\nwhile [ $i -lt 20000 ]; do echo 0123456789; i=$((i+1)); done\n");
    r = runProcess(big, {});
    CHECK_EQ(r.exitCode, 0);
    CHECK_EQ(r.output.size(), size_t(20000 * 11));

    // Killed by a signal: 128 + the signal, as the shell reports it.
    auto killed = script("killed.sh", "kill -TERM $$\n");
    r = runProcess(killed, {});
    CHECK_EQ(r.exitCode, 128 + SIGTERM);

    // Not found, not executable, a directory: KOMPOU0002 (CreateProcessW fails).
    CHECK_EQ(errorCode([] { runProcess((g_work / "missing").string(), {}); }), std::string("KOMPOU0002"));
    auto plain = g_work / "plain.txt";
    std::ofstream(plain) << "x\n";
    CHECK_EQ(errorCode([&] { runProcess(plain.string(), {}); }), std::string("KOMPOU0002"));
    CHECK_EQ(errorCode([] { runProcess(g_work.string(), {}); }), std::string("KOMPOU0002"));

    // Not searched on PATH (an application name is a path).
    CHECK_EQ(errorCode([] { runProcess("sh", {"-c", "true"}); }), std::string("KOMPOU0002"));
}

// --- runProcess with extra environment variables (the signing tools read secrets from there) -------------------

void test_environment() {
    auto show = script("env.sh", "printf '[%s][%s]' \"$KOMPOU_TEST_A\" \"$KOMPOU_TEST_B\"\n");
    setenv("KOMPOU_TEST_A", "parent", 1);
    unsetenv("KOMPOU_TEST_B");
    // Without overrides the child inherits the environment.
    auto r = runProcess(show, {});
    CHECK_EQ(r.output, std::string("[parent][]"));
    // An override replaces a variable and adds another; this process keeps its own values.
    r = runProcess(show, {}, {{"KOMPOU_TEST_A", "child"}, {"KOMPOU_TEST_B", "x y=z"}});
    CHECK_EQ(r.exitCode, 0);
    CHECK_EQ(r.output, std::string("[child][x y=z]"));
    CHECK_EQ(std::string(std::getenv("KOMPOU_TEST_A")), std::string("parent"));
    CHECK(std::getenv("KOMPOU_TEST_B") == nullptr);
    unsetenv("KOMPOU_TEST_A");
}

void test_find_on_path() {
    auto bin = g_work / "bin";
    fs::create_directories(bin);
    auto tool = bin / "kompou-test-tool";
    std::ofstream(tool) << "#!/bin/sh\necho tool \"$@\"\n";
    chmod(tool.c_str(), 0755);
    auto notExecutable = bin / "kompou-test-data";
    std::ofstream(notExecutable) << "x\n";
    fs::create_directories(bin / "kompou-test-dir");

    const char* old = std::getenv("PATH");
    std::string saved = old ? old : "";
    setenv("PATH", ("/kompou-no-such-dir:" + bin.string() + ":" + saved).c_str(), 1);

    CHECK_EQ(findOnPath("kompou-test-tool"), tool.string());
    CHECK_EQ(findOnPath("kompou-test-data"), std::string());
    CHECK_EQ(findOnPath("kompou-test-dir"), std::string());
    CHECK_EQ(findOnPath("kompou-no-such-program"), std::string());
    CHECK_EQ(findOnPath(""), std::string());
    // A name with '/' is a path, not searched.
    CHECK_EQ(findOnPath(tool.string()), tool.string());
    CHECK_EQ(findOnPath((bin / "kompou-test-data").string()), std::string());

    // An empty or relative PATH entry is the current directory, or below it: skipped.
    auto cwd = fs::current_path();
    fs::current_path(bin);
    for (const char* path : {"/kompou-no-such-dir:", ":/kompou-no-such-dir", ".", "../bin"}) {
        setenv("PATH", path, 1);
        CHECK_EQ(findOnPath("kompou-test-tool"), std::string());
    }
    fs::current_path(cwd);

    setenv("PATH", saved.c_str(), 1);
}

void test_executable_dir() {
    auto expected = fs::canonical(fs::absolute(fs::u8path(g_argv0))).parent_path();
    CHECK_EQ(fs::u8path(executableDir()), expected);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: kompou_process_tests <work dir>\n");
        return 2;
    }
    g_argv0 = argv[0];
    g_work = fs::absolute(fs::u8path(argv[1]));
    std::error_code ec;
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);

    const std::pair<const char*, void (*)()> tests[] = {
        {"run_process", test_run_process},
        {"environment", test_environment},
        {"find_on_path", test_find_on_path},
        {"executable_dir", test_executable_dir},
    };
    for (auto& [name, fn] : tests) {
        int before = g_failures;
        try {
            fn();
        } catch (const FatalError& e) {
            ++g_failures;
            std::fprintf(stderr, "  %s: %s\n", name, e.diag.message.c_str());
        } catch (const std::exception& e) {
            ++g_failures;
            std::fprintf(stderr, "  %s: %s\n", name, e.what());
        }
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
