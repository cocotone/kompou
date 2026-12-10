// expect: KOMPOU1610
// A JSON pointer that does not start with '/'.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{C093B6BC-C4C4-54DE-8348-C2211FF69EC0}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      configEdits: [{ file: "[INSTALLFOLDER]app.json", path: "Logging.Level", value: "Debug" }],
    },
  },
});
