// Recipe: a program built with Visual C++ that needs the VC++ runtime (vcruntime140.dll, msvcp140.dll)
// already installed. The package does not install the runtime; it stops with a message that says
// where to get it. See "VC++ runtime" in docs/cookbook.md for the other ways (static linking,
// app-local DLLs, a setup folder), and extras/vcredist in the release zip for a tool that finds what
// your programs need and writes this check for you (templates/vcruntime.ts).
import { defineProduct } from "kompou";

export default defineProduct({
  product: {
    name: "Cookbook VC++ Check",
    manufacturer: "Kompou cookbook",
    version: "1.0.0",
    upgradeCode: "{4E0E1C6A-27B5-4A7B-9C55-6F3B1D2E8A10}",
  },
  majorUpgrade: { downgradeErrorMessage: "A newer version of [ProductName] is already installed." },
  // The Visual C++ v14 redistributable writes the Version value (e.g. "v14.44.35211.00") under this
  // key. Every architecture's key is in the 32-bit registry view, so read it there (win64: false).
  // For x86 or ARM64 programs read the x86 or arm64 key: choose the runtime of the program's
  // architecture, not of the PC.
  searches: {
    VCRT_X64_VERSION: {
      registry: { root: "HKLM", key: "SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64", name: "Version", win64: false },
    },
  },
  launchConditions: [
    // `Installed OR` lets an installed product be repaired or removed after the runtime is gone.
    {
      condition: "Installed OR VCRT_X64_VERSION",
      message: "[ProductName] needs the Microsoft Visual C++ Redistributable (x64). Install it from https://aka.ms/vc14/vc_redist.x64.exe and run this setup again.",
    },
    // The runtime must be the same as or newer than the build tools that built the program (14.44
    // here: Visual Studio 2022 17.14). A string comparison works while the minor version has two
    // digits ("v14.52..." >= "v14.44"). `NOT VCRT_X64_VERSION OR` shows only the first message when
    // the runtime is missing.
    {
      condition: 'Installed OR NOT VCRT_X64_VERSION OR VCRT_X64_VERSION >= "v14.44"',
      message: "[ProductName] needs version 14.44 or later of the Microsoft Visual C++ Redistributable (x64). Update it from https://aka.ms/vc14/vc_redist.x64.exe and run this setup again.",
    },
  ],
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "Cookbook VC++ Check" } },
  features: { Main: {} },
  components: {
    App: { directory: "INSTALLFOLDER", feature: "Main", file: "../samples/payload/app.txt" },
  },
});
