// expect: KOMPOU1622
// "25:00" is not a time.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{58BEB022-7229-5E85-9EA7-6E9A5CD2ADC9}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      scheduledTasks: [{ name: "App", program: "[#hello.txt]", triggers: [{ daily: { at: "25:00" } }] }],
    },
  },
});
