// The package of the signing tests (tests/signing/sign-e2e.mjs and the sign.* tests of
// tests/CMakeLists.txt). Built with
//
//   KOMPOU_SIGN_TEST_BIN        the folder of sample-app.exe and sample-service.exe (the test build)
//   KOMPOU_SIGN_TEST_PRESIGNED  optional: a PE file that is signed already (kept as it is)
//   KOMPOU_SIGN_TEST_LAYOUT     media.layout: embedded (default), external or uncompressed
//
// What is signed: sample-app.exe (once, although the package installs it twice and keeps it in the
// Binary table), setup.ps1, hello.vbs, the custom action host and the package. What is not: app.js
// (.js only through signing.include), readme.txt (not a PE file or script), sample-service.exe
// (signing.exclude) and the pre-signed file.
import { defineProduct, env } from "kompou";

const bin = env("KOMPOU_SIGN_TEST_BIN", "bin");
const presigned = env("KOMPOU_SIGN_TEST_PRESIGNED", "");
const layout = env("KOMPOU_SIGN_TEST_LAYOUT", "embedded") as "embedded" | "external" | "uncompressed";

export default defineProduct({
  product: {
    name: "Kompou signing test",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{3F1B6C2D-8E47-4A95-B0D3-5C7E9A1F2B64}",
    scope: "perMachine",
    platform: "x64",
  },
  // External cabinets of at most three files: several cabinets to sign.
  media: { layout, maxCabinetFiles: 3 },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou signing test" },
    TOOLSFOLDER: { parent: "INSTALLFOLDER", name: "tools" },
  },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      files: [{ source: `${bin}/sample-app.exe`, keyPath: true }, "payload/setup.ps1", "payload/hello.vbs", "payload/app.js", "payload/readme.txt"],
    },
    Tools: {
      directory: "TOOLSFOLDER",
      feature: "Main",
      files: [{ source: `${bin}/sample-app.exe`, keyPath: true }, `${bin}/sample-service.exe`, ...(presigned ? [presigned] : [])],
    },
  },
  binaries: { Helper: `${bin}/sample-app.exe` },
  customActions: {
    Note: { script: "ca/note.ts", sequence: { after: "CostFinalize" } },
  },
  signing: {
    description: "Kompou signing test",
    url: "https://example.com/kompou",
    exclude: ["sample-service.exe"],
  },
});
