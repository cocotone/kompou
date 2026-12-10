// Japanese text in a code page 932 database: product name, folder and file names,
// registry values and shortcut names. Short (8.3) names are generated in ASCII.
import { defineProduct, shortcutComponent } from "kompou";

export default defineProduct({
  product: {
    name: "Kompou 日本語テスト",
    manufacturer: "Kompou テスト",
    version: "1.0.0",
    upgradeCode: "{62FB09C2-6D51-4AD5-A8EE-08DC958C50B5}",
    language: 1041,
    codepage: 932,
    scope: "perUser",
    description: "日本語の説明",
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Kompou 日本語テスト" },
    SUBFOLDER: { parent: "INSTALLFOLDER", name: "資料" },
    MenuFolder: { parent: "ProgramMenuFolder", name: "Kompou 日本語テスト" },
  },
  features: { Main: { title: "本体", description: "アプリケーション本体" } },
  components: {
    Doc: {
      directory: "SUBFOLDER",
      feature: "Main",
      file: { source: "../fixtures/hello.txt", id: "Doc", name: "説明書.txt" },
    },
    Settings: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      registry: [{ root: "HKMU", key: "Software\\Kompou tests\\日本語", name: "インストール先", value: "[INSTALLFOLDER]" }],
    },
    Menu: shortcutComponent({
      directory: "MenuFolder",
      feature: "Main",
      registryKey: "Software\\Kompou tests\\日本語",
      shortcuts: [{ name: "説明書", target: "[SUBFOLDER]説明書.txt" }],
    }),
  },
  launchConditions: [{ condition: "VersionNT >= 603", message: "Windows 8.1 以降が必要です。" }],
});
