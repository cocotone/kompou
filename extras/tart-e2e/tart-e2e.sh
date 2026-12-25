#!/bin/sh
# Installs a .pkg, or the .pkg of a .dmg, in a disposable macOS VM of Tart (https://tart.run), checks what it
# installed, uninstalls it and lists what it left behind; with --previous, as an upgrade. Nothing is installed on this Mac. README.md describes it.
#
#   extras/tart-e2e/tart-e2e.sh [options] <package.pkg | image.dmg>
#
# Exit code: 0 passed, 1 a check failed, 2 a problem of this Mac, of the input or of the VM.
set -u
here=$(cd "$(dirname "$0")" && pwd)

usage() {
  cat << 'END'
usage: tart-e2e.sh [options] <package.pkg | image.dmg>

  --previous <file>    a .pkg or .dmg of an earlier version: install it first, and the package over it
  --home               install into the home folder of the user, when the package can (product.scope "perUserOrMachine")
  --hand               install and uninstall by hand: the files are in Downloads in the window of the VM
  --quarantine         with --hand: mark the files as downloaded, so that Gatekeeper checks them
  --uninstaller <pkg>  the package that uninstalls it (default: "Uninstall <name>.pkg" next to the .pkg, or in the .dmg)
  --image <name>       the VM image (default: ghcr.io/cirruslabs/macos-tahoe-base:latest)
  --out <folder>       where the results go (default: a new folder in ~/Library/Logs/kompou-e2e)
  --window             show the screen of the VM
  --keep               leave the VM running at the end
  --help               this text

Environment: KOMPOU_TART_IMAGE (as --image), KOMPOU_TART_USER and KOMPOU_TART_PASSWORD (default: admin, admin).
END
}

problem() {
  [ -z "${open_line:-}" ] || echo "failed"
  echo "error: $*" >&2
  exit 2
}
# "[1/5] Checking this Mac ....... " without a line break; done_step ends the line.
step() {
  line="$1 "
  while [ ${#line} -lt 36 ]; do line="$line."; done
  printf '%s ' "$line"
  open_line=yes
  step_start=$(date +%s)
}
done_step() {
  echo "ok${1:+ ($1)}"
  open_line=""
}
seconds() { echo "$(($(date +%s) - step_start)) s"; }

image=${KOMPOU_TART_IMAGE:-ghcr.io/cirruslabs/macos-tahoe-base:latest}
user=${KOMPOU_TART_USER:-admin}
KOMPOU_TART_PASSWORD=${KOMPOU_TART_PASSWORD:-admin}
export KOMPOU_TART_PASSWORD
package="" previous="" uninstaller="" out="" keep="" home="" hand="" quarantine="" graphics=--no-graphics
while [ $# -gt 0 ]; do
  case $1 in
    --help | -h) usage; exit 0 ;;
    --keep) keep=yes ;;
    --home) home=--home ;;
    --hand) hand=--hand graphics="" ;;
    --quarantine) quarantine=--quarantine ;;
    --window) graphics="" ;;
    --previous | --uninstaller | --image | --out)
      [ $# -ge 2 ] || problem "$1 needs a value"
      case $1 in
        --previous) previous=$2 ;;
        --uninstaller) uninstaller=$2 ;;
        --image) image=$2 ;;
        --out) out=$2 ;;
      esac
      shift
      ;;
    -*) problem "unknown option $1 (--help lists them)" ;;
    *)
      [ -z "$package" ] || problem "one package at a time: $package, $1"
      package=$1
      ;;
  esac
  shift
done
if [ -z "$package" ]; then
  usage >&2
  exit 2
fi
[ -z "$home" ] || [ -z "$hand" ] || problem "--home and --hand do not go together: with --hand, Installer asks where to install"
[ -z "$quarantine" ] || [ -n "$hand" ] || problem "--quarantine needs --hand: without it, nothing asks Gatekeeper"
[ -f "$package" ] || problem "$package not found"
case $package in
  *.pkg)
    kind=pkg
    if [ -z "$uninstaller" ]; then
      uninstaller="$(dirname "$package")/Uninstall $(basename "$package")"
      [ -f "$uninstaller" ] || uninstaller=""
    fi
    ;;
  *.dmg) kind=dmg ;;
  *) problem "$package is not a .pkg or a .dmg" ;;
esac
case $previous in
  "") ;;
  *.pkg | *.dmg) [ -f "$previous" ] || problem "$previous not found" ;;
  *) problem "$previous is not a .pkg or a .dmg" ;;
esac
[ -z "$uninstaller" ] || [ -f "$uninstaller" ] || problem "$uninstaller not found"

echo "Kompou Tart E2E"
step "[1/5] Checking this Mac"
[ "$(uname -s)" = Darwin ] && [ "$(sysctl -n hw.optional.arm64 2> /dev/null)" = 1 ] || problem "Tart needs a Mac with Apple silicon"
command -v tart > /dev/null || problem "Tart is not installed: see https://tart.run"
tart list --quiet | grep -Fxq "$image" \
  || problem "the VM image is not on this Mac. Get it once (a download of many GB, some 35 GB on the disk):
  tart pull $image"
done_step "macOS $(sw_vers -productVersion), Tart $(tart --version)"

vm="kompou-e2e-$$" ip="" started=""
work=$(mktemp -d)
delete_vm() {
  [ -n "$started" ] || return 0
  started=""
  tart stop "$vm" > /dev/null 2>&1
  tart delete "$vm" > /dev/null 2>&1
}
cleanup() {
  if [ -n "$keep" ] && [ -n "$ip" ]; then
    echo "The VM $vm is still running:  ssh $user@$ip"
    echo "Delete it with:  tart stop $vm; tart delete $vm"
  else
    delete_vm
  fi
  rm -rf "$work"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM HUP

step "[2/5] Preparing the package"
mkdir -p "$work/e2e/in"
cp "$here"/guest/* "$work/e2e/" && cp "$package" "$work/e2e/in/package.$kind" || problem "cannot copy $package"
[ -z "$uninstaller" ] || cp "$uninstaller" "$work/e2e/in/uninstall.pkg" || problem "cannot copy $uninstaller"
[ -z "$previous" ] || cp "$previous" "$work/e2e/in/previous.${previous##*.}" || problem "cannot copy $previous"
# The names of the files, for --hand.
basename "$package" > "$work/e2e/in/package.name"
[ -z "$uninstaller" ] || basename "$uninstaller" > "$work/e2e/in/uninstall.name"
[ -z "$previous" ] || basename "$previous" > "$work/e2e/in/previous.name"
[ -n "$out" ] || out="$HOME/Library/Logs/kompou-e2e/$(date +%Y%m%d-%H%M%S)"
mkdir -p "$out" && out=$(cd "$out" && pwd) || problem "cannot write to $out"
done_step "$(basename "$package")${uninstaller:+, $(basename "$uninstaller")}${previous:+; previous: $(basename "$previous")}"

# The password for ssh, without sshpass: OpenSSH asks this script for it.
printf '#!/bin/sh\nprintf "%%s\\n" "$KOMPOU_TART_PASSWORD"\n' > "$work/askpass"
chmod 700 "$work/askpass"
in_vm() {
  SSH_ASKPASS="$work/askpass" SSH_ASKPASS_REQUIRE=force DISPLAY=none \
    ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o PubkeyAuthentication=no \
    -o ConnectTimeout=5 -o ServerAliveInterval=15 -o ServerAliveCountMax=4 "$user@$ip" "$@"
}

step "[3/5] Starting the VM"
tart clone "$image" "$vm" > "$work/tart.log" 2>&1 || problem "tart clone: $(cat "$work/tart.log")"
started=yes
# shellcheck disable=SC2086 # empty with --window
nohup tart run $graphics "$vm" > "$work/tart.log" 2>&1 < /dev/null &
ip=$(tart ip --wait 120 "$vm" 2> /dev/null) || problem "the VM did not start (macOS runs two at a time): $(cat "$work/tart.log")"
tries=0
until in_vm true < /dev/null 2> /dev/null; do
  tries=$((tries + 1))
  [ "$tries" -lt 60 ] || problem "no SSH to $user@$ip"
  sleep 2
done
# sudo without a password in the VM: its images have it, others get it here.
in_vm 'sudo -n true 2> /dev/null || { IFS= read -r p; printf "%s\n" "$p" | sudo -S sh -c "echo \"$(id -un) ALL=(ALL) NOPASSWD: ALL\" > /etc/sudoers.d/kompou-e2e"; }' << END 2> /dev/null || problem "sudo does not work for $user in the VM"
$KOMPOU_TART_PASSWORD
END
COPYFILE_DISABLE=1 tar -C "$work" -cf - e2e | in_vm 'tar -xf -' || problem "cannot copy the package into the VM"
done_step "macOS $(in_vm sw_vers -productVersion < /dev/null), $(seconds)"

echo "[4/5] Testing the package"
if [ -n "$hand" ]; then
  if [ "$KOMPOU_TART_PASSWORD" = admin ]; then password=admin; else password="the one of KOMPOU_TART_PASSWORD"; fi
  echo "      When Installer asks: user $user, password $password"
fi
in_vm "bash e2e/guest.sh $home $hand $quarantine" < /dev/null
status=$?
in_vm 'cd e2e/results && tar -cf - .' < /dev/null 2> /dev/null | tar -C "$out" -xf - 2> /dev/null || echo "warning: the results could not be copied from the VM" >&2

if [ -z "$keep" ]; then
  step "[5/5] Deleting the VM"
  delete_vm
  done_step
fi
echo
case $status in
  0) echo "PASSED   Results: $out" ;;
  1) echo "FAILED   Results: $out" ;;
  *) echo "NOT TESTED   Results: $out" && status=2 ;;
esac
exit "$status"
