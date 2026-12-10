// expect: KOMPOU1625
// A boot trigger needs a task that runs as a service account.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{4807F3EB-D93B-50EB-9523-DAC6F389ECE4}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      scheduledTasks: [{ name: "App", program: "[#hello.txt]", runAs: "installingUser", triggers: [{ boot: true }] }],
    },
  },
});
