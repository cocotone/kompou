import { defineProduct, importDirectory, target, type DirectorySpec, type FeatureSpec } from "kompou";

// An audio plug-in for Windows and macOS from one definition: target() says what the build writes, and the
// definition picks the bundles and folders of that platform.
//
//   kompou build examples/audio-plugin/installer.ts --validate      a .msi: VST3 and CLAP, for all users
//   kompou build examples/audio-plugin/installer.ts --target pkg    a .pkg: VST3, Audio Unit and CLAP
//   kompou build examples/audio-plugin/installer.ts --target dmg    the .pkg in a disk image
//
// The .pkg and the .dmg need a kompou built with the experimental macOS targets (docs/macos.md).
//
// Each format is a feature: a feature of the .msi, a package and a choice of the macOS installer. The factory
// presets go with VST3. The folders are those of the practices audio-plugin and audio-plugin-macos
// (docs/practices.md), where every folder comes with its source. The files of payload/ are stand-ins: put your
// plug-in's bundles there (on macOS, universal binaries; sign and notarize with --signing, docs/signing.md).

const mac = target() !== "msi";
const NAME = "Example Synth";
const VENDOR = "Kompou examples";
const payload = mac ? "payload/macos" : "payload/windows";

// The bundles (folders) of the formats, each installed as it is: one component per file.
const vst3 = importDirectory(`${payload}/${NAME}.vst3`, { directory: "VST3BUNDLE", feature: "VST3", prefix: "Vst3" });
const au = mac ? importDirectory(`${payload}/${NAME}.component`, { directory: "AUBUNDLE", feature: "AU", prefix: "Au" }) : undefined;
// CLAP: a bundle on macOS, one DLL on Windows.
const clap = mac ? importDirectory(`${payload}/${NAME}.clap`, { directory: "CLAPBUNDLE", feature: "CLAP", prefix: "Clap" }) : undefined;
const presets = importDirectory("payload/presets", { directory: "PRESETS", feature: "VST3", prefix: "Presets" });

// The folders and the features differ per platform. Typed as maps, each platform's object stands on its own
// (an object literal of defineProduct must have the same keys on both branches of a ?:).
const directories: { [id: string]: DirectorySpec<string> } = mac
  ? {
      // /Library/Audio/Plug-Ins/VST3, /Library/Audio/Plug-Ins/Components, /Library/Audio/Plug-Ins/CLAP
      VST3BUNDLE: { parent: "MacVST3Folder", name: `${NAME}.vst3` },
      AUBUNDLE: { parent: "MacComponentsFolder", name: `${NAME}.component` },
      CLAPBUNDLE: { parent: "MacCLAPFolder", name: `${NAME}.clap` },
      // /Library/Audio/Presets/<vendor>/<plug-in>
      PRESETSVENDOR: { parent: "MacAudioPresetsFolder", name: VENDOR },
      PRESETS: { parent: "PRESETSVENDOR", name: NAME },
    }
  : {
      // C:\Program Files\Common Files\VST3 and \CLAP
      VST3FOLDER: { parent: "CommonFiles64Folder", name: "VST3" },
      VST3BUNDLE: { parent: "VST3FOLDER", name: `${NAME}.vst3` },
      CLAPFOLDER: { parent: "CommonFiles64Folder", name: "CLAP" },
      // C:\ProgramData\VST3 Presets\<vendor>\<plug-in>
      PRESETSROOT: { parent: "CommonAppDataFolder", name: "VST3 Presets" },
      PRESETSVENDOR: { parent: "PRESETSROOT", name: VENDOR },
      PRESETS: { parent: "PRESETSVENDOR", name: NAME },
    };
const features: { [id: string]: FeatureSpec<string, string> } = {
  VST3: { title: "VST3", description: "The VST3 plug-in and its factory presets" },
  ...(mac ? { AU: { title: "Audio Unit", description: "The Audio Unit plug-in" } } : {}),
  CLAP: { title: "CLAP", description: "The CLAP plug-in" },
};

export default defineProduct({
  product: {
    name: NAME,
    manufacturer: VENDOR,
    version: "1.0.0",
    upgradeCode: "{8E2B5C71-4A3D-4F09-B6E8-1D7C9A0F3B52}",
    // Common Files and /Library are shared by all users.
    scope: "perMachine",
  },
  directories: {
    ...directories,
    ...vst3.directories,
    ...au?.directories,
    ...clap?.directories,
    ...presets.directories,
  },
  features,
  components: {
    ...vst3.components,
    ...au?.components,
    ...(clap
      ? clap.components
      : { Clap: { directory: "CLAPFOLDER", feature: "CLAP", file: `${payload}/${NAME}.clap` } }),
    ...presets.components,
  },
  // Read by the macOS targets only.
  macos: {
    pkg: { identifier: "com.example.kompou.examplesynth", minimumSystemVersion: "11.0" },
    dmg: { volumeName: NAME },
  },
});
