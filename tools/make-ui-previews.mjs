// Regenerates the dialog pictures in docs/images/ui from the UI showcase packages.
//
//   node tools/make-ui-previews.mjs [path/to/kompou.exe]
//
// Every package in examples/ui-showcase is built, then `kompou preview` renders the dialogs listed
// below to docs/images/ui/<package>/<Dialog>[.<state>].svg. The pictures follow the real dialogs
// closely (see docs/ui.md, "Previewing dialogs").
import { execFileSync } from "node:child_process";
import { copyFileSync, existsSync, mkdirSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const kompou = process.argv[2] ?? join(root, "build", "x64", "src", "Release", "kompou.exe");
const out = join(root, "docs", "images", "ui");

/** package -> state -> dialogs */
const pictures = {
  simple: { install: ["WelcomeLicenseDlg", "ProgressDlg", "ExitDlg"] },
  folder: { install: ["WelcomeDlg", "FolderDlg", "BrowseDlg", "VerifyReadyDlg"] },
  features: { install: ["CustomizeDlg"] },
  "setup-type": {
    install: [
      "WelcomeDlg", "LicenseDlg", "SetupTypeDlg", "CustomizeDlg", "DiskCostDlg", "VerifyReadyDlg", "PrepareDlg",
      "ProgressDlg", "ExitDlg", "UserExitDlg", "FatalErrorDlg", "CancelDlg", "ErrorDlg", "WaitForCostingDlg",
      "FilesInUse", "MsiRMFilesInUse", "OutOfDiskDlg", "OutOfRbDiskDlg",
    ],
    change: ["MaintenanceWelcomeDlg", "MaintenanceTypeDlg"],
    repair: ["VerifyReadyDlg", "ProgressDlg"],
    remove: ["VerifyReadyDlg", "ProgressDlg"],
    resume: ["ResumeDlg"],
  },
  scope: { install: ["ScopeDlg", "FolderDlg", "VerifyReadyDlg"] },
  pages: { install: ["EditionDlg", "ConnectionDlg"] },
  japanese: { install: ["WelcomeDlg", "LicenseDlg", "SetupTypeDlg", "CustomizeDlg", "ProgressDlg", "ExitDlg"] },
  branded: { install: ["WelcomeDlg", "LicenseDlg", "FolderDlg", "ExitDlg"] },
};

const work = mkdtempSync(join(tmpdir(), "kompou-ui-previews-"));
try {
  for (const [pkg, states] of Object.entries(pictures)) {
    const msi = join(work, `${pkg}.msi`);
    execFileSync(kompou, ["build", join(root, "examples", "ui-showcase", `${pkg}.ts`), "-o", msi], { stdio: "inherit" });
    for (const [state, dialogs] of Object.entries(states)) {
      const dir = join(work, `${pkg}-${state}`);
      execFileSync(kompou, ["preview", msi, "-o", dir, "--state", state, ...dialogs.flatMap((d) => ["--dialog", d])], {
        stdio: "inherit",
      });
      mkdirSync(join(out, pkg), { recursive: true });
      for (const d of dialogs) {
        const from = join(dir, `${d}.svg`);
        const to = join(out, pkg, state === "install" ? `${d}.svg` : `${d}.${state}.svg`);
        // Leave unchanged pictures alone (git checks them out with CRLF; kompou writes LF).
        const text = (p) => (existsSync(p) ? readFileSync(p, "utf8").replace(/\r\n/g, "\n") : null);
        if (text(from) !== text(to)) copyFileSync(from, to);
      }
    }
  }
  console.log(`dialog pictures written to ${out}`);
} finally {
  rmSync(work, { recursive: true, force: true });
}
