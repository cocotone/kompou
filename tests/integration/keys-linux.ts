// Definition keys of the Linux targets (`linux`): every key of the section. A Windows Installer build reads it and ignores
// it, so this definition builds and is validated like every integration test. tests/definition-keys.cmake checks that every
// key the definition reader knows is used by a definition that builds.
//
// The same definition is built as a .deb and an .rpm (tests/linux/LinuxTests.cmake), which
// tests/linux/install-check.sh (Debian, Ubuntu) and install-check-rpm.sh (Fedora) install, upgrade and remove: a service, a command, a menu entry, a file type, a configuration file.
import { defineProduct, env, target } from "kompou";

const linux = target() === "deb" || target() === "rpm";
const version = env("KEYS_LINUX_VERSION", "1.2.3");
const files = "../linux/resources";

export default defineProduct({
  product: {
    name: "Keys Linux",
    manufacturer: "Kompou tests",
    version: "1.2.3",
    upgradeCode: "{A4C1D9E7-2B60-4F0E-8E53-6B7D1F92C038}",
    description: "Every key of the linux section",
    platform: env("KEYS_LINUX_PLATFORM") === "arm64" ? "arm64" : "x64",
  },
  directories: {
    INSTALLFOLDER: { parent: linux ? "LinuxOptFolder" : "ProgramFiles64Folder", name: linux ? "kompou-keys" : "Keys Linux" },
    ...(linux ? { CONFIG: { parent: "LinuxEtcFolder", name: "kompou-keys" }, STATE: { parent: "INSTALLFOLDER", name: "state" } } : {}),
  } as { [id: string]: { parent: "INSTALLFOLDER" | "LinuxOptFolder" | "LinuxEtcFolder" | "ProgramFiles64Folder"; name: string } },
  features: { Main: { title: "Keys Linux" } },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", files: [{ source: "../fixtures/hello.txt", keyPath: true }] },
    ...(linux
      ? {
          Program: { directory: "INSTALLFOLDER", feature: "Main", files: [`${files}/kompou-keys`, `${files}/settings.conf`], createFolders: ["STATE"] },
          Config: { directory: "CONFIG", feature: "Main", file: `${files}/keys.conf` },
          Service: { directory: "LinuxSystemdSystemFolder", feature: "Main", file: `${files}/kompou-keys.service` },
          Menu: { directory: "LinuxApplicationsFolder", feature: "Main", file: `${files}/kompou-keys.desktop` },
          Mime: { directory: "LinuxMimePackagesFolder", feature: "Main", file: `${files}/kompou-keys.xml` },
        }
      : {}),
  },
  linux: {
    packageName: "kompou-keys",
    version,
    epoch: Number(env("KEYS_LINUX_EPOCH", "0")), // 0 and "": as without them
    revision: env("KEYS_LINUX_REVISION", ""),
    maintainer: "Kompou tests <kompou@example.com>",
    summary: "Every key of the linux section",
    description: "The first paragraph.\n\nThe second one, 日本語.",
    homepage: "https://example.com/kompou-keys",
    links: { "/usr/bin/kompou-keys": "/opt/kompou-keys/kompou-keys" },
    configFiles: ["/opt/kompou-keys/settings.conf"],
    modes: { "/opt/kompou-keys/settings.conf": env("KEYS_LINUX_MODE", "0644") }, // 0644: as without it
    preinstall: `${files}/preinstall`,
    postinstall: `${files}/postinstall`,
    preremove: `${files}/preremove`,
    postremove: `${files}/postremove`,
    deb: {
      depends: ["libc6 (>= 2.17)"],
      recommends: ["shared-mime-info"],
      conflicts: ["kompou-keys-old (<< 1.0)"],
      replaces: ["kompou-keys-old (<< 1.0)"],
      section: "utils",
    },
    rpm: {
      license: "MIT",
      requires: ["(glibc >= 2.17 or musl)"],
      recommends: ["shared-mime-info"],
      conflicts: ["kompou-keys-old < 1.0"],
      obsoletes: ["kompou-keys-old < 1.0"],
    },
  },
});
