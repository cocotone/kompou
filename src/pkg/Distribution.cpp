#include "pkg/Distribution.h"

#include <functional>
#include <set>
#include <utility>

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

/// What the installer script has to know of a choice whose package leaves a receipt.
struct Installable {
    std::string choice, package;
    std::vector<std::string> previous;  // packages of earlier releases that count as this one
};

/// The script of the choices.
///
/// startSelected: when one of them is installed, those that are installed are selected, so that an upgrade changes every
/// feature that is there and adds none that the user left out; else the ones of the definition. Without it, a feature
/// that is not selected by default would stay at the old release. packageUpgradeAction knows only the receipts of the
/// computer, not those of the home folder (`home`), and only those of the packages of this release: the script looks for
/// the files of the others.
/// selectedWith: a choice that is needed by others is selected with them.
/// allSelected: what removes a feature of an earlier release is selected with all features that it became.
std::string choicesScript(const std::vector<Installable>& packages, bool computer, bool home) {
    std::string list, previous;
    for (auto& p : packages) {
        list += (list.empty() ? "\"" : ", \"") + p.choice + "\": \"" + p.package + "\"";
        std::string ids;
        for (auto& id : p.previous) ids += (ids.empty() ? "\"" : ", \"") + id + "\"";
        if (!ids.empty()) previous += (previous.empty() ? "\"" : ", \"") + p.choice + "\": [" + ids + "]";
    }
    std::string paths;
    if (computer) paths = "system.files.fileExistsAtPath(\"/private/var/db/receipts/\" + previous[i] + \".bom\")";
    if (home)
        paths += std::string(paths.empty() ? "" : " ||\n            ") +
                 "system.files.fileExistsAtPath(system.env.HOME + \"/Library/Receipts/\" + previous[i] + \".bom\")";
    return "    <script><![CDATA[\n"
           "var packages = {" + list + "};\n" +
           (previous.empty() ? "" : "var previousPackages = {" + previous + "};\n") +
           "function isInstalled(id) {\n"
           "    var action = choices[id].packageUpgradeAction;\n"
           "    if (action == \"installed\" || action == \"upgrade\" || action == \"downgrade\" || action == \"mixed\") return true;\n" +
           (previous.empty() ? ""
                             : "    var previous = previousPackages[id] || [];\n"
                               "    for (var i = 0; i < previous.length; i++)\n"
                               "        if (" + paths + ") return true;\n") +
           (home ? "    return system.files.fileExistsAtPath(system.env.HOME + \"/Library/Receipts/\" + packages[id] + \".bom\");\n"
                 : "    return false;\n") +
           "}\n"
           "function startSelected(byDefault) {\n"
           "    try {\n"
           "        for (var id in packages)\n"
           "            if (isInstalled(id)) return isInstalled(my.choice.id);\n"
           "    } catch (e) {\n"
           "        system.log(\"startSelected: \" + e);\n"
           "    }\n"
           "    return byDefault;\n"
           "}\n"
           "function selectedWith(ids) {\n"
           "    for (var i = 0; i < ids.length; i++)\n"
           "        if (choices[ids[i]].selected) return true;\n"
           "    return my.choice.selected;\n"
           "}\n" +
           (previous.empty() ? ""
                             : "function allSelected(ids) {\n"
                               "    for (var i = 0; i < ids.length; i++)\n"
                               "        if (!choices[ids[i]].selected) return false;\n"
                               "    return true;\n"
                               "}\n") +
           "]]></script>\n";
}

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
    const bool postinstall = !c.postinstall.empty() || !c.postinstallData.empty() || !c.previous.empty();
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

    std::set<std::string> receipts;  // a package without a payload leaves none
    for (auto& c : p.packages)
        if (!c.payload.empty()) receipts.insert(c.identifier);
    auto leavesReceipt = [&](const Choice& c) { return !c.packages.empty() && receipts.count(c.packages[0]) != 0; };
    size_t visible = 0;
    std::vector<Installable> installable;
    std::function<void(const std::vector<Choice>&)> count = [&](const std::vector<Choice>& cs) {
        for (auto& c : cs) {
            if (c.visible) ++visible;
            if (leavesReceipt(c)) installable.push_back({c.id, c.packages[0], c.previous});
            count(c.children);
        }
    };
    count(p.choices);
    // The choices that can be another way than by default: those that the user can change, and the hidden ones that are not
    // selected (the command line can). A required or hidden feature that is new in this release is installed.
    auto followsInstalled = [&](const Choice& c) {
        return c.enabled && leavesReceipt(c) && (c.visible || c.ofFeature ? visible > 1 : !c.selected);
    };
    // One that is always selected needs no expression.
    auto followsOthers = [](const Choice& c) { return !c.neededBy.empty() && (c.enabled || !c.selected); };
    bool script = false;
    std::function<void(const std::vector<Choice>&)> needScript = [&](const std::vector<Choice>& cs) {
        for (auto& c : cs) {
            script = script || followsInstalled(c) || followsOthers(c) || !c.selectedWithAll.empty();
            needScript(c.children);
        }
    };
    needScript(p.choices);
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

    if (script) x += choicesScript(installable, p.localSystem, p.currentUserHome);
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
             "\" start_selected=\"" +
             (followsInstalled(c) ? std::string("startSelected(") + boolText(c.selected) + ")" : boolText(c.selected)) + "\"";
        auto selected = [&](const char* function, const std::vector<std::string>& others) {
            std::string ids;
            for (auto& id : others) ids += (ids.empty() ? "'" : ", '") + id + "'";
            x += std::string(" selected=\"") + function + "([" + esc(ids) + "])\"";
        };
        if (followsOthers(c)) selected("selectedWith", c.neededBy);
        if (!c.selectedWithAll.empty()) selected("allSelected", c.selectedWithAll);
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
