// Checks which artifacts --fetch-cahosts takes the custom action hosts from (ownArtifacts of scripts/workflow/cahosts.mjs),
// with made-up answers of GitHub's API: those of the repository's own branches, newest first; not those of a fork's pull
// request, which the API lists with the others, nor expired ones, nor ones that do not say where they are from.
//
//   node tests/workflow/cahosts-test.mjs
//
// test.yml runs it in the windows job, at both levels, after cmake-version-test.sh.
import assert from "node:assert/strict";
import { ownArtifacts } from "../../scripts/workflow/cahosts.mjs";

const REPOSITORY = 100;
const FORK = 200;
const artifact = (id, day, run, expired = false) =>
  ({ id, expired, created_at: `2026-01-${day}T00:00:00Z`, workflow_run: run });
const own = { id: 1, repository_id: REPOSITORY, head_repository_id: REPOSITORY };

function check(what, artifacts, expected) {
  assert.deepEqual(ownArtifacts(artifacts).map((a) => a.id), expected, what);
  console.log(`ok: ${what}`);
}

check("the repository's own, newest first", [artifact(1, "01", own), artifact(2, "03", own), artifact(3, "02", own)], [2, 3, 1]);
check("a newer one of a fork", [artifact(1, "01", own),
  artifact(2, "02", { id: 2, repository_id: REPOSITORY, head_repository_id: FORK })], [1]);
check("an expired one", [artifact(1, "01", own), artifact(2, "02", own, true)], [1]);
check("no run, or a run without its repositories", [artifact(1, "01", undefined), artifact(2, "02", null), artifact(3, "03", {}),
  artifact(4, "04", { id: 4, repository_id: REPOSITORY, head_repository_id: null })], []);
