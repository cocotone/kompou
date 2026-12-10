// expect: KOMPOU0141
// A trigger with two kinds.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{A6E777F5-D6EA-5A74-9AE5-F9FB6E3AF020}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      scheduledTasks: [{ name: "App", program: "[#hello.txt]", triggers: [{ logon: true, boot: true }] }],
    },
  },
});
