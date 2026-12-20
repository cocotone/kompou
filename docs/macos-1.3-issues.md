# Making the macOS targets stable in v1.3.0

A work list for `--target pkg` and `--target dmg`, as of 2026-12-17 (branch `feature/target-macos-pkg-dmg`, from v1.2.0). No release
up to v1.2.0 contains them. v1.3.0 is to contain them, with the promises of [compatibility.md](compatibility.md), which are written.

Each session takes one or more entries. Delete an entry when it is done and move what stays useful to the page it belongs to.
Keep the numbers of the others. Delete this file before the tag ([20](#20-delete-this-file)): `docs/` is in the release packages.

Each entry says how it is known:

- **measured**: seen in a run;
- **read**: follows from the code or the workflows, not run;
- **not checked**: nobody has looked yet. It may turn out to be no problem.

A "Proposal" is not decided. [macos.md](macos.md#working-on-the-macos-targets) says where the code is, what is easy to get wrong, and
which checks must not run on a Mac that is in use.

## Order

1. Run macos-pkg.yml on main, without `only-signing` ([Checked](#checked) says what is left for it).
2. Then [20](#20-delete-this-file).

## Checked

On 2026-12-19, macos-pkg.yml passed on `bad0e24`. The `kompou` of every release build (Windows x64, x86 and ARM64, Linux x64 and arm64 with
glibc and with musl, both halves of the universal one for macOS) wrote the same bytes. So did the x86 and the x64 `kompou.exe` for a `.pkg` and a
`.dmg` with a file of more than 4 GiB and a `.pkg` with 100,000 files. porting.yml passed on `e1a4c34`, with `macos`.

On the same day, macos-pkg.yml with `only-signing` passed on `af11fd8`. Apple notarized the test packages signed with the Developer ID on Linux and on
Windows (rcodesign) and on macOS (`"signer": "apple"`, with a `keychainProfile` and with an API key). They passed every check on the newest macOS and on
macOS 15, on arm64 and on Intel, and so did the packages signed ad hoc. An earlier run had found that rcodesign on Windows left the hardened runtime out
of a framework in a bundle; `af11fd8` fixed it. A full run on `af11fd8` passed
too, with `sign.pkg-nested` on Windows, which also looks at helpers and at an app in a bundle. The entitlements came after these
runs. With them, `only-signing` passed on `e947bd2`: codesign gets `--preserve-metadata=entitlements` with the Developer ID too, and Apple notarized the packages.
Since then `framework.pkg` has an app with an entitlement, and `signature-check.sh` looks for it: passed in a VM with self-signed certificates, with
`rcodesign` and `apple`. With the Developer ID and notarized, an app signed by `apple` kept its entitlement (Kompou Tremolo, below). Left for the run on main
before the release: the same with `rcodesign`, and the unit tests of the entitlements on Windows and Linux.

The release packages have the licenses of miniz and of the Unicode data, and both in the SBOM, when they are built with the targets: looked at for macOS,
checked by `check-static.sh` for Linux (`bad0e24`), and looked at in the zips for Windows that ci.yml made from `63f4929` (x86 and ARM64 with the targets; x64
without them, and with neither).

On 2026-12-20, a whole product, Kompou Tremolo, passed ad hoc signed and notarized, also by hand in Finder and Installer, with no remarks on the windows
([macos.md](macos.md#how-the-packages-are-checked)). The names and defaults stay.

## Decided

On 2026-12-19:

- v1.3.0 has the targets, stable: the condition, a check with a whole product, is met ([Checked](#checked)).
- The signers `rcodesign` and `apple` become stable: `apple` passed with a Developer ID. `quill` stays
  experimental: it signs neither bundles nor packages, and nobody has run it.
- Packages are promised to work on macOS 13 and later ([macos.md](macos.md#supported-versions-of-macos)). macOS 14 was not checked.
- The names and defaults stay as they are: the keys of `macos`, `MacFolder`, the targets and stages of the command line, the macOS keys
  of signing.json, the file name `Uninstall <name>.pkg`, and the ids of the packages and of the features' choices
  ([macos.md](macos.md#the-ids-of-the-choices)). The ids with a `$` may change. Values that mean nothing became errors: `uninstaller: true`,
  a `window` or `iconSize` out of range, and a version that is not numbers (`KOMPOU1716`).
- What an upgrade does by default stays too: an older package is refused, and a feature that the user clears is removed. The uninstaller
  is written unless `uninstaller: false`.
- Upgrades between versions of Kompou: v1.2.0, built with the option, and `e1a4c34` write the same `.pkg` files and uninstallers (32 files), so the
  checks of upgrades and uninstallers hold for both. [macos.md](macos.md#working-on-the-macos-targets) says how to check it after a change.
- Entitlements get no key in v1.3.0. The signers `rcodesign` and `apple` keep those that the code has, and Kompou warns when a command loses them
  (`KOMPOU0426`; [signing.md](signing.md#entitlements)). A key can come later without breaking a definition.
- The targets stay an option of the build: `KOMPOU_MACOS_TARGETS`, `ON` by default and in the releases
  ([macos.md](macos.md#a-kompou-without-the-macos-targets)).

## Left

### 20. Delete this file

Before the tag v1.3.0. `docs/` is copied into the release packages.

## Not for v1.3.0

These are documented limits. They do not stop the release:

- kompou-gui builds `.msi` packages only. Its Practices dialog makes a definition for macOS and says to build it on the command line;
- a framework outside a bundle is not signed as a whole ([macos.md](macos.md#folders));
- a `postinstall` that fails is not rolled back ([macos-upgrades.md](macos-upgrades.md#when-something-fails));
- `duplicateFiles` and `configurableDirectory` (`KOMPOU1706`), and files of 8 GiB or more (`KOMPOU4101`);
- a missing entry of `previousFeatures` is not noticed ([macos-upgrades.md](macos-upgrades.md#limits)).
