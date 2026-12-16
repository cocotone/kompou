// kompou targets: lists what `kompou build --target` takes, and whether this kompou can build it (the macOS targets
// are compiled in only with KOMPOU_EXPERIMENTAL_MACOS, pipeline/BuildPipeline.h).
#include "cli/Commands.h"

#include "core/JsonWriter.h"
#include "pipeline/BuildPipeline.h"

#include <cstdio>
#include <string>
#include <vector>

namespace kompou::cli {

namespace {

using pipeline::Target;

struct TargetInfo {
    Target target;
    const char* description;
    bool experimental;
    bool available;
};

constexpr Target kDefaultTarget = Target::Msi;

constexpr TargetInfo kTargets[] = {
    {Target::Msi, "Windows Installer package", false, true},
    {Target::Pkg, "macOS installer package", true, pipeline::kMacosTargets},
    {Target::Dmg, "macOS disk image with the installer package", true, pipeline::kMacosTargets},
};

std::string targetsJson() {
    JsonWriter w;
    w.beginObject();
    w.key("targets").beginArray();
    for (const auto& t : kTargets) {
        w.beginObject();
        w.field("name", pipeline::targetName(t.target));
        w.field("description", t.description);
        w.field("default", t.target == kDefaultTarget);
        w.field("experimental", t.experimental);
        w.field("available", t.available);
        w.endObject();
    }
    w.endArray();
    w.endObject();
    return w.str();
}

} // namespace

int cmdTargets(const std::vector<std::string>& args) {
    // args[0] is "targets".
    bool json = false;
    for (size_t i = 1; i < args.size(); ++i) {
        if (args[i] == "--json") {
            json = true;
        } else {
            fprintf(stderr, "kompou targets: unknown argument '%s'\nusage: kompou targets [--json]\n", args[i].c_str());
            return 2;
        }
    }
    if (json) {
        printf("%s\n", targetsJson().c_str());
        return 0;
    }
    for (const auto& t : kTargets) {
        std::string notes;
        auto note = [&](const char* text) { notes += (notes.empty() ? "" : ", ") + std::string(text); };
        if (t.target == kDefaultTarget) note("default");
        if (t.experimental) note("experimental");
        if (!t.available) note("not in this build");
        printf("%s  %s%s\n", pipeline::targetName(t.target), t.description, notes.empty() ? "" : (" (" + notes + ")").c_str());
    }
    return 0;
}

} // namespace kompou::cli
