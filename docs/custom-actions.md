# Custom actions in JavaScript / TypeScript

A custom action runs your own code during an installation. Most installations need none: look for a
key of the [definition](definition.md) first. What these keys write is rolled back when the
installation fails and removed on uninstall, without code of yours.

| To do this | Use |
| ---------- | --- |
| Install, copy or remove files and folders | `files`, `createFolders`, `duplicateFiles`, `removeFiles`, `moveFiles` (what `removeFiles` and `moveFiles` do is not undone on uninstall) |
| Write registry values, .ini lines, environment variables | `registry`, `iniFiles`, `environment` |
| Remove old registry values | `removeRegistry` (not undone on uninstall) |
| Set values in XML or JSON files | `configEdits` |
| Create shortcuts, services, scheduled tasks, firewall rules | `shortcuts`, `services`, `scheduledTasks`, `firewall` |
| Register file types, COM classes, type libraries, fonts | `extensions`, `classes`, `typeLibs`, `files[].font` |
| Read the registry or the file system before the installation | `searches` |
| Close a running program | `closeApplications` |

`kompou build` lints scripts that look like they do one of those things (see
[diagnostics.md](diagnostics.md#lint-rules-for-custom-actions)).

Script actions work in x64, x86 and ARM64 packages: Kompou embeds the host DLL that matches
`product.platform`.

When you do need logic, write it as a script:

```ts
// installer.ts
customActions: {
  Detect: { script: "ca/detect.ts", sequence: { after: "CostFinalize", condition: "NOT Installed" } },
}
```

```ts
// ca/detect.ts
import { defineCustomAction } from "kompou";

export default defineCustomAction((session) => {
  const dir = session.property("INSTALLFOLDER");
  session.log(`installing into ${dir}`);
  session.setProperty("DETECTED", "1");
  return "success";
});
```

Each script is bundled with esbuild (imports and npm packages included) and stored in the Binary
table. At install time a small host DLL (`KompouCaHost`, in the Binary table) runs it in QuickJS. The
host only runs code from the package itself. Nothing is downloaded, and nothing is read from disk.
See [Security](#security) for where deferred code comes from.

## The session object

| Member | Windows Installer API | Available in |
| ------ | --------------------- | ------------ |
| `action` | name of the running action | all |
| `mode` | `"immediate"`, `"deferred"`, `"rollback"`, `"commit"` | all |
| `data` | `CustomActionData` (the formatted `data` of the action) | deferred / rollback / commit |
| `property(name)` | `MsiGetProperty` | immediate (deferred: only a few properties) |
| `setProperty(name, value)` | `MsiSetProperty` | immediate |
| `format(text)` | `MsiFormatRecord` (`[Prop]`, `[#File]`, …) | immediate (deferred: limited) |
| `evaluateCondition(cond)` | `MsiEvaluateCondition` | immediate |
| `log(message)` | `INSTALLMESSAGE_INFO` (shows in `msiexec /l*v`) | all |

Return values: `"success"` (or nothing), `"failure"` (the install fails and rolls back),
`"skip"` (skip the remaining actions), `"cancel"` (user cancel). A thrown exception counts as
`"failure"`, and its message is written to the log as `script error: …`. Scripts are synchronous:
there is no event loop, timers or I/O beyond the session API, and returning a Promise is an error.

## Execution modes

![What runs when](images/sequences.svg)

```ts
customActions: {
  // Rollback first: it must already be scheduled when the action it undoes runs.
  WriteMarkerRollback: { script: "ca/marker.ts", execute: "rollback", data: "[INSTALLFOLDER]",
                         sequence: { after: "InstallFiles", condition: "NOT REMOVE" } },
  WriteMarker:         { script: "ca/marker.ts", execute: "deferred", data: "[INSTALLFOLDER]|[ProductVersion]",
                         sequence: { after: "WriteMarkerRollback", condition: "NOT REMOVE" } },
}
```

| `execute` | When it runs | Can change the system? |
| --------- | ------------ | ---------------------- |
| `immediate` (default) | while the installer builds the script; can read/set properties | should not |
| `deferred` | inside the install transaction, in order with InstallFiles etc. | yes (elevated for per-machine when `impersonate: false`) |
| `rollback` | only if the install fails after it was scheduled | undo the deferred action |
| `commit` | after the transaction succeeded | cleanup |

Deferred, rollback and commit actions cannot read properties. Pass what they need through `data`,
which is formatted (`[INSTALLFOLDER]`, `[ProductVersion]`) when the action is scheduled.
`impersonate: false` runs a deferred action as LocalSystem. `ignoreResult: true` continues even if
the script fails.

## What gets generated

![A script custom action, end to end](images/custom-actions.svg)

For an action `X`:

| Row | Purpose |
| --- | ------- |
| `CustomAction X_Select` (Type 51, immediate actions) | sets `KompouCurrentAction = X`, so the host knows which script to run |
| `CustomAction X_Schedule` (Type 51, deferred, rollback and commit actions) | sets property `X`, which becomes X's CustomActionData, to `X\|~\|<formatted data>` (+8192 when the data is hidden) |
| `CustomAction X` (Type 1, +1024 deferred, +256 rollback, +512 commit, +2048 no-impersonate, +8192 hidden data, +64 ignore result) | runs `RunScript` in the host DLL |
| `Binary KompouCaHost` | the host DLL (QuickJS + bindings), matching the package platform, with the code of the deferred, rollback and commit actions embedded as a resource |
| `Binary KompouJs.X` | the bundled script |
| `KompouScript` (custom table) | action → script binary and data template |

The two actions are placed next to each other in the sequence with the same condition. Run
`kompou build --dump-tables` to see every row.

## Secrets and the install log

A verbose log (`msiexec /l*v`) contains every property value and the CustomActionData of each
deferred action. List secret properties in `hiddenProperties` (the `MsiHiddenProperties` property):

```ts
hiddenProperties: ["DB_PASSWORD"],
customActions: {
  // data references DB_PASSWORD, so its CustomActionData is hidden automatically.
  ConfigureDb: { script: "ca/db.ts", execute: "deferred", impersonate: false, data: "[DB_PASSWORD]",
                 sequence: { after: "InstallFiles", condition: "NOT REMOVE" } },
  // hideData hides the data of an action that holds a secret from elsewhere.
  Activate: { script: "ca/activate.ts", execute: "deferred", data: "[#license.key]", hideData: true,
              sequence: { after: "ConfigureDb", condition: "NOT REMOVE" } },
}
```

A deferred action whose `data` references a hidden property, or that sets `hideData: true`, gets
the hidden-target bit (+8192) and is added to `MsiHiddenProperties`, so the log shows
`**********` for its data. `session.log()` writes what it is given: do not log secrets from a script.

## Security

- **Deferred code comes from the host DLL, not from CustomActionData.** `X` may run as LocalSystem
  (`impersonate: false`). `kompou build` therefore embeds the code of every deferred, rollback and
  commit action in its private copy of the host DLL, and CustomActionData only names the action
  and carries its data. Tampering with CustomActionData cannot choose the code that runs elevated.
- **No code of the user's session prepares CustomActionData.** `X_Schedule` is a Type 51 action:
  Windows Installer formats the data itself. (Before Kompou 1.0 it was a DLL action that ran as the
  user, a process the user could change.)
- **`session.data` is still input.** It comes from properties, and whoever sets those properties
  (the command line, a transform, the user interface) chooses the data. A script that runs as
  LocalSystem should check `session.data` (for example, that a path is inside `[INSTALLFOLDER]`)
  before it uses it.
- **`--cahost` must come from the same Kompou version.** Kompou refuses a host DLL older than
  `KOMPOU_CAHOST_PROTOCOL` 4 for deferred script actions, firewall rules, configuration edits,
  scheduled tasks and `closeApplications` (`KOMPOU0212`). Kompou writes a resource into its copy of the
  DLL, so an existing signature of that DLL becomes invalid; `--signing` signs Kompou's copy after the
  scripts are embedded ([signing.md](signing.md)).
- **Bundled npm packages run at install time,** possibly as LocalSystem. Pin them with a lockfile and
  keep custom action dependencies few.

See [security.md](security.md) for the security model of Kompou as a whole.

## Debugging

```console
> msiexec /i app.msi /l*v install.log
> findstr /c:"kompou:" install.log
```

Each `session.log()` line appears as `kompou: [Action] message`. Script errors appear as
`kompou: [Action] script error: …`.
