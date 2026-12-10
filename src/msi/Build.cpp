#include "msi/Build.h"

#include "msi/Cabinet.h"
#include "msi/Dump.h"
#include "msi/Lower.h"
#include "msi/Writer.h"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <exception>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

namespace fs = std::filesystem;

namespace kompou::msi {

bool buildMsi(const ir::Package& pkg, const BuildOptions& opt, Diagnostics& diags) {
    auto work = fs::temp_directory_path() /
                ("kompou-build-" + std::to_string(GetCurrentProcessId()) + "-" + std::to_string(GetTickCount64()));
    fs::create_directories(work);
    struct Cleanup {
        fs::path p;
        bool keep;
        ~Cleanup() {
            std::error_code ec;
            if (!keep) fs::remove_all(p, ec);
        }
    } cleanup{work, opt.keepWorkDir};

    try {
        LowerOptions lo;
        lo.workDir = work.u8string();
        lo.caHostDll = opt.caHostDll;
        LowerResult lr;
        if (!lower(pkg, lo, lr, diags)) return false;

        auto outDir = fs::u8path(opt.outputPath).parent_path();
        if (outDir.empty()) outDir = fs::current_path();
        auto placeNextToPackage = [&](const fs::path& from, const std::string& relative) {
            auto to = outDir / fs::u8path(relative);
            std::error_code ec;
            fs::create_directories(to.parent_path(), ec);
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            if (ec)
                throw FatalError("KOMPOU4007", "could not write " + to.u8string() + ": " + ec.message(),
                                 "Check that the output folder is writable and the file is not in use.");
            if (opt.extraOutputs) opt.extraOutputs->push_back(to.u8string());
        };

        // MSZIP in cabinet.dll compresses about 2 MB/s, so the cabinets are built in parallel, one
        // per thread. How the files are split does not depend on the machine.
        {
            std::atomic<size_t> next{0};
            std::exception_ptr failure;
            std::mutex failureLock;
            auto worker = [&] {
                for (size_t i; (i = next++) < lr.cabinets.size();) {
                    try {
                        buildCabinet((work / fs::u8path(lr.cabinets[i].name)).u8string(), lr.cabinets[i].entries,
                                     pkg.media.compression);
                    } catch (...) {
                        std::lock_guard<std::mutex> lock(failureLock);
                        if (!failure) failure = std::current_exception();
                        next = lr.cabinets.size();
                    }
                }
            };
            size_t threads = std::min<size_t>(lr.cabinets.size(), std::max(1u, std::thread::hardware_concurrency()));
            std::vector<std::thread> pool;
            for (size_t t = 1; t < threads; ++t) pool.emplace_back(worker);
            worker();
            for (auto& t : pool) t.join();
            if (failure) std::rethrow_exception(failure);
        }

        if (!lr.embedCabinets && opt.beforeWrite && !lr.cabinets.empty()) {
            std::vector<std::string> paths;
            for (auto& cab : lr.cabinets) paths.push_back((work / fs::u8path(cab.name)).u8string());
            if (!opt.beforeWrite(paths, lr.db)) return false;
        }

        uint64_t embedded = 0;
        for (auto& cab : lr.cabinets) {
            auto path = work / fs::u8path(cab.name);
            if (lr.embedCabinets) {
                embedded += fs::file_size(path);
                lr.db.streams.emplace_back(cab.name, path.u8string());
            } else {
                placeNextToPackage(path, cab.name);
            }
        }
        // A package is a structured storage file, which cannot exceed 2 GB.
        if (embedded > 0x7FFFFFFFull - 64ull * 1024 * 1024)
            throw FatalError("KOMPOU4006",
                             "the embedded cabinets take " + std::to_string(embedded / (1024 * 1024)) +
                                 " MB; a package cannot exceed 2 GB",
                             "Use media: { layout: \"external\" } to write the cabinets next to the .msi.");
        for (auto& f : lr.layoutFiles) placeNextToPackage(fs::u8path(f.sourcePath), f.relativePath);

        writeDatabase(lr.db, opt.outputPath, diags);
        if (diags.hasErrors()) return false;

        if (!opt.dumpTablesPath.empty()) {
            auto json = dumpTablesJson(opt.outputPath);
            auto path = fs::u8path(opt.dumpTablesPath);
            std::error_code ec;
            if (path.has_parent_path()) fs::create_directories(path.parent_path(), ec);
            std::ofstream f(path, std::ios::binary);
            f << json;
            if (!f)
                throw FatalError("KOMPOU4007", "could not write " + opt.dumpTablesPath, "Check the --dump-tables path.");
        }
    } catch (const FatalError& e) {
        diags.add(e.diag);
        return false;
    } catch (const std::exception& e) {
        diags.error("KOMPOU9000", "", std::string("unexpected error: ") + e.what(),
                    "This is likely a bug in Kompou; please report it with your definition.");
        return false;
    }
    return true;
}

} // namespace kompou::msi
