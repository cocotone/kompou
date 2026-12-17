// Two products for the uninstaller that `--target pkg` writes (tests/macos/ci/uninstall-check.sh), chosen with
// KOMPOU_TEST_PRODUCT: "a" has an app, a daemon and two agents, a file with a name that is not ASCII, and scripts;
// "b" has one file of its own. Both install shared.txt into the same folder.
import { defineProduct, env } from "kompou";

const a = env("KOMPOU_TEST_PRODUCT", "a") === "a";
const hello = "../fixtures/hello.txt";

export default defineProduct({
  product: {
    name: a ? "Kompou Uninstall A" : "Kompou Uninstall B",
    manufacturer: "Kompou tests",
    version: "1.0.0",
    upgradeCode: a ? "{0B6E2C94-7D1F-4A35-8E60-5C9A3F1D7B28}" : "{E15D7A3C-42B8-4F96-9D0E-6A8C2B4F1357}",
  },
  directories: {
    INSTALLFOLDER: { parent: "MacApplicationSupportFolder", name: "Kompou Uninstall" },
    APP: { parent: "MacApplicationsFolder", name: "Kompou Uninstall.app" },
    CONTENTS: { parent: "APP", name: "Contents" },
    MACOS: { parent: "CONTENTS", name: "MacOS" },
  },
  features: { Main: { title: "Main" } },
  components: a
    ? {
        Files: {
          directory: "INSTALLFOLDER",
          feature: "Main",
          files: [{ source: hello, name: "shared.txt", keyPath: true }, { source: hello, name: "プリセット é 'a'.txt" }, { source: hello, name: "a.txt" }],
        },
        Info: { directory: "CONTENTS", feature: "Main", files: [{ source: "uninstall/Info.plist", keyPath: true }] },
        Program: { directory: "MACOS", feature: "Main", files: [{ source: "plugin/Unit.vst3/Contents/MacOS/Unit", keyPath: true }] },
        Daemon: {
          directory: "MacLaunchDaemonsFolder",
          feature: "Main",
          files: [{ source: "uninstall/daemon.plist", name: "com.example.kompou.uninstall.daemon.plist", keyPath: true }],
        },
        Agent: {
          directory: "MacLaunchAgentsFolder",
          feature: "Main",
          files: [{ source: "uninstall/agent.plist", name: "com.example.kompou.uninstall.agent.plist", keyPath: true }],
        },
        Background: {
          directory: "MacLaunchAgentsFolder",
          feature: "Main",
          files: [{ source: "uninstall/background.plist", name: "com.example.kompou.uninstall.background.plist", keyPath: true }],
        },
      }
    : {
        Files: {
          directory: "INSTALLFOLDER",
          feature: "Main",
          files: [{ source: hello, name: "shared.txt", keyPath: true }, { source: hello, name: "b.txt" }],
        },
      },
  macos: {
    pkg: {
      identifier: a ? "com.example.kompou.uninstall-a" : "com.example.kompou.uninstall-b",
      minimumSystemVersion: "11.0",
      postinstall: a ? "uninstall/postinstall" : undefined,
      uninstaller: a ? { script: "uninstall/uninstall" } : undefined,
    },
  },
});
