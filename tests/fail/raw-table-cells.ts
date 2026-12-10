// expect: KOMPOU2003 KOMPOU2004 KOMPOU2005 KOMPOU2006
// Cells that do not fit their column. (Checked when the tables are written, after the other checks,
// so these rows have a definition of their own.)
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  components: { App: { directory: "INSTALLFOLDER", feature: "Main", file: "../fixtures/hello.txt" } },
  tables: {
    Cells: {
      columns: { Id: "s72*", Small: "I2", Number: "I4", Short: "S4" },
      rows: [
        { Id: "a", Number: "one" }, // KOMPOU2003: a string in an integer column
        { Id: "b", Small: 40000 }, // KOMPOU2004: does not fit in 16 bits
        { Id: "c", Short: "too long" }, // KOMPOU2005
        { Id: "c" }, // KOMPOU2006: the key is used twice
      ],
    },
  },
});
