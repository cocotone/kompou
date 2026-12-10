// expect: KOMPOU1214.*'beta' is not one of the choices
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  ui: {
    dialogs: "folder",
    pages: {
      ChannelDlg: {
        title: "Channel",
        controls: [{ type: "radioButtons", property: "CHANNEL", value: "beta", choices: [{ value: "stable", text: "&Stable" }] }],
      },
    },
  },
});
