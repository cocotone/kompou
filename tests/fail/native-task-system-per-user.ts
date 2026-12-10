// expect: KOMPOU1620
// A per-user package cannot register a task that runs as LocalSystem.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{1A4C3509-4A49-5FDD-8F12-BF0B7051AAA4}", scope: "perUser" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      scheduledTasks: [{ name: "App", program: "[#hello.txt]", runAs: "system", triggers: [{ logon: true }] }],
    },
  },
});
