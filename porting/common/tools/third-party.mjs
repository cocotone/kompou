// Writes the license texts and the SBOM of a kompou build for macOS / Linux:
// <out>/licenses/ and <out>/sbom.spdx.json (SPDX 2.3, as the root's tools/make-sbom.mjs writes for
// Windows).
//
//   node porting/common/tools/third-party.mjs --manifest <build>/third-party/manifest.json --binary <kompou> --out <dir>
//        [--binary <another shipped program>...] [--esbuild <shipped esbuild>... --esbuild-package <npm name>...]
//
// --binary: the programs of kompou (kompou, kompou-gui), hashed in the SBOM; --esbuild: the esbuild shipped with them
// (porting/common/tools/package.mjs; the same binary may be shipped twice, next to kompou and inside kompou-gui.app), of
// the npm packages pinned by the root's package-lock.json (two for a universal macOS binary). A path under --out is
// named relative to it in the SBOM.
//
// The manifest comes from porting/common/cmake/ThirdParty.cmake. What kompou contains:
// - kompou (the root's LICENSE), choc and the QuickJS inside it, miniz and the Unicode data of src/dmg in a build
//   with KOMPOU_MACOS_TARGETS (the root's third_party/licenses, the pins of cmake/Dependencies.cmake), the custom action hosts when they are embedded (cahost/LICENSE);
// - with kompou-gui among the --binary: the CodeMirror packages of its code editor and the TypeScript of its
//   completion (the root's tools/codemirror-packages.mjs, third_party/licenses/CodeMirror.txt and TypeScript.txt);
// - the rust backend: the crates that are linked, from `cargo metadata --filter-platform <target>` for each target
//   (normal dependencies only), with the license files each crate ships and the checksums of Cargo.lock; the msi crate
//   is the pinned rust-msi commit with porting/common/rust/patches/msi; the Rust standard library with the toolchain's
//   COPYRIGHT-library.html and its license texts;
// - the gnome backend: the shared libraries kompou loads from the prefix of porting/common/gnome/deps/build-deps.sh
//   (libmsi, libgcab, GLib, libgsf, libxml2, libffi, proxy-libintl) and PCRE2 inside GLib, from the prefix's
//   share/kompou-third-party/ (components.tsv and licenses/); the archives they are built from are in its sources/;
// - a statically linked C / C++ runtime (the musl build): musl with porting/common/licenses/musl-<version>.txt, and
//   GCC's libstdc++ and libgcc (GPL-3.0-or-later WITH GCC-exception-3.1: the exception puts no condition on kompou).
//
// It fails when a component has no license text, or when a license is not one of the permissive ones kompou ships
// under. The LGPL is accepted only for a shared library that kompou loads (the gnome backend: DYNAMIC_LINK
// in the SBOM), never for code linked into kompou; it also fails when the prefix has a shared library that no component
// accounts for.
import { createHash } from "node:crypto";
import { execFileSync, spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, readdirSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { basename, dirname, join, relative } from "node:path";
import { codemirrorLicenseFile, codemirrorPackages, typescriptLicenseFile, typescriptPackages } from "../../../tools/codemirror-packages.mjs";

function fail(message) {
  console.error(`third-party: ${message}`);
  process.exit(1);
}

// --binary, --esbuild and --esbuild-package may be given more than once.
const args = { binary: [], esbuild: [], "esbuild-package": [] };
const usage = "usage: --manifest <file> --binary <kompou> [--binary <file>...] --out <dir> " +
  "[--esbuild <file>... --esbuild-package <npm name>...]";
for (let i = 2; i < process.argv.length; i += 2) {
  const key = process.argv[i].replace(/^--/, "");
  const value = process.argv[i + 1];
  if (!["manifest", "binary", "out", "esbuild", "esbuild-package"].includes(key) || value === undefined) fail(usage);
  if (Array.isArray(args[key])) args[key].push(value);
  else args[key] = value;
}
for (const k of ["manifest", "out"]) if (!args[k]) fail(`--${k} is required`);
if (!args.binary.length) fail("--binary is required");
if (!args.esbuild.length !== !args["esbuild-package"].length) fail("--esbuild and --esbuild-package go together");
const m = JSON.parse(readFileSync(args.manifest, "utf8"));
for (const f of [...args.binary, ...args.esbuild]) if (!existsSync(f)) fail(`${f} not found`);

const run = (cmd, argv, cwd) => {
  try {
    return execFileSync(cmd, argv, { cwd, encoding: "utf8", stdio: ["ignore", "pipe", "pipe"], maxBuffer: 1 << 28 });
  } catch (e) {
    fail(`${cmd} ${argv.join(" ")} failed:\n${e.stderr || e.message}`);
  }
};
const sha = (algorithm, path) => createHash(algorithm).update(readFileSync(path)).digest("hex");
const sha512Hex = (integrity) => Buffer.from(String(integrity).replace(/^sha512-/, ""), "base64").toString("hex");

// ---- licenses: the permissive ones kompou ships under. An SPDX expression is accepted when it can be satisfied with
// these (A OR B needs one of them, A AND B both); `WITH` exceptions only as listed.
const permissive = new Set(["MIT", "Apache-2.0", "BSD-2-Clause", "BSD-3-Clause", "ISC", "Zlib", "0BSD", "Unlicense",
  "BSL-1.0", "Unicode-3.0", "CC0-1.0"]);
const exceptions = new Set(["Apache-2.0 WITH LLVM-exception", "BSD-3-Clause WITH PCRE2-exception"]);
// Only for a dynamically linked library (p.dynamic): kompou does not contain it and it can be replaced.
const lgpl = new Set(["LGPL-2.0-or-later", "LGPL-2.1-only", "LGPL-2.1-or-later"]);
function spdx(expression) {
  // Cargo's old "MIT/Apache-2.0" means OR.
  return expression.replace(/\s*\/\s*/g, " OR ").trim();
}
function satisfiable(expression, dynamic = false) {
  const tokens = expression.match(/\(|\)|[A-Za-z0-9.+-]+/g) || [];
  let i = 0;
  const primary = () => {
    if (tokens[i] === "(") {
      i++;
      const v = or();
      if (tokens[i++] !== ")") throw new Error("unbalanced parentheses");
      return v;
    }
    const id = tokens[i++];
    if (!id) throw new Error("unexpected end");
    if (tokens[i] === "WITH") {
      const exception = tokens[i + 1];
      i += 2;
      return exceptions.has(`${id} WITH ${exception}`);
    }
    return permissive.has(id) || (dynamic && lgpl.has(id));
  };
  const and = () => {
    let v = primary();
    while (tokens[i] === "AND") {
      i++;
      v = primary() && v;
    }
    return v;
  };
  const or = () => {
    let v = and();
    while (tokens[i] === "OR") {
      i++;
      v = and() || v;
    }
    return v;
  };
  const v = or();
  if (i !== tokens.length) throw new Error(`unexpected '${tokens[i]}'`);
  return v;
}

// ---- components
const packages = []; // { id, name, version, license, download, checksums, purl, comment, parent, dynamic, files: [[src, dest]], noText }
const add = (p) => {
  p.id = `SPDXRef-Package-${p.key.replace(/[^A-Za-z0-9.-]/g, "-")}`;
  packages.push(p);
  return p;
};

add({
  key: "kompou", name: "kompou", version: m.version, license: "MIT", purpose: "APPLICATION",
  comment: `kompou for ${m.os} with the ${m.backend} backend (porting/${m.os}/${m.backend}).`,
  files: [[join(m.root, "LICENSE"), "kompou.txt"]],
});

// The custom action hosts, built on Windows and embedded (-DKOMPOU_CAHOST_<ARCH>, porting/common/winapi).
if (m.cahost && m.cahost.length) {
  add({
    key: "kompou-cahost", name: "kompou custom action host", version: m.version, license: "0BSD", parent: "kompou",
    comment: `Built on Windows from the root's cahost/ and embedded in kompou (${m.cahost.map((c) => `${c.arch} ` +
      `SHA-256 ${c.sha256}`).join(", ")}); kompou copies it into every package with custom actions or native actions.`,
    files: [[join(m.root, "cahost", "LICENSE"), "kompou-cahost.txt"]],
  });
}

// esbuild, shipped next to kompou (not linked): the npm packages of the root's package-lock.json.
if (args["esbuild-package"].length) {
  const lock = JSON.parse(readFileSync(join(m.root, "package-lock.json"), "utf8"));
  const text = join(m.root, "node_modules", "esbuild", "LICENSE.md");
  const universal = args["esbuild-package"].length > 1;
  for (const name of args["esbuild-package"]) {
    const e = lock.packages?.[`node_modules/${name}`] || fail(`${name} is not in the root's package-lock.json`);
    add({
      key: `esbuild-${name.split("/").pop()}`, name, version: e.version, license: "MIT", purpose: "APPLICATION",
      parent: "kompou", relationship: "DEPENDS_ON", esbuild: true,
      download: e.resolved, checksums: [{ algorithm: "SHA512", checksumValue: sha512Hex(e.integrity) }],
      purl: `pkg:npm/${name.replace("@", "%40")}@${e.version}`,
      comment: "esbuild ships next to kompou (and inside kompou-gui.app); kompou runs it to bundle definitions and custom " +
        "action scripts." + (universal ? " Joined with the other architecture's into one universal binary (lipo)." : ""),
      files: [[text, "esbuild.txt"]],
    });
  }
}

// kompou-gui's code editor: the npm packages bundled in the root's src/gui/web/codemirror.js, and
// TypeScript for its completion in typescript.js.
if (args.binary.some((f) => basename(f) === "kompou-gui")) {
  let editor;
  try {
    editor = [
      ...codemirrorPackages(m.root).map((p) => ({
        ...p, files: [[codemirrorLicenseFile(m.root), "CodeMirror.txt"]],
        comment: "Part of the code editor (CodeMirror 6) bundled into kompou-gui (the root's src/gui/web/codemirror.js).",
      })),
      ...typescriptPackages(m.root).map((p) => ({
        ...p, files: [[typescriptLicenseFile(m.root), "TypeScript.txt"]],
        comment: "The code completion of the code editor, bundled into kompou-gui (the root's src/gui/web/typescript.js).",
      })),
    ];
  } catch (e) {
    fail(e.message);
  }
  for (const p of editor) {
    add({
      key: `npm-${p.name.replace(/^@/, "")}`, name: p.name, version: p.version, license: p.license, parent: "kompou",
      download: p.resolved, checksums: [{ algorithm: "SHA512", checksumValue: p.sha512 }], purl: p.purl,
      comment: p.comment,
      files: p.files,
    });
  }
}

const quickjsHeader = join(m.choc.dir, "choc", "javascript", "choc_javascript_QuickJS.h");
if (!existsSync(quickjsHeader)) fail(`${quickjsHeader} not found`);
const quickjsVersion = (readFileSync(quickjsHeader, "utf8").match(/#define CONFIG_VERSION "([^"]+)"/) || [])[1] || "NOASSERTION";
const choc = add({
  key: "choc", name: "choc", version: m.choc.commit, license: "ISC", parent: "kompou",
  download: `https://github.com/Tracktion/choc/archive/${m.choc.commit}.tar.gz`,
  checksums: [{ algorithm: "SHA256", checksumValue: m.choc.sha256 }],
  purl: `pkg:github/Tracktion/choc@${m.choc.commit}`,
  files: [[join(m.root, "third_party", "licenses", "choc.txt"), "choc.txt"]],
});
add({
  key: "quickjs", name: "QuickJS", version: quickjsVersion, license: "MIT", parent: choc.key,
  comment: `The copy of QuickJS inside choc ${m.choc.commit} (choc/javascript/choc_javascript_QuickJS.h).`,
  files: [[join(m.root, "third_party", "licenses", "QuickJS.txt"), "QuickJS.txt"]],
});
// miniz: only in a build with the macOS or the Linux targets (KOMPOU_MACOS_TARGETS, KOMPOU_LINUX_TARGETS, ThirdParty.cmake).
if (m.miniz) add({
  key: "miniz", name: "miniz", version: m.miniz.version, license: "MIT", parent: "kompou",
  download: `https://github.com/richgel999/miniz/releases/download/${m.miniz.version}/miniz-${m.miniz.version}.zip`,
  checksums: [{ algorithm: "SHA256", checksumValue: m.miniz.sha256 }],
  purl: `pkg:github/richgel999/miniz@${m.miniz.version}`,
  comment: "Deflate and CRC-32 for the macOS and Linux package formats (.pkg, .dmg, .deb).",
  files: [[join(m.root, "third_party", "licenses", "miniz.txt"), "miniz.txt"]],
});
// XZ Embedded and the decoder of zstd: only in a build with the Linux targets.
if (m.xzEmbedded) add({
  key: "xz-embedded", name: "XZ Embedded", version: m.xzEmbedded.commit, license: "0BSD", parent: "kompou",
  download: `https://github.com/tukaani-project/xz-embedded/archive/${m.xzEmbedded.commit}.tar.gz`,
  checksums: [{ algorithm: "SHA256", checksumValue: m.xzEmbedded.sha256 }],
  purl: `pkg:github/tukaani-project/xz-embedded@${m.xzEmbedded.commit}`,
  comment: "Decompresses the parts of .deb and .rpm files for kompou import and kompou diff.",
  files: [[join(m.root, "third_party", "licenses", "xz-embedded.txt"), "xz-embedded.txt"]],
});
if (m.zstd) add({
  key: "zstd", name: "Zstandard", version: m.zstd.version, license: "BSD-3-Clause", parent: "kompou",
  download: `https://github.com/facebook/zstd/releases/download/v${m.zstd.version}/zstd-${m.zstd.version}.tar.gz`,
  checksums: [{ algorithm: "SHA256", checksumValue: m.zstd.sha256 }],
  purl: `pkg:github/facebook/zstd@v${m.zstd.version}`,
  comment: "Its decoder only (lib/common, lib/decompress): decompresses the parts of .deb and .rpm files for kompou import and kompou diff.",
  files: [[join(m.root, "third_party", "licenses", "zstd.txt"), "zstd.txt"]],
});
// Unicode data: only with the macOS targets.
if (m.unicode) add({
  key: "unicode-ucd", name: "Unicode Character Database", version: m.unicode.version, license: "Unicode-3.0",
  parent: "kompou", download: "https://www.unicode.org/Public/3.2-Update/",
  comment: "The canonical decompositions of the Unicode Character Database 3.2.0 in src/dmg/HfsUnicodeTable.inc (tools/gen-hfs-unicode.py), for the names on the HFS+ volume of a .dmg.",
  files: [[join(m.root, "third_party", "licenses", "Unicode.txt"), "Unicode.txt"]],
});
if (m.unicode) add({
  key: "unicode-ucd-names", name: "Unicode Character Database", version: m.unicode.namesVersion, license: "Unicode-3.0",
  parent: "kompou", download: `https://www.unicode.org/Public/${m.unicode.namesVersion}/`,
  comment: `The canonical decompositions, case foldings and combining classes of the Unicode Character Database ${m.unicode.namesVersion} in src/pkg/NameTable.inc (tools/gen-mac-names.py), for the names that a Mac takes as equal.`,
  files: [[join(m.root, "third_party", "licenses", "Unicode.txt"), "Unicode.txt"]],
});

const licenseFile = /^(licen[cs]e|copying|copyright|notice|unlicense)/i;
const licenseFilesIn = (dir, dest) =>
  readdirSync(dir).filter((f) => licenseFile.test(f)).sort().map((f) => [join(dir, f), `${dest}/${f}`]);
const filesUnder = (dir, dest) =>
  readdirSync(dir, { withFileTypes: true }).sort((a, b) => a.name.localeCompare(b.name)).flatMap((e) =>
    e.isDirectory() ? filesUnder(join(dir, e.name), `${dest}/${e.name}`) : [[join(dir, e.name), `${dest}/${e.name}`]]);

if (m.rust) {
  const r = m.rust;
  // The Rust standard library, linked into the static library.
  const rustcVersion = run(r.rustc, ["--version"], r.dir).trim();
  const stdVersion = (rustcVersion.match(/^rustc (\S+)/) || [])[1] || fail(`unexpected rustc --version: ${rustcVersion}`);
  const sysroot = run(r.rustc, ["--print", "sysroot"], r.dir).trim();
  const doc = join(sysroot, "share", "doc", "rust");
  const stdFiles = [[join(doc, "COPYRIGHT-library.html"), "rust-std/COPYRIGHT-library.html"]];
  if (!existsSync(stdFiles[0][0])) fail(`${stdFiles[0][0]} not found (the toolchain's license texts)`);
  for (const f of readdirSync(join(doc, "licenses")).sort()) stdFiles.push([join(doc, "licenses", f), `rust-std/licenses/${f}`]);
  add({
    key: "rust-std", name: "Rust standard library", version: stdVersion, license: "MIT OR Apache-2.0", parent: "kompou",
    download: "https://github.com/rust-lang/rust", purl: `pkg:generic/rust-std@${stdVersion}`,
    comment: `std, core, alloc and their dependencies from ${rustcVersion}, linked into kompou-native for ` +
      `${r.targets.join(", ")}. COPYRIGHT-library.html lists the licenses of each part.`,
    files: stdFiles,
  });

  // Checksums of the crates.io packages (Cargo.lock).
  const lock = readFileSync(join(dirname(r.manifest), "Cargo.lock"), "utf8");
  const checksums = new Map();
  for (const block of lock.split("[[package]]")) {
    const get = (k) => (block.match(new RegExp(`^${k} = "([^"]+)"`, "m")) || [])[1];
    if (get("name") && get("checksum")) checksums.set(`${get("name")}@${get("version")}`, get("checksum"));
  }

  // The crates that are linked: the normal dependencies of kompou-native, for each target.
  const crates = new Map();
  for (const target of r.targets) {
    const meta = JSON.parse(run(r.cargo, ["metadata", "--format-version", "1", "--locked", "--manifest-path", r.manifest,
      "--config", r.config, "--filter-platform", target], r.dir));
    const byId = new Map(meta.packages.map((p) => [p.id, p]));
    const nodes = new Map(meta.resolve.nodes.map((n) => [n.id, n]));
    const stack = [meta.resolve.root];
    const seen = new Set();
    while (stack.length) {
      const id = stack.pop();
      if (seen.has(id)) continue;
      seen.add(id);
      for (const d of nodes.get(id).deps) if (d.dep_kinds.some((k) => k.kind === null)) stack.push(d.pkg);
    }
    seen.delete(meta.resolve.root);
    for (const id of seen) {
      const p = byId.get(id);
      const key = `${p.name}@${p.version}`;
      if (!crates.has(key)) crates.set(key, { p, targets: [] });
      crates.get(key).targets.push(target);
    }
  }
  const patches = readdirSync(join(r.dir, "patches", "msi")).filter((f) => f.endsWith(".patch")).sort();
  for (const [key, { p, targets }] of [...crates].sort(([a], [b]) => a.localeCompare(b))) {
    if (!p.license) fail(`the crate ${key} declares no license`);
    const dest = `crates/${p.name}-${p.version}`;
    const pkg = {
      key: `crate-${p.name}-${p.version}`, name: p.name, version: p.version, license: spdx(p.license), parent: "kompou",
      files: licenseFilesIn(dirname(p.manifest_path), dest),
      comment: targets.length === r.targets.length ? undefined : `Linked for ${targets.join(", ")} only.`,
    };
    if (p.source && p.source.startsWith("registry+")) {
      pkg.download = `https://crates.io/api/v1/crates/${p.name}/${p.version}/download`;
      const c = checksums.get(key) || fail(`no checksum for ${key} in Cargo.lock`);
      pkg.checksums = [{ algorithm: "SHA256", checksumValue: c }];
      pkg.purl = `pkg:cargo/${p.name}@${p.version}`;
    } else if (p.name === "msi" && p.source == null) {
      pkg.download = `https://github.com/mdsteele/rust-msi/archive/${r.msi.commit}.tar.gz`;
      pkg.checksums = [{ algorithm: "SHA256", checksumValue: r.msi.sha256 }];
      pkg.purl = `pkg:github/mdsteele/rust-msi@${r.msi.commit}`;
      pkg.comment = `rust-msi ${r.msi.commit} (msi ${p.version}) with the patches of porting/common/rust/patches/msi: ` +
        `${patches.join(", ")}.`;
    } else {
      fail(`the crate ${key} comes from ${p.source}: only crates.io and the patched msi are expected`);
    }
    add(pkg);
  }
}

if (m.gnome) {
  const tp = join(m.gnome.prefix, "share", "kompou-third-party");
  const tsv = join(tp, "components.tsv");
  if (!existsSync(tsv)) fail(`${tsv} not found: build the prefix again with porting/common/gnome/deps/build-deps.sh`);
  const [header, ...rows] = readFileSync(tsv, "utf8").trim().split("\n").map((l) => l.split("\t"));
  if (header.join(",") !== "key,name,version,license,link,url,sha256,archive") fail(`${tsv}: unexpected header ${header.join(",")}`);
  const patches = readdirSync(join(tp, "sources", "patches")).filter((f) => f.endsWith(".patch")).sort();
  const keys = new Set(rows.map((r) => r[0]));
  for (const [key, name, version, license, link, url, sha256] of rows) {
    const dynamic = link === "dynamic";
    const inside = link.startsWith("static:") ? link.slice(7) : undefined;
    if (!dynamic && !keys.has(inside)) fail(`${tsv}: ${key} is linked '${link}'`);
    let comment = dynamic
      ? "A shared library kompou loads (dynamically linked); its source archive and the script that builds it are in the source offer."
      : `Linked statically into ${inside}.`;
    if (key === "msitools") comment += ` libmsi only, with the patches of porting/common/gnome/deps/patches: ${patches.join(", ")}.`;
    add({
      key: `gnome-${key}`, name, version, license, parent: dynamic ? "kompou" : `gnome-${inside}`, dynamic,
      relationship: dynamic ? "DYNAMIC_LINK" : "CONTAINS",
      download: url, checksums: [{ algorithm: "SHA256", checksumValue: sha256 }], purl: `pkg:generic/${key}@${version}`,
      comment, files: filesUnder(join(tp, "licenses", key), `gnome/${key}`),
    });
  }
  // Every shared library of the prefix belongs to a component (a new dependency must be added to build-deps.sh).
  const owners = [[/^lib(glib|gio|gobject|gmodule|gthread|girepository)-2\.0/, "glib"], [/^libffi\./, "libffi"],
    [/^libintl\./, "proxy-libintl"], [/^libxml2\./, "libxml2"], [/^libgsf-1\./, "libgsf"], [/^libgcab-1\.0/, "gcab"],
    [/^libmsi-1\.0/, "msitools"]];
  for (const f of readdirSync(join(m.gnome.prefix, "lib")).filter((f) => /\.(dylib|so)(\.|$)/.test(f)).sort()) {
    const owner = owners.find(([re]) => re.test(f));
    if (!owner || !keys.has(owner[1])) fail(`${m.gnome.prefix}/lib/${f}: not a component of ${tsv}`);
  }
}

// The C and C++ runtime, when linked statically.
if (m.runtime.static) {
  if (!/musl/.test(m.runtime.machine)) fail(`a static build for ${m.runtime.machine}: only musl is expected`);
  // musl's ldd prints its version on stderr and exits with 1.
  const ldd = spawnSync("ldd", ["--version"], { encoding: "utf8" });
  const lddOut = `${ldd.stdout || ""}${ldd.stderr || ""}`;
  const muslVersion = (lddOut.match(/Version (\d+\.\d+\.\d+)/) || [])[1] || fail(`could not read the musl version from ldd --version:\n${lddOut}`);
  const text = join(m.porting, "common", "licenses", `musl-${muslVersion}.txt`);
  if (!existsSync(text)) fail(`${text} not found: add musl's COPYRIGHT of v${muslVersion} (https://git.musl-libc.org/cgit/musl/plain/COPYRIGHT?h=v${muslVersion})`);
  add({
    key: "musl", name: "musl", version: muslVersion, license: "MIT", parent: "kompou",
    download: `https://musl.libc.org/releases/musl-${muslVersion}.tar.gz`, purl: `pkg:generic/musl@${muslVersion}`,
    comment: "The C library, linked statically.", files: [[text, "musl.txt"]],
  });
  if (m.runtime.compiler !== "GNU") fail(`a static build with ${m.runtime.compiler}: only GCC's runtime is expected`);
  add({
    key: "gcc-runtime", name: "GCC runtime libraries (libstdc++, libgcc)", version: m.runtime.compilerVersion,
    license: "GPL-3.0-or-later WITH GCC-exception-3.1", parent: "kompou", noText: true,
    download: "https://gcc.gnu.org/", purl: `pkg:generic/gcc@${m.runtime.compilerVersion}`,
    comment: "Linked statically. The GCC Runtime Library Exception 3.1 puts no license condition on kompou, which is " +
      "compiled by GCC (an Eligible Compilation Process); listed for completeness.",
  });
}

// ---- checks
for (const p of packages) {
  if (!p.noText && (!p.files || p.files.length === 0)) fail(`${p.name} ${p.version}: no license text`);
  for (const [src] of p.files || []) if (!existsSync(src)) fail(`${p.name}: ${src} not found`);
  if (p.noText) continue;
  let ok;
  try {
    ok = satisfiable(p.license, p.dynamic);
  } catch (e) {
    fail(`${p.name} ${p.version}: cannot read the license '${p.license}': ${e.message}`);
  }
  if (!ok) fail(`${p.name} ${p.version}: '${p.license}' is not a permissive license kompou ships under`);
}

// ---- licenses/
const licensesDir = join(args.out, "licenses");
rmSync(licensesDir, { recursive: true, force: true });
const index = ["Third-party code in kompou and its licenses (written by porting/common/tools/third-party.mjs).", ""];
for (const p of packages) {
  for (const [src, dest] of p.files || []) {
    mkdirSync(dirname(join(licensesDir, dest)), { recursive: true });
    copyFileSync(src, join(licensesDir, dest));
  }
  const where = p.noText ? "(no text needed: see the comment)" : [...new Set((p.files || []).map(([, d]) => d.includes("/") ? `${d.split("/").slice(0, /^(crates|gnome)\//.test(d) ? 2 : 1).join("/")}/` : d))].join(", ");
  index.push(`${p.name} ${p.version}`, `  License: ${p.license}`, `  Text: ${where}`);
  if (p.comment) index.push(`  ${p.comment}`);
  index.push("");
}
writeFileSync(join(licensesDir, "README.txt"), index.join("\n"));

// ---- sbom.spdx.json
const fileEntry = (path, license) => {
  const under = relative(args.out, path);
  const name = under && !under.startsWith("..") ? under : basename(path);
  return {
    fileName: `./${name}`,
    SPDXID: `SPDXRef-File-${name.replace(/[^A-Za-z0-9.-]/g, "-")}`,
    checksums: [
      { algorithm: "SHA1", checksumValue: sha("sha1", path) },
      { algorithm: "SHA256", checksumValue: sha("sha256", path) },
    ],
    licenseConcluded: license,
    copyrightText: "NOASSERTION",
  };
};
const files = args.binary.map((f) => fileEntry(f, "NOASSERTION"));
const esbuildFiles = args.esbuild.map((f) => fileEntry(f, "MIT"));
const spdxPackages = packages.map((p) => ({
  SPDXID: p.id,
  name: p.name,
  versionInfo: p.version,
  downloadLocation: p.download || "NOASSERTION",
  filesAnalyzed: false,
  licenseConcluded: p.license,
  licenseDeclared: p.license,
  copyrightText: "NOASSERTION",
  ...(p.purpose ? { primaryPackagePurpose: p.purpose } : { primaryPackagePurpose: "LIBRARY" }),
  ...(p.checksums ? { checksums: p.checksums } : {}),
  ...(p.purl ? { externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: p.purl }] } : {}),
  ...(p.comment ? { comment: p.comment } : {}),
}));
const idOf = new Map(packages.map((p) => [p.key, p.id]));
const relationships = [{ spdxElementId: "SPDXRef-DOCUMENT", relationshipType: "DESCRIBES", relatedSpdxElement: idOf.get("kompou") }];
for (const p of packages) if (p.parent) relationships.push({ spdxElementId: idOf.get(p.parent), relationshipType: p.relationship || "CONTAINS", relatedSpdxElement: p.id });
for (const f of files) relationships.push({ spdxElementId: idOf.get("kompou"), relationshipType: "CONTAINS", relatedSpdxElement: f.SPDXID });
for (const p of packages.filter((p) => p.esbuild)) {
  for (const f of esbuildFiles) relationships.push({ spdxElementId: p.id, relationshipType: "CONTAINS", relatedSpdxElement: f.SPDXID });
}

const platform = m.rust ? m.rust.targets.join("+") : m.runtime.machine;
const name = `kompou-${m.version}-${m.os}-${m.backend}-${platform}`;
const digest = createHash("sha256").update([name, ...[...files, ...esbuildFiles].map((f) => f.checksums[1].checksumValue)].join("|")).digest("hex");
const document = {
  spdxVersion: "SPDX-2.3",
  dataLicense: "CC0-1.0",
  SPDXID: "SPDXRef-DOCUMENT",
  name,
  documentNamespace: `https://spdx.org/spdxdocs/${name}-${digest.slice(0, 32)}`,
  creationInfo: { created: new Date().toISOString().replace(/\.\d+Z$/, "Z"), creators: ["Tool: Kompou porting/common/tools/third-party.mjs"] },
  packages: spdxPackages,
  files: [...files, ...esbuildFiles],
  relationships,
};
mkdirSync(args.out, { recursive: true });
writeFileSync(join(args.out, "sbom.spdx.json"), JSON.stringify(document, null, 2) + "\n");
console.log(`third-party: ${join(args.out, "sbom.spdx.json")} and ${licensesDir}/ (${packages.length} components)`);
