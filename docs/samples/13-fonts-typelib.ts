// A font in the Windows Fonts folder (Font table) and a COM type library (TypeLib table).
//
// payload/kompou-sample.ttf is a test font made for the samples (tools/gen-sample-font.py), and
// payload/typelib/kompou-sample.tlb is built from kompou-sample.idl next to it.
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Sample Fonts and Type Library",
    manufacturer: "Kompou samples",
    version: "1.0.0",
    upgradeCode: "{8B426DA2-805F-4312-A108-A83FCBB5172C}",
    // FontsFolder is the Windows Fonts folder: per-machine only (the default).
  },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Sample Fonts and Type Library" } },
  features: { Main: {} },
  components: {
    // A font gets its own component in FontsFolder. RegisterFonts adds it to
    // HKLM\SOFTWARE\Microsoft\Windows NT\CurrentVersion\Fonts; uninstalling removes it again.
    SampleFont: { directory: "FontsFolder", feature: "Main", file: { source: "payload/kompou-sample.ttf", font: true } },

    // The type library file is the component's key path. RegisterTypeLibraries registers it under
    // HKCR\TypeLib\{libId} (and its interfaces under HKCR\Interface).
    TypeLibrary: {
      directory: "INSTALLFOLDER",
      feature: "Main",
      file: "payload/typelib/kompou-sample.tlb",
      typeLibs: [{ libId: "{58525714-16CE-4CB2-862B-243D75498D1E}", version: "1.0", description: "Kompou sample type library" }],
    },
  },
});
