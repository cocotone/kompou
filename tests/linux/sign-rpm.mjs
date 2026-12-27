// Signs an .rpm with the real gpg and throwaway keys, in one step and with `kompou sign --stage rpm`, and checks the signature with
// gpg: only the signature structure of the package may differ from the unsigned one. What rpm says of such a package:
// tests/linux/install-check-rpm.sh.
//   node sign-rpm.mjs --kompou <kompou> --gpg <gpg> --entry <keys-linux.ts> --out <folder>
// Ends with 77 (skipped) without a gpg that takes the paths of this system.
import { spawnSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";

const options = {};
for (let i = 2; i < process.argv.length; i += 2) options[process.argv[i].slice(2)] = process.argv[i + 1];
const { kompou, gpg, entry, out } = options;
const PASSPHRASE = "correct horse 'battery' staple";
const env = { ...process.env, SOURCE_DATE_EPOCH: "1700000000", KOMPOU_T_GPG: PASSPHRASE };
delete env.KOMPOU_T_GPG_MISSING;

const run = (exe, args) => {
  const r = spawnSync(exe, args, { env, encoding: "utf8" });
  return { code: r.status, text: `${r.stdout ?? ""}${r.stderr ?? ""}${r.error ?? ""}` };
};
const version = gpg ? run(gpg, ["--version"]) : { code: 1 };
if (version.code !== 0 || (process.platform === "win32" && /^Home: \//m.test(version.text))) {
  console.log("skipped: no gpg, or one that belongs to MSYS");
  process.exit(77);
}

let failures = 0;
const check = (ok, what, detail = "") => {
  if (!ok) failures++;
  console.log(`${ok ? "ok  " : "FAIL"} ${what}${ok ? "" : `\n${detail}`}`);
};

/** The parts of an .rpm, and the entries of its signature structure: tag -> { type, offset, count }. */
function parts(file) {
  const rpm = readFileSync(file);
  const structure = (at) => ({ count: rpm.readUInt32BE(at + 8), end: at + 16 + 16 * rpm.readUInt32BE(at + 8) + rpm.readUInt32BE(at + 12) });
  const first = structure(96);
  const start = Math.ceil(first.end / 8) * 8;
  const tags = new Map();
  for (let i = 0; i < first.count; i++) {
    const at = 112 + 16 * i;
    const offset = 112 + 16 * first.count + rpm.readUInt32BE(at + 8);
    tags.set(rpm.readUInt32BE(at), rpm.subarray(offset, offset + rpm.readUInt32BE(at + 12)));
  }
  return { lead: rpm.subarray(0, 96), tags, header: rpm.subarray(start, structure(start).end), rest: rpm.subarray(start) };
}

rmSync(out, { recursive: true, force: true });
mkdirSync(out, { recursive: true });
// A short path: gpg-agent has its socket there, and the path of a socket has about 100 characters at most.
const home = mkdtempSync(join(tmpdir(), "kgpg-"));
try {
  const unsigned = join(out, "unsigned.rpm");
  const built = run(kompou, ["build", entry, "--target", "rpm", "-o", unsigned]);
  check(built.code === 0, "the unsigned package", built.text);
  const plain = parts(unsigned);

  for (const [name, algorithm, tag, passphrase] of [["rsa", "rsa3072", 268, true], ["ed25519", "ed25519", 267, false], ["p384", "nistp384", 267, false]]) {
    const made = run(gpg, ["--homedir", home, "--batch", "--pinentry-mode", "loopback", "--passphrase", passphrase ? PASSPHRASE : "",
      "--quick-generate-key", `Kompou test ${name}`, algorithm, "sign", "never"]);
    if (made.code !== 0) throw new Error(`gpg made no ${algorithm} key:\n${made.text}`);
    const key = /^fpr:+([0-9A-F]+):/m.exec(run(gpg, ["--homedir", home, "--batch", "--with-colons", "--list-keys", `Kompou test ${name}`]).text)[1];
    const config = join(out, `${name}.json`);
    writeFileSync(config, JSON.stringify({ signer: "gpg", gpg: { path: gpg, key, homedir: home, ...(passphrase ? { passphraseEnv: "KOMPOU_T_GPG" } : {}) } }));

    const oneStep = join(out, `${name}.rpm`);
    const build = run(kompou, ["build", entry, "--target", "rpm", "-o", oneStep, "--signing", config]);
    check(build.code === 0 && !/KOMPOU\d/.test(build.text), `${name}: kompou build --signing`, build.text);
    check(!build.text.includes(PASSPHRASE), `${name}: the passphrase is not in the output`);
    const later = join(out, `${name}-later.rpm`);
    copyFileSync(unsigned, later);
    const sign = run(kompou, ["sign", "--stage", "rpm", later, "--signing", config]);
    check(sign.code === 0 && !/KOMPOU\d/.test(sign.text), `${name}: kompou sign --stage rpm`, sign.text);

    for (const file of [oneStep, later]) {
      if (!existsSync(file)) continue;
      const p = parts(file);
      check(p.lead.equals(plain.lead) && p.rest.equals(plain.rest), `${name}: the header and the payload are those of the unsigned package`);
      check([...p.tags.keys()].filter((t) => !plain.tags.has(t)).join() === String(tag), `${name}: the signature has the tag ${tag}`, [...p.tags.keys()].join());
      const signature = join(out, "header.sig"), header = join(out, "header");
      writeFileSync(signature, p.tags.get(tag) ?? "");
      writeFileSync(header, p.header);
      const verified = run(gpg, ["--homedir", home, "--batch", "--status-fd", "1", "--verify", signature, header]);
      check(verified.text.includes(`VALIDSIG ${key}`), `${name}: gpg finds the signature good`, verified.text);
    }
    const again = run(kompou, ["sign", "--stage", "rpm", later, "--signing", config]);
    check(again.code !== 0 && again.text.includes("KOMPOU0421"), `${name}: a signed package is refused`, again.text);
  }

  // What fails leaves no package that looks finished.
  const refused = (what, gpgKeys, code) => {
    const config = join(out, "refused.json"), file = join(out, "refused.rpm");
    writeFileSync(config, JSON.stringify({ signer: "gpg", gpg: { path: gpg, homedir: home, ...gpgKeys } }));
    const r = run(kompou, ["build", entry, "--target", "rpm", "-o", file, "--signing", config]);
    check(r.code !== 0 && r.text.includes(code) && !existsSync(file), `${what}: ${code}, and no package`, r.text);
  };
  refused("a key that gpg does not have", { key: "0000000000000000000000000000000000000000" }, "KOMPOU0409");
  refused("a variable that is not set", { key: "Kompou test rsa", passphraseEnv: "KOMPOU_T_GPG_MISSING" }, "KOMPOU0406");
  const damaged = join(out, "damaged.rpm");
  const bytes = readFileSync(unsigned);
  bytes[bytes.length - plain.rest.length + 40] ^= 1;  // in the header
  writeFileSync(damaged, bytes);
  const r = run(kompou, ["sign", "--stage", "rpm", damaged, "--signing", join(out, "ed25519.json")]);
  check(r.code !== 0 && r.text.includes("KOMPOU0428") && readFileSync(damaged).equals(bytes), "a damaged package: KOMPOU0428, and unchanged", r.text);
} finally {
  // Ends the gpg-agent that gpg started for this keyring.
  run(gpg.replace(/gpg(\.exe)?$/i, "gpgconf$1"), ["--homedir", home, "--kill", "all"]);
  rmSync(home, { recursive: true, force: true });
}
console.log(failures ? `${failures} failure(s)` : "all ok");
process.exit(failures ? 1 : 0);
