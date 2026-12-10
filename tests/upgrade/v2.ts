// Breaks the component rules against v1: A keeps its GUID but installs a different file name,
// B keeps its file but gets a new GUID.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Upgrade Rules", manufacturer: "Kompou tests", version: "1.1.0", upgradeCode: "{3B1E0F7A-9C2D-4E5F-8A6B-7C8D9E0F1A2B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Upgrade Rules" } },
  features: { Main: {} },
  components: {
    A: { directory: "INSTALLFOLDER", feature: "Main", guid: "{11111111-1111-4111-8111-111111111111}", file: { source: "../fixtures/hello.txt", name: "renamed.txt" } },
    B: { directory: "INSTALLFOLDER", feature: "Main", guid: "{33333333-3333-4333-8333-333333333333}", file: { source: "../fixtures/hello.txt", name: "b.txt" } },
  },
});
