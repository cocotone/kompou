// What `kompou import` of a .deb or .rpm has to bring back, besides the keys of tests/integration/keys-linux.ts: a version that is not
// numbers alone, an epoch and a revision, permissions, another processor, texts and names with unusual characters, folders with the same name, an empty folder, scripts
// that look like those around them, several units. tests/linux/LinuxTests.cmake builds, imports and rebuilds it, and compares the bytes.
//
//   KOMPOU_TEST_LINKS     optional: a folder with relative symbolic links in it
//   KOMPOU_TEST_WINDOWS   optional: 1 for the names that Windows can write
//   KOMPOU_TEST_PROGRAM   optional: a program for Linux, whose libraries an .rpm names
import { defineProduct, env, importDirectory, target, type ComponentSpec, type DirectorySpec } from "kompou";

const resources = "resources";
const links = env("KOMPOU_TEST_LINKS", "");
const quote = env("KOMPOU_TEST_WINDOWS", "") ? "'" : "\"";
const program = env("KOMPOU_TEST_PROGRAM", "");
const linked = links ? importDirectory(links, { directory: "LINKED", feature: "Main", prefix: "Linked" }) : undefined;

const directories: { [id: string]: DirectorySpec<string> } = {
  OPT: { parent: "LinuxOptFolder", name: "Kompou Import" },
  OPTDATA: { parent: "OPT", name: "data" },
  LIB: { parent: "LinuxUsrLibFolder", name: "kompou-import" },
  LIBDATA: { parent: "LIB", name: "data" },
  LINKED: { parent: "LIB", name: "linked" },
  STATE: { parent: "LinuxVarLibFolder", name: "kompou-import" },
  LOG: { parent: "LinuxVarLogFolder", name: "kompou-import" },
  LIBEXEC: { parent: "LinuxUsrLibexecFolder", name: "kompou-import" },
  LOCAL: { parent: "LinuxUsrLocalFolder", name: "kompou-import" },
  BUNDLE: { parent: "LinuxLV2Folder", name: "kompou-import.lv2" },
  ...linked?.directories,
};
const components: { [id: string]: ComponentSpec<string, string> } = {
  Names: {
    directory: "OPT",
    feature: "Main",
    files: [
      { source: `${resources}/settings.conf`, name: ".hidden" },
      { source: `${resources}/settings.conf`, name: `a ${quote}quoted${quote} name.conf` },
      { source: `${resources}/keys.conf`, name: "設定.conf" },
      { source: `${resources}/keys.conf`, name: "2nd.conf" },
    ],
  },
  OptData: { directory: "OPTDATA", feature: "Main", file: `${resources}/keys.conf` },
  LibData: { directory: "LIBDATA", feature: "Extra", files: [`${resources}/keys.conf`, `${resources}/kompou-keys`, ...(program ? [program] : [])] },
  State: { directory: "STATE", feature: "Main", createFolders: ["STATE"] },
  Log: { directory: "LOG", feature: "Main", createFolders: ["LOG"] },
  Libexec: { directory: "LIBEXEC", feature: "Main", file: `${resources}/kompou-keys` },
  Local: { directory: "LOCAL", feature: "Main", file: `${resources}/keys.conf` },
  Library: { directory: "LinuxLibraryFolder", feature: "Main", files: [{ source: `${resources}/keys.conf`, name: "libkompou-import.so.1" }] },
  Sbin: { directory: "LinuxUsrSbinFolder", feature: "Main", files: [{ source: `${resources}/kompou-keys`, name: "kompou-import-admin" }] },
  Cache: { directory: "LinuxVarCacheFolder", feature: "Main", files: [{ source: `${resources}/keys.conf`, name: "kompou-import" }] },
  Bundle: { directory: "BUNDLE", feature: "Extra", file: `${resources}/keys.conf` },
  Etc: { directory: "LinuxEtcFolder", feature: "Main", files: [{ source: `${resources}/keys.conf`, name: "kompou-import.conf" }] },
  Units: {
    directory: "LinuxSystemdSystemFolder",
    feature: "Main",
    files: [
      { source: `${resources}/kompou-keys.service`, name: "kompou-import.service" },
      { source: `${resources}/kompou-keys.service`, name: "kompou-import-more.service" },
      { source: `${resources}/kompou-keys.service`, name: "kompou-import@.service" },
      { source: `${resources}/keys.conf`, name: "kompou-import.timer" },
    ],
  },
  ...linked?.components,
};

export default defineProduct({
  product: {
    name: "Kompou Import",
    manufacturer: "Kompou tests: import",
    version: "2.0.0",
    upgradeCode: "{0B2F3B2E-61C5-4C0B-9C39-6F0E5F2A7D14}",
    platform: "arm64",
  },
  directories,
  features: { Main: { title: "Main" }, Extra: { title: "Extra" } },
  components,
  linux: {
    packageName: "kompou-import",
    version: "2.0.0~beta1+x",
    epoch: 2,
    revision: target() === "rpm" ? "4.fc99_1^x" : "4~x+1",
    maintainer: "Kompou, \"tests\" <kompou@example.com>",
    summary: "A \\ summary: with \"quotes\", and ${more}",
    description: "  indented\n.\n\n\nThe end: x\n",
    links: { "/usr/sbin/kompou-import": "/usr/lib/kompou-import/data/kompou-keys", "/usr/bin/kompou-import": "/usr/sbin/kompou-import" },
    configFiles: ["/usr/lib/kompou-import/data/keys.conf", "/opt/Kompou Import/.hidden"],
    modes: { "/opt/Kompou Import/.hidden": "0600", "/etc/kompou-import.conf": "640", "/usr/sbin/kompou-import-admin": "4755", "/var/log/kompou-import": "1777" },
    postinstall: `${resources}/like-the-others`,
    preremove: `${resources}/like-the-others`,
    postremove: `${resources}/preremove`,
    deb: { depends: ["libc6 (>= 2.17) | musl", "adduser:any"], replaces: ["kompou-older"] },
    rpm: {
      license: "MIT OR Apache-2.0",
      requires: ["/bin/sh", "(glibc >= 2.17 or musl)", "shadow-utils >= 1:4.0-1"],
      obsoletes: ["kompou-older <= 1.0", "kompou-oldest"],
    },
  },
});
