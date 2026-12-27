#include "linuxpkg/Scripts.h"

#include "core/Text.h"
#include "linuxpkg/Folders.h"

namespace kompou::linuxpkg {

namespace {

/// A script of the definition as a shell function that runs in a subshell: its `exit`, `cd` and variables stay its own. It
/// has the options of its first line ("#!/bin/sh -e"), not those of the script around it.
std::string asFunction(const std::string& name, const std::string& text) {
    const std::string interpreter = "#!/bin/sh";
    auto end = std::min(text.find('\n'), text.size());
    std::string options = text.substr(interpreter.size(), end - interpreter.size());
    options.erase(0, options.find_first_not_of(" \t"));
    std::string s = name + "() (\nset +e\n";
    if (options.size() > 1 && options[0] == '-') s += "set " + options + "\n";
    s += end < text.size() ? text.substr(end + 1) : std::string();
    return s + (s.back() == '\n' ? "" : "\n") + ")\n";
}

/// The same for a script that the definition may not have.
std::string function(const std::string& name, const std::string& text) { return text.empty() ? std::string() : asFunction(name, text); }

/// `lines` as a branch of a case, or nothing.
std::string branch(const std::string& pattern, const std::string& lines) {
    return lines.empty() ? std::string() : pattern + ")\n" + lines + "    ;;\n";
}

/// The script from the functions in front and the branches on its first argument; "" without branches.
std::string script(const std::string& functions, const std::string& branches) {
    if (branches.empty()) return {};
    return "#!/bin/sh\n# Written by Kompou.\nset -e\n" + functions + "case \"$1\" in\n" + branches + "esac\nexit 0\n";
}

} // namespace

std::vector<std::pair<std::string, std::string>> debScripts(const Product& p) {
    const std::string units = join(p.units, " ");
    const std::string booted = "    if [ -d /run/systemd/system ]; then\n";
    const std::string reload = booted + "        systemctl --system daemon-reload >/dev/null || true\n    fi\n";
    auto invoke = [&](const std::string& action) { return booted + "        deb-systemd-invoke " + action + " " + units + " >/dev/null || true\n    fi\n"; };

    std::string preinst;
    if (!p.preinstall.empty()) preinst = branch("install", "    preinstall install\n") + branch("upgrade", "    preinstall upgrade\n");

    // dpkg gives the version that was configured before as the second argument: none in a first installation. The branch
    // abort-* undoes a removal or an upgrade that failed.
    std::string configure, resume;
    if (!p.units.empty()) {
        configure = "    for unit in " + units + "; do\n"
                    "        deb-systemd-helper unmask \"$unit\" >/dev/null || true\n"
                    "        if deb-systemd-helper --quiet was-enabled \"$unit\"; then\n"
                    "            deb-systemd-helper enable \"$unit\" >/dev/null || true\n"
                    "        else\n"
                    "            deb-systemd-helper update-state \"$unit\" >/dev/null || true\n"
                    "        fi\n"
                    "    done\n" + reload;
        resume = configure + invoke("start");
    }
    if (!p.postinstall.empty()) configure += "    if [ -z \"$2\" ]; then postinstall install; else postinstall upgrade; fi\n";
    if (!p.units.empty()) configure += "    if [ -z \"$2\" ]; then action=start; else action=restart; fi\n" + invoke("$action");

    std::string remove, removed, purged;
    if (!p.units.empty()) remove = invoke("stop");
    if (!p.preremove.empty()) remove += "    preremove remove\n";
    if (!p.postremove.empty()) removed = "    postremove remove\n", purged = "    postremove purge\n";
    if (!p.units.empty()) {
        removed += reload;
        purged = "    if [ -x /usr/bin/deb-systemd-helper ]; then\n"
                 "        deb-systemd-helper purge " + units + " >/dev/null || true\n    fi\n" + purged;
    }

    std::vector<std::pair<std::string, std::string>> out;
    auto add = [&](const char* name, const std::string& text) {
        if (!text.empty()) out.emplace_back(name, text);
    };
    add("postinst", script(function("postinstall", p.postinstall), branch("configure", configure) + branch("abort-upgrade|abort-remove|abort-deconfigure", resume)));
    add("postrm", script(function("postremove", p.postremove), branch("remove", removed) + branch("purge", purged)));
    add("preinst", script(function("preinstall", p.preinstall), preinst));
    add("prerm", script(function("preremove", p.preremove), branch("remove", remove)));
    return out;
}

RpmScripts rpmScripts(const Product& p) {
    const std::string units = join(p.units, " "), list = "/run/" + p.name + ".units";
    const std::string reload = "if [ -d /run/systemd/system ]; then systemctl daemon-reload || true; fi\n";
    const std::string enable = "if [ -n \"$units\" ] && command -v systemctl >/dev/null; then systemctl --quiet --no-reload enable $units || true; fi\n";
    auto script = [](const std::string& functions, const std::string& lines) {
        return lines.empty() ? std::string() : "#!/bin/sh\n# Written by Kompou.\nset -e\n" + functions + lines + "exit 0\n";
    };
    auto inRemoval = [](const std::string& lines) { return lines.empty() ? lines : "if [ \"$1\" -eq 0 ]; then\n" + lines + "fi\n"; };
    const std::string action = "if [ \"$1\" -gt 1 ]; then action=upgrade; else action=install; fi\n";
    const bool renamed = !p.units.empty() && !p.rpm.obsoletes.empty();

    std::string pre, post, preun, postun, posttrans;
    if (!p.preinstall.empty()) pre = action + "preinstall $action\n";
    if (!p.units.empty())
        pre += "mkdir -p /run\n"
               "for unit in " + units + "; do\n"
               "    if [ ! -e " + std::string(kSystemUnitFolder) + "/$unit ] || [ \"$(systemctl is-enabled $unit 2>/dev/null)\" = enabled ]; then echo $unit; fi\n"
               "done > " + list + "\n";

    if (!p.units.empty()) post = "units=$(cat " + list + " 2>/dev/null || true)\n" + (renamed ? "" : "rm -f " + list + "\n") + enable + reload;
    if (!p.postinstall.empty()) post += action + "postinstall $action\n";
    if (!p.units.empty())
        post += "if [ -d /run/systemd/system ]; then\n"
                "    for unit in " + units + "; do\n"
                "        if systemctl --quiet is-enabled $unit || systemctl --quiet is-active $unit; then systemctl restart $unit || true; fi\n"
                "    done\n"
                "fi\n";

    if (!p.units.empty()) preun = "if [ -d /run/systemd/system ]; then systemctl stop " + units + " || true; fi\n";
    if (!p.preremove.empty()) preun += "preremove remove\n";
    if (!p.units.empty()) preun += "if command -v systemctl >/dev/null; then systemctl --quiet --no-reload disable " + units + " || true; fi\n";

    if (!p.postremove.empty()) postun = "postremove remove\n";
    if (!p.units.empty()) postun += reload;

    if (renamed)
        posttrans = "units=$(cat " + list + " 2>/dev/null || true)\nrm -f " + list + "\n" + enable + reload +
                    "if [ -n \"$units\" ] && [ -d /run/systemd/system ]; then systemctl start $units || true; fi\n";

    return {script(function("preinstall", p.preinstall), pre), script(function("postinstall", p.postinstall), post),
            script(function("preremove", p.preremove), inRemoval(preun)), script(function("postremove", p.postremove), inRemoval(postun)),
            script("", posttrans)};
}

} // namespace kompou::linuxpkg
