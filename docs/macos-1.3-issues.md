# Making the macOS targets stable in v1.3.0

A work list for `--target pkg` and `--target dmg`, as of 2026-12-17 (branch `feature/target-macos-pkg-dmg`, from v1.2.0). They
are [experimental](compatibility.md#experimental), and no release up to v1.2.0 contains them. v1.3.0 is to contain them, and to
make the promises of [compatibility.md](compatibility.md) for them.

Each session takes one or more entries. Delete an entry when it is done and move what stays useful to the page it belongs to.
Keep the numbers of the others. Delete this file before the tag ([20](#20-delete-this-file)): `docs/` is in the release packages.

Each entry says how it is known:

- **measured**: seen in a run;
- **read**: follows from the code or the workflows, not run;
- **not checked**: nobody has looked yet. It may turn out to be no problem.

A "Proposal" is not decided. [macos.md](macos.md#working-on-the-macos-targets) says where the code is, what is easy to get wrong, and
which checks must not run on a Mac that is in use.

## Order

1. Run macos-pkg.yml again for 21.
2. Check 14. 14 can still change a name or a default, and v1.3.0 waits for it, so start it early.
3. Do 10, 13 and 18 to 20 last, together: the texts that say experimental.

## Summary

| # | Issue | Kind | Known |
| - | ----- | ---- | ----- |
| [9](#9-licenses-and-the-sbom) | Licenses and the SBOM | build | Linux and macOS checked, Windows not |
| [10](#10-the-promises) | The promises | texts | read |
| [13](#13-texts-of-the-programs-that-say-experimental) | Texts of the programs that say experimental | texts | read |
| [14](#14-a-real-product) | A real product | check | measured, not signed |
| [18](#18-kompou-gui) | kompou-gui | texts | read |
| [19](#19-the-documentation) | The documentation | docs | read |
| [20](#20-delete-this-file) | Delete this file | docs | |
| [21](#21-the-hardened-runtime-of-nested-code-signed-on-windows) | The hardened runtime of nested code signed on Windows | bug | fixed, not run on Windows |
| [22](#22-entitlements) | Entitlements | signing | measured |

## Checked

On 2026-12-19, macos-pkg.yml passed on `bad0e24`. The `kompou` of every release build (Windows x64, x86 and ARM64, Linux x64 and arm64 with
glibc and with musl, both halves of the universal one for macOS) wrote the same bytes. So did the x86 and the x64 `kompou.exe` for a `.pkg` and a
`.dmg` with a file of more than 4 GiB and a `.pkg` with 100,000 files. porting.yml passed on `e1a4c34`, with `macos`.

On the same day, macos-pkg.yml with `only-signing` ran on `2a3f6b7`. Apple notarized the test packages signed with the Developer ID on Linux and on
Windows (rcodesign) and on macOS (`"signer": "apple"`, with a `keychainProfile` and with an API key). Gatekeeper accepts them on the newest macOS
and on macOS 15, on arm64 and on Intel. The packages of Linux and macOS passed every check. Those of Windows failed the check of the code signed ad hoc
([21](#21-the-hardened-runtime-of-nested-code-signed-on-windows)).

## Decided

On 2026-12-19:

- v1.3.0 has the targets, stable, when [14](#14-a-real-product) went well. Until then the texts say experimental.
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
- The targets stay an option of the build: `KOMPOU_MACOS_TARGETS`, `ON` by default and in the releases
  ([macos.md](macos.md#a-kompou-without-the-macos-targets)).

## Builds and releases

### 9. Licenses and the SBOM

The packages for macOS and Linux have the licenses of miniz and of the Unicode data, and both in the SBOM: looked at for macOS, and checked by
`check-static.sh` for Linux (macos-pkg.yml on `bad0e24`, x64 and arm64). Look into one zip for Windows: `licenses\miniz.txt`, `licenses\Unicode.txt`, and `miniz` and
`Unicode Character Database` in `sbom.spdx.json`. `tools/package-release.ps1` has not run with the targets.

## Promises

### 10. The promises

The tests are there: `mac_package_ids_are_frozen` for the ids, `api.surface` for the declarations, `diagnostics.coverage` for the codes. The texts
change with the others that say experimental, after [14](#14-a-real-product):

- [compatibility.md](compatibility.md): move what was [decided](#decided) from "Experimental" to the table of promises. Add the ids of the packages and of the
  features' choices there, as derived GUIDs are for `.msi`.
- [diagnostics.md](diagnostics.md#stability): the codes of macOS packages become stable. The warnings stay warnings (`KOMPOU0423`, `KOMPOU1713`, `KOMPOU1715`,
  `KOMPOU4107`): each is about something that can be intended, an unsigned test package for one.
- Remove `@experimental` in `types/msi.d.ts`.

### 13. Texts of the programs that say experimental

- `kompou targets`: the note, and `experimental` in `--json` (`src/cli/TargetsCommand.cpp`; its tests are in both test lists). The field stays.
- The usage text (`src/cli/Commands.cpp`), what `kompou init` says after a practice for macOS (`src/cli/InitCommand.cpp`), and the text of
  `KOMPOU0005` (`src/pipeline/BuildPipeline.cpp`).
- kompou-gui: [18](#18-kompou-gui).

## Checks

### 14. A real product

The product is an audio plug-in of the owner. It is confidential: do not name or describe it here, in commits or in issues. An earlier release was
packaged by a build of Kompou 1.1.0 with the targets, and none was distributed with a `.pkg` of another tool. On 2026-12-19, in a VM with macOS 26.6.2, with ad hoc signatures:

- its definition builds unchanged, without a warning;
- a newer release, packaged by the present Kompou with files added and removed for the test, upgrades it: the files are exactly those of the new one, the
  signatures of the bundles hold, and `auval` validates the Audio Unit before and after;
- the Audio Unit is removed when it is cleared, and an upgrade does not bring it back;
- the uninstaller of the `.dmg` removes the product, also the release that Kompou 1.1.0 packaged, and keeps the user's presets and the plug-in of another product.

A package of Kompou 1.1.0 installs over a newer release: the refusal of older packages came later, and cannot be added to a package that exists.

`auval` finds an Audio Unit only in the session of the screen, not over SSH: `sudo launchctl asuser <uid> sudo -u <user> auval ...`.

Left: sign and notarize it, download the `.dmg` with a browser, so that Gatekeeper checks it as for a customer, and look at the Finder window and the
pages of Installer. Write down what was unclear: that is the last chance to change names.

### 21. The hardened runtime of nested code signed on Windows

With rcodesign on Windows, and no `notarization` in signing.json, the code inside a bundle (frameworks, helpers, apps) was signed without the hardened
runtime. Kompou named that code with `/`, rcodesign compares its paths with `\`, and ignores a path that it does not know. The bundles themselves were
right, and so is everything signed with `notarization`, where rcodesign sets the hardened runtime itself.

Fixed: `rcodesignPaths` in `src/sign/Signer.cpp`. Left: `sign.pkg-nested` on Windows, which macos-pkg.yml runs without
`only-signing`. It fails when the paths do not match (checked in a VM). The run on main before the release checks the packages of Windows on macOS again.

### 22. Entitlements

Kompou signs code without entitlements, and signing.json and the definition have no key for them. An `.app` that was signed ad hoc with entitlements
loses them without a message (seen with `"signer": "apple"`; the arguments of rcodesign have none either). With the hardened runtime, an app needs one to use
the microphone, for example. Plug-ins are not affected: they run with the entitlements of their host.

What works now: sign the app before the build, with the Developer ID, the hardened runtime, a timestamp and its entitlements. Kompou keeps a signature
made with a certificate (`alreadySigned: "skip"`, the default). No page says so.

Proposal: for v1.3.0, say it in [signing.md](signing.md#macos-packages), and warn when the code to sign has entitlements. A key for them can come later
without breaking a definition.

## Texts

### 18. kompou-gui

kompou-gui builds `.msi` packages only. Its Practices dialog makes a definition for macOS and then says to build it on the command
line, "experimental" (`src/gui/web/app.js`).

Proposal: that stays a limitation in v1.3.0, and only the text changes. Building a `.pkg` in the Editor is a feature of its own.

### 19. The documentation

- README.md, README.ja.md and README.zh-CN.md; [examples/README.md](../examples/README.md) and the comment in
  `examples/audio-plugin/installer.ts`.
- [macos.md](macos.md): the status at the top; what is supported.
- [macos-upgrades.md](macos-upgrades.md), [uninstall.md](uninstall.md), [cli.md](cli.md#targets), [build.md](build.md),
  [signing.md](signing.md#macos-packages), [signing-agents.md](signing-agents.md#macos-packages-are-experimental), [llms.txt](llms.txt),
  [porting/README.md](../porting/README.md).
- [releasing.md](releasing.md): the secrets that macos-pkg.yml needs for notarization are those of the App Store Connect API key. An Apple ID
  is enough for release-macos.yml only.
- The public site (`site/`) does not mention the macOS targets. Change it only when the owner asks for it.

Find the rest with `git grep -i experimental`.

### 20. Delete this file

Before the tag v1.3.0. `docs/` is copied into the release packages.

## Not for v1.3.0

These are documented limits. They do not stop the release:

- a framework outside a bundle is not signed as a whole ([macos.md](macos.md#folders));
- a `postinstall` that fails is not rolled back ([macos-upgrades.md](macos-upgrades.md#when-something-fails));
- `duplicateFiles` and `configurableDirectory` (`KOMPOU1706`), and files of 8 GiB or more (`KOMPOU4101`);
- a missing entry of `previousFeatures` is not noticed ([macos-upgrades.md](macos-upgrades.md#limits)).
