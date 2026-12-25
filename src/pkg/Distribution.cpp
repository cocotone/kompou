#include "pkg/Distribution.h"

#include "core/Text.h"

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
/// leftOut: what removes a feature that the user cleared, or one of an earlier release when one of the features that it
/// became is cleared. Not when startSelected may have selected the ones of the definition: then nobody cleared them.
std::string choicesScript(const std::vector<Installable>& packages, bool computer, bool home, bool leftOut) {
    std::string list, previous;
    for (auto& p : packages) {
        list += (list.empty() ? "\"" : ", \"") + p.choice + "\": \"" + p.package + "\"";
        std::string ids;
        for (auto& id : p.previous) ids += (ids.empty() ? "\"" : ", \"") + id + "\"";
        if (!ids.empty()) previous += (previous.empty() ? "\"" : ", \"") + p.choice + "\": [" + ids + "]";
    }
    std::string paths;
    if (computer) paths = "system.files.fileExistsAtPath(\"/private/var/db/receipts/\" + id + \".bom\")";
    if (home)
        paths += std::string(paths.empty() ? "" : " ||\n        ") +
                 "system.files.fileExistsAtPath(system.env.HOME + \"/Library/Receipts/\" + id + \".bom\")";
    return "var packages = {" + list + "};\n" +
           (previous.empty() ? "" : "var previousPackages = {" + previous + "};\n") +
           (previous.empty() && !leftOut ? ""
                                         : "function hasReceipt(id) {\n"
                                           "    return " + paths + ";\n"
                                           "}\n") +
           "function isInstalled(id) {\n"
           "    var action = choices[id].packageUpgradeAction;\n"
           "    if (action == \"installed\" || action == \"upgrade\" || action == \"downgrade\" || action == \"mixed\") return true;\n" +
           (previous.empty() ? ""
                             : "    var previous = previousPackages[id] || [];\n"
                               "    for (var i = 0; i < previous.length; i++)\n"
                               "        if (hasReceipt(previous[i])) return true;\n") +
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
           (previous.empty() && !leftOut ? ""
                                         : "function allSelected(ids) {\n"
                                           "    for (var i = 0; i < ids.length; i++)\n"
                                           "        if (!choices[ids[i]].selected) return false;\n"
                                           "    return true;\n"
                                           "}\n") +
           (!leftOut ? ""
                     : "function leftOut(id, ids) {\n"
                       "    try {\n"
                       "        for (var other in packages) isInstalled(other);\n"
                       "        for (var i = 0; i < ids.length; i++)\n"
                       "            if (!isInstalled(ids[i])) return false;\n"
                       "        return hasReceipt(id) && !allSelected(ids);\n"
                       "    } catch (e) {\n"
                       "        return false;\n"
                       "    }\n"
                       "}\n");
}

/// `s` as a string of JavaScript in a CDATA section.
std::string jsString(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        switch (c) {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': break;
        case '>': out += "\\x3E"; break;  // not "]]>"
        default: out += c;
        }
    }
    return out + "\"";
}

/// A text of `p` in a script: in a package with several languages, it is the key of the one that Installer shows.
std::string shown(const Product& p, const std::string& text) {
    return p.languages.empty() ? jsString(text) : "system.localizedString(" + jsString(text) + ")";
}

/// The script of the check before the installation, isNotOlder(): whether no package of `p` is on the Mac in a newer version.
/// No script knows yet whether the user will install for the computer or into the home folder, so it looks into both.
std::string versionScript(const Product& p, const std::set<std::string>& receipts) {
    std::string ids, folders;
    for (auto& id : receipts) ids += (ids.empty() ? "\"" : ", \"") + id + "\"";
    if (p.localSystem) folders = "\"/private/var/db/receipts/\"";
    if (p.currentUserHome) folders += std::string(folders.empty() ? "" : ", ") + "system.env.HOME + \"/Library/Receipts/\"";
    return "function isNotOlder() {\n"
           "    var ids = [" + ids + "];\n"
           "    var folders = [" + folders + "];\n"
           "    try {\n"
           "        for (var f = 0; f < folders.length; f++)\n"
           "            for (var i = 0; i < ids.length; i++) {\n"
           "                if (!system.files.fileExistsAtPath(folders[f] + ids[i] + \".bom\")) continue;\n"
           "                var receipt = system.files.plistAtPath(folders[f] + ids[i] + \".plist\");\n"
           "                if (!receipt || system.compareVersions(receipt.PackageVersion, " + jsString(p.version) + ") <= 0) continue;\n"
           "                system.log(ids[i] + \" is installed in version \" + receipt.PackageVersion);\n"
           "                my.result.type = \"Fatal\";\n"
           "                my.result.title = " + shown(p, p.title) + " + \" \" + receipt.PackageVersion;\n"
           "                my.result.message = " + shown(p, p.newerMessage) + ";\n"
           "                return false;\n"
           "            }\n"
           "    } catch (e) {\n"
           "        system.log(\"isNotOlder: \" + e);\n"
           "    }\n"
           "    return true;\n"
           "}\n";
}

/// The script of the check before an uninstaller for either domain, isFound(): it says where the product is, when that is not
/// only for the computer, the destination that Installer offers first. A script cannot choose the destination.
std::string foundScript(const Product& p) {
    std::string ids;
    for (auto& id : p.removes) ids += (ids.empty() ? "\"" : ", \"") + id + "\"";
    return "function isFound() {\n"
           "    var ids = [" + ids + "];\n"
           "    var computer = false, home = false;\n"
           "    try {\n"
           "        for (var i = 0; i < ids.length; i++) {\n"
           "            computer = computer || system.files.fileExistsAtPath(\"/private/var/db/receipts/\" + ids[i] + \".bom\");\n"
           "            home = home || system.files.fileExistsAtPath(system.env.HOME + \"/Library/Receipts/\" + ids[i] + \".bom\");\n"
           "        }\n"
           "    } catch (e) {\n"
           "        system.log(\"isFound: \" + e);\n"
           "    }\n"
           "    if (!home) return true;\n"
           "    my.result.type = \"Warn\";\n"
           "    my.result.title = " + shown(p, p.title) + ";\n"
           "    my.result.message = computer ? " + shown(p, p.inBothMessage) + " : " + shown(p, p.inHomeMessage) + ";\n"
           "    return false;\n"
           "}\n";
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
    const bool preinstall = !c.preinstall.empty() || !c.preinstallData.empty();
    const bool postinstall = !c.postinstall.empty() || !c.postinstallData.empty() || !c.previous.empty();
    if (preinstall || postinstall) {
        x += "    <scripts>\n";
        if (preinstall) x += "        <preinstall file=\"./preinstall\"/>\n";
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
    // One that is always selected needs no expression.
    auto followsOthers = [](const Choice& c) { return !c.neededBy.empty() && (c.enabled || !c.selected); };
    bool script = false, leftOut = false;
    std::function<void(const std::vector<Choice>&)> needScript = [&](const std::vector<Choice>& cs) {
        for (auto& c : cs) {
            leftOut = leftOut || !c.leftOut.empty();
            script = script || leftOut || c.followsInstalled || followsOthers(c) || !c.selectedWithAll.empty();
            needScript(c.children);
        }
    };
    needScript(p.choices);
    x += std::string("    <options customize=\"") + (visible > 1 ? "allow" : "never") +
         "\" require-scripts=\"false\" hostArchitectures=\"" + esc(p.hostArchitectures) + "\"/>\n";
    x += std::string("    <domains enable_anywhere=\"false\" enable_currentUserHome=\"") + boolText(p.currentUserHome) +
         "\" enable_localSystem=\"" + boolText(p.localSystem) + "\"/>\n";
    const bool checksVersion = !p.newerMessage.empty() && !receipts.empty();
    if (checksVersion) x += "    <installation-check script=\"isNotOlder()\"/>\n";
    if (!p.removes.empty()) x += "    <installation-check script=\"isFound()\"/>\n";
    if (!p.minimumSystemVersion.empty())
        x += "    <volume-check>\n        <allowed-os-versions>\n            <os-version min=\"" + esc(p.minimumSystemVersion) +
             "\"/>\n        </allowed-os-versions>\n    </volume-check>\n";
    std::set<std::string> elements;
    for (auto& r : p.resources) {
        if (!elements.insert(r.element).second) continue;  // the same file name in another language
        x += "    <" + r.element + " file=\"" + esc(r.name) + "\"";
        if (startsWith(r.element, "background"))
            x += " alignment=\"" + esc(p.backgroundAlignment) + "\" scaling=\"" + esc(p.backgroundScaling) + "\"";
        x += "/>\n";
    }

    if (script || checksVersion || !p.removes.empty())
        x += "    <script><![CDATA[\n" + (checksVersion ? versionScript(p, receipts) : std::string()) +
             (p.removes.empty() ? std::string() : foundScript(p)) +
             (script ? choicesScript(installable, p.localSystem, p.currentUserHome, leftOut) : std::string()) + "]]></script>\n";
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
             (c.followsInstalled ? std::string("startSelected(") + boolText(c.selected) + ")" : boolText(c.selected)) + "\"";
        auto selected = [&](const std::string& function, const std::vector<std::string>& others) {
            std::string ids;
            for (auto& id : others) ids += (ids.empty() ? "'" : ", '") + id + "'";
            x += " selected=\"" + esc(function + "[" + ids + "])") + "\"";
        };
        if (followsOthers(c)) selected("selectedWith(", c.neededBy);
        if (!c.selectedWithAll.empty()) selected("allSelected(", c.selectedWithAll);
        if (!c.leftOut.empty()) selected("leftOut('" + c.leftOut + "', ", c.leftOutOf);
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
