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

## How Kompou is secured

[docs/security.md](docs/security.md) describes the model: where the code of custom actions comes
from, what the native actions check when they run as LocalSystem, signing, and how the third-party
code is pinned and listed in the SBOM of each release.
