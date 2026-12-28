import { defineProduct, importDirectory, target, type DirectorySpec, type FeatureSpec } from "kompou";

// An audio plug-in for Windows, macOS and Linux from one definition: target() says what the build writes, and the
// definition picks the bundles and folders of that platform.
//
//   kompou build examples/audio-plugin/installer.ts --validate      a .msi: VST3 and CLAP, for all users
//   kompou build examples/audio-plugin/installer.ts --target pkg    a .pkg: VST3, Audio Unit and CLAP
//   kompou build examples/audio-plugin/installer.ts --target dmg    the .pkg in a disk image
//   kompou build examples/audio-plugin/installer.ts --target deb    a .deb: VST3, CLAP and LV2 (experimental)
//   kompou build examples/audio-plugin/installer.ts --target rpm    an .rpm with the same (experimental)
//
// The .pkg and the .dmg are described in docs/macos.md, the .deb and the .rpm in docs/linux.md: they
// need a kompou with the Linux targets.
//
// Each format is a feature: a feature of the .msi, a package and a choice of the macOS installer. A Linux package has
// all of them. The factory presets go with VST3. The folders are those of the practices audio-plugin,
// audio-plugin-macos and audio-plugin-linux (docs/practices.md), where every folder comes with its source. The files of
// payload/ are stand-ins: put your plug-in's bundles there (on macOS, universal binaries; sign and notarize with
// --signing, docs/signing.md; on Linux, name the packages with the libraries that they load in linux.deb.depends).

const mac = target() === "pkg" || target() === "dmg";
const linux = target() === "deb" || target() === "rpm";
const NAME = "Example Synth";
const VENDOR = "Kompou examples";
const payload = linux ? "payload/linux" : mac ? "payload/macos" : "payload/windows";

// The bundles (folders) of the formats, each installed as it is: one component per file.
const vst3 = importDirectory(`${payload}/${NAME}.vst3`, { directory: "VST3BUNDLE", feature: "VST3", prefix: "Vst3" });
const au = mac ? importDirectory(`${payload}/${NAME}.component`, { directory: "AUBUNDLE", feature: "AU", prefix: "Au" }) : undefined;
const lv2 = linux ? importDirectory(`${payload}/${NAME}.lv2`, { directory: "LV2BUNDLE", feature: "LV2", prefix: "Lv2" }) : undefined;
// CLAP: a bundle on macOS, one file (the DLL or the shared library) on Windows and Linux.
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
  : linux
  ? {
      // /usr/lib/vst3; /usr/lib/lv2, and in an .rpm for x64 and arm64 /usr/lib64/lv2
      VST3BUNDLE: { parent: "LinuxVST3Folder", name: `${NAME}.vst3` },
      LV2BUNDLE: { parent: "LinuxLV2Folder", name: `${NAME}.lv2` },
      // /usr/share/vst3/presets/<vendor>/<plug-in>
      VST3SHARE: { parent: "LinuxUsrShareFolder", name: "vst3" },
      PRESETSROOT: { parent: "VST3SHARE", name: "presets" },
      PRESETSVENDOR: { parent: "PRESETSROOT", name: VENDOR },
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
  ...(linux ? { LV2: { title: "LV2", description: "The LV2 plug-in" } } : {}),
};

export default defineProduct({
  product: {
    name: NAME,
    manufacturer: VENDOR,
    version: "1.0.0",
    upgradeCode: "{8E2B5C71-4A3D-4F09-B6E8-1D7C9A0F3B52}",
    // Common Files, /Library and /usr/lib are shared by all users.
    scope: "perMachine",
  },
  directories: {
    ...directories,
    ...vst3.directories,
    ...au?.directories,
    ...clap?.directories,
    ...lv2?.directories,
    ...presets.directories,
  },
  features,
  components: {
    ...vst3.components,
    ...au?.components,
    ...(clap
      ? clap.components
      : { Clap: { directory: linux ? "LinuxCLAPFolder" : "CLAPFOLDER", feature: "CLAP", file: `${payload}/${NAME}.clap` } }),
    ...lv2?.components,
    ...presets.components,
  },
  // Read by the macOS targets only.
  macos: {
    pkg: { identifier: "com.example.kompou.examplesynth", minimumSystemVersion: "13.0" },
    dmg: { volumeName: NAME },
  },
  // Read by the Linux targets only.
  linux: {
    packageName: "kompou-example-synth",
    maintainer: "Kompou examples <kompou@example.com>",
    summary: "An audio plug-in from one definition for every system",
    rpm: { license: "MIT" },
  },
});
