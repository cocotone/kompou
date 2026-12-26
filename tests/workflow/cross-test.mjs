// Checks which names of a producer the cross test takes from a meta.json (readMeta of scripts/test/cross.mjs): fetch
// replaces the folder of that name in <cross dir> with what it downloaded, so a name must not lead out of it.
//
//   node tests/workflow/cross-test.mjs
//
// test.yml runs it in the windows job, at both levels, after cahosts-test.mjs.
import assert from "node:assert/strict";
import { mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { readMeta } from "../../scripts/test/cross.mjs";

const dir = mkdtempSync(join(tmpdir(), "kompou-cross-test-"));
const file = join(dir, "meta.json");
try {
  for (const name of ["windows-x64", "macos-arm64", "linux-x64-gcc_13"]) {
    writeFileSync(file, JSON.stringify({ name, os: "x" }));
    assert.equal(readMeta(file).name, name);
    console.log(`ok: ${name}`);
  }
  for (const name of ["..", "../windows-x64", "a/b", "a\\b", "/tmp", "C:", ".check-x", "-x", "", "a\n", undefined, null, 1, ["a"]]) {
    writeFileSync(file, JSON.stringify({ name }));
    assert.throws(() => readMeta(file), /producer's name/, JSON.stringify(name));
    console.log(`ok: refused ${JSON.stringify(name)}`);
  }
} finally {
  rmSync(dir, { recursive: true, force: true });
}
