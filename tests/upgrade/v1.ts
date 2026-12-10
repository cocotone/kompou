// Baseline for the upgrade-rule test (tests/CMakeLists.txt builds v2 with --baseline v1.msi).
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Upgrade Rules", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{3B1E0F7A-9C2D-4E5F-8A6B-7C8D9E0F1A2B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Upgrade Rules" } },
  features: { Main: {} },
  components: {
    A: { directory: "INSTALLFOLDER", feature: "Main", guid: "{11111111-1111-4111-8111-111111111111}", file: "../fixtures/hello.txt" },
    B: { directory: "INSTALLFOLDER", feature: "Main", guid: "{22222222-2222-4222-8222-222222222222}", file: { source: "../fixtures/hello.txt", name: "b.txt" } },
  },
});
