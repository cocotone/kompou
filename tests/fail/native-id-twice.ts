// expect: KOMPOU1601
// A firewall rule and a scheduled task with the same id.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{1116DE0B-988E-5118-AA82-0E891E4D5C34}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      firewall: [{ id: "Same", name: "App", port: 8080 }],
      scheduledTasks: [{ id: "Same", name: "App", program: "[#hello.txt]", triggers: [{ logon: true }] }],
    },
  },
});
