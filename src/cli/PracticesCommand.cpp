// kompou practices: lists the practices Kompou finds (practice/Practices.h), and adds or removes the user's paths.
#include "cli/Commands.h"

#include "core/Text.h"
#include "practice/Practices.h"

#include <algorithm>
#include <cstdio>
#include <string>
#include <vector>

namespace kompou::cli {

namespace {

const char* kPracticesUsage =
    "usage: kompou practices [--path <file|folder>]... [--json]   list the practices and where they come from\n"
    "       kompou practices add <file|folder>...                 use your own practices from these paths too\n"
    "       kompou practices remove <file|folder>...              stop using paths added before\n";

int listPractices(const std::vector<std::string>& paths, bool json) {
    auto c = practice::load(paths);
    if (json) {
        printf("%s\n", practice::toJson(c).c_str());
        return c.problems.empty() ? 0 : 1;
    }
    size_t width = 0;
    for (const auto& p : c.practices) width = std::max(width, p.id.size());
    bool any = false, anyHidden = false;
    for (const auto& p : c.practices) {
        if (!p.hiddenBy.empty()) {
            anyHidden = true;
            continue;
        }
        any = true;
        printf("%-*s  %s\n", int(width), p.id.c_str(), p.titleEn.c_str());
        printf("%-*s  %s: %s\n", int(width), "", p.isVendor() ? "vendor" : practice::originName(p.origin), p.path.c_str());
    }
    if (!any) printf("No practices were found.\n");
    if (anyHidden) {
        printf("\nnot used (a practice with the same id comes first):\n");
        for (const auto& p : c.practices)
            if (!p.hiddenBy.empty())
                printf("  %s  %s: %s\n    instead: %s\n", p.id.c_str(), practice::originName(p.origin), p.path.c_str(),
                       p.hiddenBy.c_str());
    }
    printf("\nsearched, in this order:\n");
    for (const auto& pl : c.places) {
        std::string where = pl.path.empty() ? std::string("(not found next to kompou)") : pl.path;
        printf("  %-12s  %s%s\n", practice::originName(pl.origin), where.c_str(),
               pl.path.empty() || pl.exists ? "" : "  (does not exist)");
    }
    if (std::string f = practice::addedPathsFile(); !f.empty()) printf("added paths are kept in %s\n", f.c_str());
    fflush(stdout);
    for (const auto& pr : c.problems) fprintf(stderr, "warning: %s: %s\n", pr.path.c_str(), pr.message.c_str());
    return c.problems.empty() ? 0 : 1;
}

} // namespace

int cmdPractices(const std::vector<std::string>& in) {
    // in[0] is "practices".
    std::string action = in.size() > 1 && !startsWith(in[1], "-") ? in[1] : "list";
    size_t first = in.size() > 1 && !startsWith(in[1], "-") ? 2 : 1;
    if (action == "add" || action == "remove") {
        if (first >= in.size()) return fputs(kPracticesUsage, stderr), 2;
        int status = 0;
        for (size_t i = first; i < in.size(); ++i) {
            std::string error = action == "add" ? practice::addPath(in[i]) : practice::removePath(in[i]);
            if (!error.empty()) {
                fprintf(stderr, "kompou practices %s: %s\n", action.c_str(), error.c_str());
                status = 1;
            }
        }
        if (status == 0) printf("The added paths are kept in %s.\n", practice::addedPathsFile().c_str());
        return status;
    }
    if (action != "list") {
        fprintf(stderr, "kompou practices: unknown action '%s'\n%s", action.c_str(), kPracticesUsage);
        return 2;
    }
    std::vector<std::string> paths;
    bool json = false;
    for (size_t i = first; i < in.size(); ++i) {
        const std::string& arg = in[i];
        if (arg == "--json") {
            json = true;
        } else if (arg == "--path") {
            if (i + 1 >= in.size()) return fputs(kPracticesUsage, stderr), 2;
            paths.push_back(in[++i]);
        } else if (startsWith(arg, "--path=")) {
            paths.push_back(arg.substr(7));
        } else {
            fprintf(stderr, "kompou practices: unknown argument '%s'\n%s", arg.c_str(), kPracticesUsage);
            return 2;
        }
    }
    return listPractices(paths, json);
}

} // namespace kompou::cli
