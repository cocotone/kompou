// expect: KOMPOU2010 KOMPOU2011 KOMPOU2012 KOMPOU2013 KOMPOU2014 KOMPOU2015 KOMPOU2016
// Rows for tables that do not exist or do not have those columns.
import { defineProduct } from "kompou";
export default defineProduct({
  product: { name: "Fail", manufacturer: "Kompou tests", version: "1.0.0", upgradeCode: "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Fail" } },
  features: { Main: {} },
  tables: {
    Property: { columns: { Property: "s72*", Value: "l0" }, rows: [] }, // KOMPOU2010: a standard table
    Propety: [{ Property: "X", Value: "1" }], // KOMPOU2011: not a standard table, no columns
    ThisCustomTableNameIsTooLongForMsi: { columns: { Id: "s72*" }, rows: [] }, // KOMPOU2012
    BadType: { columns: { Id: "q5*" }, rows: [] }, // KOMPOU2013
    Counter: { columns: { Id: "s72*", N: "i4" }, rows: [{ Id: "a", Missing: 1 }, { Id: "b", N: 5000000000 }] }, // KOMPOU2014, KOMPOU2015
    Binary: [{ Name: "Missing", Data: { file: "missing.bin" } }], // KOMPOU2016
  },
});
