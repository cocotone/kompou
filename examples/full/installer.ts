import { defineProduct, env, importDirectory, shortcutComponent, type ProductVersion } from "kompou";

// A per-user package (no admin rights needed) that shows most features:
// nested directories, multi-file components, registry, environment variables,
// a Start menu shortcut, major upgrades, raw table rows and JavaScript custom actions.
//
//   kompou build examples/full/installer.ts --dump-tables --validate
//   msiexec /i examples\full\installer.msi /l*v install.log

const REG_KEY = "Software\\Kompou examples\\Full";

// One component per file for everything in payload/docs, placed in DOCSFOLDER.
const docs = importDirectory("payload/docs", { directory: "DOCSFOLDER", feature: "Docs" });

const product = defineProduct({
  product: {
    name: "Kompou Full Example",
    manufacturer: "Kompou examples",
    // The version can come from CI: EXAMPLE_VERSION=1.1.0 kompou build ...
    version: env("EXAMPLE_VERSION", "1.0.0") as ProductVersion,
    upgradeCode: "{560FCD21-F312-464F-8F00-2D0FC42C03D0}",
    scope: "perUser",
    description: "Demonstrates Kompou features",
  },
  arp: {
    contact: "Kompou examples",
    helpLink: "https://example.invalid/help",
  },
  majorUpgrade: {
    downgradeErrorMessage: "A newer version of [ProductName] is already installed.",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou Full Example" },
    BINFOLDER: { parent: "INSTALLFOLDER", name: "bin" },
    DOCSFOLDER: { parent: "INSTALLFOLDER", name: "Documentation" },
    AppMenuFolder: { parent: "ProgramMenuFolder", name: "Kompou Full Example" },
  },
  features: {
    Main: { title: "Application", description: "The application files.", display: "expand", allowAbsent: false },
    Docs: { title: "Documentation", parent: "Main" },
  },
  components: {
    // A multi-file component needs an explicit key path.
    AppFiles: {
      directory: "BINFOLDER",
      feature: "Main",
      files: [{ source: "payload/bin/hello.cmd", id: "HelloCmd", keyPath: true }],
    },
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/README.txt" },
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [
        { root: "HKMU", key: REG_KEY, name: "InstallDir", value: "[INSTALLFOLDER]", keyPath: true },
        { root: "HKMU", key: REG_KEY, name: "Build", type: "integer", value: 42 },
        { root: "HKMU", key: REG_KEY, name: "Channels", type: "multiString", value: ["stable", "beta"] },
        { root: "HKMU", key: REG_KEY + "\\Empty", type: "createAndRemoveKey" },
      ],
      environment: [{ name: "KOMPOU_FULL_EXAMPLE_HOME", value: "[INSTALLFOLDER]", system: false }],
    },
    // Shortcuts in a per-user folder need a HKCU key path (ICE38/ICE43): the helper adds it.
    StartMenu: shortcutComponent({
      directory: "AppMenuFolder",
      feature: "Main",
      registryKey: REG_KEY,
      shortcuts: [
        {
          name: "Kompou Hello",
          description: "Runs the example script",
          target: { file: "HelloCmd" },
          workingDirectory: "BINFOLDER",
        },
      ],
    }),
    ...docs.components,
  },
  launchConditions: [{ condition: "VersionNT64", message: "This example requires 64-bit Windows." }],
  properties: { ARPNOREPAIR: "1" },
  customActions: {
    // Immediate: reads properties and sets one (only immediate actions may set properties).
    CheckEnvironment: {
      script: "ca/check.ts",
      sequence: { after: "CostFinalize", condition: "NOT Installed" },
    },
    // Rollback: undoes RecordInstall if the install fails later. It must be scheduled
    // before the action it undoes, so it is declared first.
    RecordInstallRollback: {
      script: "ca/record.ts",
      execute: "rollback",
      data: "[INSTALLFOLDER]",
      sequence: { after: "InstallFiles", condition: "NOT REMOVE" },
    },
    // Deferred: runs inside the install script and only sees its CustomActionData (`data`).
    RecordInstall: {
      script: "ca/record.ts",
      execute: "deferred",
      data: "[INSTALLFOLDER]|[ProductVersion]",
      sequence: { after: "RecordInstallRollback", condition: "NOT REMOVE" },
    },
  },
});

// Escape hatch: append rows to any table, typed for standard tables.
product.table("Property").add({ Property: "KOMPOU_EXAMPLE", Value: "full" });
// Custom tables declare their columns (IDT types; "*" marks the primary key).
product.table("KompouExampleConfig", { columns: { Key: "s72*", Value: "S255" } }).add({ Key: "mode", Value: "demo" });

export default product;
