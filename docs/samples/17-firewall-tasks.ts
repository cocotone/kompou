// A per-machine package with a firewall rule, scheduled tasks and a program to close before the
// files are replaced (carried out by the Kompou custom action host; rolled back if the
// installation fails, removed on uninstall).
//
// The program is the executable of sample 09; point SAMPLE_BIN_DIR at the folder that contains it:
//   set SAMPLE_BIN_DIR=C:\src\kompou\build\x64\tests\Release
//   kompou build docs/samples/17-firewall-tasks.ts
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: {
    name: "Sample Firewall Tasks",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{8F4A0D63-27C5-4B1E-9A38-D6E21F75C049}",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Firewall Tasks" } },
  properties: { PORT: "8080" },
  features: { Main: {} },
  components: {
    Server: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: { source: `${bin}/sample-service.exe`, id: "ServerExe", name: "sample-server.exe" },
      // Inbound TCP connections to the program on PORT (msiexec ... PORT=9000), private and
      // domain networks only.
      firewall: [
        {
          name: "Kompou Sample Server",
          description: "Lets clients reach the Kompou sample server.",
          program: "[#ServerExe]",
          port: "[PORT]",
          profiles: ["domain", "private"],
        },
      ],
      scheduledTasks: [
        // Every night at 03:00 as LocalSystem; runs later if the computer was off.
        {
          name: "Sample Server Maintenance",
          folder: "Kompou samples",
          description: "Compacts the data of the Kompou sample server.",
          program: "[#ServerExe]",
          arguments: "--maintenance",
          triggers: [{ daily: { at: "03:00" } }],
          timeLimit: "PT1H",
        },
        // At every logon, for each user (Users group), 30 seconds after the logon.
        {
          name: "Sample Server Check",
          folder: "Kompou samples",
          program: "[#ServerExe]",
          arguments: "--check",
          runAs: "users",
          triggers: [{ logon: { delay: "PT30S" } }],
        },
      ],
    },
  },
  // Close a running copy of the program before the files are replaced (and before uninstalling):
  // its windows are asked to close, and it is ended if it is still running after 5 seconds.
  closeApplications: { Server: { target: "[#ServerExe]", terminate: true, timeout: 5 } },
});
