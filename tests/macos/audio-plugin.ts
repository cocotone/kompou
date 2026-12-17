// An audio plug-in in three formats, as a .pkg (tests/CMakeLists.txt, macos.audio-plugin): a bundle per
// format from tests/macos/plugin, imported with importDirectory into its folder, a feature (a package and
// a choice) per format. The bundles' MacOS/Unit files are universal Mach-O files (arm64, x86_64) made by
// tests/macos/tools/make-macho.py, so they are installed executable (0755) and signing tools accept them;
// their code is one return instruction: stand-ins, not plug-ins.
// KOMPOU_TEST_RELEASE "1.1" makes the next release, which tests/macos/ci/install-check.sh installs over 1.0.
import { defineProduct, env, importDirectory } from "kompou";

const vst3 = importDirectory("plugin/Unit.vst3", { directory: "VST3BUNDLE", feature: "VST3", prefix: "Vst3" });
const au = importDirectory("plugin/Unit.component", { directory: "AUBUNDLE", feature: "AU", prefix: "Au" });
const clap = importDirectory("plugin/Unit.clap", { directory: "CLAPBUNDLE", feature: "CLAP", prefix: "Clap" });

export default defineProduct({
  product: {
    name: "Kompou Unit Synth",
    manufacturer: "Kompou tests",
    version: env("KOMPOU_TEST_RELEASE", "1.0") === "1.1" ? "1.1.0" : "1.0.0",
    upgradeCode: "{5B1E7C3A-2D4F-4A86-9E0B-7C3D1F5A2E64}",
  },
  directories: {
    VST3BUNDLE: { parent: "MacVST3Folder", name: "Unit.vst3" },
    AUBUNDLE: { parent: "MacComponentsFolder", name: "Unit.component" },
    CLAPBUNDLE: { parent: "MacCLAPFolder", name: "Unit.clap" },
    ...vst3.directories,
    ...au.directories,
    ...clap.directories,
  },
  features: {
    VST3: { title: "VST3", description: "The VST3 plug-in" },
    AU: { title: "Audio Unit", description: "The Audio Unit (AUv2)" },
    CLAP: { title: "CLAP", description: "The CLAP plug-in", level: 2 },
  },
  components: { ...vst3.components, ...au.components, ...clap.components },
  macos: { pkg: { identifier: "com.example.kompou.unitsynth", minimumSystemVersion: "11.0" } },
});
