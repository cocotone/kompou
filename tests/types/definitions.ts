// Compile-time tests for types/msi.d.ts (run with `npm run typecheck`).
// Every `@ts-expect-error` line must fail to type-check; if the types become
// looser, tsc reports "Unused '@ts-expect-error' directive".
import { defineCustomAction, defineProduct, type CustomActionResult, importDirectory, shortcutComponent } from "kompou";

const base = {
  name: "Types",
  manufacturer: "Kompou tests",
  version: "1.0.0",
  upgradeCode: "{11111111-2222-3333-4444-555555555555}",
} as const;

// A valid definition.
const ok = defineProduct({
  product: { ...base },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Types" },
    SUB: { parent: "INSTALLFOLDER", name: "sub" },
  },
  features: { Main: { title: "Main" }, Extra: { parent: "Main", level: 1000, conditions: [{ level: 1, condition: "EXTRA" }] } },
  components: {
    A: { directory: "SUB", feature: "Main", file: "a.txt" },
    B: { directory: "INSTALLFOLDER", features: ["Main", "Extra"], registry: [{ key: "Software\\T", name: "x", value: "1", keyPath: true }] },
    C: { directory: "INSTALLFOLDER", feature: "Main", registry: [{ key: "Software\\T", type: "integer", name: "n", value: 1, keyPath: true }] },
  },
  customActions: {
    Ca: { script: "ca.ts", execute: "deferred", data: "[INSTALLFOLDER]", sequence: { after: "InstallFiles" } },
  },
});
ok.table("Property").add({ Property: "X", Value: "1" });
ok.table("MyTable", { columns: { Id: "s72*", Value: "S255" } }).add({ Id: "a", Value: null });

defineProduct({
  product: { ...base },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "T" } },
  features: { Main: {} },
  components: {
    // @ts-expect-error unknown directory id
    A: { directory: "NOPE", feature: "Main", file: "a.txt" },
  },
});

defineProduct({
  product: { ...base },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "T" } },
  features: { Main: {} },
  components: {
    // @ts-expect-error unknown feature id
    A: { directory: "INSTALLFOLDER", feature: "Mian", file: "a.txt" },
  },
});

defineProduct({
  product: { ...base },
  directories: {
    // @ts-expect-error parent must be a declared or standard directory
    INSTALLFOLDER: { parent: "ProgramFiles65Folder", name: "T" },
  },
});

// @ts-expect-error upgradeCode must look like a GUID
defineProduct({ product: { ...base, upgradeCode: "not-a-guid" } });

// @ts-expect-error version must be dotted numbers
defineProduct({ product: { ...base, version: "v1" } });

defineProduct({
  product: { ...base },
  features: { Main: {} },
  components: {
    A: {
      directory: "ProgramFiles64Folder",
      feature: "Main",
      // @ts-expect-error integer registry values take numbers, not arrays
      registry: [{ key: "Software\\T", type: "integer", value: ["1"] }],
    },
  },
});

defineProduct({
  product: { ...base },
  features: { Main: {} },
  components: {
    A: {
      directory: "ProgramFiles64Folder",
      feature: "Main",
      // @ts-expect-error key operations take no value
      registry: [{ key: "Software\\T", type: "createKey", value: "x" }],
    },
  },
});

defineProduct({
  product: { ...base },
  customActions: {
    // @ts-expect-error a placement has exactly one of after / before / sequence
    Ca: { script: "ca.ts", sequence: { after: "InstallFiles", before: "InstallFinalize" } },
  },
});

// @ts-expect-error typed standard table rows: unknown column
ok.table("Property").add({ Property: "X", Valeu: "1" });

// @ts-expect-error custom column types use IDT notation
ok.table("Bad", { columns: { Id: "string" } });

// Helpers keep the feature/directory ids typed.
const h = importDirectory("payload", { directory: "INSTALLFOLDER", feature: "Main" });
const s = shortcutComponent({
  directory: "ProgramMenuFolder",
  feature: "Main",
  registryKey: "Software\\T",
  shortcuts: [{ name: "T", target: "[INSTALLFOLDER]t.exe" }],
});
void h;
void s;

export const action = defineCustomAction((session) => {
  session.log(session.property("INSTALLFOLDER"));
  return session.mode === "rollback" ? "skip" : "success";
});

export function badResult(): CustomActionResult {
  // @ts-expect-error results are a fixed set of strings
  return "ok";
}

defineProduct({
  product: { ...base },
  searches: {
    FOUND: { directory: { path: "[WindowsFolder]Fonts" } },
    // @ts-expect-error search properties must be public (UPPERCASE)
    found: { directory: { path: "[WindowsFolder]Fonts" } },
  },
});

defineProduct({
  product: { ...base },
  searches: {
    // @ts-expect-error exactly one of registry / directory / file
    BOTH: { directory: { path: "C:\\" }, file: { name: "a.txt", path: "C:\\" } },
  },
});

defineProduct({
  product: { ...base },
  features: { Main: {} },
  components: {
    Svc: {
      directory: "ProgramFiles64Folder",
      feature: "Main",
      file: "svc.exe",
      // @ts-expect-error start types are a fixed set
      services: [{ name: "Svc", start: "automatic" }],
    },
  },
});

// Native actions: firewall rules, configuration edits, scheduled tasks, programs to close.
defineProduct({
  product: { ...base },
  features: { Main: {} },
  components: {
    Server: {
      directory: "ProgramFiles64Folder",
      feature: "Main",
      file: { source: "server.exe", id: "ServerExe" },
      firewall: [
        { name: "Server", program: "[#ServerExe]", port: 8080, profiles: ["domain", "private"] },
        { name: "Discovery", port: "5000-5010", protocol: "udp", direction: "in", remoteAddresses: "LocalSubnet" },
        // @ts-expect-error profiles are domain, private and public
        { name: "Bad", port: 1, profiles: ["home"] },
      ],
      configEdits: [
        { file: "[INSTALLFOLDER]app.config", path: "/configuration/appSettings/add[@key='Port']/@value", value: "[PORT]" },
        { file: "[INSTALLFOLDER]appsettings.json", path: "/Port", value: 8080 },
        { file: "[INSTALLFOLDER]appsettings.json", path: "/Legacy", action: "remove" },
        // @ts-expect-error the format is xml or json
        { file: "a.ini", path: "/a", value: "1", format: "ini" },
      ],
      scheduledTasks: [
        { name: "Nightly", program: "[#ServerExe]", triggers: [{ daily: { at: "03:00" } }, { weekly: { at: "12:00", days: ["monday"] } }] },
        { name: "Logon", program: "[#ServerExe]", runAs: "users", triggers: [{ logon: { delay: "PT30S" } }, { boot: true }] },
        // @ts-expect-error days are names of weekdays
        { name: "Bad", program: "x.exe", triggers: [{ weekly: { at: "12:00", days: ["mon"] } }] },
        // @ts-expect-error runAs is a fixed set
        { name: "Bad", program: "x.exe", runAs: "admin", triggers: [{ logon: true }] },
      ],
    },
  },
  closeApplications: {
    Server: { target: "[#ServerExe]", terminate: true, timeout: 5 },
    // @ts-expect-error target is required
    Tray: { terminate: true },
  },
});

// Entries of `sequences`: the action and exactly one of after / before / sequence.
defineProduct({
  product: { ...base },
  sequences: {
    InstallExecuteSequence: [
      { action: "MyAction", after: "InstallFiles", condition: "NOT Installed" },
      { action: "Other", sequence: 6601 },
      // @ts-expect-error after and sequence together
      { action: "Both", after: "InstallFiles", sequence: 6602 },
      // @ts-expect-error no placement
      { action: "Nowhere" },
    ],
  },
});

// The macOS targets (`macos`): the folders of macOS, the processors, and the folders whose location
// can be replaced.
defineProduct({
  product: { ...base },
  directories: { PLUGIN: { parent: "MacVST3Folder", name: "Types.vst3" } },
  features: { Main: { title: "Main" } },
  components: {
    Bin: { directory: "PLUGIN", feature: "Main", file: "a.bin" },
    Presets: { directory: "MacAudioPresetsFolder", feature: "Main", file: "a.vstpreset", createFolders: ["MacFontsFolder"] },
  },
  macos: {
    pkg: {
      identifier: "com.example.types",
      hostArchitectures: ["arm64", "x86_64"],
      installLocations: { MacVST3Folder: "/Library/Audio/Plug-Ins/VST3" },
      previousFeatures: { Presets: ["Main"], Extras: [] },
      packageIdentifiers: { Main: "com.example.Types_Main.pkg", Presets: "Types Presets" },
      uninstaller: { script: "uninstall.sh" },
    },
    dmg: { volumeName: "Types", window: { width: 640, height: 400 } },
  },
});
defineProduct({
  product: { ...base },
  features: { Main: { title: "Main" } },
  macos: {
    pkg: {
      // @ts-expect-error not a feature of this definition
      previousFeatures: { Presets: ["Sounds"] },
      // @ts-expect-error not a processor of macOS
      hostArchitectures: ["x64"],
      // @ts-expect-error not a macOS folder
      installLocations: { ProgramFiles64Folder: "/Applications" },
      // @ts-expect-error written by default: only false, or the settings
      uninstaller: true,
    },
    // @ts-expect-error the window needs both sizes
    dmg: { window: { width: 640 } },
  },
});
