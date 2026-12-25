# Security policy

## Reporting a vulnerability

Please report vulnerabilities privately, through GitHub's private vulnerability reporting: the
**Security** tab of this repository, then **Report a vulnerability**. Do not open a public issue
for them.

Useful in a report: the Kompou version (`kompou --version`), the definition or package that shows
the problem (as small as you can make it), what an attacker needs (a standard user account, a
modified package, a property on the command line, ...) and what they gain.

Reports about the packages that Kompou builds are in scope as much as reports about Kompou itself
(on Windows, macOS or Linux):
for example, a way for a standard user to make the custom action host run other code, or change
another file, as LocalSystem.

## Supported versions

Fixes go into the latest release. From 1.0.0 on, that is the latest 1.x
([docs/compatibility.md](docs/compatibility.md)). A package built with a fixed version contains the
fixed custom action host; packages built before keep their own copy, so rebuild and re-release
them.

## The signing key of the Linux packages

The Linux packages of the releases after 1.3.4 are signed with this GPG key: a detached signature
(`<file>.asc`) of each package and of `SHA256SUMS-linux.txt`, and the signature inside each `.rpm`.

- User ID: `Kompou Release Signing <company@cocotone.jp>`
- Fingerprint: `0AFA AC30 2E93 BD0F 8749  AFCC 15BF FBC0 F5FB 12DB`
- Public key: [kompou.asc](kompou.asc) in this repository
  (<https://raw.githubusercontent.com/cocotone/kompou/main/kompou.asc>). It is not among the files of
  a release: a key that comes with the files it signs proves nothing.

[docs/install.md](docs/install.md#checking-the-signature) says how to check a package with it.

## How Kompou is secured

[docs/security.md](docs/security.md) describes the model: where the code of custom actions comes
from, what the native actions check when they run as LocalSystem, signing, and how the third-party
code is pinned and listed in the SBOM of each release.
