// --fetch-cahosts: downloads the three custom action hosts (kompou-cahost-x64.dll, -x86.dll, -arm64.dll) that the
// macOS and Linux packages embed, from the artifact "cahost" of cahosts.yml (called by test.yml and the release workflows),
// instead of building them on a Windows PC.
//
// Only the artifacts of runs on the repository's own branches count: a pull request from a fork runs the fork's code, and
// its artifacts are listed with the others. They are tried from the newest; the first whose three DLLs are of this
// repository's version (their VERSIONINFO, from project(VERSION) of the commit they were built from) is taken. Each DLL
// is also checked to be a PE file of its own CPU. Artifact downloads need a token, even for a public repository: GH_TOKEN
// or GITHUB_TOKEN (a fine-grained token with "Actions: read" is enough), or else the token of the GitHub CLI (gh auth
// token).
// No npm dependencies: the zip is read here, with node:zlib.
import { spawnSync } from "node:child_process";
import { mkdirSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { inflateRawSync } from "node:zlib";
import { fail, which } from "./lib.mjs";

const MACHINE = { x64: 0x8664, x86: 0x014c, arm64: 0xaa64 };
const API = "https://api.github.com";
const MAX_TRIED = 10; // artifacts downloaded at most before giving up

export async function fetchCahosts({ repo, version, dir, shownDir }) {
  const slug = githubRepo(repo);
  const token = githubToken();
  const headers = {
    Accept: "application/vnd.github+json",
    Authorization: `Bearer ${token}`,
    "User-Agent": "kompou-workflow",
    "X-GitHub-Api-Version": "2022-11-28",
  };

  const listUrl = `${API}/repos/${slug}/actions/artifacts?name=cahost&per_page=100`;
  const list = await request(listUrl, headers, "the list of artifacts");
  const artifacts = ownArtifacts((await list.json()).artifacts);
  if (artifacts.length === 0) {
    fail(`${slug} has no artifact "cahost" of its own branches that has not expired: run test.yml or a release workflow ` +
      `(Actions tab), or build the CA hosts on a Windows PC (docs/build.md#build-environments)`);
  }

  const seen = [];
  for (const artifact of artifacts.slice(0, MAX_TRIED)) {
    const run = artifact.workflow_run ?? {};
    const where = `run ${run.id ?? "?"} (${(run.head_sha ?? "").slice(0, 7) || "?"}, ${artifact.created_at})`;
    const files = await download(artifact, headers);
    const hosts = checkHosts(files, where);
    const versions = [...new Set(Object.values(hosts).map((h) => h.version))];
    if (versions.length !== 1 || !sameVersion(versions[0], version)) {
      seen.push(`${where}: ${versions.join(", ")}`);
      continue;
    }
    mkdirSync(dir, { recursive: true });
    for (const [name, host] of Object.entries(hosts)) writeFileSync(join(dir, name), host.bytes);
    console.log(`CA hosts ${versions[0]} from ${where}`);
    console.log(`  https://github.com/${slug}/actions/runs/${run.id}`);
    console.log(`written to ${shownDir}: ${Object.keys(hosts).join(", ")}`);
    return 0;
  }
  fail(`no artifact "cahost" of version ${version} among the ${seen.length} newest:\n  ${seen.join("\n  ")}\n` +
    `run test.yml on a commit of version ${version}, or build the CA hosts on a Windows PC`);
}

// The artifacts that have not expired, of runs whose commit is in the repository itself (not in a fork), newest first. An
// artifact that does not say where its commit is from is left out.
export function ownArtifacts(artifacts) {
  return artifacts
    .filter((a) => !a.expired && a.workflow_run?.repository_id != null &&
      a.workflow_run.head_repository_id === a.workflow_run.repository_id)
    .sort((a, b) => b.created_at.localeCompare(a.created_at));
}

// owner/name of the GitHub repository of the remote "origin".
function githubRepo(repo) {
  const r = spawnSync("git", ["remote", "get-url", "origin"], { cwd: repo, encoding: "utf8" });
  if (r.status !== 0) fail("git remote get-url origin failed: the GitHub repository is taken from the remote origin");
  const m = /github\.com[:/]([^/]+)\/([^/]+?)(?:\.git)?\/?$/.exec(r.stdout.trim());
  if (!m) fail(`the remote origin (${r.stdout.trim()}) is not a GitHub repository`);
  return `${m[1]}/${m[2]}`;
}

function githubToken() {
  for (const name of ["GH_TOKEN", "GITHUB_TOKEN"]) if (process.env[name]) return process.env[name];
  if (which("gh")) {
    const r = spawnSync("gh", ["auth", "token"], { encoding: "utf8" });
    if (r.status === 0 && r.stdout.trim()) return r.stdout.trim();
  }
  fail("a GitHub token is needed to download artifacts: set GH_TOKEN (a fine-grained token with \"Actions: read\" " +
    "on this repository), or sign in with the GitHub CLI (gh auth login)");
}

async function request(url, headers, what, options = {}) {
  let response;
  try {
    response = await fetch(url, { headers, ...options });
  } catch (e) {
    fail(`${what}: ${e.cause?.message ?? e.message}`);
  }
  if (response.status >= 400) {
    const hint = response.status === 401 ? " (the token was refused)"
      : response.status === 403 || response.status === 404 ? " (does the token have \"Actions: read\" on this repository?)" : "";
    fail(`${what}: HTTP ${response.status}${hint}`);
  }
  return response;
}

// The files of the artifact's zip, by name. The download URL redirects to a signed URL of another host, which gets no
// Authorization header.
async function download(artifact, headers) {
  const what = `artifact ${artifact.id}`;
  let response = await request(artifact.archive_download_url, headers, what, { redirect: "manual" });
  if (response.status >= 300 && response.status < 400) {
    const location = response.headers.get("location");
    if (!location) fail(`${what}: a redirect without a location`);
    response = await request(location, { "User-Agent": headers["User-Agent"] }, what);
  }
  return readZip(Buffer.from(await response.arrayBuffer()), what);
}

// A zip without zip64 (an artifact of three DLLs): the central directory, then each entry (stored or deflated).
export function readZip(zip, what) {
  let end = -1;
  for (let i = zip.length - 22; i >= Math.max(0, zip.length - 22 - 0xffff); i--) {
    if (zip.readUInt32LE(i) === 0x06054b50) { end = i; break; }
  }
  if (end < 0) fail(`${what}: not a zip file`);
  const count = zip.readUInt16LE(end + 10);
  let p = zip.readUInt32LE(end + 16);
  const files = {};
  for (let n = 0; n < count; n++) {
    if (zip.readUInt32LE(p) !== 0x02014b50) fail(`${what}: a damaged zip (central directory)`);
    const method = zip.readUInt16LE(p + 10);
    const size = zip.readUInt32LE(p + 20);
    const nameLength = zip.readUInt16LE(p + 28);
    const local = zip.readUInt32LE(p + 42);
    const name = zip.toString("utf8", p + 46, p + 46 + nameLength);
    p += 46 + nameLength + zip.readUInt16LE(p + 30) + zip.readUInt16LE(p + 32);
    if (name.endsWith("/")) continue;
    if (zip.readUInt32LE(local) !== 0x04034b50) fail(`${what}: a damaged zip (${name})`);
    const start = local + 30 + zip.readUInt16LE(local + 26) + zip.readUInt16LE(local + 28);
    const data = zip.subarray(start, start + size);
    if (method === 0) files[name] = Buffer.from(data);
    else if (method === 8) files[name] = inflateRawSync(data);
    else fail(`${what}: ${name} is compressed with method ${method}`);
  }
  return files;
}

// The three DLLs, each a PE file of its CPU, with the version of its VERSIONINFO.
function checkHosts(files, where) {
  const hosts = {};
  for (const [arch, machine] of Object.entries(MACHINE)) {
    const name = `kompou-cahost-${arch}.dll`;
    const key = Object.keys(files).find((f) => f === name || f.endsWith(`/${name}`));
    if (!key) fail(`${where}: the artifact has no ${name}`);
    const bytes = files[key];
    const pe = bytes.length > 0x40 && bytes.toString("latin1", 0, 2) === "MZ" ? bytes.readUInt32LE(0x3c) : -1;
    if (pe < 0 || pe + 6 > bytes.length || bytes.readUInt32LE(pe) !== 0x00004550) fail(`${where}: ${name} is not a PE file`);
    const found = bytes.readUInt16LE(pe + 4);
    if (found !== machine) fail(`${where}: ${name} is for machine 0x${found.toString(16)}, not ${arch}`);
    hosts[name] = { bytes, version: fileVersion(bytes) ?? "no version" };
  }
  return hosts;
}

// The file version of VS_FIXEDFILEINFO (signature 0xFEEF04BD), as major.minor.patch.
function fileVersion(bytes) {
  const at = bytes.indexOf(Buffer.from([0xbd, 0x04, 0xef, 0xfe]));
  if (at < 0 || at + 16 > bytes.length) return null;
  const ms = bytes.readUInt32LE(at + 8);
  const ls = bytes.readUInt32LE(at + 12);
  return `${ms >>> 16}.${ms & 0xffff}.${ls >>> 16}`;
}

function sameVersion(a, b) {
  const parts = (v) => [...v.split(".").map(Number), 0, 0, 0].slice(0, 3).join(".");
  return parts(a) === parts(b);
}
