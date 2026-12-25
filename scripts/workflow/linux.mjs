// The Linux steps of the local release workflow (scripts/workflow-linux.sh):
//   build    sh porting/build.sh linux-rust --cahost-dir <dir>: kompou and kompou-gui with this system's glibc, GTK 3
//            and WebKitGTK 4.1, with the CA hosts of a Windows build, and the tests
//   package  porting/common/tools/package.mjs --deb --rpm: .out/porting/kompou-<version>-linux-<arch>-gui.tar.gz,
//            kompou_<version>_<amd64|arm64>.deb and kompou-<version>-1.<x86_64|aarch64>.rpm, and SHA256SUMS-linux.txt
//   sign     the .rpm signed with GPG (porting/linux/common/sign-rpm.sh) and its checksum written again, then detached
//            signatures (<file>.asc) of SHA256SUMS-linux.txt and of every package it lists
//   verify   SHA256SUMS-linux.txt and the signatures
// The packages depend on the libraries of the system they are built on (dpkg-shlibdeps, rpmbuild): the release builds them on
// Ubuntu 22.04, the oldest system they are for (.github/workflows/release-linux.yml). The static CLI-only tar.gz of
// the release (musl, in Alpine) is not made here.
import { createHash } from "node:crypto";
import { readFileSync, writeFileSync } from "node:fs";
import { join, relative } from "node:path";
import { exists, fail, shown, which } from "./lib.mjs";

export const steps = ["build", "package", "sign", "verify"];
// The steps that need the settings file when signing.
export const signedSteps = ["sign", "verify"];
export const describe = `  build    sh porting/build.sh linux-rust --cahost-dir <dir> (kompou, kompou-gui, tests)
  package  porting/common/tools/package.mjs --deb --rpm: the -gui tar.gz, the .deb and the .rpm in .out/porting/
  sign     rpmsign: the .rpm; gpg --detach-sign: <file>.asc for SHA256SUMS-linux.txt and each package
  verify   SHA256SUMS-linux.txt and the .asc signatures`;

const PRESET = "linux-rust";
// The checksums of the packages, under the name the release publishes them (package.mjs writes it).
const SUMS = "SHA256SUMS-linux.txt";
const outDir = (ctx) => ctx.opts.out ?? join(ctx.repo, ".out", "porting");
const CAHOSTS = ["x64", "x86", "arm64"].map((a) => `kompou-cahost-${a}.dll`);
const cahostDir = (ctx) => ctx.opts.cahostDir ?? ctx.settings.cahostDir ?? null;
const deb = (ctx) => ctx.settings.deb !== false;
const rpm = (ctx) => ctx.settings.rpm !== false;

export async function doctor(ctx, problems) {
  const { log, settings: s, steps, opts } = ctx;
  if (steps.includes("build")) {
    for (const tool of ["cmake", "npm", "node", "rustup", "pkg-config"]) if (!which(tool)) problems.push(`${tool} is not on PATH`);
    const gui = await ctx.run("pkg-config", ["--exists", "gtk+-3.0", "webkit2gtk-4.1"], { quiet: true, allowFail: true }).catch(() => ({ code: 1 }));
    if (gui.code !== 0) problems.push("the GTK 3 and WebKitGTK 4.1 development files (Debian / Ubuntu: apt install libgtk-3-dev libwebkit2gtk-4.1-dev)");
  }
  if (steps.includes("build") || opts.doctor) {
    const dir = cahostDir(ctx);
    if (dir) {
      const missing = CAHOSTS.filter((f) => !exists(join(dir, f)));
      if (missing.length) problems.push(`${missing.join(", ")} in ${dir}`);
      else log.line(`CA hosts: ${dir}`);
    } else if (!opts.incomplete) {
      problems.push("the CA hosts of a Windows build: linux.cahostDir in the settings, or --cahost-dir (--incomplete packages without them)");
    }
  }
  if (steps.includes("package") && deb(ctx)) {
    for (const tool of ["dpkg-deb", "dpkg-shlibdeps"]) if (!which(tool)) problems.push(`${tool} (apt install dpkg-dev), or linux.deb false`);
    log.line(`.deb: Maintainer ${s.debMaintainer ?? "(package.mjs's default)"}`);
  }
  if (steps.includes("package") && rpm(ctx)) {
    if (!which("rpmbuild")) problems.push("rpmbuild (apt install rpm), or linux.rpm false");
    log.line(`.rpm: Packager ${s.rpmPackager ?? "(none)"}`);
  }
  if (!opts.sign) {
    log.line("signing: off (--no-sign)");
    return;
  }
  if (!steps.includes("sign") && !steps.includes("verify") && !opts.doctor) return;
  if (!which("gpg")) {
    problems.push("gpg");
    return;
  }
  if (!s.gpgKey) {
    problems.push("linux.gpgKey (the key ID or fingerprint to sign with), or --no-sign");
    return;
  }
  if (steps.includes("sign") && rpm(ctx)) {
    for (const tool of ["rpmsign", "rpmkeys"]) if (!which(tool)) problems.push(`${tool} (apt install rpm), or linux.rpm false`);
  }
  const r = await ctx.run("gpg", ["--batch", "--list-secret-keys", "--with-colons", s.gpgKey], { quiet: true, allowFail: true });
  if (r.code !== 0) problems.push(`the secret key ${s.gpgKey} (gpg --list-secret-keys)`);
  else log.line(`GPG key: ${/^uid:[^:]*:[^:]*:[^:]*:[^:]*:[^:]*:[^:]*:[^:]*:[^:]*:([^:]*)/m.exec(r.out)?.[1] ?? s.gpgKey}`);
}

export async function build(ctx) {
  const args = ["porting/build.sh", PRESET];
  if (cahostDir(ctx)) args.push("--cahost-dir", cahostDir(ctx));
  if (ctx.opts.tests === "none") args.push("--skip-tests");
  if (ctx.opts.tests === "minimum") args.push("--minimum-tests");
  await ctx.run("sh", args);
}

export async function packageStep(ctx) {
  const args = ["porting/common/tools/package.mjs", "--build", `build/${PRESET}`, "--out", relative(ctx.repo, outDir(ctx))];
  if (deb(ctx)) args.push("--deb");
  if (rpm(ctx)) args.push("--rpm");
  if (ctx.opts.incomplete) args.push("--incomplete");
  const { debMaintainer, rpmPackager } = ctx.settings;
  await ctx.run("node", args, { env: {
    ...(debMaintainer ? { KOMPOU_DEB_MAINTAINER: debMaintainer } : {}),
    ...(rpmPackager ? { KOMPOU_RPM_PACKAGER: rpmPackager } : {}),
  } });
}
export { packageStep as package };

// The Linux packages of this version that SHA256SUMS-linux.txt lists.
function packages(ctx) {
  const sums = join(outDir(ctx), SUMS);
  if (!exists(sums)) fail(`${relative(ctx.repo, sums)} not found: run the package step`);
  return readFileSync(sums, "utf8").split("\n").filter(Boolean).map((l) => l.split(/\s+\*?/)[1])
    .filter((f) => f.startsWith(`kompou-${ctx.version}-linux-`) || f.startsWith(`kompou_${ctx.version}`) ||
      (f.startsWith(`kompou-${ctx.version}`) && f.endsWith(".rpm")));
}

// The .rpm packages signed with the key, and checked with its public key; their lines of SHA256SUMS-linux.txt after it.
async function signRpms(ctx, rpms) {
  const { settings: s } = ctx;
  const publicKey = join(ctx.work, "gpg-public-key.asc");
  await ctx.run("gpg", ["--batch", "--yes", "--armor", "--output", publicKey, "--export", s.gpgKey]);
  await ctx.run("sh", [join(ctx.repo, "porting", "linux", "common", "sign-rpm.sh"), s.gpgKey, publicKey, ...rpms],
    { cwd: outDir(ctx), input: s.gpgPassphrase != null ? `${s.gpgPassphrase}\n` : undefined });
  const sums = join(outDir(ctx), SUMS);
  const lines = readFileSync(sums, "utf8").split("\n").map((l) => {
    const f = l.split(/\s+\*?/)[1];
    return rpms.includes(f) ? `${createHash("sha256").update(readFileSync(join(outDir(ctx), f))).digest("hex")}  ${f}` : l;
  });
  writeFileSync(sums, lines.join("\n"));
}

export async function sign(ctx) {
  const { settings: s } = ctx;
  const rpms = packages(ctx).filter((f) => f.endsWith(".rpm"));
  if (rpms.length) await signRpms(ctx, rpms);
  const passphrase = s.gpgPassphrase != null ? ["--pinentry-mode", "loopback", "--passphrase-fd", "0"] : [];
  for (const f of [SUMS, ...packages(ctx)]) {
    await ctx.run("gpg", ["--batch", "--yes", ...passphrase, "--local-user", s.gpgKey, "--armor", "--detach-sign", "--output", `${f}.asc`, f],
      { cwd: outDir(ctx), input: s.gpgPassphrase != null ? `${s.gpgPassphrase}\n` : undefined });
    ctx.log.line(`  ${f}.asc`);
  }
}

export async function verify(ctx) {
  await ctx.run("sha256sum", ["-c", SUMS], { cwd: outDir(ctx) });
  if (!ctx.opts.sign) return;
  for (const f of [SUMS, ...packages(ctx)]) {
    if (!exists(join(outDir(ctx), `${f}.asc`))) fail(`${f}.asc not found: run the sign step`);
    await ctx.run("gpg", ["--batch", "--verify", `${f}.asc`, f], { cwd: outDir(ctx) });
  }
}

export function report(ctx) {
  if (!exists(join(outDir(ctx), SUMS))) return;
  ctx.log.line(`\n${shown(ctx, outDir(ctx))}/:`);
  for (const f of [SUMS, ...packages(ctx)]) {
    ctx.log.line(`  ${f}${exists(join(outDir(ctx), `${f}.asc`)) ? `  (+ ${f}.asc)` : ""}`);
  }
}
