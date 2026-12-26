// Permissions of installed folders, files and registry keys (MsiLockPermissionsEx table): a log
// folder in ProgramData that every user may write to, a file only administrators may read, and a
// settings key that users may change. (Services: see 09-service-file-types.ts.)
//
// Each `permissions` is a security descriptor string (SDDL). The common pieces:
//   D:            the access list; D:P... = protected (does not inherit from the parent)
//   (A;OICI;FA;;;SY)  Allow, inherited by files (OI) and folders (CI), full access (FA), SYSTEM (SY)
//   BA = Administrators, BU = Users, AU = Authenticated Users, IU = interactive users
//   FA full, FR read, 0x1301bf modify (read, write, execute, delete); KA / KR / KW for registry keys
import { defineProduct } from "kompou";

const USERS_MODIFY = "D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)";
const ADMINS_ONLY = "D:P(A;;FA;;;SY)(A;;FA;;;BA)";
const USERS_WRITE_KEY = "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)";
const USERS_READ_KEY = "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;BU)";

export default defineProduct({
  product: {
    name: "Sample Permissions",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{B908BEC5-0BD5-4B83-AA15-D985DAE077F4}",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Permissions" },
    DATAFOLDER: { parent: "CommonAppDataFolder", name: "Sample Permissions" },
    LOGSFOLDER: { parent: "DATAFOLDER", name: "Logs" },
  },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },

    // ProgramData is read-only for users by default. The program writes its logs here, so the
    // folder (and everything created in it, OI/CI) is writable for Users.
    Logs: {
      directory: "LOGSFOLDER",
      feature: "Main",
      createFolders: [{ directory: "LOGSFOLDER", permissions: USERS_MODIFY }],
      // Log files the program wrote are not part of the package; remove them on uninstall.
      removeFiles: [{ directory: "LOGSFOLDER", name: "*.log", on: "uninstall" }],
    },

    // Readable by administrators only: the protected DACL drops the inherited "Users: read".
    // Keep SYSTEM in it, or Windows Installer cannot repair or remove the file (KOMPOU1171).
    AdminNotes: {
      directory: "DATAFOLDER",
      feature: "Main",
      file: { source: "payload/readme.txt", name: "admin-notes.txt", permissions: ADMINS_ONLY },
    },

    // HKLM is read-only for users; the program's settings key is writable for Users.
    // The key above it, the vendor's, has a descriptor of its own: when it does not exist yet, Windows
    // Installer would create it with the one of the settings key, and users could write there too
    // (KOMPOU1172; docs/definition.md#permissions, "Keys above a registry key").
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [
        { root: "HKLM", key: "Software\\Kompou samples", type: "createKey", permissions: USERS_READ_KEY },
        { root: "HKLM", key: "Software\\Kompou samples\\Permissions", type: "createKey", permissions: USERS_WRITE_KEY },
        { root: "HKLM", key: "Software\\Kompou samples\\Permissions", name: "Theme", value: "light", keyPath: true },
      ],
    },
  },
});
