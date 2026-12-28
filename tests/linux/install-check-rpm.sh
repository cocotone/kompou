#!/bin/sh
# Installs, upgrades and removes the .rpm files of tests/integration/keys-linux.ts on this Fedora, RHEL or openSUSE system, and
# checks what is there after each step: what install-check.sh does for the .deb files. It changes the system: run it as root in a throwaway VM.
#
#   KEYS_LINUX_VERSION=1.2.3 KEYS_LINUX_PLATFORM=arm64 kompou build tests/integration/keys-linux.ts --target rpm -o 1.rpm
#   KEYS_LINUX_VERSION=1.3.0 KEYS_LINUX_PLATFORM=arm64 kompou build tests/integration/keys-linux.ts --target rpm -o 2.rpm
#   sudo sh tests/linux/install-check-rpm.sh 1.rpm 2.rpm
#
# The checks of the service need a running systemd and are left out without one, as in most containers.
set -u
old=$(realpath "$1") new=$(realpath "$2")
name=kompou-keys log=/var/log/kompou-keys.log failures=0
systemd=no; [ -d /run/systemd/system ] && systemd=yes

check() { # check <what> <command>...
    what=$1; shift
    if "$@" > /dev/null 2>&1; then echo "ok    $what"; else echo "FAIL  $what: $*"; failures=$((failures + 1)); fi
}
is() { # is <what> <expected> <actual>
    if [ "$2" = "$3" ]; then echo "ok    $1"; else echo "FAIL  $1: expected '$2', got '$3'"; failures=$((failures + 1)); fi
}
if command -v zypper > /dev/null; then
    manager() { # manager install|reinstall|remove <package>
        case $1 in
            install) zypper --non-interactive install --allow-unsigned-rpm "$2" ;;
            reinstall) zypper --non-interactive install --allow-unsigned-rpm --force "$2" ;;
            remove) zypper --non-interactive remove "$2" ;;
        esac
    }
else
    manager() { dnf -y --setopt=localpkg_gpgcheck=0 "$@"; }
fi
manage() { # manage <arguments of manager>: its output only when it fails or a script did
    manager "$@" > /tmp/manager.log 2>&1 || { cat /tmp/manager.log; failures=$((failures + 1)); }
    if grep -iE 'script(let)?s?.*(fail|error)|(fail|error).*script|conflicts with file' /tmp/manager.log; then failures=$((failures + 1)); fi
}
version() { rpm -q --qf '%{VERSION}' $name 2> /dev/null || true; }
pid() { systemctl show -p MainPID --value $name; }
if rpm -q $name > /dev/null 2>&1; then echo "$name is installed already"; exit 2; fi
rm -f $log

echo "== installation"
check "the digests" rpm -K --nosignature "$old"
manage install "$old"
is "version" 1.2.3 "$(version)"
is "the command" "kompou-keys works" "$(kompou-keys)"
is "the link" /opt/$name/$name "$(readlink /usr/bin/$name)"
is "owner and mode of the program" "root:root 755" "$(stat -c '%U:%G %a' /opt/$name/$name)"
is "mode of a text file" 644 "$(stat -c %a /opt/$name/hello.txt)"
check "the empty folder" test -d /opt/$name/state
is "rpm --verify" "" "$(rpm --verify $name)"
is "the scripts" "preinstall install,postinstall install," "$(tr '\n' ',' < $log)"
is "configuration files" "/etc/$name/keys.conf,/opt/$name/settings.conf," "$(rpm -qc $name | tr '\n' ',')"
is "no folder of the system is owned" "" "$(rpm -ql $name | grep -xE '/opt|/etc|/usr|/usr/bin|/usr/lib|/usr/share|/usr/share/applications')"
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
manage install "$new"
is "version" 1.3.0 "$(version)"
is "the scripts" "preinstall upgrade,postinstall upgrade," "$(tr '\n' ',' < $log)"
is "/etc keeps the change" changed "$(cat /etc/$name/keys.conf)"
is "configFiles keeps the change" changed "$(cat /opt/$name/settings.conf)"
check "nothing is left in /run" test ! -e /run/$name.units
if [ $systemd = yes ]; then
    is "the service is enabled" enabled "$(systemctl is-enabled $name)"
    is "the service runs" active "$(systemctl is-active $name)"
    check "the service was restarted" test "$(pid)" != "$before"
    systemctl disable --now $name > /dev/null 2>&1
    manage reinstall "$new"
    is "a service that the administrator disabled stays disabled" disabled "$(systemctl is-enabled $name)"
    is "and stopped" inactive "$(systemctl is-active $name)"
    systemctl enable --now $name > /dev/null 2>&1
fi

echo "== removal"
: > $log
manage remove $name
is "version" "package $name is not installed" "$(rpm -q $name)"
is "the scripts" "preremove remove,postremove remove," "$(tr '\n' ',' < $log)"
check "the program is gone" test ! -e /opt/$name/$name
check "the link is gone" test ! -L /usr/bin/$name
is "the changed configuration stays, renamed" changed "$(cat /etc/$name/keys.conf.rpmsave)"
check "/opt itself stays" test -d /opt
if [ $systemd = yes ]; then
    is "the service is stopped" inactive "$(systemctl is-active $name)"
    check "no link of the service is left" test ! -L /etc/systemd/system/multi-user.target.wants/$name.service
fi
rm -rf /etc/$name /opt/$name $log

echo "== installation again, without changes, then removal"
manage install "$new"
[ $systemd = yes ] && is "the service runs" active "$(systemctl is-active $name)"
manage remove $name
check "nothing is left in /opt" test ! -e /opt/$name
check "nothing is left in /etc" test ! -e /etc/$name
rm -f $log
[ $failures = 0 ] && echo "install-check-rpm: ok" || { echo "install-check-rpm: $failures failure(s)"; exit 1; }
