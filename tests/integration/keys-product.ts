// Definition keys that no sample uses: product, arp, media, signing, major upgrade, icons and binaries,
// searches, sequences of your own. tests/definition-keys.cmake checks that every key the definition
// reader knows is used by a definition that builds; like every integration test, this one is built
// with --validate and imported again (kompou import) with no differences.
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: {
    name: "Keys Product",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E301}",
    productCode: "{7C2E5A91-0B3D-4F6E-8A17-29D4C6B8E302}",
    platform: "x64",
    comments: "Built by the Kompou key test.",
    keywords: "Kompou; tests",
  },
  arp: {
    aboutLink: "https://example.com/about",
    updateLink: "https://example.com/update",
    helpTelephone: "+1 555 0100",
    comments: "Installed by the Kompou key test.",
    readme: "[INSTALLFOLDER]readme.txt",
    icon: "app.ico",
    noModify: true,
    noRepair: true,
    noRemove: false,
  },
  icons: { "app.ico": "../../src/res/kompou.ico" },
  binaries: { Notes: "../fixtures/hello.txt" },
  properties: { GREETING: "Hi" },
  hiddenProperties: ["GREETING"],
  majorUpgrade: { migrateFeatures: false },
  media: { compression: "lzx", maxCabinetSize: 100 },
  // Read but unused without --signing (tests/signing builds signed packages).
  signing: {
    description: "Keys Product",
    url: "https://example.com/keys",
    include: ["*.js"],
    exclude: ["vendor/**"],
    alreadySigned: "replace",
    verifyExternalCabinets: false,
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Keys Product", shortName: "KEYSPROD" } },
  features: { Main: { allowAdvertise: true } },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: `${bin}/sample-service.exe` } },
  searches: {
    OLD_FOLDER: { directory: { path: "[ProgramFiles64Folder]Keys Product", depth: 1 } },
    NOTEPAD: { file: { name: "notepad.exe", path: "[WindowsFolder]", depth: 1, minVersion: "6.0", maxVersion: "99.0" } },
  },
  ui: { dialogs: "simple", launch: { file: "App", arguments: "--welcome" } },
  // An action of your own, scheduled by sequence number and before a standard action.
  tables: { CustomAction: [{ Action: "SetGreeting", Type: 51, Source: "GREETING", Target: "Hello" }] },
  sequences: {
    InstallUISequence: [{ action: "SetGreeting", before: "CostInitialize" }],
    InstallExecuteSequence: [{ action: "SetGreeting", sequence: 1050 }],
  },
});
