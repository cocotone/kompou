# Samples

Short, self-contained definitions. Each one builds with 0 ICE errors and 0 warnings (they are part of
the test suite):

```console
> kompou build docs/samples/01-minimal.ts -o out/minimal.msi --validate --dump-tables
```

| File | Shows |
| ---- | ----- |
| [01-minimal.ts](01-minimal.ts) | one file in Program Files, per-machine |
| [02-per-user-shortcut.ts](02-per-user-shortcut.ts) | per-user install without elevation, Start menu shortcut |
| [03-registry-env.ts](03-registry-env.ts) | every registry value type, `removeRegistry`, values imported from a .reg file ([defaults.reg](payload/defaults.reg)), environment variables, appending to PATH |
| [04-import-directory.ts](04-import-directory.ts) | `importDirectory()` for a folder tree (with `exclude` patterns and attributes for every file), multi-file component with a key path |
| [05-raw-tables.ts](05-raw-tables.ts) | `product.table()` for standard tables (AppSearch/RegLocator) and custom tables |
| [06-custom-actions.ts](06-custom-actions.ts) | immediate, deferred and rollback script custom actions ([ca/](ca/)) |
| [07-upgrade.ts](07-upgrade.ts) | version from the environment, major upgrade options, launch condition |
| [08-plain.js](08-plain.js) | a CommonJS definition that needs no esbuild |
| [09-service-file-types.ts](09-service-file-types.ts) | a Windows service (with permissions to start and stop it), a file association (extension, ProgId, verb, MIME type) and a COM class |
| [10-ini-search.ts](10-ini-search.ts) | `searches` (registry, folder, versioned file) feeding a launch condition and an .ini file |
| [11-conditions.ts](11-conditions.ts) | feature conditions (Condition table), component conditions, `transitive`, `neverOverwrite`, `permanent` |
| [12-permissions.ts](12-permissions.ts) | `permissions` (MsiLockPermissionsEx, SDDL): a folder users can write, an administrators-only file, a settings key users can change |
| [13-fonts-typelib.ts](13-fonts-typelib.ts) | a font (Font table, [kompou-sample.ttf](payload/kompou-sample.ttf) from [tools/gen-sample-font.py](../../tools/gen-sample-font.py)) and a type library (TypeLib table, [kompou-sample.idl](payload/typelib/kompou-sample.idl)) |
| [14-copy-move-files.ts](14-copy-move-files.ts) | a copy of an installed file (DuplicateFile) and settings of an older version moved into place (MoveFile + AppSearch) |
| [15-media.ts](15-media.ts) | `media`: external cabinets next to the .msi, split by file count; an uncompressed layout (`SAMPLE_LAYOUT=uncompressed`) |
| [16-config-edits.ts](16-config-edits.ts) | `configEdits`: values in an XML ([app.config](payload/config/app.config)) and a JSON file ([appsettings.json](payload/config/appsettings.json)) set from properties, undone on uninstall |
| [17-firewall-tasks.ts](17-firewall-tasks.ts) | `firewall`, `scheduledTasks` (LocalSystem nightly, every user at logon) and `closeApplications`, per machine |

Payload files are in [payload/](payload/). Complete projects are in [../../examples](../../examples).
