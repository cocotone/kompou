// The scripts of a Linux package, which run around the installation, an upgrade and the removal. Kompou writes them from the
// scripts of the definition and the units of systemd, so that those run at the same moments and with the same arguments in every
// format.
//
// A .deb (Debian Policy, chapter 6):
//
//   preinst    preinstall install | upgrade
//   postinst   enable the units, systemctl daemon-reload, postinstall install | upgrade, start or restart the units
//   prerm      in a removal: stop the units, preremove remove
//   postrm     in a removal: postremove remove, systemctl daemon-reload; in a purge: forget the units, postremove purge
//
// In an upgrade dpkg runs the prerm and postrm of the old release too. They do nothing then, so that an old release never
// stops or removes what the new one has.
//
// The units go through deb-systemd-helper and deb-systemd-invoke (init-system-helpers, which every Debian system has), as in
// the packages of Debian: a unit that the administrator disabled stays disabled, and policy-rc.d is respected.
//
// An .rpm, whose scripts get the number of releases that are installed afterwards (1: a first installation, 2: an upgrade, 0: a
// removal):
//
//   %pre       preinstall install | upgrade
//   %post      enable the units, systemctl daemon-reload, postinstall install | upgrade, start or restart the units
//   %preun     in a removal: stop the units, preremove remove, disable the units
//   %postun    in a removal: postremove remove, systemctl daemon-reload
//   %posttrans with linux.rpm.obsoletes: enable and start the units again
//
// In an upgrade rpm runs %preun and %postun of the old release after everything of the new one; they do nothing then. The units are
// enabled by name, not with the presets of the system, which leave the services of other vendors off in Fedora. Only
// those that are new or were enabled before are enabled, so that one that the administrator disabled stays disabled: %pre writes
// their names to /run/<package>.units.
//
// A package that this one obsoletes, such as an earlier name of the product, is removed after %post: its %preun stops and disables
// its units, also those that this package has under the same names. %posttrans, which runs last, puts that right.
#pragma once

#include "linuxpkg/Lower.h"

#include <string>
#include <utility>
#include <vector>

namespace kompou::linuxpkg {

/// The names and texts of the scripts that `p` needs, in the order of their names.
std::vector<std::pair<std::string, std::string>> debScripts(const Product& p);

/// The texts of the scripts of an .rpm; "" for one that the product does not need.
struct RpmScripts {
    std::string pre, post, preun, postun, posttrans;
};
RpmScripts rpmScripts(const Product& p);

} // namespace kompou::linuxpkg
