// expect: KOMPOU1020 KOMPOU1022 KOMPOU1023
// Features that cannot be written to the Feature table.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" }, lowerDir: { parent: "INSTALLFOLDER", name: "Sub" } },
  features: {
    ThisFeatureIdIsLongerThanThirtyEightCharacters: {}, // KOMPOU1020
    Child: { parent: "Missing" }, // KOMPOU1022
    Movable: { configurableDirectory: "lowerDir" }, // KOMPOU1023: not a public property
  },
});
