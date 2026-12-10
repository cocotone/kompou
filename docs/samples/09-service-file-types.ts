// A per-machine package with a Windows service, a file association and a COM class
// (ServiceInstall/ServiceControl, Extension/ProgId/Verb/MIME, Class tables).
//
// The program is a real executable. Point SAMPLE_BIN_DIR at the folder that contains it
// (relative paths are resolved from this file's folder):
//   set SAMPLE_BIN_DIR=C:\src\kompou\build\x64\tests\Release
//   kompou build docs/samples/09-service-file-types.ts
// The test suite builds sample-service.exe from tests/fixtures/service.
import { defineProduct, env } from "kompou";

const bin = env("SAMPLE_BIN_DIR", "bin");

export default defineProduct({
  product: {
    name: "Sample Service",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{CD73431F-AA51-4E81-BD01-A9F1DA30CB41}",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Service" } },
  features: { Main: {} },
  components: {
    // The service executable must be the component's key path (here: its only file).
    Service: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: `${bin}/sample-service.exe`,
      services: [
        {
          name: "KompouSampleService",
          displayName: "Kompou Sample Service",
          description: "Installed by the Kompou service sample.",
          start: "auto", // started after install; stopped and removed on uninstall (defaults)
          account: "NT AUTHORITY\\LocalService",
          // Windows' default service permissions, plus: Users may start and stop the service
          // (LC = query status, RP = start, WP = stop). See "permissions" in docs/definition.md.
          permissions:
            "D:(A;;CCLCSWRPWPDTLOCRRC;;;SY)(A;;CCDCLCSWRPWPDTLOCRSDRCWDWO;;;BA)(A;;CCLCSWLOCRRC;;;IU)(A;;CCLCSWLOCRRC;;;SU)(A;;LCRPWP;;;BU)",
        },
      ],
      // Opening a .kompoudoc file runs the key path file with the file name as argument.
      extensions: [
        {
          extension: "kompoudoc",
          progId: "KompouSample.Document",
          description: "Kompou sample document",
          contentType: "application/x-kompou-sample",
          verbs: [{ verb: "open", command: "&Open", argument: '"%1"' }],
        },
      ],
      // A COM class served by the executable (out-of-process).
      classes: [
        {
          clsid: "{A40B910E-08E8-41A4-8887-BAC986C6556D}",
          context: "localServer32",
          description: "Kompou sample object",
          progId: "KompouSample.Object.1",
          versionIndependentProgId: "KompouSample.Object",
        },
      ],
    },
  },
});
