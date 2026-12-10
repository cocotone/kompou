// Runs the lifecycle tests (tests/smoke/lifecycle-all.mjs) in Windows Sandbox: a clean Windows of
// the host's version, with nothing installed, thrown away afterwards. This covers the Windows
// versions that CI has no runners for (Windows 10, x64 Windows 11) and shows that the packages
// need nothing that a developer machine happens to have.
//
//   node tests/smoke/sandbox.mjs --kompou build\x64\src\Release\kompou.exe [--platform x64]
//        [--only perUser,perMachine] [--keep-open] [--timeout-minutes 30]
//
// Needs the Windows Sandbox feature (Windows 10/11 Pro or Enterprise: "Windows Sandbox" in
// Windows features) and `npm ci` (esbuild in node_modules). The sandbox sees the repository
// read-only, the folder of this node.exe, and build\sandbox\results, where it writes the output
// and the logs. Its user is an administrator, so the per-machine lifecycles run too. Without
// --keep-open the sandbox shuts down when the tests end; only one sandbox can run at a time.
//
// Smart App Control is in evaluation mode in Windows Sandbox (Windows 11). Then Windows Installer
// asks for the reputation of every package it is to install, which in the sandbox ends only after
// a two-minute timeout ("SOFTWARE RESTRICTION POLICY: Verifying package" in the log, with or
// without networking), and one lifecycle takes about 15 minutes instead of one. So the sandbox
// turns Smart App Control off for itself before the tests; that changes nothing on the PC.
import { spawn } from "node:child_process";
import { existsSync, mkdirSync, readFileSync, realpathSync, rmSync, writeFileSync } from "node:fs";
import { dirname, join, relative, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..");
const args = {};
for (let i = 2; i < process.argv.length; i++) {
  const k = process.argv[i].replace(/^-+/, "");
  if (k === "keep-open") args[k] = true;
  else args[k] = process.argv[++i];
}
function fail(message) {
  console.error(`sandbox: ${message}`);
  process.exit(1);
}
const sandboxExe = join(process.env.SystemRoot || "C:\\Windows", "System32", "WindowsSandbox.exe");
if (!existsSync(sandboxExe)) fail("Windows Sandbox is not installed (Windows features -> Windows Sandbox)");
const kompou = resolve(args.kompou || join(root, "build", "x64", "src", "Release", "kompou.exe"));
if (!existsSync(kompou)) fail(`${kompou} not found; build it first`);
const rel = relative(root, kompou);
if (rel.startsWith("..")) fail(`${kompou} must be inside the repository (the sandbox sees only that)`);
if (!existsSync(join(root, "node_modules", "esbuild"))) fail("node_modules\\esbuild not found; run npm ci first");
const platform = args.platform || "x64";
const timeoutMinutes = Number(args["timeout-minutes"] || 30);

// Folders as the sandbox sees them.
const box = { repo: "C:\\kompou", node: "C:\\node", results: "C:\\results" };
const results = join(root, "build", "sandbox", "results");
rmSync(results, { recursive: true, force: true });
mkdirSync(results, { recursive: true });
const nodeDir = dirname(realpathSync(process.execPath));  // nvm and similar link their folders

// The packages, the logs and the output go to C:\results (the repository is read-only), so that the
// progress can be followed on the host in build\sandbox\results\lifecycle.txt.
const command = [
  `${box.node}\\node.exe ${box.repo}\\tests\\smoke\\lifecycle-all.mjs --kompou "${box.repo}\\${rel}" --platform ${platform}`,
  `--out ${box.results}\\out${args.only ? ` --only ${args.only}` : ""} > ${box.results}\\lifecycle.txt 2>&1`,
].join(" ");
const script = [
  "@echo off",
  // Smart App Control off (see the top of this file). Windows 10 has neither it nor CiTool.
  "reg add HKLM\\SYSTEM\\CurrentControlSet\\Control\\CI\\Policy /v VerifiedAndReputablePolicyState /t REG_DWORD /d 0 /f > nul 2>&1",
  "CiTool.exe --refresh > nul 2>&1",
  command,
  `echo %ERRORLEVEL% > ${box.results}\\exit-code.tmp`,
  `move /y ${box.results}\\exit-code.tmp ${box.results}\\exit-code.txt > nul`,
  args["keep-open"] ? "" : "shutdown /s /t 5",
].join("\r\n");
writeFileSync(join(results, "run.cmd"), script + "\r\n");

const xml = (s) => s.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;");
const map = (host, sandbox, readOnly) =>
  `    <MappedFolder><HostFolder>${xml(host)}</HostFolder><SandboxFolder>${sandbox}</SandboxFolder><ReadOnly>${readOnly}</ReadOnly></MappedFolder>`;
const wsb = `<Configuration>
  <Networking>Disable</Networking>
  <MappedFolders>
${map(root, box.repo, true)}
${map(nodeDir, box.node, true)}
${map(results, box.results, false)}
  </MappedFolders>
  <LogonCommand><Command>cmd.exe /c ${box.results}\\run.cmd</Command></LogonCommand>
</Configuration>
`;
const wsbPath = join(root, "build", "sandbox", "lifecycle.wsb");
writeFileSync(wsbPath, wsb);

console.log(`sandbox: starting Windows Sandbox (${wsbPath}); the lifecycles of ${platform} run in it`);
spawn(sandboxExe, [wsbPath], { detached: true, stdio: "ignore" }).unref();

const exitFile = join(results, "exit-code.txt");
const deadline = Date.now() + timeoutMinutes * 60 * 1000;
const timer = setInterval(() => {
  if (existsSync(exitFile)) {
    clearInterval(timer);
    const code = parseInt(readFileSync(exitFile, "utf8").trim(), 10);
    const output = existsSync(join(results, "lifecycle.txt")) ? readFileSync(join(results, "lifecycle.txt"), "utf8") : "";
    console.log(output);
    console.log(`sandbox: lifecycle-all exited with ${code}; output and logs in ${results}`);
    process.exit(code === 0 ? 0 : 1);
  } else if (Date.now() > deadline) {
    clearInterval(timer);
    fail(`no result after ${timeoutMinutes} minutes; see ${results} (close the sandbox window)`);
  }
}, 5000);
