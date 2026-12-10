// expect: KOMPOU1170
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: {
    // "Users" is not an SDDL account alias (BU is).
    Data: { directory: "INSTALLFOLDER", feature: "Main", createFolders: [{ directory: "INSTALLFOLDER", permissions: "D:(A;OICI;FA;;;Users)" }] },
  },
});
