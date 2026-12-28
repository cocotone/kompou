#!/bin/sh
# Installs, upgrades, removes and purges the .deb files of tests/integration/keys-linux.ts on this Debian or Ubuntu system, and
# checks what is there after each step. It changes the system: run it as root in a throwaway VM or container.
#
#   KEYS_LINUX_VERSION=1.2.3 KEYS_LINUX_PLATFORM=arm64 kompou build tests/integration/keys-linux.ts --target deb -o 1.deb
#   KEYS_LINUX_VERSION=1.3.0 KEYS_LINUX_PLATFORM=arm64 kompou build tests/integration/keys-linux.ts --target deb -o 2.deb
#   sudo sh tests/linux/install-check.sh 1.deb 2.deb
#
# The checks of the service need a running systemd and are left out without one, as in most containers.
set -u
old=$(realpath "$1") new=$(realpath "$2")
name=kompou-keys log=/var/log/kompou-keys.log failures=0
export DEBIAN_FRONTEND=noninteractive
systemd=no; [ -d /run/systemd/system ] && systemd=yes

check() { # check <what> <command>...
    what=$1; shift
    if "$@" > /dev/null 2>&1; then echo "ok    $what"; else echo "FAIL  $what: $*"; failures=$((failures + 1)); fi
}
is() { # is <what> <expected> <actual>
    if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: expected '$2', got '$3'"; failures=$((failures + 1)); fi
}
state() { dpkg-query -W -f '${db:Status-Status}' $name 2> /dev/null || echo none; }
pid() { systemctl show -p MainPID --value $name; }
[ "$(state)" = none ] || { echo "$name is installed already"; exit 2; }
rm -f $log

echo "== installation"
check "dpkg-deb reads the package" dpkg-deb --info "$old"
apt-get install -y "$old" > /tmp/install.log 2>&1 || cat /tmp/install.log
is "installed" installed "$(state)"
is "version" 1.2.3 "$(dpkg-query -W -f '${Version}' $name)"
is "the command" "kompou-keys works" "$(kompou-keys)"
is "the link" /opt/$name/$name "$(readlink /usr/bin/$name)"
is "owner and mode of the program" "root:root 755" "$(stat -c '%U:%G %a' /opt/$name/$name)"
is "mode of a text file" 644 "$(stat -c %a /opt/$name/hello.txt)"
check "the empty folder" test -d /opt/$name/state
check "dpkg --verify" dpkg --verify $name
is "the scripts" "preinstall install,postinstall install," "$(tr '\n' ',' < $log)"
is "configuration files" "/etc/$name/keys.conf,/opt/$name/settings.conf," "$(dpkg-query -W -f '${Conffiles}\n' $name | awk 'NF {print $1}' | tr '\n' ',')"
if command -v update-mime-database > /dev/null; then
    check "the file type is known" grep -q 'application/x-kompou-keys' /usr/share/mime/globs2
fi
if command -v update-desktop-database > /dev/null; then
    check "the menu entry is known" grep -q 'application/x-kompou-keys=kompou-keys.desktop' /usr/share/applications/mimeinfo.cache
fi
if [ $systemd = yes ]; then
    is "the service is enabled" enabled "$(systemctl is-enabled $name)"
    is "the service runs" active "$(systemctl is-active $name)"
    before=$(pid)
fi

echo "== upgrade, with changed configuration files"
echo changed > /etc/$name/keys.conf; echo changed > /opt/$name/settings.conf; : > $log
apt-get install -y "$new" > /tmp/upgrade.log 2>&1 || cat /tmp/upgrade.log
is "version" 1.3.0 "$(dpkg-query -W -f '${Version}' $name)"
is "the scripts" "preinstall upgrade,postinstall upgrade," "$(tr '\n' ',' < $log)"
is "/etc keeps the change" changed "$(cat /etc/$name/keys.conf)"
is "configFiles keeps the change" changed "$(cat /opt/$name/settings.conf)"
if [ $systemd = yes ]; then
    is "the service runs" active "$(systemctl is-active $name)"
    check "the service was restarted" test "$(pid)" != "$before"
    systemctl disable --now $name > /dev/null 2>&1
    apt-get install -y --reinstall "$new" > /dev/null 2>&1
    is "a service that the administrator disabled stays disabled" disabled "$(systemctl is-enabled $name)"
    is "and stopped" inactive "$(systemctl is-active $name)"
    systemctl enable --now $name > /dev/null 2>&1
fi

echo "== removal"
: > $log
apt-get remove -y $name > /tmp/remove.log 2>&1 || cat /tmp/remove.log
is "state" config-files "$(state)"
is "the scripts" "preremove remove,postremove remove," "$(tr '\n' ',' < $log)"
check "the program is gone" test ! -e /opt/$name/$name
check "the link is gone" test ! -L /usr/bin/$name
check "the configuration stays" test -e /etc/$name/keys.conf
[ $systemd = yes ] && is "the service is stopped" inactive "$(systemctl is-active $name)"

echo "== installation again, then purge"
apt-get install -y "$new" > /dev/null 2>&1
is "installed" installed "$(state)"
[ $systemd = yes ] && is "the service runs" active "$(systemctl is-active $name)"
: > $log
apt-get purge -y $name > /tmp/purge.log 2>&1 || cat /tmp/purge.log
is "state" none "$(state)"
is "the scripts" "preremove remove,postremove remove,postremove purge," "$(tr '\n' ',' < $log)"
check "nothing is left in /opt" test ! -e /opt/$name
check "nothing is left in /etc" test ! -e /etc/$name
[ $systemd = yes ] && check "no link of the service is left" test ! -L /etc/systemd/system/multi-user.target.wants/$name.service
rm -f $log
[ $failures = 0 ] && echo "install-check: ok" || { echo "install-check: $failures failure(s)"; exit 1; }
