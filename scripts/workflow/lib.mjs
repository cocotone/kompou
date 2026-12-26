// The common parts of scripts/workflow-*: the log (with secrets masked), running commands, and the settings file
// (.secrets/workflow.json). No npm dependencies: runs on the Node.js the build needs anyway.
import { spawn, spawnSync } from "node:child_process";
import { appendFileSync, chmodSync, existsSync, mkdirSync, readFileSync, statSync } from "node:fs";
import { dirname, isAbsolute, relative, resolve } from "node:path";

export class WorkflowError extends Error {}
export const fail = (message) => {
  throw new WorkflowError(message);
};

// ---- the log: everything on the screen also goes to the file; every secret is replaced with *** in both

export class Log {
  constructor(file) {
    this.file = file;
    this.secrets = [];
    mkdirSync(dirname(file), { recursive: true });
    appendFileSync(this.file, "");
  }
  addSecret(value) {
    if (typeof value !== "string" || value.length === 0) return;
    this.secrets.push(value);
    this.secrets.sort((a, b) => b.length - a.length);
  }
  mask(text) {
    for (const s of this.secrets) text = text.split(s).join("***");
    return text;
  }
  raw(text, { screen = true } = {}) {
    text = this.mask(text);
    if (screen) process.stdout.write(text);
    appendFileSync(this.file, text);
  }
  line(text = "", options) {
    this.raw(`${text}\n`, options);
  }
  // Only in the file (details the screen does not need).
  detail(text) {
    this.raw(`${text}\n`, { screen: false });
  }
  step(text) {
    this.line(`\n=== ${text}  [${new Date().toLocaleTimeString()}]`);
  }
  warn(text) {
    this.line(`warning: ${text}`);
  }
}

// ---- commands

const quote = (a) => (/^[\w@%+=:,./\\-]+$/.test(a) ? a : `"${a.replace(/"/g, '\\"')}"`);

// Output as text: UTF-8, or else (Windows) the console's code page, in which cmd.exe, MSBuild and Windows
// PowerShell write in a non-English Windows (932 in Japanese).
const utf8 = new TextDecoder("utf-8", { fatal: true });
let legacy = null;
function decode(bytes) {
  try {
    return utf8.decode(bytes);
  } catch {
    if (!legacy) {
      let label = "windows-1252";
      if (process.platform === "win32") {
        const cp = /(\d+)/.exec(spawnSync("cmd.exe", ["/d", "/c", "chcp"], { encoding: "latin1" }).stdout ?? "")?.[1];
        const known = { 932: "shift_jis", 936: "gbk", 949: "euc-kr", 950: "big5", 866: "ibm866", 1251: "windows-1251" };
        if (known[cp]) label = known[cp];
      }
      legacy = new TextDecoder(label);
    }
    return legacy.decode(bytes);
  }
}

// run(log, cmd, args, options): runs without a shell; output goes through the log (masked), line by line.
// options: cwd, env (added to process.env), input (written to stdin), allowFail, quiet (output only in the file),
// verbatim (Windows: args is one command line, for cmd.exe).
// Resolves to { code, out } (out: stdout and stderr together, unmasked, for parsing).
export function run(log, cmd, args, options = {}) {
  const { cwd, env, input, allowFail = false, quiet = false, verbatim = false } = options;
  log.detail(`$ ${quote(cmd)} ${verbatim ? args.join(" ") : args.map(quote).join(" ")}${cwd ? `   (in ${cwd})` : ""}`);
  if (env) log.detail(`  env: ${Object.keys(env).join(", ")}`);
  const started = Date.now();
  return new Promise((resolvePromise, reject) => {
    let child;
    try {
      child = spawn(cmd, args, {
        cwd,
        env: env ? { ...process.env, ...env } : process.env,
        stdio: [input == null ? "ignore" : "pipe", "pipe", "pipe"],
        windowsVerbatimArguments: verbatim,
        windowsHide: true,
      });
    } catch (e) {
      reject(new WorkflowError(`${cmd}: ${e.message}`));
      return;
    }
    let out = "";
    const pending = { stdout: Buffer.alloc(0), stderr: Buffer.alloc(0) };
    const show = (bytes) => {
      const text = decode(bytes);
      out += text;
      log.raw(text, { screen: !quiet });
    };
    // Whole lines only: a secret is masked even when it arrives in two chunks, and a character is never cut in two.
    const take = (name) => (chunk) => {
      const all = Buffer.concat([pending[name], chunk]);
      const end = all.lastIndexOf(0x0a);
      if (end >= 0) show(all.subarray(0, end + 1));
      pending[name] = end >= 0 ? all.subarray(end + 1) : all;
    };
    child.stdout.on("data", take("stdout"));
    child.stderr.on("data", take("stderr"));
    if (input != null) child.stdin.end(input);
    child.on("error", (e) => reject(new WorkflowError(`${cmd}: ${e.code === "ENOENT" ? "not found" : e.message}`)));
    child.on("close", (code) => {
      for (const name of ["stdout", "stderr"]) if (pending[name].length) show(Buffer.concat([pending[name], Buffer.from("\n")]));
      log.detail(`  exit ${code} after ${((Date.now() - started) / 1000).toFixed(1)} s`);
      if (code !== 0 && !allowFail) reject(new WorkflowError(`${cmd} exited with ${code}`));
      else resolvePromise({ code, out });
    });
  });
}

// Whether a program is on PATH.
export function which(cmd) {
  const r = process.platform === "win32" ? spawnSync("where", [cmd], { encoding: "utf8" }) : spawnSync("sh", ["-c", `command -v "$1"`, "sh", cmd], { encoding: "utf8" });
  return r.status === 0 ? r.stdout.split(/\r?\n/)[0].trim() : null;
}

// The version of the project: project(kompou VERSION x.y.z) in CMakeLists.txt.
export function projectVersion(repo) {
  const m = /project\(kompou\s+VERSION\s+([0-9.]+)/.exec(readFileSync(resolve(repo, "CMakeLists.txt"), "utf8"));
  if (!m) fail("project(VERSION) not found in CMakeLists.txt");
  return m[1];
}

// ---- the settings file

// The keys of each OS block and their kinds. "secret": a string that is masked in the log; each secret key <k> may be
// given as <k>Env instead: the name of an environment variable holding it. "private": masked too, but
// no secret: what identifies an account. "path": relative to the settings file.
const KEYS = {
  windows: {
    signtool: "path",
    pfx: "path",
    pfxPassword: "secret",
    certThumbprint: "string",
    certStore: "string",
    machineStore: "boolean",
    signtoolArgs: "string[]",
    timestampUrls: "string[]",
    description: "string",
    url: "string",
    requireTrusted: "boolean",
  },
  macos: {
    cahostDir: "path",
    signIdentity: "string",
    notarize: "boolean",
    notaryKeychainProfile: "string",
    notaryAppleId: "private",
    notaryTeamId: "string",
    notaryPassword: "secret",
    notaryKey: "path",
    notaryKeyId: "private",
    notaryIssuer: "private",
  },
  linux: {
    cahostDir: "path",
    deb: "boolean",
    debMaintainer: "string",
    rpm: "boolean",
    rpmPackager: "string",
    gpgKey: "string",
    gpgPassphrase: "secret",
  },
};

const isHidden = (kind) => kind === "secret" || kind === "private";

function checkKind(where, value, kind) {
  const ok =
    kind === "boolean" ? typeof value === "boolean" :
    kind === "string[]" ? Array.isArray(value) && value.every((v) => typeof v === "string") :
    typeof value === "string";
  if (!ok) fail(`${where} must be ${kind === "string[]" ? "an array of strings" : kind === "boolean" ? "true or false" : "a string"}`);
}

// Loads the block of one OS. Keys starting with $ ($schema, $comment) are skipped; other unknown keys are errors (a
// misspelled key would otherwise be ignored without a word). Returns { file, settings } with paths resolved and
// secrets taken from the environment where <k>Env is given; every secret is registered with the log.
export function loadSettings({ file, os, log }) {
  const text = readFileSync(file, "utf8");
  let json;
  try {
    json = JSON.parse(text);
  } catch (e) {
    fail(`${file}: ${e.message}`);
  }
  if (typeof json !== "object" || json === null || Array.isArray(json)) fail(`${file}: an object is expected`);
  for (const key of Object.keys(json)) {
    if (key.startsWith("$")) continue;
    if (!(key in KEYS)) fail(`${file}: unknown key "${key}" (expected "windows", "macos" or "linux")`);
  }
  const block = json[os] ?? {};
  if (typeof block !== "object" || Array.isArray(block)) fail(`${file}: "${os}" must be an object`);
  const kinds = KEYS[os];
  const base = dirname(file);
  const settings = {};
  const origin = {};
  for (const [key, value] of Object.entries(block)) {
    if (key.startsWith("$")) continue;
    const where = `${file}: ${os}.${key}`;
    if (key.endsWith("Env") && kinds[key.slice(0, -3)] === "secret") {
      checkKind(where, value, "string");
      const name = key.slice(0, -3);
      if (name in block) continue; // the value itself wins
      if (process.env[value] == null) fail(`${where}: the environment variable ${value} is not set`);
      settings[name] = process.env[value];
      origin[name] = `environment variable ${value}`;
      continue;
    }
    const kind = kinds[key];
    if (!kind) fail(`${where}: unknown key (known: ${Object.keys(kinds).join(", ")})`);
    checkKind(where, value, kind === "path" || isHidden(kind) ? "string" : kind);
    settings[key] = kind === "path" ? resolve(base, value) : value;
    origin[key] = "settings file";
  }
  for (const [key, kind] of Object.entries(kinds)) if (isHidden(kind)) log.addSecret(settings[key]);

  // What was read, without the secrets.
  log.detail(`settings: ${file} (${os})`);
  for (const key of Object.keys(settings)) {
    const shown = isHidden(kinds[key]) ? "***" : JSON.stringify(settings[key]);
    log.detail(`  ${key} = ${shown}   (${origin[key]})`);
  }
  return settings;
}

// The settings file must stay out of git: ignored and not tracked. On macOS and Linux it is made readable by its owner
// only.
export function guardSettingsFile({ file, repo, log }) {
  if (which("git")) {
    const rel = relative(repo, file);
    if (!rel.startsWith("..") && !isAbsolute(rel)) {
      const tracked = spawnSync("git", ["ls-files", "--error-unmatch", "--", rel], { cwd: repo, encoding: "utf8" });
      if (tracked.status === 0) fail(`${rel} is tracked by git: remove it from the index (git rm --cached) before putting secrets in it`);
      const ignored = spawnSync("git", ["check-ignore", "-q", "--", rel], { cwd: repo });
      if (ignored.status !== 0) fail(`${rel} is not ignored by git: keep it in .secrets/ (ignored by .gitignore)`);
    }
  } else {
    log.warn("git is not on PATH: whether the settings file is ignored by git is not checked");
  }
  if (process.platform !== "win32" && existsSync(file)) {
    const mode = statSync(file).mode & 0o777;
    if (mode & 0o077) {
      chmodSync(file, 0o600);
      log.line(`${shown({ repo }, file)} was readable by others (${mode.toString(8)}): made 600`);
    }
  }
}

export const exists = (p) => p != null && existsSync(p);

// A path for the screen: relative to the repository when it is inside it.
export function shown(ctx, p) {
  const rel = relative(ctx.repo, p);
  return rel.startsWith("..") || isAbsolute(rel) ? p : rel;
}
