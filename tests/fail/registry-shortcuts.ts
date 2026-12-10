// expect: KOMPOU1050 KOMPOU1051 KOMPOU1060 KOMPOU1061 KOMPOU1062 KOMPOU1070 KOMPOU1071 KOMPOU1080 KOMPOU1082 KOMPOU1083 KOMPOU1084 KOMPOU1091
// Registry entries, shortcuts, folders, icons and launch conditions that point nowhere.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  arp: { icon: "undefined.ico" }, // KOMPOU1082
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  icons: { "missing.ico": "missing.ico" }, // KOMPOU1080
  binaries: { Missing: "missing.bin" }, // KOMPOU1084
  launchConditions: [{ condition: "", message: "Never shown." }], // KOMPOU1091
  components: {
    BadKey: { directory: "INSTALLFOLDER", feature: "Main", registry: [{ key: "\\Software\\X", name: "A", value: "1" }] }, // KOMPOU1050
    KeyOnly: { directory: "INSTALLFOLDER", feature: "Main", registry: [{ key: "Software\\X", type: "createKey", keyPath: true }] }, // KOMPOU1051
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      shortcuts: [
        { directory: "Missing", name: "Nowhere", target: "[#App]" }, // KOMPOU1060
        { directory: "INSTALLFOLDER", name: "Unknown file", target: { file: "NoSuchFile" } }, // KOMPOU1061
        { directory: "INSTALLFOLDER", name: "Undefined icon", target: "[#App]", icon: "undefined.ico" }, // KOMPOU1083
      ],
      removeFiles: [{ directory: "Missing", name: "*.log" }], // KOMPOU1070
      createFolders: ["Missing"], // KOMPOU1071
    },
    NoTarget: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [{ key: "Software\\X", name: "B", value: "1" }],
      shortcuts: [{ directory: "INSTALLFOLDER", name: "No target" }], // KOMPOU1062
    },
  },
});
