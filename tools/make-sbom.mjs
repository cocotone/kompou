// Writes the SBOM of a release zip (SPDX 2.3 JSON, sbom.spdx.json): kompou.exe and kompou-gui.exe,
// what they contain (the custom action host, choc, QuickJS, WebView2Loader, miniz and Unicode data in a build with the
// macOS targets, XZ Embedded and zstd in one with the Linux targets, and the CodeMirror packages and TypeScript of
// kompou-gui.exe's code editor: tools/codemirror-packages.mjs) and the esbuild.exe that
// ships next to them, with versions, licenses, download locations and checksums. The versions and
// hashes come from where the build pins them: cmake/Dependencies.cmake, package-lock.json and the
// QuickJS header of the choc commit. tools/package-release.ps1 runs it for every zip.
//
//   node tools/make-sbom.mjs --version 1.0.0 --arch x64 --stage <folder with kompou.exe>
//        --choc-dir <build>\<arch>\_deps\choc_src-src --macos-targets ON|OFF --linux-targets ON|OFF [-o sbom.spdx.json]
//
// --stage is hashed: kompou.exe (required), kompou-gui.exe and esbuild.exe when present.
// --macos-targets: ON when the build has KOMPOU_MACOS_TARGETS (CMakeLists.txt), which has the
// Unicode data of src/dmg/HfsUnicodeTable.inc and src/pkg/NameTable.inc. --linux-targets: the same for
// KOMPOU_LINUX_TARGETS. A build with either links miniz, one with the latter XZ Embedded and zstd.
import { readFileSync, writeFileSync, existsSync } from "node:fs";
import { createHash } from "node:crypto";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { codemirrorPackages, typescriptPackages } from "./codemirror-packages.mjs";

const root = join(dirname(fileURLToPath(import.meta.url)), "..");
const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^-+/, "")] = process.argv[i + 1];
function fail(message) {
  console.error(`make-sbom: ${message}`);
  process.exit(1);
}
const version = args.version || fail("--version is required");
const arch = args.arch || fail("--arch is required");
if (!["x64", "x86", "arm64"].includes(arch)) fail(`unknown architecture '${arch}'`);
const stage = args.stage || fail("--stage is required");
const out = args.o || args.out || join(stage, "sbom.spdx.json");
const isOn = (option) => {
  const value = String(args[option] || fail(`--${option} is required`)).toUpperCase();
  if (!["ON", "OFF"].includes(value)) fail(`--${option} is ON or OFF`);
  return value === "ON";
};
const withMacos = isOn("macos-targets");
const withLinux = isOn("linux-targets");

// ---- pinned versions
const deps = readFileSync(join(root, "cmake", "Dependencies.cmake"), "utf8");
const pin = (name) => (deps.match(new RegExp(`set\\(${name} ([0-9A-Za-z.]+)\\)`)) || [])[1] || fail(`${name} not found in cmake/Dependencies.cmake`);
const chocCommit = pin("KOMPOU_CHOC_COMMIT");
const chocSha256 = pin("KOMPOU_CHOC_SHA256");
const minizVersion = pin("KOMPOU_MINIZ_VERSION");
const minizSha256 = pin("KOMPOU_MINIZ_SHA256");
const xzCommit = pin("KOMPOU_XZ_EMBEDDED_COMMIT");
const xzSha256 = pin("KOMPOU_XZ_EMBEDDED_SHA256");
const zstdVersion = pin("KOMPOU_ZSTD_VERSION");
const zstdSha256 = pin("KOMPOU_ZSTD_SHA256");
const webview2Version = pin("KOMPOU_WEBVIEW2_VERSION");
const webview2Sha256 = (deps.match(/Microsoft\.Web\.WebView2[\s\S]*?URL_HASH SHA256=([0-9a-f]+)/) || [])[1] || fail("the WebView2 URL_HASH not found");

const lock = JSON.parse(readFileSync(join(root, "package-lock.json"), "utf8"));
const esbuildPackage = `@esbuild/win32-${arch === "x86" ? "ia32" : arch}`;
const esbuild = lock.packages?.[`node_modules/${esbuildPackage}`] || fail(`${esbuildPackage} not in package-lock.json`);
const sha512Hex = (integrity) => Buffer.from(String(integrity).replace(/^sha512-/, ""), "base64").toString("hex");

let quickjsVersion = "NOASSERTION";
const quickjsHeader = args["choc-dir"] && join(args["choc-dir"], "choc", "javascript", "choc_javascript_QuickJS.h");
if (quickjsHeader && existsSync(quickjsHeader)) {
  quickjsVersion = (readFileSync(quickjsHeader, "utf8").match(/#define CONFIG_VERSION "([^"]+)"/) || [])[1] || "NOASSERTION";
} else if (args["choc-dir"]) {
  fail(`${quickjsHeader} not found`);
}

// ---- shipped files
const sha256File = (path) => createHash("sha256").update(readFileSync(path)).digest("hex");
const sha1File = (path) => createHash("sha1").update(readFileSync(path)).digest("hex");
const shipped = ["kompou.exe", "kompou-gui.exe", "esbuild.exe"].filter((f) => existsSync(join(stage, f)));
if (!shipped.includes("kompou.exe")) fail(`kompou.exe not found in ${stage}`);

const files = shipped.map((name) => ({
  fileName: `./${name}`,
  SPDXID: `SPDXRef-File-${name.replace(/[^A-Za-z0-9]/g, "-")}`,
  checksums: [
    { algorithm: "SHA1", checksumValue: sha1File(join(stage, name)) },
    { algorithm: "SHA256", checksumValue: sha256File(join(stage, name)) },
  ],
  licenseConcluded: name === "esbuild.exe" ? "MIT" : "NOASSERTION",
  copyrightText: "NOASSERTION",
}));

const pkg = (id, name, versionInfo, license, extra = {}) => ({
  SPDXID: `SPDXRef-Package-${id}`,
  name,
  versionInfo,
  downloadLocation: "NOASSERTION",
  filesAnalyzed: false,
  licenseConcluded: license,
  licenseDeclared: license,
  copyrightText: "NOASSERTION",
  ...extra,
});

const packages = [
  pkg("kompou", "kompou", version, "MIT", {
    primaryPackagePurpose: "APPLICATION",
    comment: `kompou.exe and kompou-gui.exe for Windows ${arch}.`,
  }),
  pkg("kompou-cahost", "kompou custom action host", version, "0BSD", {
    primaryPackagePurpose: "LIBRARY",
    comment: "Embedded in kompou.exe for x64, x86 and ARM64; kompou copies it into every package with custom actions or native actions.",
  }),
  pkg("choc", "choc", chocCommit, "ISC", {
    primaryPackagePurpose: "LIBRARY",
    downloadLocation: `https://github.com/Tracktion/choc/archive/${chocCommit}.tar.gz`,
    checksums: [{ algorithm: "SHA256", checksumValue: chocSha256 }],
    externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: `pkg:github/Tracktion/choc@${chocCommit}` }],
  }),
  pkg("quickjs", "QuickJS", quickjsVersion, "MIT", {
    primaryPackagePurpose: "LIBRARY",
    comment: `The copy of QuickJS inside choc ${chocCommit} (choc/javascript/choc_javascript_QuickJS.h).`,
  }),
  ...(withMacos || withLinux
    ? [pkg("miniz", "miniz", minizVersion, "MIT", {
        primaryPackagePurpose: "LIBRARY",
        downloadLocation: `https://github.com/richgel999/miniz/releases/download/${minizVersion}/miniz-${minizVersion}.zip`,
        checksums: [{ algorithm: "SHA256", checksumValue: minizSha256 }],
        externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: `pkg:github/richgel999/miniz@${minizVersion}` }],
        comment: "Deflate and CRC-32 for the macOS and Linux package formats (.pkg, .dmg, .deb, .rpm).",
      })]
    : []),
  ...(withLinux
    ? [pkg("xz-embedded", "XZ Embedded", xzCommit, "0BSD", {
        primaryPackagePurpose: "LIBRARY",
        downloadLocation: `https://github.com/tukaani-project/xz-embedded/archive/${xzCommit}.tar.gz`,
        checksums: [{ algorithm: "SHA256", checksumValue: xzSha256 }],
        externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: `pkg:github/tukaani-project/xz-embedded@${xzCommit}` }],
        comment: "Decompresses the parts of .deb and .rpm files for kompou import and kompou diff.",
      }),
      pkg("zstd", "Zstandard", zstdVersion, "BSD-3-Clause", {
        primaryPackagePurpose: "LIBRARY",
        downloadLocation: `https://github.com/facebook/zstd/releases/download/v${zstdVersion}/zstd-${zstdVersion}.tar.gz`,
        checksums: [{ algorithm: "SHA256", checksumValue: zstdSha256 }],
        externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: `pkg:github/facebook/zstd@v${zstdVersion}` }],
        comment: "Its decoder only (lib/common, lib/decompress): decompresses the parts of .deb and .rpm files for kompou import and kompou diff.",
      })]
    : []),
  ...(withMacos
    ? [pkg("unicode-ucd", "Unicode Character Database", "3.2.0", "Unicode-3.0", {
        primaryPackagePurpose: "OTHER",
        downloadLocation: "https://www.unicode.org/Public/3.2-Update/",
        comment: "The canonical decompositions of the Unicode Character Database 3.2.0 in src/dmg/HfsUnicodeTable.inc (tools/gen-hfs-unicode.py), for the names on the HFS+ volume of a .dmg.",
      }),
      pkg("unicode-ucd-names", "Unicode Character Database", "13.0.0", "Unicode-3.0", {
        primaryPackagePurpose: "OTHER",
        downloadLocation: "https://www.unicode.org/Public/13.0.0/",
        comment: "The canonical decompositions, case foldings and combining classes of the Unicode Character Database 13.0.0 in src/pkg/NameTable.inc (tools/gen-mac-names.py), for the names that a Mac takes as equal.",
      })]
    : []),
  pkg("webview2loader", "WebView2Loader", webview2Version, "BSD-3-Clause", {
    primaryPackagePurpose: "LIBRARY",
    downloadLocation: `https://www.nuget.org/api/v2/package/Microsoft.Web.WebView2/${webview2Version}`,
    ...(arch === "x86" ? { checksums: [{ algorithm: "SHA256", checksumValue: webview2Sha256 }] } : {}),
    externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: `pkg:nuget/Microsoft.Web.WebView2@${webview2Version}` }],
    comment: arch === "x86" ? "WebView2Loader.dll from the NuGet package, embedded in kompou-gui.exe." : "WebView2Loader.dll as choc embeds it, inside kompou-gui.exe.",
  }),
];
// kompou-gui.exe's code editor: the npm packages bundled in src/gui/web/codemirror.js (tools/bundle-codemirror.mjs), and
// TypeScript for its completion in src/gui/web/typescript.js (tools/bundle-typescript.mjs).
let editor = [];
if (shipped.includes("kompou-gui.exe")) {
  try {
    const part = "bundled into kompou-gui.exe";
    editor = [
      ...codemirrorPackages(root).map((p) => ({ ...p, comment: `Part of the code editor (CodeMirror 6) ${part} (src/gui/web/codemirror.js).` })),
      ...typescriptPackages(root).map((p) => ({ ...p, comment: `The code completion of the code editor, ${part} (src/gui/web/typescript.js).` })),
    ];
  } catch (e) {
    fail(e.message);
  }
}
const editorId = (p) => `npm-${p.name.replace(/[^A-Za-z0-9]/g, "-").replace(/^-+/, "")}`;
for (const p of editor) {
  packages.push(
    pkg(editorId(p), p.name, p.version, p.license, {
      primaryPackagePurpose: "LIBRARY",
      downloadLocation: p.resolved,
      checksums: [{ algorithm: "SHA512", checksumValue: p.sha512 }],
      externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: p.purl }],
      comment: p.comment,
    })
  );
}
if (shipped.includes("esbuild.exe")) {
  packages.push(
    pkg("esbuild", esbuildPackage, esbuild.version, "MIT", {
      primaryPackagePurpose: "APPLICATION",
      downloadLocation: esbuild.resolved,
      checksums: [{ algorithm: "SHA512", checksumValue: sha512Hex(esbuild.integrity) }],
      externalRefs: [{ referenceCategory: "PACKAGE-MANAGER", referenceType: "purl", referenceLocator: `pkg:npm/${esbuildPackage.replace("@", "%40")}@${esbuild.version}` }],
      comment: "esbuild.exe ships next to kompou.exe; kompou runs it to bundle definitions and custom action scripts.",
    })
  );
}

const rel = (a, type, b) => ({ spdxElementId: a, relationshipType: type, relatedSpdxElement: b });
const relationships = [
  rel("SPDXRef-DOCUMENT", "DESCRIBES", "SPDXRef-Package-kompou"),
  rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-kompou-cahost"),
  rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-choc"),
  rel("SPDXRef-Package-choc", "CONTAINS", "SPDXRef-Package-quickjs"),
  rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-webview2loader"),
];
if (withMacos || withLinux) relationships.push(rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-miniz"));
if (withLinux) {
  relationships.push(rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-xz-embedded"));
  relationships.push(rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-zstd"));
}
if (withMacos) {
  relationships.push(rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-unicode-ucd"));
  relationships.push(rel("SPDXRef-Package-kompou", "CONTAINS", "SPDXRef-Package-unicode-ucd-names"));
}
for (const p of editor) relationships.push(rel("SPDXRef-Package-kompou", "CONTAINS", `SPDXRef-Package-${editorId(p)}`));
if (shipped.includes("esbuild.exe")) relationships.push(rel("SPDXRef-Package-kompou", "DEPENDS_ON", "SPDXRef-Package-esbuild"));
for (const f of files) {
  const owner = f.fileName === "./esbuild.exe" ? "SPDXRef-Package-esbuild" : "SPDXRef-Package-kompou";
  relationships.push(rel(owner, "CONTAINS", f.SPDXID));
}

// A namespace that is unique for these files: derived from the version, the architecture and the hashes.
const digest = createHash("sha256")
  .update([version, arch, ...files.map((f) => f.checksums[1].checksumValue)].join("|"))
  .digest("hex");
const document = {
  spdxVersion: "SPDX-2.3",
  dataLicense: "CC0-1.0",
  SPDXID: "SPDXRef-DOCUMENT",
  name: `kompou-${version}-win-${arch}`,
  documentNamespace: `https://spdx.org/spdxdocs/kompou-${version}-win-${arch}-${digest.slice(0, 32)}`,
  creationInfo: { created: new Date().toISOString().replace(/\.\d+Z$/, "Z"), creators: ["Tool: Kompou tools/make-sbom.mjs"] },
  packages,
  files,
  relationships,
};
writeFileSync(out, JSON.stringify(document, null, 2) + "\n");
console.log(`make-sbom: ${out} (${packages.length} packages, ${files.length} files)`);
