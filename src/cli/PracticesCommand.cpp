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

int cmdPractices(const ParsedArgs& a) {
    const std::string action = a.positional.empty() ? "list" : a.positional[0];
    if (action == "add" || action == "remove") {
        if (a.positional.size() < 2) return usageError("practices", "give the file or folder to " + action);
        if (!a.options.empty()) return usageError("practices", action + " takes no options");
        int status = 0;
        for (size_t i = 1; i < a.positional.size(); ++i) {
            const std::string& path = a.positional[i];
            std::string error = action == "add" ? practice::addPath(path) : practice::removePath(path);
            if (!error.empty()) {
                fprintf(stderr, "kompou practices %s: %s\n", action.c_str(), error.c_str());
                status = 1;
            }
        }
        if (status == 0) printf("The added paths are kept in %s.\n", practice::addedPathsFile().c_str());
        return status;
    }
    if (action != "list") return usageError("practices", "unknown action '" + action + "'");
    if (a.positional.size() > 1) return usageError("practices", "unexpected argument '" + a.positional[1] + "'");
    return listPractices(a.all("--path"), a.has("--json"));
}

} // namespace kompou::cli
