// expect: KOMPOU1604
// Firewall rules need a per-machine installation.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{E3E563A2-FBF1-574A-B76C-59F4BAEE7F6E}", scope: "perUser" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      firewall: [{ name: "App", port: 8080 }],
    },
  },
});
