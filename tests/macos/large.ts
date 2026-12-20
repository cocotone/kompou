// A package with a file of more than 4 GiB, or with very many files (tests/macos/ci/large-pkgs.sh, which makes the files):
// KOMPOU_TEST_FILES is their folder.
import { defineProduct, env, importDirectory } from "kompou";

const all = importDirectory(env("KOMPOU_TEST_FILES", "."), { directory: "INSTALLFOLDER", feature: "Main" });

export default defineProduct({
  product: {
    name: "Kompou Large",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{B0C7A0F4-6D0E-4B52-9D59-3E0E3B7C1A26}",
  },
  directories: { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Large" }, ...all.directories },
  features: { Main: { title: "Main" } },
  components: all.components,
  macos: { pkg: { identifier: "com.example.kompou.large", minimumSystemVersion: "13.0" } },
});
