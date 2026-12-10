// Escape hatch: write rows into any MSI table, or create your own tables.
import { defineProduct } from "kompou";

const product = defineProduct({
  product: {
    name: "Sample Raw Tables",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{84CC7B30-C583-4A0E-8001-AC31A3B0E0FE}",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Raw Tables" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },
  },
  // Rows can also be given declaratively.
  tables: {
    Property: [{ Property: "SAMPLE_MODE", Value: "declarative" }],
  },
});

// Standard tables are typed: unknown columns are compile errors.
product.table("Property").add({ Property: "SAMPLE_FLAVOR", Value: "raw" });

// AppSearch + RegLocator: look up a previous install folder (sets INSTALLFOLDER_PREV).
product.table("RegLocator").add({ Signature_: "PrevInstall", Root: 2, Key: "Software\\Kompou samples\\Raw", Name: "InstallDir", Type: 2 });
product.table("AppSearch").add({ Property: "INSTALLFOLDER_PREV", Signature_: "PrevInstall" });

// Custom tables declare IDT column types; "*" marks primary-key columns.
product
  .table("SampleConfig", { columns: { Key: "s72*", Value: "S255" } })
  .addMany([
    { Key: "a", Value: "1" },
    { Key: "b", Value: null },
  ]);

export default product;
