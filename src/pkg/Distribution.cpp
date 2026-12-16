#include "pkg/Distribution.h"

#include <functional>

namespace kompou::pkg {

namespace {

std::string esc(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += c;
        }
    }
    return out;
}

const char* boolText(bool b) { return b ? "true" : "false"; }

const char* kHeader = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n";

} // namespace

std::string packageInfo(const Product& p, const ComponentPackage& c) {
    std::string x = kHeader;
    bool homeOnly = p.currentUserHome && !p.localSystem;
    x += "<pkg-info format-version=\"2\" identifier=\"" + esc(c.identifier) + "\" version=\"" + esc(p.version) +
         "\" install-location=\"/\" auth=\"" + (homeOnly ? "none" : "root") +
         "\" relocatable=\"false\" overwrite-permissions=\"false\" postinstall-action=\"none\" generator-version=\"" +
         esc(p.generator) + "\">\n";
    if (!c.payload.empty())
        x += "    <payload numberOfFiles=\"" + std::to_string(c.payload.size()) + "\" installKBytes=\"" +
             std::to_string(c.installKBytes) + "\"/>\n";
    const bool postinstall = !c.postinstall.empty() || !c.postinstallData.empty();
    if (!c.preinstall.empty() || postinstall) {
        x += "    <scripts>\n";
        if (!c.preinstall.empty()) x += "        <preinstall file=\"./preinstall\"/>\n";
        if (postinstall) x += "        <postinstall file=\"./postinstall\"/>\n";
        x += "    </scripts>\n";
    }
    x += "</pkg-info>\n";
    return x;
}

std::string distribution(const Product& p) {
    std::string x = kHeader;
    x += "<installer-gui-script minSpecVersion=\"2\">\n";
    x += "    <title>" + esc(p.title) + "</title>\n";

    size_t visible = 0;
    std::function<void(const std::vector<Choice>&)> count = [&](const std::vector<Choice>& cs) {
        for (auto& c : cs) {
            if (c.visible) ++visible;
            count(c.children);
        }
    };
    count(p.choices);
    x += std::string("    <options customize=\"") + (visible > 1 ? "allow" : "never") +
         "\" require-scripts=\"false\" hostArchitectures=\"" + esc(p.hostArchitectures) + "\"/>\n";
    x += std::string("    <domains enable_anywhere=\"false\" enable_currentUserHome=\"") + boolText(p.currentUserHome) +
         "\" enable_localSystem=\"" + boolText(p.localSystem) + "\"/>\n";
    if (!p.minimumSystemVersion.empty())
        x += "    <volume-check>\n        <allowed-os-versions>\n            <os-version min=\"" + esc(p.minimumSystemVersion) +
             "\"/>\n        </allowed-os-versions>\n    </volume-check>\n";
    for (auto& r : p.resources) {
        x += "    <" + r.element + " file=\"" + esc(r.name) + "\"";
        if (r.element == "background") x += " alignment=\"bottomleft\" scaling=\"proportional\"";
        x += "/>\n";
    }

    x += "    <choices-outline>\n";
    std::function<void(const Choice&, int)> line = [&](const Choice& c, int depth) {
        std::string indent(size_t(depth) * 4, ' ');
        if (c.children.empty()) {
            x += indent + "<line choice=\"" + esc(c.id) + "\"/>\n";
            return;
        }
        x += indent + "<line choice=\"" + esc(c.id) + "\">\n";
        for (auto& child : c.children) line(child, depth + 1);
        x += indent + "</line>\n";
    };
    for (auto& c : p.choices) line(c, 2);
    x += "    </choices-outline>\n";

    std::function<void(const Choice&)> choice = [&](const Choice& c) {
        x += "    <choice id=\"" + esc(c.id) + "\"";
        if (!c.title.empty()) x += " title=\"" + esc(c.title) + "\"";
        if (!c.description.empty()) x += " description=\"" + esc(c.description) + "\"";
        x += std::string(" start_visible=\"") + boolText(c.visible) + "\" start_enabled=\"" + boolText(c.enabled) +
             "\" start_selected=\"" + boolText(c.selected) + "\"";
        if (c.packages.empty()) {
            x += "/>\n";
        } else {
            x += ">\n";
            for (auto& id : c.packages) x += "        <pkg-ref id=\"" + esc(id) + "\"/>\n";
            x += "    </choice>\n";
        }
        for (auto& child : c.children) choice(child);
    };
    for (auto& c : p.choices) choice(c);

    for (auto& c : p.packages)
        x += "    <pkg-ref id=\"" + esc(c.identifier) + "\" version=\"" + esc(p.version) + "\" installKBytes=\"" +
             std::to_string(c.installKBytes) + "\" onConclusion=\"none\">#" + esc(c.fileName) + "</pkg-ref>\n";
    x += "    <product id=\"" + esc(p.identifier) + "\" version=\"" + esc(p.version) + "\"/>\n";
    x += "</installer-gui-script>\n";
    return x;
}

} // namespace kompou::pkg
