#!/bin/sh
# Installs, upgrades and removes the packages of build-packages.sh on another Linux system: in a container of its image, with
# systemd running in it, so that the checks of the service run too (../install-check.sh, ../install-check-rpm.sh). The container
# is removed afterwards. It needs Docker, and a processor of the packages (x64, arm64).
#
#   tests/linux/ci/check-in-container.sh <image, e.g. debian:13> <folder with the packages>
#
# The container is privileged: systemd needs its own control groups. Run it on a throwaway machine, such as a CI runner or a VM.
set -eu
image=$1
packages=$(cd "$2" && pwd)
tests=$(cd "$(dirname "$0")/.." && pwd)
case $(uname -m) in
  x86_64) platform=x64 ;;
  aarch64 | arm64) platform=arm64 ;;
  *) echo "check-in-container: no packages for $(uname -m)" >&2; exit 1 ;;
esac
name=kompou-check-$$
trap 'docker rm -f "$name" > /dev/null 2>&1 || true' EXIT

# What the images leave out: systemd, and the programs that read the file types and the menu entries. The images of Debian and
# Ubuntu forbid packages to start services (policy-rc.d), which a computer does not.
docker run -d --name "$name" --privileged --tmpfs /run --tmpfs /run/lock \
  -v "$tests:/tests:ro" -v "$packages:/packages:ro" "$image" sh -euc '
    if command -v apt-get > /dev/null; then
      export DEBIAN_FRONTEND=noninteractive
      apt-get update -qq
      apt-get install -y -qq systemd systemd-sysv shared-mime-info desktop-file-utils
      rm -f /usr/sbin/policy-rc.d
    elif command -v zypper > /dev/null; then
      zypper --non-interactive install systemd shared-mime-info desktop-file-utils
    else
      dnf -y install systemd shared-mime-info desktop-file-utils
    fi
    touch /prepared
    exec /usr/lib/systemd/systemd' > /dev/null

# systemd is up when its state is running, or degraded: units of the image that do not work in a container.
state=
for _ in $(seq 150); do
  if [ "$(docker inspect -f '{{.State.Running}}' "$name")" != true ]; then break; fi
  state=$(docker exec "$name" sh -c '[ ! -e /prepared ] || systemctl is-system-running' 2> /dev/null || true)
  case $state in running | degraded) break ;; esac
  sleep 2
done
case $state in
  running | degraded) ;;
  *) docker logs "$name" 2>&1 | tail -n 40; echo "check-in-container: systemd does not run in $image (state: $state)" >&2; exit 1 ;;
esac

docker exec "$name" sh -c '. /etc/os-release; echo "$PRETTY_NAME"; systemctl --version | head -n 1'
if docker exec "$name" sh -c 'command -v dpkg > /dev/null'; then
  format=deb check=install-check.sh
else
  format=rpm check=install-check-rpm.sh
fi
docker exec "$name" sh "/tests/$check" "/packages/keys-1.2.3-$platform.$format" "/packages/keys-1.3.0-$platform.$format"
