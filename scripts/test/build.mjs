// The build command of scripts/test/main.mjs: kompou for this OS, built and tested at the level.
//
// Windows
//   minimum  type checks, the x86 and ARM64 CA hosts, kompou and kompou-gui for x64 with the three CA hosts (the
//            release preset x64-all-hosts), ctest -L minimum, then the x64 zip of tools\package-release.ps1 in
//            .out\test\release and its SHA256SUMS-windows.txt (install.ps1 takes it in e2e.yml); --install-tests:
//            tests/smoke/roundtrip-all.ps1 -Level minimum
//   full     scripts\build-release.bat --no-package (x64, x86 and ARM64 with every CA host, all the tests of x64 and
//            x86), then the zips of tools\package-release.ps1 in .out\test\release and their SHA256SUMS-windows.txt;
//            --install-tests: tests/smoke/roundtrip-all.ps1 -Level full
//   --cahost-dir: after the tests, kompou and kompou-gui of each architecture are linked again with those three CA
//            hosts (before the zips), so that the cross test compares packages that embed the same CA host bytes as
//            the macOS and Linux producers (two MSVC builds of a CA host are not the same bytes)
// macOS, Linux
//   porting/build.sh <preset> (default macos-rust / linux-rust for minimum, macos-universal / linux-rust for full),
//   with the CA hosts of --cahost-dir or .secrets/cahost, ctest -L minimum (minimum) or every test (full); full also
//   checks the code page corrections against Microsoft's tables (porting/common/tools/codepages.py). --no-tests: the
//   build alone.
import { spawnSync } from "node:child_process";
import { existsSync, readFileSync } from "node:fs";
import { join, relative } from "node:path";
import { exists, fail, which } from "../workflow/lib.mjs";

export const defaultPreset = (os, level) => (os === "macos" ? (level === "full" ? "macos-universal" : "macos-rust") : "linux-rust");
const CAHOSTS = ["x64", "x86", "arm64"].map((a) => `kompou-cahost-${a}.dll`);

// What the build made, for produce and check: the kompou, the sample programs, the name of the producer.
export function builtKompou(ctx) {
  if (ctx.os === "windows") {
    const kompou = join(ctx.repo, "build", "x64", "src", "Release", "kompou.exe");
    return exists(kompou) ? { kompou, sampleBin: join(ctx.repo, "build", "x64", "tests", "Release"), backend: "" } : null;
  }
  const preset = ctx.opts.preset ?? defaultPreset(ctx.os, ctx.opts.level);
  const kompou = join(ctx.repo, "build", preset, "kompou");
  return exists(kompou) ? { kompou, sampleBin: null, backend: preset.includes("gnome") ? "gnome" : "" } : null;
}

export async function build(ctx) {
  if (ctx.os === "windows") await windows(ctx);
  else await porting(ctx);
  ctx.built = builtKompou(ctx);
  if (!ctx.built) fail("the build made no kompou");
  ctx.log.line(`kompou: ${relative(ctx.repo, ctx.built.kompou)}`);
}

// ---- Windows

// cmd.exe runs batch files and npm (npm.cmd); /s with the quotes keeps the command line as it is.
const cmd = (ctx, line) => ctx.run("cmd.exe", ["/d", "/s", "/c", `"${line}"`], { verbatim: true });
const powershell = () => (which("pwsh") ? "pwsh" : "powershell");
const ps1 = (ctx, file, args) => ctx.run(powershell(), ["-NoProfile", "-ExecutionPolicy", "Bypass", "-File", file, ...args]);

// Whether the ARM64 CA host can be built here, as scripts\build-release.bat decides: always on an Arm64 PC, otherwise
// when the newest Visual Studio has the MSVC ARM64 build tools (without vswhere: try).
function canBuildArm64() {
  if (process.arch === "arm64") return true;
  const vswhere = join(process.env["ProgramFiles(x86)"] ?? "C:\\Program Files (x86)", "Microsoft Visual Studio", "Installer", "vswhere.exe");
  if (!existsSync(vswhere)) return true;
  const r = spawnSync(vswhere, ["-latest", "-requires", "Microsoft.VisualStudio.Component.VC.Tools.ARM64", "-property", "installationPath"], { encoding: "utf8" });
  return r.status === 0 && r.stdout.trim() !== "";
}

// The zips as the release makes them (nothing is published): their layout, esbuild.exe of each CPU, the licenses, the
// SBOM, and SHA256SUMS-windows.txt in ASCII with LF line ends (shasum -c on macOS takes a CR as part of the name).
async function zips(ctx, archs) {
  const out = join(ctx.work, "release");
  await ps1(ctx, "tools\\package-release.ps1", ["-Arch", archs, "-Out", out]);
  const sums = readFileSync(join(out, "SHA256SUMS-windows.txt"), "latin1");
  const count = archs.split(",").length;
  if (!new RegExp(`^([0-9a-f]{64}  kompou-[0-9.]+-win-(x64|x86|arm64)\\.zip\\n){${count}}$`).test(sums)) {
    fail(`unexpected ${relative(ctx.repo, join(out, "SHA256SUMS-windows.txt"))}: ${JSON.stringify(sums)}`);
  }
  ctx.log.line(`zips: ${relative(ctx.repo, out)} (SHA256SUMS-windows.txt lists ${count})`);
}

async function windows(ctx) {
  const { log, opts } = ctx;
  for (const tool of ["cmake", "ctest", "node"]) if (!which(tool)) fail(`${tool} is not on PATH`);
  const missing = opts.cahostDir ? CAHOSTS.filter((f) => !exists(join(opts.cahostDir, f))) : [];
  if (missing.length) fail(`${missing.join(", ")} not in ${opts.cahostDir}`);
  if (!exists(join(ctx.repo, "node_modules", "esbuild", "package.json"))) await cmd(ctx, "npm ci");

  if (opts.level === "full") {
    const r = await cmd(ctx, `scripts\\build-release.bat --no-package`);
    const archs = /build-release: built ([a-z0-9,]+)/.exec(r.out)?.[1] ?? fail("build-release.bat did not say what it built");
    log.line(`built: ${archs}`);
    await embedCahosts(ctx, archs.split(","));
    await zips(ctx, archs);
  } else {
    await cmd(ctx, "npm run typecheck");
    const arm64 = canBuildArm64();
    await ctx.run("cmake", ["--preset", "x86"]);
    await ctx.run("cmake", ["--build", "--preset", "x86-release"]);
    if (arm64) {
      await ctx.run("cmake", ["--preset", "arm64"]);
      await ctx.run("cmake", ["--build", "--preset", "arm64-release"]);
    } else {
      log.warn("the MSVC ARM64 build tools are not installed: kompou.exe is built without the ARM64 CA host");
    }
    await ctx.run("cmake", ["--preset", "x64-all-hosts", ...(arm64 ? [] : ["-DKOMPOU_CAHOST_ARM64="])]);
    await ctx.run("cmake", ["--build", "--preset", "x64-all-hosts-release"]);
    await ctx.run("ctest", ["--preset", "x64-all-hosts-release", "-L", "minimum"]);
    await embedCahosts(ctx, ["x64"]);
    await zips(ctx, "x64");
  }

  if (opts.installTests) {
    await ps1(ctx, "tests\\smoke\\roundtrip-all.ps1", ["-Level", opts.level, "-Out", "build\\x64\\tests\\out",
      "-LogDir", relative(ctx.repo, join(ctx.work, "install-logs"))]);
  }
}

// With --cahost-dir: kompou and kompou-gui of build\<arch> (an *-all-hosts tree) linked again with the CA hosts of
// that folder, for all three CPUs. Only what embeds them is built again.
async function embedCahosts(ctx, archs) {
  const dir = ctx.opts.cahostDir;
  if (!dir) return;
  const defines = ["x64", "x86", "arm64"].map((a) => `-DKOMPOU_CAHOST_${a.toUpperCase()}=${join(dir, `kompou-cahost-${a}.dll`)}`);
  for (const arch of archs) {
    const tree = join("build", arch);
    ctx.log.line(`CA hosts of ${relative(ctx.repo, dir) || dir} embedded in ${tree}`);
    await ctx.run("cmake", ["-S", ".", "-B", tree, ...defines]);
    await ctx.run("cmake", ["--build", tree, "--config", "Release", "--target", "kompou", "kompou-gui"]);
  }
}

// ---- macOS, Linux

function cahostDir(ctx) {
  if (ctx.opts.cahostDir) {
    const missing = CAHOSTS.filter((f) => !exists(join(ctx.opts.cahostDir, f)));
    if (missing.length) fail(`${missing.join(", ")} not in ${ctx.opts.cahostDir}`);
    return ctx.opts.cahostDir;
  }
  const dir = join(ctx.repo, ".secrets", "cahost");
  return CAHOSTS.every((f) => exists(join(dir, f))) ? dir : null;
}

async function porting(ctx) {
  const { log, opts } = ctx;
  const preset = opts.preset ?? defaultPreset(ctx.os, opts.level);
  if (!preset.startsWith(`${ctx.os}-`)) fail(`--preset ${preset} is not a preset for ${ctx.os}`);
  const gui = opts.gui ?? opts.level === "full";
  const args = ["porting/build.sh", preset];
  const cahosts = cahostDir(ctx);
  if (cahosts) {
    args.push("--cahost-dir", cahosts);
    log.line(`CA hosts: ${relative(ctx.repo, cahosts) || cahosts}`);
  } else if (opts.tests) {
    log.warn("no CA hosts (--cahost-dir, or .secrets/cahost: `sh scripts/workflow-macos.sh --fetch-cahosts`): the definitions " +
      "with custom actions do not build, and the cross test skips them");
  }
  if (!opts.tests) args.push("--skip-tests");
  else if (opts.level === "minimum") args.push("--minimum-tests");
  if (!gui) args.push("--no-gui");
  if (opts.strict) args.push("--strict");
  await ctx.run("sh", args);

  // The code page corrections against Microsoft's tables (downloaded from unicode.org, pinned by SHA-256): when they
  // are not what the converter needs, the table it needs is written to build/codepages/ to commit.
  if (opts.tests && opts.level === "full") {
    const converter = preset.includes("gnome") ? (ctx.os === "macos" ? "iconv-macos" : "iconv-glibc") : "encoding_rs";
    const tool = join("build", preset, "tests", "kompou_codepage_list");
    const table = join("porting", "common", "data", `codepages-${converter}.tsv`);
    const r = await ctx.run("python3", ["-I", "porting/common/tools/codepages.py", tool, table, "build/bestfit"], { allowFail: true });
    if (r.code !== 0) {
      await ctx.run("python3", ["-I", "porting/common/tools/codepages.py", tool, join("build", "codepages", `codepages-${converter}.tsv`),
        "build/bestfit", "--write"], { allowFail: true });
      fail(`the code page corrections of ${table} are not what ${converter} needs (the table it needs: build/codepages/)`);
    }
  }
}
