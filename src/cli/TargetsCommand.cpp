// kompou targets: lists what `kompou build --target` takes, and whether this kompou can build it (the macOS and
// Linux targets are compiled in only with KOMPOU_MACOS_TARGETS and KOMPOU_LINUX_TARGETS, pipeline/BuildPipeline.h).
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
};

constexpr Target kDefaultTarget = Target::Msi;

constexpr TargetInfo kDescriptions[] = {
    {Target::Msi, "Windows Installer package"},
    {Target::Pkg, "macOS installer package"},
    {Target::Dmg, "macOS disk image with the installer package"},
    {Target::Deb, "package for Debian and Ubuntu"},
    {Target::Rpm, "package for Fedora, RHEL and openSUSE"},
};

std::string targetsJson() {
    JsonWriter w;
    w.beginObject();
    w.key("targets").beginArray();
    for (const auto& t : kDescriptions) {
        w.beginObject();
        w.field("name", pipeline::targetName(t.target));
        w.field("description", t.description);
        w.field("default", t.target == kDefaultTarget);
        w.field("experimental", pipeline::isExperimental(t.target));
        w.field("available", pipeline::hasTarget(t.target));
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
    for (const auto& t : kDescriptions) {
        std::string notes;
        auto note = [&](const char* text) { notes += (notes.empty() ? "" : ", ") + std::string(text); };
        if (t.target == kDefaultTarget) note("default");
        if (pipeline::isExperimental(t.target)) note("experimental");
        if (!pipeline::hasTarget(t.target)) note("not in this build");
        printf("%s  %s%s\n", pipeline::targetName(t.target), t.description, notes.empty() ? "" : (" (" + notes + ")").c_str());
    }
    return 0;
}

} // namespace kompou::cli
