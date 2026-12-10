// expect: KOMPOU1008
// Windows Installer cannot store an empty property value. (Checked when the Property table is
// written, after the other checks, so it has a definition of its own.)
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  properties: { EMPTY: "" },
});
