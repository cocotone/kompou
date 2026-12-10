// expect: KOMPOU1120 KOMPOU1121 KOMPOU1130 KOMPOU1131 KOMPOU1132 KOMPOU1133 KOMPOU1135 KOMPOU1140 KOMPOU1141 KOMPOU1142 KOMPOU1143 KOMPOU1151 KOMPOU1182 KOMPOU1183 KOMPOU1184 KOMPOU1191 KOMPOU1193
// .ini entries, file associations, COM classes, type libraries, searches and file copies that
// cannot be registered.
import { defineProduct } from "kompou";
const LIB = "{58525714-16CE-4CB2-862B-243D75498D1E}";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  searches: { FOUND: { registry: { key: "Software\\X\\" } } }, // KOMPOU1151
  components: {
    App: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "../fixtures/hello.txt",
      iniFiles: [
        { file: "app.ini", directory: "Missing", section: "S", key: "K", value: "V" }, // KOMPOU1120
        { file: "a:b.ini", section: "S", key: "K", value: "V" }, // KOMPOU1121
      ],
      extensions: [
        { extension: "a b" }, // KOMPOU1131
        { extension: "one", progId: "Fail.Doc" },
        { extension: "two", progId: "Fail.Doc" }, // KOMPOU1132
        { extension: "three", progId: "Fail.Three", icon: "undefined.ico" }, // KOMPOU1133
        { extension: "four", description: "No ProgId" }, // KOMPOU1135
      ],
      classes: [
        { clsid: "{6F1D5A0E-1D2C-4B3A-9F8E-7D6C5B4A3F21}", icon: "undefined.ico" }, // KOMPOU1141
        { clsid: "{6F1D5A0E-1D2C-4B3A-9F8E-7D6C5B4A3F22}", versionIndependentProgId: "Fail.Class" }, // KOMPOU1142
        { clsid: "{6F1D5A0E-1D2C-4B3A-9F8E-7D6C5B4A3F23}", context: "localServer32", threadingModel: "both" }, // KOMPOU1143
      ],
      typeLibs: [
        { libId: LIB, helpDirectory: "Missing" }, // KOMPOU1184
        { libId: LIB }, // KOMPOU1183: same library and language twice
      ],
      duplicateFiles: [{ file: "App", name: "hello.txt" }], // KOMPOU1191: the copy would replace the file
      moveFiles: [{ sourceFolder: "INSTALLFOLDER", sourceName: "*.log", destFolder: "INSTALLFOLDER", destName: "old.log" }], // KOMPOU1193
    },
    NoKeyFile: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [{ key: "Software\\X", name: "A", value: "1" }],
      extensions: [{ extension: "five" }], // KOMPOU1130
      classes: [{ clsid: "{6F1D5A0E-1D2C-4B3A-9F8E-7D6C5B4A3F24}" }], // KOMPOU1140
      typeLibs: [{ libId: "{58525714-16CE-4CB2-862B-243D75498D1F}" }], // KOMPOU1182
    },
  },
});
