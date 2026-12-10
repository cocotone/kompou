// Plain CommonJS JavaScript also works (no esbuild needed).
const { defineProduct } = require("kompou");

module.exports = defineProduct({
  product: {
    name: "Sample Plain JS",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{7DCFC652-D633-4315-8C2B-F251E1C3537D}",
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Plain JS" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "payload/app.txt" },
  },
});
