// Recipe: a per-machine product whose main part is a Windows service.
//
// - The service runs as a built-in low-privilege account, starts automatically, is stopped before
//   an upgrade or uninstall replaces its file, and is removed on uninstall.
// - Its configuration is kept when the user changed it (neverOverwrite), also across upgrades.
// - Its data folder in ProgramData is writable by the service account only (permissions).
// - Users may start and stop the service without being administrators.
//
// The program is the test suite's sample-service.exe (see docs/samples/09-service-file-types.ts):
//   set SAMPLE_BIN_DIR=C:\src\kompou\build\x64\tests\Release
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: {
    name: "Cookbook Service",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{8B7D3F52-1E4C-4C1F-A6D2-9E0B5C7A3F64}",
  },
  // Removing the old version last keeps the service's files in place when they did not change.
  majorUpgrade: {
    downgradeErrorMessage: "A newer version of [ProductName] is already installed.",
    schedule: "afterInstallExecute",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook Service" },
    DATAFOLDER: { parent: "CommonAppDataFolder", name: "Cookbook Service" },
  },
  features: { Main: {} },
  components: {
    Service: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: `${bin}/sample-service.exe`,
      services: [
        {
          name: "KompouCookbookService",
          displayName: "Kompou Cookbook Service",
          description: "Installed by the Kompou service recipe.",
          start: "auto",
          account: "NT AUTHORITY\\LocalService",
          // Windows' defaults plus start and stop (RP, WP) for Users.
          permissions:
            "D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)(A;;LCRPWP;;;BU)",
        },
      ],
    },

    // A settings file the administrator edits. neverOverwrite keeps an existing file, so a repair
    // or an upgrade does not undo the changes. Uninstall removes it.
    Config: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../samples/payload/settings.ini",
      neverOverwrite: true,
    },

    // The service writes here. LocalService (LS) may change the folder; administrators and SYSTEM
    // keep full control; everyone else has no access.
    Data: {
      directory: "DATAFOLDER",
      feature: "Main",
      createFolders: [{ directory: "DATAFOLDER", permissions: "D:PAI(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;LS)" }],
      // Logs the service wrote are removed on uninstall.
      removeFiles: [{ directory: "DATAFOLDER", name: "*.log", on: "uninstall" }],
    },
  },
});
