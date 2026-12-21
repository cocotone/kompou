// The macOS steps of the local release workflow (scripts/workflow-macos.sh):
//   build    sh porting/build.sh macos-universal --cahost-dir <dir>: kompou and kompou-gui.app for Apple silicon and
//            Intel, with the CA hosts of a Windows build, and the tests
//   package  porting/common/tools/package.mjs: signs the code with the Developer ID (porting/macos/common/sign.sh:
//            hardened runtime, secure timestamp), notarizes it and staples the ticket to kompou-gui.app, then makes
//            the disk image, signs, notarizes and staples it: .out/porting/kompou-<version>-macos-universal.dmg
//   verify   the signatures of the disk image and of the code in it, the stapled tickets and Gatekeeper's assessment,
//            and SHA256SUMS-macos.txt
// The Developer ID certificate must be in a keychain of this Mac (Keychain Access, or `security import`).
import { spawnSync } from "node:child_process";
import { mkdirSync, readFileSync, rmSync } from "node:fs";
import { join, relative } from "node:path";
import { exists, fail, shown, which } from "./lib.mjs";

export const steps = ["build", "package", "verify"];
// The steps that need the settings file when signing.
export const signedSteps = ["package", "verify"];
export const describe = `  build    sh porting/build.sh macos-universal --cahost-dir <dir> (kompou, kompou-gui.app, tests)
  package  porting/common/tools/package.mjs: sign (Developer ID), notarize, staple, the .dmg: .out/porting/
  verify   codesign, stapler and spctl on the .dmg and its contents, and SHA256SUMS-macos.txt`;

const PRESET = "macos-universal";
// The checksums of the packages, under the name the release publishes them (package.mjs writes it).
const SUMS = "SHA256SUMS-macos.txt";
const outDir = (ctx) => ctx.opts.out ?? join(ctx.repo, ".out", "porting");
const CAHOSTS = ["x64", "x86", "arm64"].map((a) => `kompou-cahost-${a}.dll`);

const cahostDir = (ctx) => ctx.opts.cahostDir ?? ctx.settings.cahostDir ?? null;
const identity = (ctx) => (ctx.opts.sign ? ctx.settings.signIdentity : "-");
const notarizing = (ctx) => ctx.opts.sign && ctx.opts.notarize && ctx.settings.notarize !== false;

// The environment package.mjs reads for notarytool, from the first of: a keychain profile, an API key, an Apple ID.
function notaryEnv(s) {
  if (s.notaryKeychainProfile) return { KOMPOU_NOTARY_PROFILE: s.notaryKeychainProfile };
  if (s.notaryKey) return { KOMPOU_NOTARY_KEY: s.notaryKey, KOMPOU_NOTARY_KEY_ID: s.notaryKeyId, KOMPOU_NOTARY_ISSUER: s.notaryIssuer };
  if (s.notaryAppleId) return { KOMPOU_NOTARY_APPLE_ID: s.notaryAppleId, KOMPOU_NOTARY_TEAM_ID: s.notaryTeamId, KOMPOU_NOTARY_PASSWORD: s.notaryPassword };
  return null;
}

export async function doctor(ctx, problems) {
  const { log, settings: s, steps, opts } = ctx;
  if (steps.includes("build")) {
    for (const tool of ["cmake", "npm", "node", "rustup"]) if (!which(tool)) problems.push(`${tool} is not on PATH`);
  }
  if (steps.includes("build") || opts.doctor) {
    const dir = cahostDir(ctx);
    if (dir) {
      const missing = CAHOSTS.filter((f) => !exists(join(dir, f)));
      if (missing.length) problems.push(`${missing.join(", ")} in ${dir}`);
      else log.line(`CA hosts: ${dir}`);
    } else if (!opts.incomplete) {
      problems.push("the CA hosts of a Windows build: macos.cahostDir in the settings, or --cahost-dir (--incomplete packages without them)");
    }
  }
  if (!opts.sign) {
    log.line("signing: ad hoc (--no-sign; macOS asks before opening a downloaded copy)");
    return;
  }
  if (!steps.includes("package") && !opts.doctor) return;
  if (!s.signIdentity) {
    problems.push('macos.signIdentity ("Developer ID Application: <name> (<team ID>)")');
    return;
  }
  const r = await ctx.run("security", ["find-identity", "-v", "-p", "codesigning"], { quiet: true, allowFail: true });
  if (!r.out.includes(`"${s.signIdentity}"`)) problems.push(`the identity "${s.signIdentity}" in a keychain (security find-identity -v -p codesigning)`);
  else log.line(`identity: ${s.signIdentity}`);

  if (!notarizing(ctx)) {
    log.warn("not notarized (--no-notarize or macos.notarize false): Gatekeeper asks before opening a downloaded copy");
    return;
  }
  const env = notaryEnv(s);
  if (!env) {
    problems.push("notarization credentials: macos.notaryKeychainProfile, macos.notaryKey (+ notaryKeyId, notaryIssuer), " +
      "or macos.notaryAppleId (+ notaryTeamId, notaryPassword: an app-specific password)");
    return;
  }
  for (const [k, v] of Object.entries(env)) if (!v) problems.push(`${k.replace("KOMPOU_", "").toLowerCase()} for notarization`);
  if (s.notaryKey && !exists(s.notaryKey)) problems.push(`the API key ${s.notaryKey}`);
  log.line(`notarization: ${s.notaryKeychainProfile ? `keychain profile ${s.notaryKeychainProfile}` : s.notaryKey ? `API key ${s.notaryKeyId}` : `Apple ID ${s.notaryAppleId} (team ${s.notaryTeamId})`}`);
}

export async function build(ctx) {
  const args = ["porting/build.sh", PRESET];
  if (cahostDir(ctx)) args.push("--cahost-dir", cahostDir(ctx));
  if (ctx.opts.tests === "none") args.push("--skip-tests");
  if (ctx.opts.tests === "minimum") args.push("--minimum-tests");
  await ctx.run("sh", args);
}

export async function packageStep(ctx) {
  const args = ["porting/common/tools/package.mjs", "--build", `build/${PRESET}`, "--out", relative(ctx.repo, outDir(ctx)), "--sign", identity(ctx)];
  if (notarizing(ctx)) args.push("--notarize");
  if (ctx.opts.incomplete) args.push("--incomplete");
  await ctx.run("node", args, { env: notarizing(ctx) ? notaryEnv(ctx.settings) : undefined });
}
export { packageStep as package };

function packages(ctx) {
  const sums = join(outDir(ctx), SUMS);
  if (!exists(sums)) fail(`${relative(ctx.repo, sums)} not found: run the package step`);
  return readFileSync(sums, "utf8").split("\n").filter(Boolean).map((l) => l.split(/\s+\*?/)[1])
    .filter((f) => f.startsWith(`kompou-${ctx.version}-macos-`) && f.endsWith(".dmg"));
}

export async function verify(ctx) {
  const { log } = ctx;
  await ctx.run("shasum", ["-a", "256", "-c", SUMS], { cwd: outDir(ctx) });
  for (const dmg of packages(ctx)) {
    log.line(dmg);
    const image = join(outDir(ctx), dmg);
    const name = dmg.replace(/\.dmg$/, "");
    if (ctx.opts.sign) {
      await ctx.run("codesign", ["--verify", "--strict", image]);
      const d = await ctx.run("codesign", ["-dvv", image], { quiet: true, allowFail: true });
      log.line(`  ${dmg}: ${/^Authority=(.*)$/m.exec(d.out)?.[1] ?? "not signed"}`);
    }
    if (notarizing(ctx)) {
      await ctx.run("xcrun", ["stapler", "validate", image]);
      await ctx.run("spctl", ["--assess", "--type", "open", "--context", "context:primary-signature", "--verbose=2", image]);
    }
    const mount = join(ctx.work, "verify", name);
    rmSync(mount, { recursive: true, force: true });
    mkdirSync(mount, { recursive: true });
    const unmount = await mountImage(ctx, image, mount);
    try {
      const root = join(mount, name);
      const app = join(root, "kompou-gui.app");
      for (const file of [join(root, "bin", "kompou"), join(root, "bin", "esbuild"), app]) {
        if (!exists(file)) continue;
        await ctx.run("codesign", ["--verify", "--strict", ...(file === app ? ["--deep"] : []), file]);
        const d = await ctx.run("codesign", ["-dvv", file], { quiet: true, allowFail: true });
        const authority = /^Authority=(.*)$/m.exec(d.out)?.[1] ?? "ad hoc";
        const runtime = /flags=.*runtime/.test(d.out);
        log.line(`  ${relative(root, file)}: ${authority}${runtime ? ", hardened runtime" : ""}`);
      }
      if (notarizing(ctx) && exists(app)) {
        await ctx.run("xcrun", ["stapler", "validate", app]);
        await ctx.run("spctl", ["--assess", "--type", "execute", "--verbose=2", app]);
      }
    } finally {
      await unmount();
    }
  }
}

// Mounts a disk image read-only, without a Finder window, at mount; returns the function that unmounts it.
// Newer macOS deprecates hdiutil attach and detach -force for diskutil image attach and diskutil eject force, which
// older macOS lacks: diskutil when it has the image verb, hdiutil otherwise. Forced only when a plain unmount fails.
async function mountImage(ctx, image, mount) {
  const quiet = { quiet: true, allowFail: true };
  if (spawnSync("diskutil", ["image", "attach", "--help"], { stdio: "ignore" }).status === 0) {
    await ctx.run("diskutil", ["image", "attach", "--readOnly", "--nobrowse", "--mountPoint", mount, image], { quiet: true });
    return async () => {
      if ((await ctx.run("diskutil", ["eject", mount], quiet)).code !== 0) await ctx.run("diskutil", ["eject", "force", mount], quiet);
    };
  }
  await ctx.run("hdiutil", ["attach", "-nobrowse", "-readonly", "-noautoopen", "-mountpoint", mount, image], { quiet: true });
  return async () => {
    if ((await ctx.run("hdiutil", ["detach", mount], quiet)).code !== 0) await ctx.run("hdiutil", ["detach", mount, "-force"], quiet);
  };
}

export function report(ctx) {
  if (!exists(join(outDir(ctx), SUMS))) return;
  ctx.log.line(`\n${shown(ctx, outDir(ctx))}/:`);
  for (const f of packages(ctx)) ctx.log.line(`  ${f}`);
  ctx.log.line(`  ${SUMS}`);
}
