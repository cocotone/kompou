// The scripts of a .deb, which dpkg runs around the installation, an upgrade and the removal (Debian Policy, chapter 6).
// Kompou writes them from the scripts of the definition and the units of systemd:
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
#pragma once

#include "linuxpkg/Lower.h"

#include <string>
#include <utility>
#include <vector>

namespace kompou::linuxpkg {

/// The names and texts of the scripts that `p` needs, in the order of their names.
std::vector<std::pair<std::string, std::string>> debScripts(const Product& p);

} // namespace kompou::linuxpkg
