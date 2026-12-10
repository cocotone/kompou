// vcruntime.ts: the Visual C++ runtime in a Kompou definition.
//
//   Version 1 (Kompou 0.11.0); knowledge checked on 2026-12-07 (extras/vcredist/knowledge/vcredist.json).
//   The newest copy is extras/vcredist/templates/vcruntime.ts in the Kompou release zip.
//
// Copy this file next to your installer.ts and import it:
//
//   import { vcRuntimeCheck, vcRuntimeAppLocal } from "./vcruntime";
//
//   const vc = vcRuntimeCheck({ arch: "x64", minVersion: "14.44" });
//   export default defineProduct({
//     ...
//     searches: { ...vc.searches },
//     launchConditions: [...vc.launchConditions],
//   });
//
// find-dependency.bat (extras/vcredist) tells which architecture and minimum version your programs
// need. This file is an extra of Kompou, not part of the "kompou" module: it only returns
// `searches`, `launchConditions` and `components` of the definition API, and is not covered by the
// compatibility promise of Kompou 1.x.
import type { ComponentSpec, SearchSpec, StandardDirectory } from "kompou";

export type VcArch = "x64" | "x86" | "arm64";

/** The Visual C++ v14 Redistributable of each architecture (knowledge/vcredist.json, "packages"). */
export const vcRedistPackages = {
  x64: { url: "https://aka.ms/vc14/vc_redist.x64.exe", file: "vc_redist.x64.exe", registryKey: "SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x64" },
  x86: { url: "https://aka.ms/vc14/vc_redist.x86.exe", file: "vc_redist.x86.exe", registryKey: "SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\x86" },
  arm64: { url: "https://aka.ms/vc14/vc_redist.arm64.exe", file: "vc_redist.arm64.exe", registryKey: "SOFTWARE\\Microsoft\\VisualStudio\\14.0\\VC\\Runtimes\\arm64" },
} as const;

const messages = {
  en: {
    missing: "[ProductName] needs the Microsoft Visual C++ Redistributable ({arch}). Install it from {url} and run this setup again.",
    tooOld: "[ProductName] needs version {min} or later of the Microsoft Visual C++ Redistributable ({arch}). Update it from {url} and run this setup again.",
  },
  ja: {
    missing: "[ProductName] には Microsoft Visual C++ 再頒布可能パッケージ ({arch}) が必要です。{url} からインストールして、このセットアップをもう一度実行してください。",
    tooOld: "[ProductName] には Microsoft Visual C++ 再頒布可能パッケージ ({arch}) のバージョン {min} 以降が必要です。{url} から更新して、このセットアップをもう一度実行してください。",
  },
} as const;

export interface VcRuntimeCheckOptions {
  /** The architecture of your programs (not of the PC): x64 programs need the x64 runtime. */
  arch: VcArch;
  /**
   * The oldest runtime your programs run with: the version of the build tools that built them,
   * e.g. "14.44" (find-dependency.bat shows it). The runtime must be the same or newer.
   */
  minVersion: `14.${number}`;
  /** Prefix of the property AppSearch sets; default "VCRT_X64" (VCRT_X64_VERSION). */
  propertyPrefix?: Uppercase<string>;
  /** Language of the default messages; default "en". */
  language?: "en" | "ja";
  /** Messages of your own, e.g. loc("VcRuntimeMissing"); {arch}, {url} and {min} are filled in. */
  messages?: { missing?: string; tooOld?: string };
}

/**
 * A prerequisite check: the installation stops with a message when the runtime is missing or older
 * than `minVersion`. The redistributable writes the Version value (e.g. "v14.44.35211.00") under
 * HKLM in the 32-bit registry view on every Windows, for every architecture. Repairs and
 * uninstallations of an installed product are not stopped (`Installed OR ...`).
 */
export function vcRuntimeCheck(options: VcRuntimeCheckOptions): {
  property: string;
  searches: { [property: Uppercase<string>]: SearchSpec };
  launchConditions: { condition: string; message: string }[];
} {
  const pkg = vcRedistPackages[options.arch];
  if (!pkg) throw new Error(`vcRuntimeCheck: arch must be x64, x86 or arm64, not "${options.arch}"`);
  if (!/^14\.\d{2}$/.test(options.minVersion)) {
    throw new Error(`vcRuntimeCheck: minVersion must look like "14.44" (major 14, two-digit minor), not "${options.minVersion}"`);
  }
  const property = `${options.propertyPrefix ?? `VCRT_${options.arch.toUpperCase()}`}_VERSION` as Uppercase<string>;
  const texts = messages[options.language ?? "en"];
  const fill = (text: string) =>
    text.replace(/\{arch\}/g, options.arch).replace(/\{url\}/g, pkg.url).replace(/\{min\}/g, options.minVersion);
  return {
    property,
    searches: {
      [property]: { registry: { root: "HKLM", key: pkg.registryKey, name: "Version", win64: false } },
    },
    launchConditions: [
      { condition: `Installed OR ${property}`, message: fill(options.messages?.missing ?? texts.missing) },
      // A string comparison: "v14.52.37029.00" >= "v14.44" holds while minor versions have two digits.
      // Only when the runtime is there, so that a missing runtime shows the first message alone.
      {
        condition: `Installed OR NOT ${property} OR ${property} >= "v${options.minVersion}"`,
        message: fill(options.messages?.tooOld ?? texts.tooOld),
      },
    ],
  };
}

export interface VcRuntimeAppLocalOptions<D extends string, F extends string> {
  /** The folder of your program: the DLLs must be next to the .exe that loads them. */
  directory: D | StandardDirectory;
  feature: F;
  /** The folder with the DLLs, relative to installer.ts (make-template.bat copies them to redist/). */
  sourceDir: string;
  /** The DLLs your programs load (find-dependency.bat lists them), e.g. ["vcruntime140.dll", "msvcp140.dll"]. */
  dlls: string[];
  /** Prefix of the component ids; default "VcRuntime". */
  idPrefix?: string;
}

/**
 * App-local runtime DLLs: one component per DLL (each a versioned file and its own key path, so
 * Windows Installer compares versions file by file). Never install them into System64Folder or
 * SystemFolder: that is the redistributable's place.
 */
export function vcRuntimeAppLocal<const D extends string, const F extends string>(
  options: VcRuntimeAppLocalOptions<D, F>,
): { [id: string]: ComponentSpec<D, F> } {
  const components: { [id: string]: ComponentSpec<D, F> } = {};
  for (const dll of options.dlls) {
    if (!/^[A-Za-z0-9_]+\.dll$/.test(dll)) throw new Error(`vcRuntimeAppLocal: "${dll}" is not a DLL name`);
    const id = `${options.idPrefix ?? "VcRuntime"}_${dll.replace(/\.dll$/i, "").replace(/[^A-Za-z0-9]/g, "_")}`;
    components[id] = { directory: options.directory, feature: options.feature, file: `${options.sourceDir}/${dll}` };
  }
  return components;
}
