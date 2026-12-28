// Folders whose names mean something else in a definition, for `kompou import` (tests/macos/PkgTests.cmake): it makes the ids of the
// directories from these names, and must not take the name of a folder of Windows, macOS or Linux, or a key that sets a prototype.
import { defineProduct, type ComponentSpec } from "kompou";

const names = ["FontsFolder", "TARGETDIR", "LinuxOptFolder", "MacFontsFolder", "__proto__"];
const directories: Record<string, { parent: string; name: string }> = { INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Folder Names" } };
const components: Record<string, ComponentSpec<string, "Main">> = {};
names.forEach((name, i) => {
  directories[`Below${i}`] = { parent: "INSTALLFOLDER", name };
  directories[`Top${i}`] = { parent: "MacApplicationSupportFolder", name };
  for (const directory of [`Below${i}`, `Top${i}`]) components[directory] = { directory, feature: "Main", file: "upgrade/1.1/folder/changed.txt" };
});

export default defineProduct({
  product: {
    name: "Kompou Folder Names",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: "{5B0D6E1F-83C4-4A7D-9E25-C16F70A4D8B3}",
  },
  directories,
  features: { Main: { title: "Kompou Folder Names" } },
  components,
  macos: { pkg: { identifier: "com.example.kompou.folder-names", minimumSystemVersion: "11.0" } },
});
