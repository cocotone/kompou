#!/bin/sh
# The macos job of .github/workflows/macos-pkg.yml in a macOS VM of Tart (https://tart.run), without GitHub
# Actions, on a Mac with Apple silicon: clones a fresh VM from an image, copies the packages of linux.sh and
# the files the checks compare with into it, runs macos-steps.sh there over SSH, takes back its output and
# /var/log/install.log, and deletes the VM. Nothing is installed on this Mac.
#
#   tests/macos/local/macos.sh [<out folder of linux.sh>]     (default: build/macos-local)
#
# Writes <out>/macos/macos.log and install.log. The image needs SSH, a user with sudo, and Python 3 (the
# Command Line Tools): Cirrus Labs' "-base" images have them. Environment:
#   KOMPOU_TART_IMAGE     default ghcr.io/cirruslabs/macos-tahoe-base:latest (macOS 26, as macos-latest)
#   KOMPOU_TART_USER      default admin
#   KOMPOU_TART_PASSWORD  default admin
#   KOMPOU_TART_KEEP=1    leave the VM running at the end, to look into it (tart stop / tart delete it)
set -eu
repo=$(cd "$(dirname "$0")/../../.." && pwd)
out=$(cd "${1:-$repo/build/macos-local}" && pwd)
image=${KOMPOU_TART_IMAGE:-ghcr.io/cirruslabs/macos-tahoe-base:latest}
user=${KOMPOU_TART_USER:-admin}
password=${KOMPOU_TART_PASSWORD:-admin}
vm="kompou-macos-check-$$"
work=$(mktemp -d)
started=""

fail() {
  echo "error: $*" >&2
  exit 1
}

cleanup() {
  if [ -n "$started" ] && [ "${KOMPOU_TART_KEEP:-}" = 1 ]; then
    echo "the VM $vm is left running (ssh $user@$(tart ip "$vm" 2> /dev/null || echo '?'))"
  elif [ -n "$started" ]; then
    tart stop "$vm" > /dev/null 2>&1 || true
    tart delete "$vm" > /dev/null 2>&1 || true
  fi
  rm -rf "$work"
}
trap cleanup EXIT

command -v tart > /dev/null || fail "Tart is not installed (brew install cirruslabs/cli/tart)"
for d in pkgs signed listings; do
  [ -d "$out/linux/$d" ] || fail "no $out/linux/$d: run tests/macos/local/linux.sh first"
done
mkdir -p "$out/macos"

# The password for ssh, without sshpass: OpenSSH asks this script for it.
cat > "$work/askpass" << EOF
#!/bin/sh
printf '%s\n' '$password'
EOF
chmod 700 "$work/askpass"
ssh_vm() {
  SSH_ASKPASS="$work/askpass" SSH_ASKPASS_REQUIRE=force DISPLAY=none \
    ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR \
      -o PubkeyAuthentication=no -o ConnectTimeout=10 "$user@$ip" "$@" < /dev/null
}
ssh_vm_in() {
  SSH_ASKPASS="$work/askpass" SSH_ASKPASS_REQUIRE=force DISPLAY=none \
    ssh -o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR \
      -o PubkeyAuthentication=no -o ConnectTimeout=10 "$user@$ip" "$@"
}

echo "== clone $image as $vm"
tart clone "$image" "$vm"
started=yes
tart run --no-graphics "$vm" > "$work/tart-run.log" 2>&1 &
ip=$(tart ip --wait 300 "$vm") || fail "the VM has no IP address: $(cat "$work/tart-run.log")"
echo "== $vm at $ip"
tries=0
until ssh_vm true 2> /dev/null; do
  tries=$((tries + 1))
  [ "$tries" -lt 60 ] || fail "no SSH to $user@$ip"
  sleep 5
done
ssh_vm sw_vers

# sudo without a password, as on the runner (a fresh clone, deleted at the end).
if ! ssh_vm sudo -n true 2> /dev/null; then
  ssh_vm "printf '%s\n' '$password' | sudo -S sh -c 'echo \"$user ALL=(ALL) NOPASSWD: ALL\" > /etc/sudoers.d/kompou-check'" \
    || fail "sudo does not work for $user in the VM"
fi

# Gatekeeper on, as on the runner: the images have it off, and spctl then accepts every package.
ssh_vm 'spctl --status 2>&1 | grep -q enabled || sudo spctl --global-enable; spctl --status' || fail "Gatekeeper is off in the VM"

echo "== copy the packages and the files the checks compare with"
stage="$work/stage"
mkdir -p "$stage/artifacts"
(cd "$repo" && COPYFILE_DISABLE=1 tar -cf - tests/macos/ci tests/macos/local tests/macos/plugin tests/macos/upgrade \
  tests/fixtures/hello.txt docs/images/logo/png/kompou-icon.png) | (cd "$stage" && tar -xf -)
(cd "$out/linux" && COPYFILE_DISABLE=1 tar -cf - pkgs signed listings) | (cd "$stage/artifacts" && tar -xf -)
(cd "$stage" && COPYFILE_DISABLE=1 tar -cf - .) | ssh_vm_in 'rm -rf kompou && mkdir kompou && tar -xf - -C kompou'

echo "== the macos steps"
status_file="$work/status"
{
  if ssh_vm 'cd kompou && sh tests/macos/local/macos-steps.sh artifacts'; then
    echo 0 > "$status_file"
  else
    echo $? > "$status_file"
  fi
} 2>&1 | tee "$out/macos/macos.log"
status=$(cat "$status_file")
ssh_vm 'sudo cat /var/log/install.log' > "$out/macos/install.log" 2> /dev/null || true
echo "logs: $out/macos/macos.log, $out/macos/install.log"
exit "$status"
