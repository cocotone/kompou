// Definition keys of the macOS targets (`macos`): every key of macos.pkg and macos.dmg. A Windows
// Installer build reads the section and ignores it, so this definition builds, is validated and is
// imported again (kompou import) like every integration test. tests/definition-keys.cmake checks that
// every key the definition reader knows is used by a definition that builds.
//
// The same definition is checked for macOS (`--target pkg` and `--target dmg`, tests/CMakeLists.txt):
// target() chooses the folder per target.
import { defineProduct, target } from "kompou";

const mac = target() === "pkg" || target() === "dmg";

export default defineProduct({
  product: {
    name: "Keys macOS",
    manufacturer: "Kompou tests",
    version: "1.2.3",
    upgradeCode: "{3D8A6C21-5E4F-4B7A-9C02-81F6D3E5A7B4}",
  },
  directories: {
    INSTALLFOLDER: { parent: mac ? "MacApplicationSupportFolder" : "ProgramFiles64Folder", name: "Keys macOS" },
  },
  features: { Main: { title: "Keys macOS" } },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", files: [{ source: "../fixtures/hello.txt", keyPath: true }] },
  },
  macos: {
    pkg: {
      identifier: "com.example.kompou.keys",
      version: "1.2.3",
      hostArchitectures: ["arm64", "x86_64"],
      minimumSystemVersion: "11.0",
      cultures: ["en-US"],
      welcome: "../macos/resources/welcome.txt",
      readme: "../macos/resources/readme.html",
      license: "../fixtures/hello.txt",
      conclusion: "../macos/resources/conclusion.rtf",
      background: {
        file: "../../docs/images/logo/png/kompou-icon.png",
        dark: "../../docs/images/logo/png/kompou-icon.png",
        alignment: "topleft",
        scaling: "none",
      },
      preinstall: "../macos/resources/preinstall",
      postinstall: "../macos/resources/postinstall",
      installLocations: { MacVST3Folder: "/Library/Audio/Plug-Ins/VST3" },
      previousFeatures: { Extras: [], Docs: ["Main"] },
      packageIdentifiers: { Docs: "com.example.Keys_Docs" },
      uninstaller: { script: "../macos/resources/uninstall" },
    },
    dmg: {
      volumeName: "Keys macOS",
      background: "../../docs/images/logo/png/kompou-icon.png",
      window: { width: 640, height: 400 },
      iconSize: 96,
    },
  },
});
