// expect: KOMPOU1212
// Dialog set names and text ids from before v0.4.1 still build, with a warning.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Warn", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Warn" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  // @ts-expect-error the old names are not in the types
  ui: { dialogs: "installDir", strings: { InstallDirTitle: "Folder" } },
});
