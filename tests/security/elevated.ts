// A per-machine package whose native actions run as LocalSystem, for tests/security/elevated.ps1: configuration edits of
// files the package does not install, one of them with the value of a password field, a firewall rule whose remote
// addresses come from a property, and a scheduled task. FAIL=1 makes the installation, or the
// uninstallation, fail after them.
//
// KOMPOU_ELEVATED_VERSION (default 1.0.0): 2.0.0 makes the package that the script upgrades to (-Upgrade). The old version
// is removed in the same transaction (afterInstallInitialize), so a failed upgrade has to bring it back.
import { defineProduct, env, type ProductVersion } from "kompou";

const folder = "[CommonAppDataFolder]kompou-elevated-test\\";

export default defineProduct({
  product: {
    name: "Kompou elevated test",
    manufacturer: "Kompou tests",
    version: env("KOMPOU_ELEVATED_VERSION", "1.0.0") as ProductVersion,
    upgradeCode: "{E1B7C5A3-46D2-4F98-9C0E-73A85D1F2B64}",
    scope: "perMachine",
  },
  majorUpgrade: { schedule: "afterInstallInitialize" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou elevated test" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: { id: "HelloFile", source: "../fixtures/hello.txt" },
      configEdits: [
        { file: folder + "conf\\settings.json", path: "/key", value: "[ACCOUNTKEY]" },
        { file: folder + "conf\\web.config", path: "/configuration/appSettings/add[@key='Mode']/@value", value: "edited" },
      ],
      firewall: [{ id: "PeerRule", name: "Kompou elevated test", program: "[#HelloFile]", remoteAddresses: "[PEERS]" }],
      scheduledTasks: [
        {
          name: "kompou elevated test",
          folder: "Kompou tests",
          program: "[System64Folder]cmd.exe",
          arguments: "/c exit 0",
          triggers: [{ daily: { at: "03:00" } }],
        },
      ],
    },
  },
  ui: {
    dialogs: "folder",
    pages: {
      Account: { title: "Account", controls: [{ type: "edit", property: "ACCOUNTKEY", label: "&Key:", password: true }] },
    },
  },
  customActions: {
    FailRollback: {
      script: "../integration/ca/fail.ts",
      execute: "rollback",
      sequence: { after: "RegisterUser", condition: "FAIL=1" },
    },
    Fail: {
      script: "../integration/ca/fail.ts",
      execute: "deferred",
      sequence: { after: "FailRollback", condition: "FAIL=1" },
    },
  },
});
