// Packages a porting build for distribution (Phase 7), as the root's
// tools/package-release.ps1 packages the Windows build:
//
//   node porting/common/tools/package.mjs --build build/<preset> [--out dist] [--sign <identity>] [--notarize]
//                                         [--deb] [--rpm] [--incomplete]
//
// <out>/kompou-<version>-<os>-<arch>.dmg (macOS) or .tar.gz (Linux), and <out>/SHA256SUMS-<os>.txt (every package of
// the version and the OS in <out>: the name the release workflows publish it under, next to the Windows
// SHA256SUMS-windows.txt). <arch> is x64, arm64 or universal (macOS: arm64 and x86_64 in one binary). The released
// packages use the rust backend; a gnome build is named -gnome after <arch>. A Linux build with kompou-gui (the
// glibc build of the rust entry; the static musl one has none) is named -gui after <arch>.
// The package:
//   bin/kompou, bin/esbuild           `cmake --install` (Linux: --strip); esbuild of the root's package-lock.json for
//                                    the package's CPU
//   lib/                             gnome: the shared libraries kompou loads (LGPL: replaceable)
//   kompou-gui.app                    macOS: the GUI, with its own Contents/MacOS/esbuild (kompou-gui looks for esbuild
//                                    next to itself, and the app is used on its own, e.g. moved to /Applications)
//                                    and its own Contents/Resources/examples and msi.d.ts (its Examples menu) and
//                                    Contents/Resources/practices (Kompou's practices, which it finds there)
//   bin/kompou-gui, share/           Linux (-gui): the GUI, which links the distribution's GTK 3 and WebKitGTK 4.1, and
//                                    its desktop file and icons (share/applications, share/icons/hicolor)
//   msi.d.ts, signing.schema.json, LICENSE, README.md, docs/, examples/, practices/   as in the Windows zip (each
//                                    examples/*/tsconfig.json refers to the msi.d.ts at the package's root);
//                                    docs/platforms.md describes macOS and Linux
//   extras/                          macOS: README.md and tart-e2e, the tool that runs there (the others need Windows)
//   licenses/, sbom.spdx.json        porting/common/tools/third-party.mjs, with esbuild and the CA hosts
// gnome also writes <out>/kompou-<version>-<os>-<arch>-gnome-sources.tar.gz: the sources of the LGPL libraries (the
// target kompou_gnome_sources), to publish next to the package.
//
// A release needs what the Windows jobs make: the three CA hosts embedded (-DKOMPOU_CAHOST_X64/X86/ARM64) and the tables
// of porting/common/data (lcid.tsv, fonts/*.txt). Without them the package is refused; --incomplete packages anyway
// (a local check of the layout; the name gets "-incomplete").
//
// Linux: --deb also writes <out>/kompou_<version>_<amd64|arm64>.deb, the same programs for apt / dpkg:
//   /usr/lib/kompou/kompou, kompou-gui, esbuild   (not esbuild in /usr/bin: Debian has an esbuild package of its own;
//                                                  kompou and kompou-gui find the esbuild next to their real path)
//   /usr/bin/kompou, /usr/bin/kompou-gui           links to them
//   /usr/share/applications, /usr/share/icons      the desktop file and icons
//   /usr/share/kompou/                             practices/, examples/, msi.d.ts and signing.schema.json (data that
//                                                  programs and editors read, not documentation: /usr/share/doc may be
//                                                  left out of an installation)
//   /usr/share/doc/kompou/                         copyright (Debian's format, with the LICENSE), README.md, docs/,
//                                                  licenses/, sbom.spdx.json, and links to examples/, msi.d.ts and
//                                                  signing.schema.json
// Depends comes from dpkg-shlibdeps (dpkg-dev) on the build machine: build on the oldest distribution the package is
// for (release-linux.yml: Ubuntu 22.04), as its package names and versions are what the package asks for. The
// Maintainer field is KOMPOU_DEB_MAINTAINER ("Name <address>"), else "Kompou <https://github.com/cocotone/kompou>".
//
// Linux: --rpm also writes <out>/kompou-<version>-1.<x86_64|aarch64>.rpm for Fedora, from a build with kompou-gui: the
// files of the .deb in the same places, except the license texts, which are in /usr/share/licenses/kompou/ (LICENSE
// and licenses/; an installation without documentation keeps them there). Made with rpmbuild (Debian / Ubuntu: the
// package rpm). Its Requires are the sonames and symbol versions that rpmbuild finds in the programs, not package names:
// Fedora's packages provide them, also for programs built on Ubuntu 22.04 with the .deb. The Packager
// field is KOMPOU_RPM_PACKAGER ("Name <address>"); without it the package has none. The package is not signed here:
// porting/linux/common/sign-rpm.sh signs it, which changes the file.
//
// macOS: the package is a disk image (.dmg) with the package's folder in it. --sign <identity> signs the code
// (porting/macos/common/sign.sh; "-" for ad hoc) and, with a Developer ID, the disk image. --notarize also sends the
// code to Apple's notary service and staples the ticket to kompou-gui.app, then does the same with the disk image
// (xcrun notarytool, two submissions), with the first of:
//   KOMPOU_NOTARY_PROFILE                                   a profile of `xcrun notarytool store-credentials`
//   KOMPOU_NOTARY_KEY, KOMPOU_NOTARY_KEY_ID, KOMPOU_NOTARY_ISSUER   an App Store Connect API key (the .p8 file)
//   KOMPOU_NOTARY_APPLE_ID, KOMPOU_NOTARY_TEAM_ID, KOMPOU_NOTARY_PASSWORD   an Apple ID and its app-specific password
//                                                           (passed to notarytool as an argument)
//
// Needs `npm ci` in the root first (node_modules/esbuild: its version and license text); the esbuild for another
// CPU is downloaded with `npm pack` into build/esbuild/<version>/<package>/ and checked against the integrity of
// package-lock.json (the root's tools/verify-npm-tarball.mjs).
import { createHash } from "node:crypto";
import { execFileSync } from "node:child_process";
import { chmodSync, copyFileSync, cpSync, existsSync, lstatSync, mkdirSync, readdirSync, readFileSync, renameSync, rmSync, statSync, symlinkSync, writeFileSync } from "node:fs";
import { basename, dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..", "..");
const porting = join(root, "porting");

function fail(message) {
  console.error(`package: ${message}`);
  process.exit(1);
}
const run = (cmd, argv, options = {}) => {
  try {
    return execFileSync(cmd, argv, { encoding: "utf8", stdio: ["ignore", "pipe", "inherit"], maxBuffer: 1 << 28, ...options });
  } catch (e) {
    // The app-specific password of notarization is not shown.
    const secret = process.env.KOMPOU_NOTARY_PASSWORD;
    const shown = argv.map((a) => (secret && a === secret ? "***" : a)).join(" ");
    fail(`${cmd} ${shown} failed${e.status != null ? ` (exit ${e.status})` : `: ${e.message?.split(secret || "\0").join("***")}`}`);
  }
};

// ---- arguments
const args = { out: "dist" };
const flags = new Set(["notarize", "incomplete", "deb", "rpm"]);
for (let i = 2; i < process.argv.length; i++) {
  const key = process.argv[i].replace(/^--/, "");
  if (flags.has(key)) args[key] = true;
  else if (["build", "out", "sign"].includes(key) && i + 1 < process.argv.length) args[key] = process.argv[++i];
  else fail("usage: --build <build dir> [--out <dir>] [--sign <identity>] [--notarize] [--deb] [--rpm] [--incomplete]");
}
if (!args.build) fail("--build is required");
const build = resolve(args.build);
const out = resolve(args.out);
const manifestPath = join(build, "third-party", "manifest.json");
if (!existsSync(manifestPath)) fail(`${manifestPath} not found: configure and build ${build} first`);
const m = JSON.parse(readFileSync(manifestPath, "utf8"));
if (m.os !== "macos" && m.os !== "linux") fail(`unexpected os ${m.os}`);
if ((args.sign || args.notarize) && m.os !== "macos") fail("--sign and --notarize are for macOS");
if (args.notarize && (!args.sign || args.sign === "-")) fail("--notarize needs --sign with a Developer ID identity");
if (args.deb && m.os !== "linux") fail("--deb is for Linux");
if (args.rpm && m.os !== "linux") fail("--rpm is for Linux");

// ---- the CPU: from the rust targets, or the compiler's machine (gnome)
const cpuOf = (triple) => (/^(aarch64|arm64)/.test(triple) ? "arm64" : /^x86_64/.test(triple) ? "x64" : fail(`unexpected target ${triple}`));
const cpus = [...new Set(m.rust ? m.rust.targets.map(cpuOf) : [cpuOf(m.runtime.machine)])].sort();
const arch = cpus.length > 1 ? "universal" : cpus[0];

// ---- what a release needs
const missing = [];
const cahosts = (m.cahost || []).map((c) => c.arch);
for (const a of ["x64", "x86", "arm64"]) if (!cahosts.includes(a)) missing.push(`the ${a} CA host (configure with -DKOMPOU_CAHOST_${a.toUpperCase()}=<dll>)`);
const data = join(porting, "common", "data");
if (!existsSync(join(data, "lcid.tsv"))) missing.push("porting/common/data/lcid.tsv");
if (!existsSync(join(data, "fonts")) || !readdirSync(join(data, "fonts")).some((f) => f.endsWith(".txt"))) missing.push("porting/common/data/fonts/*.txt");
if (missing.length && !args.incomplete) fail(`not a release build, it lacks:\n  ${missing.join("\n  ")}\n(--incomplete packages anyway)`);
for (const what of missing) console.warn(`package: warning: without ${what}`);

// A Linux build with kompou-gui: the install rules of its configuration have it (porting/linux/common/Gui.cmake).
const installRules = join(build, "cmake_install.cmake");
const linuxGui = m.os === "linux" && existsSync(installRules) && /kompou-gui\.desktop/.test(readFileSync(installRules, "utf8"));
if (args.rpm && !linuxGui) fail("--rpm needs a build with kompou-gui (KOMPOU_BUILD_GUI=ON)");
const name = `kompou-${m.version}-${m.os}-${arch}${m.backend === "rust" ? "" : `-${m.backend}`}${linuxGui ? "-gui" : ""}` +
  `${missing.length ? "-incomplete" : ""}`;
const stage = join(out, name);
rmSync(stage, { recursive: true, force: true });
mkdirSync(out, { recursive: true });

// ---- the build, installed. Linux: stripped (--strip), as the Rust standard library brings its debug information into
// the static program (24.8 MB with it), which the users have no use for. macOS stays as linked: its programs carry no
// DWARF (strip saved 7%), and the ad hoc signatures of the linker and of the gnome rewriting would need renewing.
const strip = m.os === "linux" ? ["--strip"] : [];
run("cmake", ["--install", build, "--prefix", stage, ...strip], { stdio: ["ignore", "ignore", "inherit"] });
const kompou = join(stage, "bin", "kompou");
if (!existsSync(kompou)) fail(`${kompou} was not installed`);
const app = join(stage, "kompou-gui.app");
const gui = m.os === "macos" ? (existsSync(app) ? join(app, "Contents", "MacOS", "kompou-gui") : null)
  : linuxGui ? join(stage, "bin", "kompou-gui") : null;
if (m.os === "macos" && !gui) fail(`${app} was not installed (configure with KOMPOU_BUILD_GUI=ON)`);
if (linuxGui && !existsSync(gui)) fail(`${gui} was not installed`);

// ---- esbuild for the package's CPU (both for universal)
const lock = JSON.parse(readFileSync(join(root, "package-lock.json"), "utf8"));
const pinned = lock.packages?.["node_modules/esbuild"]?.version || fail("esbuild is not in package-lock.json");
const installed = existsSync(join(root, "node_modules", "esbuild", "package.json"))
  ? JSON.parse(readFileSync(join(root, "node_modules", "esbuild", "package.json"), "utf8")).version
  : fail("node_modules/esbuild not found: run npm ci in the root first");
if (installed !== pinned) fail(`node_modules has esbuild ${installed} but package-lock.json pins ${pinned}: run npm ci`);
const npmPackages = cpus.map((c) => `@esbuild/${m.os === "macos" ? "darwin" : "linux"}-${c}`);
function resolveEsbuild(pkg) {
  const local = join(root, "node_modules", pkg, "bin", "esbuild");
  if (existsSync(local) && JSON.parse(readFileSync(join(root, "node_modules", pkg, "package.json"), "utf8")).version === pinned) return local;
  const dir = join(root, "build", "esbuild", pinned, pkg.split("/")[1]);
  const exe = join(dir, "esbuild");
  if (existsSync(exe)) return exe;
  mkdirSync(dir, { recursive: true });
  console.log(`package: downloading ${pkg}@${pinned}`);
  run("npm", ["pack", `${pkg}@${pinned}`, "--pack-destination", dir, "--loglevel=warn"]);
  const tgz = join(dir, `esbuild-${pkg.split("/")[1]}-${pinned}.tgz`);
  // Only the tarball package-lock.json pins (its sha512 integrity), not any the registry serves.
  run(process.execPath, [join(root, "tools", "verify-npm-tarball.mjs"), pkg, pinned, tgz], { stdio: ["ignore", "inherit", "inherit"] });
  run("tar", ["-xzf", tgz, "-C", dir, "--strip-components=2", "package/bin/esbuild"]);
  rmSync(tgz);
  if (!existsSync(exe)) fail(`${exe} was not extracted`);
  return exe;
}
const esbuilds = npmPackages.map(resolveEsbuild);
const esbuild = join(stage, "bin", "esbuild");
if (esbuilds.length > 1) run("lipo", ["-create", ...esbuilds, "-output", esbuild]);
else copyFileSync(esbuilds[0], esbuild);
chmodSync(esbuild, 0o755);
const shippedEsbuild = [esbuild];
if (gui && m.os === "macos") {
  copyFileSync(esbuild, join(app, "Contents", "MacOS", "esbuild"));
  chmodSync(join(app, "Contents", "MacOS", "esbuild"), 0o755);
  shippedEsbuild.push(join(app, "Contents", "MacOS", "esbuild"));
}

// ---- the files of the Windows zip that apply here
for (const f of ["msi.d.ts", "signing.schema.json"]) copyFileSync(join(root, "types", f), join(stage, f));
copyFileSync(join(root, "LICENSE"), join(stage, "LICENSE"));
copyFileSync(join(root, "README.md"), join(stage, "README.md"));
cpSync(join(root, "docs"), join(stage, "docs"), { recursive: true });
cpSync(join(root, "examples"), join(stage, "examples"), { recursive: true });
cpSync(join(root, "practices"), join(stage, "practices"), { recursive: true });
for (const dir of readdirSync(join(stage, "examples"))) {
  const tsconfig = join(stage, "examples", dir, "tsconfig.json");
  if (!existsSync(tsconfig)) continue;
  const text = readFileSync(tsconfig, "utf8");
  if (!text.includes("../../types/msi.d.ts")) fail(`${tsconfig} does not include ../../types/msi.d.ts`);
  writeFileSync(tsconfig, text.replaceAll("../../types/msi.d.ts", "../../msi.d.ts"));
}
// Windows' batch files of the examples do not run here: build-all.sh is the one for macOS and Linux.
for (const f of readdirSync(join(stage, "examples"))) if (f.endsWith(".bat")) rmSync(join(stage, "examples", f));
// The tools of extras/ that run on macOS (extras/README.md); none runs on Linux.
if (m.os === "macos") {
  mkdirSync(join(stage, "extras"));
  copyFileSync(join(root, "extras", "README.md"), join(stage, "extras", "README.md"));
  cpSync(join(root, "extras", "tart-e2e"), join(stage, "extras", "tart-e2e"), { recursive: true });
}
// macOS: kompou-gui lists the examples in its Examples menu and is often used on its own (moved to /Applications), so
// the app has them too, with the msi.d.ts beside them as at the package's root: Contents/Resources/examples and
// Contents/Resources/msi.d.ts; and Kompou's practices, Contents/Resources/practices. Before signing: the signature
// seals them with the rest of the bundle.
if (gui && m.os === "macos") {
  const resources = join(app, "Contents", "Resources");
  cpSync(join(stage, "examples"), join(resources, "examples"), { recursive: true });
  // The app has no kompou for it.
  rmSync(join(resources, "examples", "build-all.sh"));
  copyFileSync(join(stage, "msi.d.ts"), join(resources, "msi.d.ts"));
  cpSync(join(stage, "practices"), join(resources, "practices"), { recursive: true });
}

// ---- license texts and the SBOM
const binaries = [kompou, ...(gui ? [gui] : [])];
run(process.execPath, [join(porting, "common", "tools", "third-party.mjs"), "--manifest", manifestPath,
  ...binaries.flatMap((b) => ["--binary", b]), ...shippedEsbuild.flatMap((e) => ["--esbuild", e]),
  ...npmPackages.flatMap((p) => ["--esbuild-package", p]), "--out", stage], { stdio: ["ignore", "inherit", "inherit"] });

// ---- gnome: the source offer of the LGPL libraries
const files = [];
if (m.backend === "gnome") {
  run("cmake", ["--build", build, "--target", "kompou_gnome_sources"], { stdio: ["ignore", "ignore", "inherit"] });
  const sources = join(build, "kompou-gnome-sources.tar.gz");
  if (!existsSync(sources)) fail(`${sources} was not written`);
  const offered = `${name}-sources.tar.gz`;
  copyFileSync(sources, join(out, offered));
  files.push(offered);
}

// ---- signing, the archive, notarization
if (args.sign) run("sh", [join(porting, "macos", "common", "sign.sh"), stage, args.sign], { stdio: ["ignore", "inherit", "inherit"] });
const archive = `${name}.${m.os === "macos" ? "dmg" : "tar.gz"}`;
const loud = { stdio: ["ignore", "inherit", "inherit"] };
if (m.os === "macos") {
  if (args.notarize) {
    // 1. The code: a zip of the stage goes to the notary service (not published), and the ticket is stapled to
    // kompou-gui.app, so that the app keeps it when it is copied out of the disk image. bin/kompou and bin/esbuild
    // cannot hold a ticket (a bare program): the stapled ticket of the disk image covers them until they are copied
    // out, and after that Gatekeeper looks their tickets up online.
    const zip = join(out, `${name}.notarize.zip`);
    rmSync(zip, { force: true });
    run("ditto", ["-c", "-k", "--norsrc", "--noextattr", "--noqtn", "--noacl", "--keepParent", stage, zip]);
    run("xcrun", ["notarytool", "submit", zip, ...notaryCredentials(), "--wait", "--timeout", "1h"], loud);
    rmSync(zip);
    run("xcrun", ["stapler", "staple", app], loud);
    run("xcrun", ["stapler", "validate", app], loud);
  }
  // 2. The disk image, of the signed (and stapled) stage; signed itself, then notarized and stapled.
  makeDmg(join(out, archive));
  if (args.sign) verifyDmgCode(join(out, archive));
  if (args.sign && args.sign !== "-") run("codesign", ["--force", "--sign", args.sign, "--timestamp", join(out, archive)], loud);
  if (args.notarize) {
    run("xcrun", ["notarytool", "submit", join(out, archive), ...notaryCredentials(), "--wait", "--timeout", "1h"], loud);
    run("xcrun", ["stapler", "staple", join(out, archive)], loud);
    run("xcrun", ["stapler", "validate", join(out, archive)], loud);
  }
} else {
  rmSync(join(out, archive), { force: true });
  run("tar", ["-czf", join(out, archive), "--owner=0", "--group=0", "--sort=name", "-C", out, name]);
}
files.unshift(archive);

// The disk image holds the package's folder (<name>/bin/kompou, ..., as the zip of earlier versions did), so that it is
// copied out as a whole: kompou finds esbuild next to itself. Compressed (UDZO: macOS 10.11 and later). APFS, not HFS+:
// HFS+ stores file names decomposed (NFD), so a name codesign sealed precomposed (NFC, as APFS keeps it), such as
// examples/localized-msi/payload/ja/はじめにお読みください.txt in kompou-gui.app, is missing from the image and the app's
// signature is invalid there (notarization rejects the .dmg). APFS keeps names as written (macOS 10.13 and later).
function makeDmg(dmg) {
  rmSync(dmg, { force: true });
  const volume = join(out, `${name}.dmg-root`);
  rmSync(volume, { recursive: true, force: true });
  mkdirSync(volume);
  renameSync(stage, join(volume, name));
  const argv = ["create", "-quiet", "-volname", `Kompou ${m.version}`, "-srcfolder", volume, "-fs", "APFS",
    "-format", "UDZO", "-imagekey", "zlib-level=9", "-ov", dmg];
  // hdiutil fails now and then with "Resource busy" on CI runners; it is tried again.
  for (let attempt = 1; ; attempt++) {
    try {
      execFileSync("hdiutil", argv, { stdio: ["ignore", "inherit", "inherit"] });
      break;
    } catch (e) {
      if (attempt === 3) fail(`hdiutil ${argv.join(" ")} failed${e.status != null ? ` (exit ${e.status})` : `: ${e.message}`}`);
      console.warn(`package: hdiutil create failed, trying again (${attempt})`);
      execFileSync("sleep", [String(5 * attempt)]);
    }
  }
  renameSync(join(volume, name), stage);
  rmSync(volume, { recursive: true, force: true });
}

// Mounts a disk image read-only, without a Finder window, at mount; returns the function that unmounts it.
// Newer macOS deprecates hdiutil attach and detach -force for diskutil image attach and diskutil eject force, which
// older macOS lacks: diskutil when it has the image verb, hdiutil otherwise. Forced only when a plain unmount fails.
function mountImage(image, mount) {
  const quiet = { stdio: "ignore" };
  const unmountWith = (plain, forced) => () => {
    try {
      execFileSync(plain[0], plain.slice(1), quiet);
    } catch {
      execFileSync(forced[0], forced.slice(1), quiet);
    }
  };
  let modern = true;
  try {
    execFileSync("diskutil", ["image", "attach", "--help"], quiet);
  } catch {
    modern = false;
  }
  if (modern) {
    run("diskutil", ["image", "attach", "--readOnly", "--nobrowse", "--mountPoint", mount, image]);
    return unmountWith(["diskutil", "eject", mount], ["diskutil", "eject", "force", mount]);
  }
  run("hdiutil", ["attach", "-quiet", "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", mount, image]);
  return unmountWith(["hdiutil", "detach", "-quiet", mount], ["hdiutil", "detach", "-quiet", "-force", mount]);
}

// The code as the disk image holds it must verify as sign.sh verified it in the stage, before the image goes to the
// notary service (minutes, and a rejection says only "The signature of the binary is invalid"). The file system of the
// image can change what a signature seals: HFS+ stored the names of the files in kompou-gui.app decomposed (NFD), which
// broke the app's signature in the image while the stage's verified. Mounted read-only, without a Finder window.
function verifyDmgCode(dmg) {
  const mount = join(out, `${name}.dmg-verify`);
  rmSync(mount, { recursive: true, force: true });
  mkdirSync(mount);
  const unmount = mountImage(dmg, mount);
  const failed = [];
  try {
    const root = join(mount, name);
    const app = join(root, "kompou-gui.app");
    const libs = (dir) => (existsSync(dir) ? readdirSync(dir).filter((f) => f.endsWith(".dylib")).map((f) => join(dir, f)) : []);
    const code = [...libs(join(root, "lib")), join(root, "bin", "esbuild"), join(root, "bin", "kompou")].filter((f) => existsSync(f));
    for (const file of [...code, ...(existsSync(app) ? [app] : [])]) {
      try {
        execFileSync("codesign", ["--verify", "--strict", ...(file === app ? ["--deep"] : []), file], { stdio: ["ignore", "ignore", "pipe"] });
      } catch (e) {
        const why = String(e.stderr || e.message).trim().replaceAll(`${root}/`, "").replaceAll("\n", "\n    ");
        failed.push(`  ${relative(root, file)}: ${why}`);
      }
    }
  } finally {
    unmount();
    rmSync(mount, { recursive: true, force: true });
  }
  if (failed.length) {
    rmSync(dmg, { force: true });  // not to be published by mistake
    fail(`the code in ${basename(dmg)} does not verify, although it did in the stage (sign.sh):\n${failed.join("\n")}\n` +
      "Look for what the image's file system changes: the names of files (normalization, case) or their attributes.");
  }
  console.log(`package: the code in ${basename(dmg)} verifies`);
}

// notarytool's credentials, from the first of: a keychain profile, an App Store Connect API key, an Apple ID with an
// app-specific password.
function notaryCredentials() {
  const env = process.env;
  if (env.KOMPOU_NOTARY_PROFILE) return ["--keychain-profile", env.KOMPOU_NOTARY_PROFILE];
  if (env.KOMPOU_NOTARY_KEY) {
    for (const v of ["KOMPOU_NOTARY_KEY_ID", "KOMPOU_NOTARY_ISSUER"]) if (!env[v]) fail(`KOMPOU_NOTARY_KEY needs ${v}`);
    return ["--key", env.KOMPOU_NOTARY_KEY, "--key-id", env.KOMPOU_NOTARY_KEY_ID, "--issuer", env.KOMPOU_NOTARY_ISSUER];
  }
  if (env.KOMPOU_NOTARY_APPLE_ID) {
    for (const v of ["KOMPOU_NOTARY_TEAM_ID", "KOMPOU_NOTARY_PASSWORD"]) if (!env[v]) fail(`KOMPOU_NOTARY_APPLE_ID needs ${v}`);
    return ["--apple-id", env.KOMPOU_NOTARY_APPLE_ID, "--team-id", env.KOMPOU_NOTARY_TEAM_ID, "--password", env.KOMPOU_NOTARY_PASSWORD];
  }
  fail("--notarize needs KOMPOU_NOTARY_PROFILE, KOMPOU_NOTARY_KEY (with _KEY_ID and _ISSUER) or KOMPOU_NOTARY_APPLE_ID (with _TEAM_ID and _PASSWORD)");
}

// ---- Linux: the .deb and the .rpm
// A package without what a release needs gets a version below the release's (~ sorts first, for dpkg and rpm).
const packageVersion = `${m.version}${missing.length ? "~incomplete" : ""}`;
const summary = "Build Windows and macOS installers from TypeScript";
const programs = ["kompou", "esbuild", ...(gui ? ["kompou-gui"] : [])];
if (args.deb) files.push(makeDeb());
if (args.rpm) files.push(makeRpm());

// The files as both packages install them, in a new folder tree; the license texts are left to each.
function makeTree(tree) {
  rmSync(tree, { recursive: true, force: true });
  mkdirSync(tree, { mode: 0o755 });
  chmodSync(tree, 0o755);
  const lib = join(tree, "usr", "lib", "kompou");
  const usrBin = join(tree, "usr", "bin");
  const doc = join(tree, "usr", "share", "doc", "kompou");
  for (const d of [lib, usrBin, doc]) mkdirSync(d, { recursive: true });
  for (const p of programs) {
    copyFileSync(join(stage, "bin", p), join(lib, p));
    chmodSync(join(lib, p), 0o755);
  }
  for (const p of programs.filter((p) => p !== "esbuild")) symlinkSync(`../lib/kompou/${p}`, join(usrBin, p));
  if (gui) for (const d of ["applications", "icons"]) cpSync(join(stage, "share", d), join(tree, "usr", "share", d), { recursive: true });
  for (const f of ["README.md", "sbom.spdx.json"]) copyFileSync(join(stage, f), join(doc, f));
  cpSync(join(stage, "docs"), join(doc, "docs"), { recursive: true });
  // Data the programs read, in /usr/share/kompou (from /usr/lib/kompou they find ../../share/kompou): the practices,
  // and the examples with the msi.d.ts their tsconfig.json refer to (../../msi.d.ts), for kompou-gui's Examples menu;
  // and signing.schema.json, which editors read (the "$schema" of a signing.json).
  // Not in /usr/share/doc, which an installation may leave out (dpkg's path-exclude, as minimal and container images
  // of Ubuntu do; dnf's nodocs, as Fedora's container images do); the documentation folder links to them.
  const data = join(tree, "usr", "share", "kompou");
  cpSync(join(stage, "practices"), join(data, "practices"), { recursive: true });
  cpSync(join(stage, "examples"), join(data, "examples"), { recursive: true });
  for (const f of ["msi.d.ts", "signing.schema.json"]) copyFileSync(join(stage, f), join(data, f));
  for (const f of ["examples", "msi.d.ts", "signing.schema.json"]) symlinkSync(`../../kompou/${f}`, join(doc, f));
  return { lib, doc };
}

// Folders 755, files 644 and the programs 755. Returns the regular files, sorted within each folder.
function setModes(tree, lib) {
  const found = [];
  const walk = (dir) => {
    for (const e of readdirSync(dir).sort()) {
      const path = join(dir, e);
      const st = lstatSync(path);
      if (st.isDirectory()) {
        chmodSync(path, 0o755);
        walk(path);
      } else if (st.isFile()) {
        if (!programs.some((p) => path === join(lib, p))) chmodSync(path, 0o644);
        found.push({ path, size: st.size });
      }
    }
  };
  walk(tree);
  return found;
}

function makeDeb() {
  const debArch = { x64: "amd64", arm64: "arm64" }[arch] || fail(`no Debian architecture for ${arch}`);
  const deb = `kompou_${packageVersion}_${debArch}.deb`;
  const tree = join(out, `${name}.deb-tree`);
  const { lib, doc } = makeTree(tree);
  cpSync(join(stage, "licenses"), join(doc, "licenses"), { recursive: true });
  // Debian's machine-readable copyright file: Kompou's MIT license; the components inside are in licenses/ and the SBOM.
  const license = readFileSync(join(root, "LICENSE"), "utf8").replace(/\r\n/g, "\n").trim();
  const holder = (/^Copyright \(c\) (.+)$/m.exec(license) || fail("no Copyright line in LICENSE"))[1];
  writeFileSync(join(doc, "copyright"), [
    "Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/",
    "Upstream-Name: Kompou",
    "Source: https://github.com/cocotone/kompou",
    "Comment: The third-party components inside kompou and kompou-gui, with their licenses, are listed in",
    " /usr/share/doc/kompou/sbom.spdx.json; their license texts are in /usr/share/doc/kompou/licenses/.",
    "",
    "Files: *",
    `Copyright: ${holder}`,
    "License: MIT",
    ...license.split("\n").map((l) => (l.trim() ? ` ${l}` : " .")),
    "",
  ].join("\n"));

  // Depends: the shared libraries of the programs, as packages of this machine's distribution.
  const shlibs = join(out, `${name}.shlibdeps`);
  rmSync(shlibs, { recursive: true, force: true });
  mkdirSync(join(shlibs, "debian"), { recursive: true });
  writeFileSync(join(shlibs, "debian", "control"), "Source: kompou\n\nPackage: kompou\nArchitecture: any\n");
  const elf = programs.filter((p) => p !== "esbuild").map((p) => `-e${join(lib, p)}`);
  const substvars = run("dpkg-shlibdeps", ["-O", ...elf], { cwd: shlibs });
  rmSync(shlibs, { recursive: true, force: true });
  const depends = (/^shlibs:Depends=(.*)$/m.exec(substvars) || [])[1] || "";

  // Sizes in KiB (Installed-Size) and the md5sums of the files, as dpkg-gencontrol and dh_md5sums write them.
  const installed = setModes(tree, lib);
  const bytes = installed.reduce((n, f) => n + f.size, 0);
  const sums = installed.map((f) =>
    `${createHash("md5").update(readFileSync(f.path)).digest("hex")}  ${relative(tree, f.path).split("\\").join("/")}`);
  const maintainer = process.env.KOMPOU_DEB_MAINTAINER || "Kompou <https://github.com/cocotone/kompou>";
  mkdirSync(join(tree, "DEBIAN"));
  writeFileSync(join(tree, "DEBIAN", "md5sums"), sums.join("\n") + "\n");
  writeFileSync(join(tree, "DEBIAN", "control"), [
    "Package: kompou",
    `Version: ${packageVersion}`,
    `Architecture: ${debArch}`,
    `Maintainer: ${maintainer}`,
    `Installed-Size: ${Math.ceil(bytes / 1024)}`,
    ...(depends ? [`Depends: ${depends}`] : []),
    "Section: devel",
    "Priority: optional",
    "Homepage: https://github.com/cocotone/kompou",
    `Description: ${summary}`,
    " Kompou builds Windows Installer packages (.msi), macOS installer packages",
    " (.pkg) and macOS disk images (.dmg) from definitions written in TypeScript,",
    " JavaScript or JSON, on Windows, macOS and Linux.",
    ...(gui ? [" .", " This package has the kompou command and kompou-gui, the Editor and Previewer,",
      " in a GTK window with the distribution's WebKitGTK."] : [" .", " This package has the kompou command."]),
    "",
  ].join("\n"));
  rmSync(join(out, deb), { force: true });
  run("dpkg-deb", ["--root-owner-group", "-Zxz", "--build", tree, join(out, deb)], { stdio: ["ignore", "ignore", "inherit"] });
  rmSync(tree, { recursive: true, force: true });
  console.log(`package: ${deb}: Depends: ${depends || "(none)"}`);
  return deb;
}

function makeRpm() {
  const rpmArch = { x64: "x86_64", arm64: "aarch64" }[arch] || fail(`no RPM architecture for ${arch}`);
  // The Release is always 1, without the distribution's %{?dist}: one package for every supported Fedora.
  const rpm = `kompou-${packageVersion}-1.${rpmArch}.rpm`;
  const tree = join(out, `${name}.rpm-tree`);
  const { lib } = makeTree(tree);
  const licenses = join(tree, "usr", "share", "licenses", "kompou");
  mkdirSync(licenses, { recursive: true });
  copyFileSync(join(stage, "LICENSE"), join(licenses, "LICENSE"));
  cpSync(join(stage, "licenses"), join(licenses, "licenses"), { recursive: true });
  setModes(tree, lib);

  const top = join(out, `${name}.rpmbuild`);
  rmSync(top, { recursive: true, force: true });
  mkdirSync(top);
  const spec = join(top, "kompou.spec");
  const packager = (process.env.KOMPOU_RPM_PACKAGER || "").trim().replaceAll("%", "%%");
  writeFileSync(spec, [
    // The programs go in as they are: no debug package, no links from /usr/lib/.build-id, no second strip.
    "%global debug_package %{nil}",
    "%global _build_id_links none",
    "%global __os_install_post %{nil}",
    // Requires and Provides from the programs only, not from what the examples and the documentation hold.
    "%global __requires_exclude_from ^/usr/share/.*$",
    "%global __provides_exclude_from ^/usr/share/.*$",
    // Not left to the rpmbuild of the build machine: xz, as in the .deb, and SHA-256 for the files' digests.
    "%global _binary_payload w6.xzdio",
    "%global _binary_filedigest_algorithm 8",
    "",
    "Name: kompou",
    `Version: ${packageVersion}`,
    "Release: 1",
    `Summary: ${summary}`,
    "License: MIT",
    "URL: https://github.com/cocotone/kompou",
    ...(packager ? [`Packager: ${packager}`] : []),
    "",
    "%description",
    "Kompou builds Windows Installer packages (.msi), macOS installer packages",
    "(.pkg) and macOS disk images (.dmg) from definitions written in TypeScript,",
    "JavaScript or JSON, on Windows, macOS and Linux.",
    "",
    "This package has the kompou command and kompou-gui, the Editor and Previewer,",
    "in a GTK window with the distribution's WebKitGTK.",
    "",
    "%install",
    'mkdir -p "%{buildroot}"',
    'cp -a "%{kompou_tree}/." "%{buildroot}/"',
    "",
    // The folders with everything in them; the shared ones (icons, applications) belong to other packages.
    "%files",
    "%defattr(-,root,root,-)",
    "/usr/bin/kompou",
    "/usr/bin/kompou-gui",
    "/usr/lib/kompou",
    "/usr/share/applications/kompou-gui.desktop",
    "/usr/share/icons/hicolor/*/apps/kompou-gui.png",
    "/usr/share/kompou",
    "%doc /usr/share/doc/kompou",
    "%license /usr/share/licenses/kompou",
    "",
  ].join("\n"));
  rmSync(join(out, rpm), { force: true });
  // C.UTF-8: the examples have file names that are not ASCII. The .rpm goes straight to <out>, not to <out>/<arch>.
  run("rpmbuild", ["-bb", "--target", rpmArch, "--define", `_topdir ${top}`, "--define", `_rpmdir ${out}`,
    "--define", "_build_name_fmt %%{NAME}-%%{VERSION}-%%{RELEASE}.%%{ARCH}.rpm", "--define", `kompou_tree ${tree}`, spec],
    { stdio: ["ignore", "ignore", "inherit"], env: { ...process.env, LC_ALL: "C.UTF-8" } });
  if (!existsSync(join(out, rpm))) fail(`rpmbuild did not write ${join(out, rpm)}`);
  const requires = run("rpm", ["-qp", "--requires", join(out, rpm)]).split("\n").filter((r) => r && !r.startsWith("rpmlib("));
  for (const d of [top, tree]) rmSync(d, { recursive: true, force: true });
  console.log(`package: ${rpm}: Requires: ${[...new Set(requires)].join(", ") || "(none)"}`);
  return rpm;
}

// ---- SHA256SUMS-<os>.txt: every package of this version and OS in <out>, as the release publishes it (its name and its
// lines: "<sha256>  <file>", LF). The .deb and the .rpm have no OS in their names: they are Linux's.
// Signing changes the .rpm: whoever signs it writes these lines again.
const sumsName = `SHA256SUMS-${m.os}.txt`;
const isPackage = (f) => (f.startsWith(`kompou-${m.version}-${m.os}-`) && /\.(dmg|tar\.gz)$/.test(f)) ||
  (m.os === "linux" && f.startsWith(`kompou_${m.version}`) && f.endsWith(".deb")) ||
  (m.os === "linux" && [m.version, `${m.version}~incomplete`].some((v) => f.startsWith(`kompou-${v}-1.`)) && f.endsWith(".rpm"));
const sums = readdirSync(out)
  .filter((f) => isPackage(f) && statSync(join(out, f)).isFile())
  .sort()
  .map((f) => `${createHash("sha256").update(readFileSync(join(out, f))).digest("hex")}  ${f}`);
writeFileSync(join(out, sumsName), sums.join("\n") + "\n");
for (const f of files) console.log(`package: ${join(out, f)}`);
console.log(`package: ${join(out, sumsName)}`);
