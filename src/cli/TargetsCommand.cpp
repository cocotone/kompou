// kompou targets: lists what `kompou build --target` takes, and whether this kompou can build it (the macOS targets
// are compiled in only with KOMPOU_MACOS_TARGETS, pipeline/BuildPipeline.h).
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
    bool available;
};

constexpr Target kDefaultTarget = Target::Msi;

constexpr TargetInfo kTargets[] = {
    {Target::Msi, "Windows Installer package", true},
    {Target::Pkg, "macOS installer package", pipeline::kMacosTargets},
    {Target::Dmg, "macOS disk image with the installer package", pipeline::kMacosTargets},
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
        w.field("experimental", false);  // no target is now; the field stays for its readers (docs/compatibility.md)
        w.field("available", t.available);
        w.endObject();
    }
    w.endArray();
    w.endObject();
    return w.str();
}

} // namespace

int cmdTargets(const ParsedArgs& a) {
    if (a.has("--json")) {
        printf("%s\n", targetsJson().c_str());
        return 0;
    }
    for (const auto& t : kTargets) {
        std::string notes;
        auto note = [&](const char* text) { notes += (notes.empty() ? "" : ", ") + std::string(text); };
        if (t.target == kDefaultTarget) note("default");
        if (!t.available) note("not in this build");
        printf("%s  %s%s\n", pipeline::targetName(t.target), t.description, notes.empty() ? "" : (" (" + notes + ")").c_str());
    }
    return 0;
}

} // namespace kompou::cli
