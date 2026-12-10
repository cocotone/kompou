// expect: KOMPOU1180
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  // Windows registers fonts from its Fonts folder only.
  components: { Font: { directory: "INSTALLFOLDER", feature: "Main", file: { source: "../../docs/samples/payload/kompou-sample.ttf", font: true } } },
});
