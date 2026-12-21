// The Windows steps of the local release workflow (scripts/workflow-windows.bat):
//   build    scripts\build-release.bat --no-package: type checks, the CA hosts, kompou and kompou-gui for x64, x86 and
//            ARM64 (as far as this PC can), the tests
//   sign     copies kompou.exe and kompou-gui.exe of each architecture to .out\workflow\signed\<arch>\ and signs them
//            with signtool (a .pfx file, a certificate in the certificate store, or signtool arguments of your own)
//   package  tools\package-release.ps1 -SignedDir: the zips in .out\release\, with the signed copies
//   verify   the signatures of kompou.exe and kompou-gui.exe inside each zip, and SHA256SUMS-windows.txt
// The CA hosts are not signed here: Kompou writes the custom action scripts into its host when it builds a package,
// which invalidates any signature, and signs it then when the package is signed (docs/signing.md). esbuild.exe is
// esbuild's own program and is packaged as npm installed it.
import { createHash } from "node:crypto";
import { copyFileSync, mkdirSync, readFileSync, readdirSync, rmSync, statSync, writeFileSync } from "node:fs";
import { join, relative } from "node:path";
import { exists, fail, shown, which } from "./lib.mjs";

export const steps = ["build", "sign", "package", "verify"];
// The steps that need the settings file when signing.
export const signedSteps = ["sign", "package", "verify"];
export const describe = `  build    scripts\\build-release.bat --no-package (type checks, CA hosts, kompou and kompou-gui, tests)
  sign     signtool on copies of kompou.exe and kompou-gui.exe in .out\\workflow\\signed\\<arch>\\
  package  tools\\package-release.ps1 with the signed copies: .out\\release\\kompou-<version>-win-<arch>.zip
  verify   the signatures inside each zip, and SHA256SUMS-windows.txt`;

const PROGRAMS = ["kompou.exe", "kompou-gui.exe"];
const DEFAULT_TIMESTAMP = ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"];
const CODE_SIGNING = "1.3.6.1.5.5.7.3.3";

const archsFile = (ctx) => join(ctx.work, "windows-archs.txt");
const signedDir = (ctx) => join(ctx.work, "signed");
const releaseDir = (ctx) => ctx.opts.out ?? join(ctx.repo, ".out", "release");
const powershell = () => (which("pwsh") ? "pwsh" : "powershell");

// Runs a PowerShell script (passed encoded: no quoting of its text) with the values in env. Its output is parsed by
// the caller; lines "key=value" become an object.
async function ps(ctx, script, env, options = {}) {
  const encoded = Buffer.from(`$ErrorActionPreference = 'Stop'\n${script}`, "utf16le").toString("base64");
  const r = await ctx.run(powershell(), ["-NoProfile", "-NonInteractive", "-ExecutionPolicy", "Bypass", "-EncodedCommand", encoded],
    { env, quiet: true, allowFail: true, ...options });
  const values = {};
  for (const line of r.out.split(/\r?\n/)) {
    const i = line.indexOf("=");
    if (i > 0) values[line.slice(0, i).trim()] = line.slice(i + 1).trim();
  }
  return { ...r, values };
}

// signtool.exe: the settings', else the newest of the Windows SDK for this CPU.
function findSigntool(ctx) {
  if (ctx.settings.signtool) return ctx.settings.signtool;
  const kits = join(process.env["ProgramFiles(x86)"] ?? "C:\\Program Files (x86)", "Windows Kits", "10", "bin");
  if (!exists(kits)) return null;
  const cpu = process.arch === "arm64" ? "arm64" : "x64";
  const key = (v) => v.split(".").map((n) => n.padStart(6, "0")).join(".");
  const versions = readdirSync(kits).filter((v) => /^\d+\.\d+\.\d+\.\d+$/.test(v)).sort((a, b) => key(b).localeCompare(key(a)));
  for (const v of versions) {
    const p = join(kits, v, cpu, "signtool.exe");
    if (exists(p)) return p;
  }
  return null;
}

// The certificate arguments of signtool.
function certificateArgs(s) {
  if (s.pfx) return ["/f", s.pfx, ...(s.pfxPassword != null ? ["/p", s.pfxPassword] : [])];
  if (s.certThumbprint) return ["/sha1", s.certThumbprint, "/s", s.certStore ?? "My", ...(s.machineStore ? ["/sm"] : [])];
  return [];
}

function readArchs(ctx) {
  if (!exists(archsFile(ctx))) fail("the architectures of the last build are not known: run the build step first");
  return readFileSync(archsFile(ctx), "utf8").trim().split(",");
}

export async function doctor(ctx, problems) {
  const { log, settings: s, steps, opts } = ctx;
  for (const tool of ["cmake", "npm", "node"]) {
    if (steps.includes("build") && !which(tool)) problems.push(`${tool} is not on PATH`);
  }
  if (!steps.includes("build") && steps.some((x) => x !== "verify")) {
    if (exists(archsFile(ctx))) log.line(`architectures of the last build: ${readFileSync(archsFile(ctx), "utf8").trim()}`);
    else problems.push("no build of this workflow yet (.out\\workflow\\windows-archs.txt): run the build step");
  }
  if (!opts.sign) {
    log.line("signing: off (--no-sign)");
    return;
  }
  if (!steps.some((x) => x === "sign" || x === "package" || x === "verify") && !opts.doctor) return;

  const signtool = findSigntool(ctx);
  if (!signtool || !exists(signtool)) problems.push("signtool.exe (Windows SDK), or windows.signtool in the settings");
  else log.line(`signtool: ${signtool}`);

  if (!s.pfx && !s.certThumbprint && !s.signtoolArgs) {
    problems.push("a certificate: windows.pfx (with windows.pfxPassword or pfxPasswordEnv), windows.certThumbprint, or windows.signtoolArgs");
    return;
  }
  if (s.pfx && s.certThumbprint) problems.push("windows.pfx and windows.certThumbprint: give one of them");

  let cert = null;
  if (s.pfx) {
    if (!exists(s.pfx)) {
      problems.push(`the .pfx file ${s.pfx}`);
      return;
    }
    // The password opens the file, the file has a key, and its certificate is for code signing.
    const r = await ps(ctx, `
$all = New-Object System.Security.Cryptography.X509Certificates.X509Certificate2Collection
try { $all.Import($env:WF_PFX, $env:WF_PFX_PASSWORD, [System.Security.Cryptography.X509Certificates.X509KeyStorageFlags]::EphemeralKeySet) }
catch { "error=$($_.Exception.InnerException.Message)$($_.Exception.Message)"; exit 2 }
$c = @($all | Where-Object { $_.HasPrivateKey })[0]
if (-not $c) { "error=no certificate with a private key in the file"; exit 2 }
"subject=$($c.Subject)"; "issuer=$($c.Issuer)"; "thumbprint=$($c.Thumbprint)"
"notAfter=$($c.NotAfter.ToString('yyyy-MM-dd'))"; "expired=$($c.NotAfter -lt (Get-Date))"
"eku=$(@($c.Extensions | Where-Object { $_ -is [System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension] } | ForEach-Object { $_.EnhancedKeyUsages } | ForEach-Object { $_.Value }) -join ',')"
`, { WF_PFX: s.pfx, WF_PFX_PASSWORD: s.pfxPassword ?? "" });
    if (r.code !== 0) problems.push(`the .pfx file ${s.pfx} cannot be opened: ${r.values.error ?? r.out.trim()} (is windows.pfxPassword right?)`);
    else cert = r.values;
  } else if (s.certThumbprint) {
    const r = await ps(ctx, `
$c = Get-Item ("Cert:\\" + $env:WF_LOCATION + "\\" + $env:WF_STORE + "\\" + $env:WF_THUMB) -ErrorAction SilentlyContinue
if (-not $c) { "error=not found"; exit 2 }
"subject=$($c.Subject)"; "issuer=$($c.Issuer)"; "thumbprint=$($c.Thumbprint)"; "key=$($c.HasPrivateKey)"
"notAfter=$($c.NotAfter.ToString('yyyy-MM-dd'))"; "expired=$($c.NotAfter -lt (Get-Date))"
"eku=$(@($c.EnhancedKeyUsageList | ForEach-Object { $_.ObjectId }) -join ',')"
`, { WF_LOCATION: s.machineStore ? "LocalMachine" : "CurrentUser", WF_STORE: s.certStore ?? "My", WF_THUMB: s.certThumbprint.replace(/\s/g, "") });
    if (r.code !== 0) problems.push(`the certificate ${s.certThumbprint} in ${s.machineStore ? "LocalMachine" : "CurrentUser"}\\${s.certStore ?? "My"}`);
    else if (r.values.key !== "True") problems.push(`the certificate ${s.certThumbprint} has no private key on this PC`);
    else cert = r.values;
  } else {
    log.line(`certificate: chosen by windows.signtoolArgs (${s.signtoolArgs.join(" ")})`);
  }
  if (cert) {
    log.line(`certificate: ${cert.subject}`);
    log.line(`  issuer ${cert.issuer}, valid until ${cert.notAfter}, thumbprint ${cert.thumbprint}`);
    if (cert.expired === "True") problems.push(`the certificate expired on ${cert.notAfter}`);
    if (cert.eku && !cert.eku.split(",").includes(CODE_SIGNING)) problems.push(`the certificate is not for code signing (EKU ${cert.eku})`);
  }
  log.line(`timestamp: ${(s.timestampUrls ?? DEFAULT_TIMESTAMP).join(", ")}`);
  if (s.requireTrusted === false) log.warn("windows.requireTrusted is false: verify accepts a certificate this PC does not trust (test certificates only)");
}

export async function build(ctx) {
  const tests = { full: [], minimum: ["--minimum-tests"], none: ["--skip-tests"] }[ctx.opts.tests];
  const flags = ["--no-package", ...tests, ...(ctx.opts.installTests ? ["--install-tests"] : [])];
  // cmd.exe runs the batch file; /s with the quotes keeps the command line as it is.
  const r = await ctx.run("cmd.exe", ["/d", "/s", "/c", `"scripts\\build-release.bat ${flags.join(" ")}"`], { verbatim: true });
  const m = /build-release: built ([a-z0-9,]+)/.exec(r.out);
  if (!m) fail("build-release.bat did not say what it built");
  writeFileSync(archsFile(ctx), `${m[1]}\n`);
  ctx.log.line(`built: ${m[1]}`);
}

export async function sign(ctx) {
  const { settings: s, log } = ctx;
  const signtool = findSigntool(ctx);
  const files = [];
  rmSync(signedDir(ctx), { recursive: true, force: true });
  for (const a of readArchs(ctx)) {
    const dir = join(signedDir(ctx), a);
    mkdirSync(dir, { recursive: true });
    for (const p of PROGRAMS) {
      const from = join(ctx.repo, "build", a, "src", "Release", p);
      if (!exists(from)) fail(`${relative(ctx.repo, from)} not found: run the build step`);
      copyFileSync(from, join(dir, p));
      files.push(join(dir, p));
    }
  }
  const common = ["sign", "/fd", "sha256", "/td", "sha256", "/d", s.description ?? "Kompou", ...(s.url ? ["/du", s.url] : []),
    ...certificateArgs(s), ...(s.signtoolArgs ?? [])];
  // The time-stamp servers in turn, until one answers.
  const urls = s.timestampUrls ?? DEFAULT_TIMESTAMP;
  for (let i = 0; i < urls.length; i++) {
    log.line(`signing ${files.length} files (time stamp: ${urls[i]})`);
    const r = await ctx.run(signtool, [...common, "/tr", urls[i], ...files.map((f) => relative(ctx.repo, f))], { allowFail: true });
    if (r.code === 0) return;
    if (i + 1 < urls.length) log.warn(`signtool failed with ${urls[i]}; trying ${urls[i + 1]}`);
  }
  fail("signtool failed (the output above says why)");
}

export async function packageStep(ctx) {
  const archs = readArchs(ctx);
  const args = ["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "tools\\package-release.ps1",
    "-Version", ctx.version, "-Arch", archs.join(","), "-Out", releaseDir(ctx)];
  if (ctx.opts.sign) {
    // The signed copies must be of this build: a build after the sign step needs the sign step again.
    for (const a of archs) {
      for (const p of PROGRAMS) {
        const signed = join(signedDir(ctx), a, p);
        const built = join(ctx.repo, "build", a, "src", "Release", p);
        if (!exists(signed)) fail(`${relative(ctx.repo, signed)} not found: run the sign step`);
        if (statSync(built).mtimeMs > statSync(signed).mtimeMs) fail(`${relative(ctx.repo, built)} is newer than its signed copy: run the sign step again`);
      }
    }
    args.push("-SignedDir", relative(ctx.repo, signedDir(ctx)));
  }
  // package-release.ps1 empties the folders of the last zips first, which fails while a program runs from them.
  const running = await ps(ctx, `
$dir = [System.IO.Path]::GetFullPath($env:WF_OUT).TrimEnd('\\') + '\\'
Get-Process kompou, kompou-gui -ErrorAction SilentlyContinue | Where-Object { $_.Path -and $_.Path.StartsWith($dir, [StringComparison]::OrdinalIgnoreCase) } |
  ForEach-Object { "running=$($_.Path) (process $($_.Id))" }
`, { WF_OUT: releaseDir(ctx) });
  if (running.values.running) fail(`${running.values.running} runs from the output folder: close it first`);
  await ctx.run(powershell(), args);
}
export { packageStep as package };

const sha256 = (file) => createHash("sha256").update(readFileSync(file)).digest("hex");

export async function verify(ctx) {
  const { log, settings: s } = ctx;
  const out = releaseDir(ctx);
  const archs = readArchs(ctx);
  checkSums(ctx, out);
  if (!ctx.opts.sign) {
    log.line("signatures: not checked (--no-sign)");
    return;
  }
  const dir = join(ctx.work, "verify");
  rmSync(dir, { recursive: true, force: true });
  let failed = 0;
  for (const a of archs) {
    const zip = join(out, `kompou-${ctx.version}-win-${a}.zip`);
    if (!exists(zip)) fail(`${relative(ctx.repo, zip)} not found: run the package step`);
    const into = join(dir, a);
    mkdirSync(into, { recursive: true });
    const r = await ps(ctx, `
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$zip = [System.IO.Compression.ZipFile]::OpenRead($env:WF_ZIP)
try {
  foreach ($n in 'kompou.exe', 'kompou-gui.exe') {
    $e = $zip.GetEntry($n)
    if (-not $e) { "$n=missing"; continue }
    $file = Join-Path $env:WF_DIR $n
    [System.IO.Compression.ZipFileExtensions]::ExtractToFile($e, $file, $true)
    $sig = Get-AuthenticodeSignature -LiteralPath $file
    "$n=$($sig.Status)|$($sig.SignerCertificate.Subject)|$($sig.TimeStamperCertificate.Subject)|$($sig.StatusMessage)"
  }
} finally { $zip.Dispose() }
`, { WF_ZIP: zip, WF_DIR: into });
    if (r.code !== 0) fail(`the signatures in ${relative(ctx.repo, zip)} could not be read:\n${r.out}`);
    for (const p of PROGRAMS) {
      const [status, signer, timestamper, message] = (r.values[p] ?? "missing").split("|");
      const name = `${a}/${p}`;
      if (status === "missing") {
        log.line(`  ${name}: not in the zip`);
        failed++;
        continue;
      }
      const trusted = status === "Valid";
      const accepted = trusted || (s.requireTrusted === false && status === "UnknownError");
      const same = sha256(join(into, p)) === sha256(join(signedDir(ctx), a, p));
      log.line(`  ${name}: ${status}${trusted ? "" : ` (${message})`}`);
      log.line(`    signer ${signer || "-"}; time stamp ${timestamper || "none"}`);
      if (!accepted) failed++;
      if (!timestamper) {
        log.line("    no time stamp: the signature would end with the certificate");
        failed++;
      }
      if (!same) {
        log.line(`    differs from ${relative(ctx.repo, join(signedDir(ctx), a, p))}`);
        failed++;
      }
    }
  }
  if (failed) fail(`${failed} problem(s) with the signatures`);
}

// SHA256SUMS-windows.txt lists the files, their hashes are right, and its lines end in LF (shasum -c on macOS takes a
// CR as part of the file name).
function checkSums(ctx, dir) {
  const sums = join(dir, "SHA256SUMS-windows.txt");
  if (!exists(sums)) fail(`${relative(ctx.repo, sums)} not found: run the package step`);
  const text = readFileSync(sums, "utf8");
  if (text.includes("\r") || !text.endsWith("\n")) fail("SHA256SUMS-windows.txt: the lines must end in LF: run the package step again");
  for (const line of text.split("\n").filter(Boolean)) {
    const [hash, name] = line.split(/\s+\*?/);
    if (!exists(join(dir, name)) || sha256(join(dir, name)) !== hash) fail(`SHA256SUMS-windows.txt: ${name} does not match`);
  }
  ctx.log.line("SHA256SUMS-windows.txt: ok");
}

export function report(ctx) {
  const out = releaseDir(ctx);
  if (!exists(out)) return;
  const files = readdirSync(out).filter((f) => f.startsWith(`kompou-${ctx.version}-win-`) && f.endsWith(".zip") || f === "SHA256SUMS-windows.txt");
  ctx.log.line(`\n${shown(ctx, out)}\\:`);
  for (const f of files.sort()) ctx.log.line(`  ${f}`);
}
