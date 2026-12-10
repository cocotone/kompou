// End-to-end test of code signing with real tools and a throwaway certificate (ctest sign.e2e).
//
//   node sign-e2e.mjs --kompou <kompou.exe> --bin <folder of sample-app.exe> --out <work folder>
//                     --jsign-jar <jsign.jar> --osslsigncode <osslsigncode> --openssl <openssl>
//                     [--java <java>] [--signtool <signtool.exe>]
//
// openssl makes a root CA and a code signing certificate (EKU codeSigning) in the work folder, as a
// PFX with a random password that only the environment of kompou carries. osslsigncode checks the
// signatures against that root (-CAfile), so the certificate store of the OS is never changed. No
// timestamps ("timestamp": "none"): the test needs no network.
//
// Scenarios: one `kompou build --signing` (embedded cabinets; the files are taken out of the package
// again with `kompou import` and checked one by one); the split flow stage -> sign payload -> build
// -> sign msi with external cabinets; a signing tool that signs nothing (KOMPOU0412, exit code not 0);
// the command signer running jsign; signtool with the PFX when it is given.
//
// Exits with 77 (ctest SKIP_RETURN_CODE) when a tool is missing.
import { spawnSync } from "node:child_process";
import { createHash, randomBytes } from "node:crypto";
import fs from "node:fs";
import path from "node:path";
import { fileURLToPath } from "node:url";

const here = path.dirname(fileURLToPath(import.meta.url));
const args = {};
for (let i = 2; i < process.argv.length; i += 2) args[process.argv[i].replace(/^--/, "")] = process.argv[i + 1];

function skip(why) {
  console.log(`SKIP: ${why}`);
  process.exit(77);
}
if (!args.out) skip("--out not given");
for (const k of ["kompou", "bin", "jsign-jar", "osslsigncode", "openssl"]) {
  if (!args[k] || args[k].endsWith("-NOTFOUND") || !fs.existsSync(args[k])) skip(`--${k} not found (${args[k] ?? "not given"})`);
}
for (const k of ["kompou", "bin", "jsign-jar", "osslsigncode", "openssl"]) args[k] = path.resolve(args[k]);
const java = args.java && !args.java.endsWith("-NOTFOUND") ? args.java : "java";
if (spawnSync(java, ["-version"], { encoding: "utf8" }).status !== 0) skip("java not found (jsign runs on Java)");
const signtool = args.signtool && !args.signtool.endsWith("-NOTFOUND") && fs.existsSync(args.signtool) ? args.signtool : null;

const work = path.resolve(args.out);
fs.rmSync(work, { recursive: true, force: true });
fs.mkdirSync(work, { recursive: true });

let failures = 0;
function check(ok, what) {
  console.log(`${ok ? "ok  " : "FAIL"} ${what}`);
  if (!ok) failures++;
}

function run(exe, argv, opts = {}) {
  const r = spawnSync(exe, argv, { encoding: "utf8", cwd: opts.cwd ?? here, env: { ...process.env, ...(opts.env ?? {}) } });
  const output = (r.stdout ?? "") + (r.stderr ?? "") + (r.error ? String(r.error) : "");
  return { status: r.status, output };
}
function must(exe, argv, opts) {
  const r = run(exe, argv, opts);
  if (r.status !== 0) {
    console.log(r.output);
    throw new Error(`${path.basename(exe)} ${argv.join(" ")} failed (${r.status})`);
  }
  return r;
}
const sha256 = (file) => createHash("sha256").update(fs.readFileSync(file)).digest("hex");

// ---- the throwaway certificate
const ca = path.join(work, "ca");
fs.mkdirSync(ca);
fs.writeFileSync(
  path.join(ca, "ca.cnf"),
  [
    "[req]",
    "distinguished_name = dn",
    "prompt = no",
    "[dn]",
    "CN = Kompou Test Root",
    "[root]",
    "basicConstraints = critical, CA:TRUE",
    "keyUsage = critical, keyCertSign, cRLSign",
    "subjectKeyIdentifier = hash",
    "[leaf]",
    "basicConstraints = critical, CA:FALSE",
    "keyUsage = critical, digitalSignature",
    "extendedKeyUsage = codeSigning",
    "subjectKeyIdentifier = hash",
    "authorityKeyIdentifier = keyid",
    "",
  ].join("\n")
);
const password = randomBytes(18).toString("base64url");
const openssl = (argv) => must(args.openssl, argv, { cwd: ca });
openssl(["req", "-x509", "-newkey", "rsa:2048", "-nodes", "-keyout", "root.key", "-out", "root.pem", "-days", "2",
  "-config", "ca.cnf", "-extensions", "root"]);
openssl(["req", "-newkey", "rsa:2048", "-nodes", "-keyout", "leaf.key", "-out", "leaf.csr", "-config", "ca.cnf",
  "-subj", "/CN=Kompou Test Signer"]);
openssl(["x509", "-req", "-in", "leaf.csr", "-CA", "root.pem", "-CAkey", "root.key", "-CAcreateserial", "-out", "leaf.pem",
  "-days", "2", "-extfile", "ca.cnf", "-extensions", "leaf"]);
openssl(["pkcs12", "-export", "-out", "test.pfx", "-inkey", "leaf.key", "-in", "leaf.pem", "-certfile", "root.pem",
  "-passout", `pass:${password}`]);
const pfx = path.join(ca, "test.pfx");
const root = path.join(ca, "root.pem");
const secretEnv = { KOMPOU_E2E_PFX_PASSWORD: password };

function verified(file) {
  const r = run(args.osslsigncode, ["verify", "-CAfile", root, "-in", file]);
  return r.status === 0 && /Succeeded/.test(r.output);
}
const hasVbsSignature = (file) => fs.readFileSync(file, "latin1").includes("'' SIG '' Begin signature block");

// ---- inputs
const bin = path.resolve(args.bin);
const presigned = path.join(work, "presigned", "vendor-tool.exe");
fs.mkdirSync(path.dirname(presigned));
fs.copyFileSync(path.join(bin, "sample-service.exe"), presigned);
must(java, ["-jar", args["jsign-jar"], "--storetype", "PKCS12", "--keystore", pfx, "--storepass", "env:KOMPOU_E2E_PFX_PASSWORD",
  "--alg", "SHA-256", presigned], { env: secretEnv });
const inputs = [
  path.join(bin, "sample-app.exe"),
  path.join(bin, "sample-service.exe"),
  presigned,
  ...["setup.ps1", "hello.vbs", "app.js", "readme.txt"].map((f) => path.join(here, "payload", f)),
];
const before = new Map(inputs.map((f) => [f, sha256(f)]));

const productEnv = (layout) => ({
  KOMPOU_SIGN_TEST_BIN: bin,
  KOMPOU_SIGN_TEST_PRESIGNED: presigned,
  KOMPOU_SIGN_TEST_LAYOUT: layout,
  ...secretEnv,
});

function writeJson(name, value) {
  const file = path.join(work, name);
  fs.writeFileSync(file, JSON.stringify(value, null, 2));
  return file;
}
const jsignConfig = writeJson("jsign.json", {
  signer: "jsign",
  jsign: { jar: path.resolve(args["jsign-jar"]), java },
  keystore: { type: "pkcs12", file: pfx, passwordEnv: "KOMPOU_E2E_PFX_PASSWORD" },
  timestamp: "none",
});

/** Takes the files out of the package with `kompou import` and checks each of them. */
function checkContents(msi, label) {
  const dir = path.join(path.dirname(msi), "imported");
  must(args.kompou, ["import", msi, "-o", path.join(dir, "installer.ts")]);
  // The cabinet signature records are not carried over: the rebuilt cabinets are not signed.
  check(!/MsiDigital(Signature|Certificate): \[/.test(fs.readFileSync(path.join(dir, "installer.ts"), "utf8")),
    `${label}: kompou import leaves out the cabinet signature records`);
  const files = path.join(dir, "files");
  const find = (dirName, name) => {
    const p = path.join(files, dirName, name);
    return fs.existsSync(p) ? p : null;
  };
  const app = find("INSTALLFOLDER", "sample-app.exe");
  const toolsApp = find("TOOLSFOLDER", "sample-app.exe");
  check(app && verified(app), `${label}: sample-app.exe is signed`);
  check(toolsApp && verified(toolsApp), `${label}: its second copy (tools) is signed`);
  check(app && toolsApp && sha256(app) === sha256(toolsApp), `${label}: both copies are the same signed file (signed once)`);
  const ps1 = find("INSTALLFOLDER", "setup.ps1");
  check(ps1 && verified(ps1), `${label}: setup.ps1 is signed`);
  const vbs = find("INSTALLFOLDER", "hello.vbs");
  check(vbs && hasVbsSignature(vbs), `${label}: hello.vbs has a signature block`);
  for (const [dirName, name, source] of [
    ["INSTALLFOLDER", "app.js", path.join(here, "payload", "app.js")],
    ["INSTALLFOLDER", "readme.txt", path.join(here, "payload", "readme.txt")],
    ["TOOLSFOLDER", "sample-service.exe", path.join(bin, "sample-service.exe")],
    ["TOOLSFOLDER", "vendor-tool.exe", presigned],
  ]) {
    const p = find(dirName, name);
    check(p && sha256(p) === before.get(source), `${label}: ${name} is not changed`);
  }
  // The Binary table: Helper (sample-app.exe) and Kompou's custom action host.
  const binary = path.join(dir, "binary");
  const binaries = fs.existsSync(binary) ? fs.readdirSync(binary) : [];
  const helper = binaries.find((b) => /^Helper/.test(b));
  check(helper && verified(path.join(binary, helper)), `${label}: Binary Helper is signed`);
  // KompouJs.* rows are script text for that host, not Windows scripts: not signed.
  const host = binaries.find((b) => /^KompouCaHost/.test(b));
  check(host && verified(path.join(binary, host)), `${label}: the custom action host (Binary KompouCaHost) is signed`);
}

function checkInputs(label) {
  check([...before].every(([f, h]) => sha256(f) === h), `${label}: the input files are not changed`);
}

// ---- 1. one build, embedded cabinets
{
  const dir = path.join(work, "single");
  const msi = path.join(dir, "product.msi");
  const r = run(args.kompou, ["build", "product.ts", "-o", msi, "--signing", jsignConfig, "--validate"], { env: productEnv("embedded") });
  check(r.status === 0, "single: kompou build --signing succeeds");
  if (r.status !== 0) console.log(r.output);
  check(!r.output.includes(password), "single: the PFX password is not in the output");
  check(/KOMPOU0405/.test(r.output), "single: \"timestamp\": \"none\" is reported (KOMPOU0405)");
  check(verified(msi), "single: the package is signed");
  if (r.status === 0) checkContents(msi, "single");
  checkInputs("single");
}

// ---- 2. split flow, external cabinets
{
  const dir = path.join(work, "split");
  const staging = path.join(dir, "staging");
  const msi = path.join(dir, "out", "product.msi");
  const env = productEnv("external");
  let r = run(args.kompou, ["stage", "product.ts", "-o", staging], { env });
  check(r.status === 0 && /next: kompou sign --stage payload/.test(r.output), "split: kompou stage");
  r = run(args.kompou, ["build", "product.ts", "-o", msi, "--payload", staging], { env });
  check(r.status !== 0 && /KOMPOU0419/.test(r.output), "split: building before the payload is signed fails (KOMPOU0419)");
  r = run(args.kompou, ["sign", "--stage", "payload", staging, "--signing", jsignConfig], { env });
  check(r.status === 0, "split: kompou sign --stage payload");
  if (r.status !== 0) console.log(r.output);
  r = run(args.kompou, ["build", "product.ts", "-o", msi, "--payload", staging], { env });
  check(r.status === 0 && /next: kompou sign --stage msi/.test(r.output), "split: kompou build --payload (no signing.json)");
  if (r.status !== 0) console.log(r.output);
  const cabs = fs.existsSync(path.dirname(msi)) ? fs.readdirSync(path.dirname(msi)).filter((f) => f.endsWith(".cab")) : [];
  check(cabs.length > 1, `split: several external cabinets (${cabs.join(", ")})`);
  check(!verified(msi), "split: the package is not signed yet");
  r = run(args.kompou, ["sign", "--stage", "msi", msi, "--signing", jsignConfig, "--payload", staging], { env });
  check(r.status === 0 && /MsiDigitalSignature/.test(r.output), "split: kompou sign --stage msi (cabinets recorded in MsiDigitalSignature)");
  if (r.status !== 0) console.log(r.output);
  check(verified(msi), "split: the package is signed");
  check(cabs.length > 0 && cabs.every((c) => verified(path.join(path.dirname(msi), c))), "split: every cabinet is signed");
  if (r.status === 0) checkContents(msi, "split");
  checkInputs("split");
}

// ---- 3. a signing tool that signs nothing
{
  const config = writeJson("noop.json", { signer: "command", command: { sign: [process.execPath, "-e", "0", "{files}"] }, timestamp: "none" });
  const r = run(args.kompou, ["build", "product.ts", "-o", path.join(work, "noop", "product.msi"), "--signing", config], {
    env: productEnv("embedded"),
  });
  check(r.status !== 0 && /KOMPOU0412/.test(r.output), "noop: files left unsigned fail the build (KOMPOU0412)");
  check(!fs.existsSync(path.join(work, "noop", "product.msi")), "noop: no package is written");
}

// ---- 4. the command signer running jsign
{
  const config = writeJson("command.json", {
    signer: "command",
    command: {
      sign: [java, "-jar", path.resolve(args["jsign-jar"]), "--storetype", "PKCS12", "--keystore", pfx,
        "--storepass", "env:KOMPOU_E2E_PFX_PASSWORD", "--alg", "SHA-256", "--name", "{description}", "--url", "{url}", "{files}"],
    },
    timestamp: "none",
  });
  const msi = path.join(work, "command", "product.msi");
  const r = run(args.kompou, ["build", "product.ts", "-o", msi, "--signing", config], { env: productEnv("embedded") });
  check(r.status === 0, "command: kompou build with the command signer");
  if (r.status !== 0) console.log(r.output);
  check(verified(msi), "command: the package is signed");
  if (r.status === 0) checkContents(msi, "command");
}

// ---- 5. signtool with the PFX
if (signtool) {
  const config = writeJson("signtool.json", {
    signer: "signtool",
    signtool: { path: signtool },
    keystore: { type: "pkcs12", file: pfx, passwordEnv: "KOMPOU_E2E_PFX_PASSWORD" },
    timestamp: "none",
  });
  const msi = path.join(work, "signtool", "product.msi");
  const r = run(args.kompou, ["build", "product.ts", "-o", msi, "--signing", config], { env: productEnv("embedded") });
  check(r.status === 0, "signtool: kompou build with signtool");
  if (r.status !== 0) console.log(r.output);
  check(/KOMPOU0425/.test(r.output), "signtool: the password on signtool's command line is reported (KOMPOU0425)");
  check(!r.output.includes(password), "signtool: the PFX password is masked");
  check(verified(msi), "signtool: the package is signed");
  if (r.status === 0) checkContents(msi, "signtool");
} else {
  console.log("skip signtool: not found");
}

console.log(failures === 0 ? "all signing checks passed" : `${failures} signing check(s) failed`);
process.exit(failures === 0 ? 0 : 1);
