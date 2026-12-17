# Compatibility

From v1.0.0 on, Kompou follows semantic versioning. A minor or patch release (1.x) does not break a
definition that builds with an earlier 1.x, and the packages that two 1.x versions build from the
same definition upgrade each other. Breaking changes come only with a major version (2.0). The
[experimental](#experimental) parts are the exception.

## What stays compatible in 1.x

| Part | Promise | Checked by |
| ---- | ------- | ---------- |
| Definition API: the declarations of [types/msi.d.ts](../types/msi.d.ts) (keys, their types and values, `defineProduct`, `importDirectory`, `importRegFile`, `shortcutComponent`, `loc`, `env`, `defineCustomAction`, the `Session` of custom actions) | Nothing is removed, renamed or narrowed. New keys, values and functions may be added. | ctest `api.surface` compares the declarations with [tests/api/msi.d.ts.api](../tests/api/msi.d.ts.api) |
| `.json` definitions | The same keys as the TypeScript API, with the same meaning, plus `customActions.<id>.code` ([definition.md](definition.md#customactions--customaction-binary-sequence-tables)). Shorthands that the reader also takes (a single string where the types want an array) keep working. | ctest `definition.keys` |
| Meaning of a definition | A key keeps its effect on the package and its default. A fix may change a package only where it did not do what the documentation says. | the test packages, ICE validation and install round trips in CI |
| Derived GUIDs | Without `productCode` and `guid`, the ProductCode and the component GUIDs come from the same inputs (upgrade code, version, platform; the key path's location) and are the same with every 1.x. Packages built by different 1.x versions follow the component rules across upgrades. | unit test `derived_guids_are_frozen` |
| Diagnostic codes | A code keeps its meaning and severity; see [diagnostics.md](diagnostics.md#stability). | ctest `diagnostics.coverage` |
| Command line | The commands and options in [cli.md](cli.md) keep their meaning; the exit codes stay (`0` success, `1` errors; warnings never fail a command). | the `cli.*` tests |
| Machine-readable output | `kompou inspect` (`"format": "kompou-inspect/1"`), `--json-diagnostics`, `kompou dump`, `--dump-tables` and `kompou targets --json` keep their fields; new fields may be added. | |

Not covered, and free to improve in a minor version:

- New warnings of kompou. Warnings never fail a build, so a definition that built before still
  builds.
- The text of messages, the layout of human-readable output, and the look and texts of the built-in
  dialogs.
- Details of the tables that do not change what the package installs: generated ids and short
  names, row order, sequence numbers between standard actions, the custom action host's version.
- `tables` and `product.table()` write raw rows; what they mean is Windows Installer's business.
- `extras\` of the release zip (the Windows Sandbox E2E test and the Visual C++ runtime tools): their
  scripts, options and output. Their files carry their own version in `format`
  (`kompou-sandbox-scenario/1`, `kompou-sandbox-result/1`, `kompou-vcrt-deps/1`,
  `kompou-vcredist-knowledge/1`), which changes when their shape does. The helpers of
  `extras\vcredist\templates\vcruntime.ts` are an extra too, not part of the `kompou` module.

A package always contains its own copy of the custom action host, so a package built with one
Kompou version never depends on another version at install time.

## Experimental

The macOS targets ([macos.md](macos.md)) are experimental, and the releases are built without them. The
promises above do not cover these parts yet, and a minor version may change, rename or remove them:

- in a definition: the `macos` section (`MacosSpec`, `MacPkgSpec`, `MacUninstallerSpec`, `MacDmgSpec`), the folders of
  `MacFolder`, and the values `"pkg"` and `"dmg"` of `target()`
- on the command line: `--target pkg`, `--target dmg` and `kompou sign --stage pkg`, with their options and
  output
- in `signing.json`: the signers `rcodesign`, `quill` and `apple`, and the keys for Developer ID
  certificates and notarization ([signing.md](signing.md#macos-packages))
- the `.pkg` and `.dmg` files that a definition builds
- the diagnostics of macOS packages: `KOMPOU1700`–`1799`, `KOMPOU4100`–`4199`, `KOMPOU0422` and
  `KOMPOU0423`. Their meaning and severity may change; a retired code is still not reused.

Every build reads the `macos` section, so a change to its keys can also stop the `.msi` build of a
definition that has one. A definition that uses none of these parts is not affected. `target()` itself and
its value `"msi"` are covered by the promises above.

## Deprecated

Deprecated names keep building in 1.x, most of them with a warning that names the replacement.
They are removed in 2.0 at the earliest.

| Deprecated | Since | Use instead | Warning |
| ---------- | ----- | ----------- | ------- |
| `harvestDirectory()` | v0.4.1 | `importDirectory()` | `KOMPOU0206` |
| `ui.dialogs`: `"minimal"`, `"installDir"`, `"featureTree"`, `"mondo"`, `"advanced"` | v0.4.1 | `"simple"`, `"folder"`, `"features"`, `"setupType"`, `"scope"` | `KOMPOU1212` |
| `services[].interactive` | v1.0.0 | leave it out: it has no effect since Windows Vista | none |

## Changing the API

For contributors:

1. Only add: a new optional key, a new value of a union, a new function. Removing or renaming
   something, making a key required or a type narrower, or changing a default waits for 2.0;
   until then, add the new name and deprecate the old one (it keeps working, with a warning, and
   is listed above). The [experimental](#experimental) parts may change in a minor version.
2. Describe the key in [definition.md](definition.md) and use it in a definition that the tests
   build (ctest `definition.keys`).
3. Update the frozen declarations: `node tools/api-surface.mjs --write` (`npm run api` checks them).
   ctest `api.surface` lists what changed, apart from what was added.
4. A new diagnostic code gets a test and a row in [diagnostics.md](diagnostics.md#all-codes).
