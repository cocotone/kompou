// Secrets stay out of the install log: DB_PASSWORD is listed in hiddenProperties, so the deferred
// action whose data references it hides its CustomActionData automatically; Explicit asks for it
// with hideData; Visible keeps its data in the log. tests/CMakeLists.txt checks the generated rows,
// and the CI round trip checks the verbose log.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Kompou hidden data test",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{9C41B7E2-35D8-4A6F-B0E1-7F2C8D4A9B03}",
    scope: "perUser",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou hidden data test" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" },
  },
  properties: { DB_PASSWORD: "not-a-real-secret" },
  hiddenProperties: ["DB_PASSWORD"],
  customActions: {
    Visible: {
      script: "ca/check.ts",
      execute: "deferred",
      data: "[INSTALLFOLDER]",
      sequence: { after: "InstallFiles", condition: "NOT REMOVE" },
    },
    Secret: {
      script: "ca/check.ts",
      execute: "deferred",
      data: "[DB_PASSWORD]",
      sequence: { after: "Visible", condition: "NOT REMOVE" },
    },
    Explicit: {
      script: "ca/check.ts",
      execute: "deferred",
      data: "token=[ProductCode]",
      hideData: true,
      sequence: { after: "Secret", condition: "NOT REMOVE" },
    },
  },
});
