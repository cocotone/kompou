// /Applications as a folder of the package, with 0755 root:wheel as pkgbuild packages it, and no file right in it, for `kompou import`
// (tests/macos/PkgTests.cmake): the imported definition has to declare it too, or the folder gets 0775 root:admin.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Kompou Applications Folder",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{8E1C7B52-4D09-4F6A-B3A8-2F95D07C61E4}",
  },
  directories: {
    Applications: { parent: "MacApplicationsFolder", name: "." },
    INSTALLFOLDER: { parent: "MacApplicationsFolder", name: "Kompou Applications Folder" },
  },
  features: { Main: { title: "Kompou Applications Folder" } },
  components: { Main: { directory: "INSTALLFOLDER", feature: "Main", file: "upgrade/1.1/folder/changed.txt" } },
  macos: { pkg: { identifier: "com.example.kompou.applications-folder", minimumSystemVersion: "11.0" } },
});
