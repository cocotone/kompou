// Native actions of a per-user package, checked by tests/smoke/native.ps1: edits of configuration
// files the package does not install (undone on uninstall), a scheduled task of the installing
// user, and a program closed before the installation starts. FAIL=1 makes the installation fail
// after the native actions: the edits and the task must then be rolled back. (It fails before the
// product is published: rolling back the publication of a per-user product run without elevation
// leaves its registration behind on some machines.)
import { defineProduct } from "kompou";

const settings = "[LocalAppDataFolder]kompou-native-test\\settings.json";
const webConfig = "[LocalAppDataFolder]kompou-native-test\\web.config";

export default defineProduct({
  product: {
    name: "Kompou native test",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{2A92275E-4E16-4690-A4AA-909C6670DD2F}",
    scope: "perUser",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou native test" } },
  properties: { MODE: "installed" },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      configEdits: [
        { file: settings, path: "/mode", value: "[MODE]" },
        { file: settings, path: "/folders/app", value: "[INSTALLFOLDER]" },
        { file: settings, path: "/legacy", action: "remove" },
        { file: webConfig, path: "/configuration/appSettings/add[@key='Mode']/@value", value: "[MODE]" },
        { file: webConfig, path: "/configuration/system.web/compilation/@debug", action: "remove" },
      ],
      scheduledTasks: [
        {
          name: "kompou native test",
          folder: "Kompou tests",
          description: "Registered by the Kompou native test package.",
          program: "[System64Folder]cmd.exe",
          arguments: "/c exit 0",
          triggers: [{ logon: true }, { daily: { at: "03:00" } }],
        },
      ],
    },
  },
  closeApplications: { CloseTest: { target: "kompou-close-test.exe", terminate: true, timeout: 2 } },
  customActions: {
    FailRollback: {
      script: "ca/fail.ts",
      execute: "rollback",
      sequence: { after: "RegisterUser", condition: "FAIL=1 AND NOT REMOVE" },
    },
    Fail: {
      script: "ca/fail.ts",
      execute: "deferred",
      sequence: { after: "FailRollback", condition: "FAIL=1 AND NOT REMOVE" },
    },
  },
});
