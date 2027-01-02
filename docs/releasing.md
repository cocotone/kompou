# Releasing

How a release is made on GitHub Actions, and how the signing certificates and passwords are given
to the workflows. To make the same packages on your own machine, see
[Local signed releases](build.md#local-signed-releases). The Windows and macOS workflows run the same scripts;
release-linux.yml runs the build, packaging and signing steps itself, since it also builds in Alpine.

- [The workflows](#the-workflows)
- [Making a release](#making-a-release)
- [The jobs](#the-jobs)
- [The actions of the workflows](#the-actions-of-the-workflows)
- [How signing works](#how-signing-works)
- [Without secrets](#without-secrets)
- [The signing environments](#the-signing-environments)
- [Setting a secret](#setting-a-secret)
- [Windows: Azure Artifact Signing or KOMPOU_WINDOWS_*](#windows-azure-artifact-signing-or-kompou_windows_)
- [macOS: KOMPOU_MACOS_* and KOMPOU_NOTARY_*](#macos-kompou_macos_-and-kompou_notary_)
- [Linux: KOMPOU_GPG_*](#linux-kompou_gpg_)
- [How the secrets are handled](#how-the-secrets-are-handled)
- [Checking a release](#checking-a-release)

## The workflows

The test and release workflows run only when started by hand (Actions tab → the workflow → Run
workflow); pages.yml also runs by itself when `site/` changes on main. The test workflows (test.yml,
macos-pkg.yml, macos-import.yml, linux-pkg.yml) never publish anything; the release workflows write to the GitHub release of a tag,
and the install scripts read from it.

![What starts each workflow, which workflows it calls, and where its results go](images/workflows.svg)

| Workflow | Started with | What it does | Signing |
| -------- | ------------ | ------------ | ------- |
| [test.yml](../.github/workflows/test.yml) | any branch, the level `minimum` or `full` | builds and tests kompou on Windows, macOS and Linux, and runs the cross test: the packages each OS writes are read, validated and installed on the others ([build.md](build.md#tests)) | none |
| [macos-pkg.yml](../.github/workflows/macos-pkg.yml) | any branch (test.yml calls it at the level `full`) | checks the `.pkg` and `.dmg` files with readers that are not kompou's and with Apple's installer ([macos.md](macos.md#how-the-packages-are-checked)) | Developer ID, only when started on its own |
| [macos-import.yml](../.github/workflows/macos-import.yml) | any branch (no other workflow calls it) | builds kompou with the experimental import of `.pkg` and `.dmg` files, and tests it on Windows, macOS and Linux ([macos.md](macos.md#enabling-the-import)) | none |
| [linux-pkg.yml](../.github/workflows/linux-pkg.yml) | any branch (no other workflow calls it) | builds kompou with the experimental Linux targets, compares the `.deb` and `.rpm` files of every OS, and installs them on Debian, Ubuntu, Fedora, AlmaLinux and openSUSE ([linux.md](linux.md#working-on-the-linux-targets)) | none |
| [release.yml](../.github/workflows/release.yml) | main, the version and the tests | the release of every OS in one run: calls the three workflows below at the same time, and builds the custom action hosts once for macOS and Linux | (in the three) |
| [release-windows.yml](../.github/workflows/release-windows.yml) | main, the version and the tests (or release.yml) | the Windows zips and `SHA256SUMS-windows.txt`, signed and checked, to the release of the tag `v<version>` | Authenticode |
| [release-macos.yml](../.github/workflows/release-macos.yml) | the same | the `.dmg` and `SHA256SUMS-macos.txt` | Developer ID and notarization |
| [release-linux.yml](../.github/workflows/release-linux.yml) | the same | the `.tar.gz`, `.deb` and `.rpm` packages, `SHA256SUMS-linux.txt` | GPG (the `.rpm`, and `.asc`) |
| [e2e-producer-consumer.yml](../.github/workflows/e2e-producer-consumer.yml) | the version (default: the latest release) | the end-to-end test of a published release: kompou installed by the install scripts builds installers on Windows, macOS and Linux, which runners without kompou install and remove ([build.md](build.md#the-end-to-end-test)) | checks that kompou is signed |
| [e2e-package-managers.yml](../.github/workflows/e2e-package-managers.yml) | any branch | installs the published Kompou with winget and Homebrew, builds with it and removes it ([build.md](build.md#winget-and-homebrew)) | checks that kompou is signed |
| [cahosts.yml](../.github/workflows/cahosts.yml) | (called by test.yml, release.yml, release-macos.yml and release-linux.yml) | builds the three custom action hosts that the macOS and Linux builds embed, and checks the tables of `porting/common/data` against Windows (the font widths, tens of minutes, only with the input `font-tables`) | |
| [pages.yml](../.github/workflows/pages.yml) | a push to main that changes `site/`, or by hand | publishes `site/` to GitHub Pages | none |

The release is split by OS so that one OS can be made again without the others: a macOS runner that
could not be had, or a signing that failed, costs only that OS's run. release.yml is the usual way to
start all three; each of the three can also be started on its own.

The release workflows:

- **They run main's workflow files.** They refuse to run from another branch, so the workflow that
  receives the secrets is the reviewed one.
- **The commit.** When the tag `v<version>` exists, its commit is built. Otherwise, when the draft
  release `v<version>` exists (an earlier run made it), its commit is built, so that every OS of one
  release is built from the same commit even after main has moved. Otherwise the commit of main that
  the run started on is built.
  Either way the commit's `CMakeLists.txt` must say `project(kompou VERSION <version>)`. Commits from
  before these workflows (without `scripts/workflow-*`, `.github/actions/wait-artifact` or
  `tests/smoke/arm64-zip.ps1`, or whose `tools/package-release.ps1` still writes `SHA256SUMS.txt`, or
  whose `wait-artifact` still downloads the artifact itself) cannot be released with them, nor built again
  without `publish`. A version before 1.4.0 whose `package.mjs` has no `--rpm` is released without `.rpm`
  packages: `linux-rpm` is skipped, and the other jobs leave the `.rpm` out. From 1.4.0 on, a commit without it
  stops the run.
- **The tests.** The input `tests` is `smoke` by default: the builds run no ctest, and the run
  requires a successful run of test.yml at the level `full` on the same commit. release-macos.yml
  requires **Test (full)** with the macOS jobs; release-windows.yml and release-linux.yml also accept
  **Test (full, without macOS)** (test.yml with `macos` off), so that Windows and Linux can be
  uploaded to the draft while no macOS runner can be had. A run with `large-packages` off (**Test (full, without
  large packages)**, without the large package test of macos-pkg.yml) is not accepted. The checks of
  the packages themselves still run: the ARM64 zip on an Arm64 runner, the signatures, the static
  Linux programs outside Alpine, the `.deb` on five systems, the `.rpm` on two Fedora releases.
  `minimum` runs `ctest -L minimum` in each build
  ([tests/minimum-tests.txt](../tests/minimum-tests.txt)), and `full` every test; both take longer
  and need no earlier run of test.yml.
- **The approvals.** The jobs that sign name an environment (`signing-windows`, `signing-macos`,
  `signing-linux`), and ask for their approval when they are reached, right after the first job of
  their workflow. Called by release.yml, the three ask a few minutes apart; those pending at the same
  time can be approved in one review ([The signing environments](#the-signing-environments)).
- **Publishing.** With `publish` (the default), each workflow's `publish` job uploads that OS's files
  to the draft release once its other jobs have passed, replacing files of the same name. When there is
  no release, it creates a draft release with generated notes on the commit (release.yml creates it
  before the three start). The draft is published, which creates the tag, when the three checksum files
  (`SHA256SUMS-windows.txt`, `SHA256SUMS-macos.txt`, `SHA256SUMS-linux.txt`) are on it: whichever OS uploads
  last publishes it. Each job uploads its checksum file after its other files, so that the draft is not
  published while files are still being uploaded. Without `publish`, the files are only artifacts of the run
  (`release-windows`, `release-macos`, `release-linux`).
- **A published release does not change.** A run with `publish` stops in `prepare` when `v<version>`
  is published already: a fix is a new version. Without `publish` the run goes on, and builds the
  tag's commit. So that GitHub refuses changes too, turn on **Settings → General → Releases → Enable
  release immutability**
  ([immutable releases](https://docs.github.com/en/code-security/concepts/supply-chain-security/immutable-releases)):
  the files and the tag of the releases published from then on are locked; the title and the notes can
  still be edited.
- **The install scripts read these files.** [install.ps1](../install.ps1) and [install.sh](../install.sh)
  ([install.md](install.md)) install the release that `releases/latest` leads to, and expect its files
  under these names:
  - `kompou-<version>-win-<cpu>.zip` with `SHA256SUMS-windows.txt` (install.ps1 falls back to
    `SHA256SUMS.txt`, the name in 1.3.0 and earlier);
  - `kompou-<version>-macos-universal.dmg` with `SHA256SUMS-macos.txt` (install.sh falls back to the
    `.zip` of releases before the disk image);
  - `kompou-<version>-linux-<cpu>.tar.gz` with `SHA256SUMS-linux.txt`.

  Renaming them breaks the scripts, and the check for updates of kompou-gui, which looks for the package of its system by name
  (`updates.packages` in `src/gui/web/app.js`). The local scripts write the same names
  ([Local signed releases](build.md#local-signed-releases)).

## Making a release

![The draft release: created by the first workflow, filled by each OS, published when the three checksum files are on it](images/release-draft.svg)

1. Set the version with `scripts/bump-version.bat` (macOS, Linux: `scripts/bump-version.sh`) ([build.md](build.md#who-runs-what)) and merge it to main.
2. Run **Test** on main with the level `full`: `gh workflow run test.yml --ref main -f level=full`. It
   has to pass. It also runs macos-pkg.yml without its signing jobs; to check the `.pkg` and `.dmg`
   files signed with the Developer ID too, run **macOS packages** (macos-pkg.yml) on main as well.
3. Run **Release** on main with that version: `gh workflow run release.yml --ref main -f version=<version>`.
   Approve the three environments when the run asks. An OS without its signing secrets stops the run unless
   its `allow-unsigned` input is on ([Without secrets](#without-secrets)).
4. Check the release: [Checking a release](#checking-a-release).

The release stays a draft until the files of all three OSes are on it, so the install scripts never
meet a release without the package of their system. A user who pins a version (`--version`,
`KOMPOU_VERSION`) is not affected by a new release.

When a job fails, the `publish` job of its OS does not run; the other OSes have still uploaded their
files to the draft. Either **Re-run failed jobs** of the run (the artifacts of the jobs that passed
stay, and the custom action hosts are not built again), or run that OS's workflow on its own with the
same version: `gh workflow run release-macos.yml --ref main -f version=<version>`. It builds the
draft's commit, and publishes the release when it has passed.

When no macOS runner can be had for a while: run Test with `macos` off
(`gh workflow run test.yml --ref main -f level=full -f macos=false`), then release-windows.yml and
release-linux.yml on their own, and release-macos.yml later. The release stays a draft until
release-macos.yml has passed: files cannot be added to a published release.

## The jobs

![The jobs of release.yml: the custom action hosts built once, the jobs of each OS, and what each publish job uploads to the draft](images/release-flow.svg)

The jobs of each workflow start right after its `prepare`, at the same time; only `windows-arm64`,
`linux-deb`, `linux-rpm`, `linux-sign` (for its files, not its approval) and `publish` wait for others. A release
takes as long as its longest job, not the sum of them.

- **prepare** ([.github/actions/release-prepare](../.github/actions/release-prepare/action.yml)) checks
  the trigger and the version, finds the commit, and with `tests` `smoke` the run of test.yml. In
  release.yml it also creates the draft release.
- **cahosts** (cahosts.yml; `cahosts-macos` and `cahosts-linux` when those workflows are started on
  their own) builds the three custom action hosts with MSVC and uploads them as soon as they are built
  (artifact `cahost`). It then makes the tables of `porting/common/data` again on Windows; when they
  agree with the committed ones it uploads the artifact `tables-checked`, which the `publish` jobs of
  macOS and Linux wait for, so a difference stops their release. The font width tables take tens of
  minutes, so they are made again only with `font-tables` (off by default); otherwise the committed
  ones go into the packages as they are.
- **windows** (release-windows.yml) runs `scripts\workflow-windows.bat` twice: `--only build` builds
  x64, x86 and ARM64 with every custom action host (with the tests of `tests`), and `--skip build`
  signs, packages and verifies with the certificate. **windows-arm64** runs the ARM64 `kompou.exe` of
  the signed zip on an Arm64 runner ([tests/smoke/arm64-zip.ps1](../tests/smoke/arm64-zip.ps1)).
- **macos** (release-macos.yml) builds `macos-universal` while the custom action hosts are being
  built, then again with them (only what embeds them is built again), then
  `scripts/workflow-macos.sh --skip build` signs, notarizes, staples and verifies.
- **linux** (release-linux.yml) builds the static packages in Alpine and runs them on Ubuntu.
- **linux-gui** builds the `-gui` tar.gz, the `.deb` and the `.rpm` on Ubuntu 22.04, the oldest system
  they are for, the same way as macos: first without the custom action hosts.
- **linux-deb** installs the `.deb` with apt on Ubuntu 24.04 (x64, Arm64), Ubuntu 26.04, Debian 12 and
  Debian 13.
- **linux-rpm** installs the `.rpm` with dnf in Docker on Fedora 44 (x64) and Fedora 45 (x64, Arm64),
  runs it and removes it; it takes the package before it is signed. Change its Fedora releases, and those
  that [platforms.md](platforms.md#requirements-and-packages) names, when Fedora's support of one ends or a
  new one comes out.
- **linux-sign** signs the `.rpm` packages, then writes `SHA256SUMS-linux.txt` and the `.asc` signatures,
  when the packages of the four builds are there.
- **publish** ([.github/actions/release-publish](../.github/actions/release-publish/action.yml))
  uploads that OS's files, and publishes the draft when the other OSes' are there. Before the upload,
  `actions/attest` makes an [attestation](https://docs.github.com/en/actions/concepts/security/artifact-attestations)
  of each file: a signed record that this workflow made it, kept by GitHub and in Sigstore's public log.
  When that fails, nothing is uploaded and the release stays a draft.

The macOS and Linux jobs wait for the custom action hosts with
[.github/actions/wait-artifact](../.github/actions/wait-artifact/action.yml) rather than `needs:`, so
that they do not wait for the whole cahosts job. No build cache is used: what is released is built
from the commit alone.

## The actions of the workflows

The workflows name each action by its full version (`actions/checkout@v7.0.1`), and
[.github/workflows/actions.lock](../.github/workflows/actions.lock), a
[workflow lockfile](https://docs.github.com/en/actions/concepts/security/workflow-dependency-lockfiles),
holds the commit of each, and of the actions that these use themselves. GitHub runs the locked commits, so
moving a tag to other code does not change what the workflows run.

- **Updates.** Once a month Dependabot ([.github/dependabot.yml](../.github/dependabot.yml)) opens one
  pull request with the new versions and their entries in `actions.lock`. A version waits 7 days after
  its release. No test starts by itself: run **Test (full)** on the branch of the pull request, or on
  main before the next release. The release workflows run only from main, so when an action they use
  has changed, run release.yml with `publish` off once before the release.
- **Changing a workflow.** After adding, removing or changing a `uses:`, update the lockfile with the
  [GitHub CLI](https://cli.github.com/) and its extension, and commit it with the workflow. Do not edit
  the lockfile by hand.

  ```console
  $ gh extension install github/gh-actions-lock
  $ gh actions-lock
  $ gh actions-lock --verify
  ```

  The message `Cannot follow … workspace-local actions` is expected: it names the actions of
  `.github/actions`.
- **The Alpine image.** The static Linux programs are built in the Docker image `alpine`, which
  release-linux.yml, test.yml and macos-pkg.yml name by its digest (`alpine:3.22@sha256:…`), so that the
  tests and the release use the same image. Dependabot does not read it there. To take a newer one, put the
  first `Digest:` that this prints (the one of all CPUs) into the three files, and run **Test (full)**:

  ```console
  $ docker buildx imagetools inspect alpine:3.22
  ```

  The packages that `build-static.sh` installs in it come from Alpine's repository at the time of the run. The
  other images (Ubuntu, Debian, Fedora) only install and run the packages, and are used by their tags.
- **Local actions.** The actions of `.github/actions` must not use other actions: the lockfile cannot
  cover those, and the job would fail at that step. The job uses them itself, as it does
  `actions/download-artifact` after `wait-artifact`.

## How signing works

![Signing in the release workflows: from the secrets to the signed files, and what happens without them](images/release-signing.svg)

Each workflow takes its secrets in one step, writes them where the signing tool reads them (a `.pfx`
in `.secrets/`, a keychain made for the job, a GnuPG home in the runner's temporary folder), signs,
checks the signatures, and removes what it wrote in a step that runs even after a failure. The
sections below say how to make each secret, and [How the secrets are handled](#how-the-secrets-are-handled)
what protects them.

## Without secrets

A run that publishes stops when its OS would not be signed, right after the approval of the job that signs
(on Windows and macOS before the build). Each workflow has the input `allow-unsigned` to publish anyway;
release.yml has one for each OS: `windows-allow-unsigned`, `macos-allow-unsigned`, `linux-allow-unsigned`
(for example `gh workflow run release.yml --ref main -f version=<version> -f linux-allow-unsigned=true` while
there is no GPG key). With it, or without `publish`, the workflow goes on with what is set:

| Not set | Result with `allow-unsigned`, or without `publish` |
| ------- | ------ |
| the Azure Artifact Signing set and `KOMPOU_WINDOWS_CERTIFICATE` | the zips are made unsigned (Windows has no ad hoc signature): a warning. SmartScreen shows "Unknown publisher" |
| `KOMPOU_MACOS_CERTIFICATE` | signed ad hoc, not notarized: a warning. macOS asks before opening a downloaded copy ([platforms.md](platforms.md)) |
| the notarization secrets (with the certificate) | signed with the Developer ID, not notarized: a warning |
| `KOMPOU_GPG_PRIVATE_KEY` | the `.rpm` packages are not signed, and there are no `.asc` signatures: a warning. `rpm -i` of Fedora 45 and later refuses such a package; `dnf install ./<file>` installs it |

Half a set is an error, not a quiet fallback. This covers a certificate without its password or its
identity, half of a notarization pair, and part of the Azure Artifact Signing set: the run stops and
names the missing secret or variable. Both Windows sets at once is an error too.

## The signing environments

| Environment | Job that names it | Holds |
| ----------- | ----------------- | ----- |
| `signing-windows` | `windows` of release-windows.yml (waits before the build) | `KOMPOU_AZURE_*` secrets and variables, or `KOMPOU_WINDOWS_*` |
| `signing-macos` | `macos` of release-macos.yml (waits before the build) | `KOMPOU_MACOS_*`, `KOMPOU_NOTARY_*` |
| | `sign`, `sign-windows` and `sign-apple` of macos-pkg.yml, a test of the macOS packages, when it is started on its own (wait after the checks when started from main, or after the builds with the input `only-signing`; not when test.yml calls it) | also `KOMPOU_MACOS_INSTALLER_CERTIFICATE` and its `_PASSWORD`, the "Developer ID Installer" certificate |
| `signing-linux` | `linux-sign` of release-linux.yml (asks at the start of its workflow, then waits for the packages) | `KOMPOU_GPG_*` |

![Which job reads which secret and variable: the three signing environments, the repository variables, and the jobs and steps that read them](images/signing-references.svg)

Make them before the first release, in **Settings → Environments → New environment**. GitHub makes an
environment that a workflow names and that does not exist, without any protection. In each one:

- **Required reviewers:** who may approve. One approval is enough. On the Free, Pro and Team plans,
  required reviewers are available for public repositories only.
- **Deployment branches:** *Selected branches and tags*, with the branch `main` only. The workflows
  start from main, also for a tag. To sign the test packages of another branch (macos-pkg.yml with `only-signing`), add
  that branch for the run and remove it afterwards: the run executes the code of the branch next to the secrets.
- **Allow administrators to bypass configured protection rules:** off.

Keep the signing secrets in the environments only. A repository secret of the same name is given to a
job of any branch, without an approval.

Before you approve, check the version (the run's name shows it) and the commit that `prepare` names
in its log: the job runs that commit's code next to the secrets.

## Setting a secret

In the environment: **Settings → Environments → the environment → Add environment secret**. Or with the
GitHub CLI, from the repository folder (without `--env`, the secret goes to the repository, where no
approval protects it):

```console
$ gh secret set KOMPOU_WINDOWS_CERTIFICATE_PASSWORD --env signing-windows      # asks for the value
$ gh secret set KOMPOU_GPG_PASSPHRASE --env signing-linux < passphrase.txt     # from a file
$ gh secret list --env signing-windows
```

Binary files (`.pfx`, `.p12`, `.p8`) are stored base64-encoded:

```console
# Git Bash or Linux
$ base64 -w0 .secrets/codesign.pfx | gh secret set KOMPOU_WINDOWS_CERTIFICATE --env signing-windows
# macOS
$ base64 -i codesign.p12 | gh secret set KOMPOU_MACOS_CERTIFICATE --env signing-macos
# PowerShell
> [Convert]::ToBase64String([IO.File]::ReadAllBytes("$PWD\.secrets\codesign.pfx")) | gh secret set KOMPOU_WINDOWS_CERTIFICATE --env signing-windows
```

The files you keep in `.secrets/` for the local scripts can be the source: it is ignored by git.
Do not paste a secret into an issue, a commit or a workflow file. A secret that has been anywhere
public must be revoked, not only removed.

## Windows: Azure Artifact Signing or KOMPOU_WINDOWS_*

release-windows.yml signs the Windows zips with one of two sets: Azure Artifact Signing, or a `.pfx` file. Either way,
the job writes a `.secrets/workflow.json` and runs `scripts\workflow-windows.bat --skip build`. That
signs `kompou.exe` and `kompou-gui.exe` with signtool (SHA-256, with an RFC 3161 time stamp) and
checks that the signatures in the zips are valid and trusted on the runner.

Since June 2023, publicly trusted code signing certificates must keep their key in hardware (a token
or a cloud HSM), so a new certificate usually cannot be exported as a `.pfx`. Such a certificate is
used through its vendor's signing service. The workflow supports Azure Artifact Signing. For another
service (SSL.com eSigner, DigiCert KeyLocker, ...), the *Signing certificate* step would write that
service's `signtoolArgs` in the same way, after a login step for the service.
[signing.md](signing.md#azure-artifact-signing) describes the services.

### Azure Artifact Signing

[Azure Artifact Signing](https://learn.microsoft.com/azure/artifact-signing/) (formerly Trusted
Signing) keeps the key in Azure. The job signs in to Azure with GitHub's OpenID Connect token, so no
key, password or client secret is stored in GitHub.

| Variable (not secret) | Value |
| --------------------- | ----- |
| `KOMPOU_AZURE_SIGNING_ENDPOINT` | the account's region endpoint, e.g. `https://weu.codesigning.azure.net` (the account's *Overview* page shows it as *Account URI*) |
| `KOMPOU_AZURE_SIGNING_ACCOUNT` | the Artifact Signing account name |
| `KOMPOU_AZURE_SIGNING_PROFILE` | the certificate profile name |

| Secret | Value |
| ------ | ----- |
| `KOMPOU_AZURE_CLIENT_ID` | the application (client) ID of the Entra ID app registration (or the managed identity) that signs |
| `KOMPOU_AZURE_TENANT_ID` | the directory (tenant) ID |
| `KOMPOU_AZURE_SUBSCRIPTION_ID` | the subscription that holds the Artifact Signing account |

In Azure, once:

1. **The identity.** Make an app registration in Entra ID (or a user-assigned managed identity).
   Under *Certificates & secrets → Federated credentials* (for a managed identity, *Federated
   credentials*), add a credential for GitHub Actions:
   - Issuer: `https://token.actions.githubusercontent.com`
   - Subject: `repo:<owner>/<repository>:environment:signing-windows`. The job names that environment,
     so its subject has no branch. In a repository made (or renamed, or transferred) after July 15,
     2026, GitHub puts the IDs into the subject:
     `repo:<owner>@<owner ID>/<repository>@<repository ID>:environment:signing-windows`
     ([GitHub's reference](https://docs.github.com/en/actions/reference/security/oidc)). Azure compares
     the whole text.
   - Audience: `api://AzureADTokenExchange`
2. **The role.** On the certificate profile (or the account), give that identity the role
   *Artifact Signing Certificate Profile Signer* (named *Trusted Signing Certificate Profile Signer*
   before the rename). The identity can then sign with that profile and do nothing else.

```console
$ gh variable set KOMPOU_AZURE_SIGNING_ENDPOINT --env signing-windows --body https://weu.codesigning.azure.net
$ gh variable set KOMPOU_AZURE_SIGNING_ACCOUNT --env signing-windows --body contoso-signing
$ gh variable set KOMPOU_AZURE_SIGNING_PROFILE --env signing-windows --body contoso-public
$ gh secret set KOMPOU_AZURE_CLIENT_ID --env signing-windows
$ gh secret set KOMPOU_AZURE_TENANT_ID --env signing-windows
$ gh secret set KOMPOU_AZURE_SUBSCRIPTION_ID --env signing-windows
```

The job then does the following:

- It downloads Microsoft's dlib, the NuGet package Microsoft.ArtifactSigning.Client, which is pinned
  by version and SHA-256 in the workflow. It writes the dlib's metadata file (endpoint, account,
  profile) to `.secrets/`. The settings give signtool `/dlib` and `/dmdf` through `signtoolArgs`, and
  the time stamp server `http://timestamp.acs.microsoft.com`.
- It installs the .NET 10 runtime, which the dlib needs (`actions/setup-dotnet`).
- It signs in with `azure/login`. The job's `id-token: write` permission lets it ask GitHub for the
  OpenID Connect token. The metadata file excludes the other credentials that `DefaultAzureCredential`
  would try, so the dlib uses only this Azure CLI sign-in.

Artifact Signing certificates are valid for three days, and a new one is made as they expire. The
time stamp keeps a signature valid after its certificate has expired. To update the dlib, change
`$version` and `$sha256` in the *Signing certificate* step. The SHA-256 is that of the `.nupkg` file
from `https://api.nuget.org/v3-flatcontainer/microsoft.artifactsigning.client/<version>/microsoft.artifactsigning.client.<version>.nupkg`.

To try it locally, run `az login` and use the same `signtoolArgs` in your own `.secrets/workflow.json`
([build.md](build.md#local-signed-releases)).

### A .pfx file: KOMPOU_WINDOWS_*

| Secret | Value |
| ------ | ----- |
| `KOMPOU_WINDOWS_CERTIFICATE` | the code signing certificate with its private key, a `.pfx` (PKCS #12) file, base64 |
| `KOMPOU_WINDOWS_CERTIFICATE_PASSWORD` | the `.pfx` password (leave it out for a `.pfx` without one) |

The job writes the `.pfx` and a `.secrets/workflow.json` that points at it. The time stamp comes from
DigiCert, or else Sectigo. Check the file locally first: `scripts\workflow-windows.bat --doctor` opens
it with the password and shows its subject, issuer and expiry.

## macOS: KOMPOU_MACOS_* and KOMPOU_NOTARY_*

| Secret | Value |
| ------ | ----- |
| `KOMPOU_MACOS_CERTIFICATE` | the "Developer ID Application" certificate with its private key, a `.p12` file, base64 |
| `KOMPOU_MACOS_CERTIFICATE_PASSWORD` | the `.p12` password |
| `KOMPOU_MACOS_SIGN_IDENTITY` | its name, as `security find-identity -v -p codesigning` shows it: `Developer ID Application: Example, Inc. (TEAMID1234)` |

To make the `.p12`, open Keychain Access on a Mac that has the certificate. Under *My Certificates*,
expand the "Developer ID Application" certificate so that its private key shows. Select both and
choose *Export 2 items…*, then *Personal Information Exchange (.p12)*, with a password.

Notarization needs one of two sets.

| Secret | Value |
| ------ | ----- |
| `KOMPOU_NOTARY_KEY` | an App Store Connect API key, the `.p8` file, base64 |
| `KOMPOU_NOTARY_KEY_ID` | its key ID |
| `KOMPOU_NOTARY_ISSUER` | the issuer ID |
| or: | |
| `KOMPOU_NOTARY_APPLE_ID` | the Apple ID (e-mail) of a member of the team |
| `KOMPOU_NOTARY_TEAM_ID` | the team ID (10 characters; developer.apple.com → Account → Membership details) |
| `KOMPOU_NOTARY_PASSWORD` | an **app-specific password** of that Apple ID, not the Apple ID's own password |

- **API key:** make it in App Store Connect → Users and Access → Integrations → Team Keys (the
  Developer role is enough). The `.p8` can be downloaded only once. The key belongs to the team, not
  to a person, which suits CI.
- **App-specific password:** make it at account.apple.com → Sign-In and Security → App-Specific
  Passwords. It is given to `notarytool` as an argument on the runner. Revoke it there when it is no
  longer used.

When both sets are there, the API key is used. macos-pkg.yml needs the API key to notarize what it signs on Windows and Linux: rcodesign
takes no Apple ID.

The job imports the certificate into a keychain of its own and writes the notary key and
`.secrets/workflow.json`. It then runs `scripts/workflow-macos.sh --skip build`, which works through
[package.mjs](../porting/common/tools/package.mjs) and [sign.sh](../porting/macos/common/sign.sh):

- signs from the inside out, with the hardened runtime and a secure time stamp;
- sends the code to the notary service (as a zip, not published) and staples the ticket to
  `kompou-gui.app`, so that the app keeps it when it is copied out;
- makes the disk image of the package's folder, signs it with the same Developer ID, sends it to the
  notary service and staples the ticket to it. `bin/kompou` and `bin/esbuild` cannot hold a ticket of
  their own: the disk image's ticket covers them while they are in it, and Gatekeeper looks their
  tickets up online after they are copied out;
- checks the signatures, the tickets and Gatekeeper's assessment (`spctl`) of the disk image and of
  the code in it.

## Linux: KOMPOU_GPG_*

| Secret | Value |
| ------ | ----- |
| `KOMPOU_GPG_PRIVATE_KEY` | the signing key, ASCII-armored: `gpg --armor --export-secret-keys <fingerprint>` |
| `KOMPOU_GPG_PASSPHRASE` | its passphrase (leave it out for a key without one) |

| Variable (not secret) | Value |
| --------------------- | ----- |
| `KOMPOU_DEB_MAINTAINER` | the `.deb`'s Maintainer field, `Name <address>`; without it, the default of `package.mjs`, which names the project |
| `KOMPOU_RPM_PACKAGER` | the `.rpm`'s Packager field, `Name <address>`; without it, the package has none |

The two variables are optional, and are variables of the repository (Settings → Secrets and variables → Actions →
Variables), not of the environment: `linux-gui`, which makes the packages, names no environment. A fork does not get
them, so the packages of a fork do not name this project's contact.

```console
$ gh variable set KOMPOU_DEB_MAINTAINER --body "Example, Inc. <packages@example.com>"
$ gh variable set KOMPOU_RPM_PACKAGER --body "Example, Inc. <packages@example.com>"
$ gpg --armor --export-secret-keys 0123456789ABCDEF0123456789ABCDEF01234567 | gh secret set KOMPOU_GPG_PRIVATE_KEY --env signing-linux
```

A key made for signing releases only (or a signing subkey, exported with
`--export-secret-subkeys <subkey>!`) limits what a leaked secret can do. The public key is
[kompou.asc](../kompou.asc) in the root of the repository, and
[SECURITY.md](../SECURITY.md#the-signing-key-of-the-linux-packages) names its fingerprint: users find it
apart from the release, as a key that comes with the files it signs proves nothing.

The job signs in this order:

1. **The `.rpm` packages**, with `rpmsign` ([sign-rpm.sh](../porting/linux/common/sign-rpm.sh)). The signature
   goes into the file, so this comes before the checksums. Each one is then checked with `kompou.asc` alone: when
   `KOMPOU_GPG_PRIVATE_KEY` is another key, the job stops, and nothing is published.
2. **`SHA256SUMS-linux.txt`**, of the packages as they are published.
3. **`<file>.asc`**, detached and armored, of `SHA256SUMS-linux.txt` and of each package, the `.rpm` too. Each
   one is checked.

The `.deb` itself carries no signature: apt checks the signatures of repositories, not of a `.deb` installed from a
file.

To sign with another key (a new one, or a fork's own), replace `kompou.asc` with its public key
(`gpg --armor --export <fingerprint> > kompou.asc`) and change the fingerprint and the user ID in SECURITY.md and
[install.md](install.md#checking-the-signature), before the release that uses it.

## How the secrets are handled

- A secret is given only to the step that needs it, through that step's environment variables. No
  `run:` script contains `${{ secrets.* }}`, so a value is never pasted into a script's text.
- Certificates and keys are written to `.secrets/` (ignored by git), to a keychain made for the job,
  or to a GnuPG home in the runner's temporary folder. The passphrase of the GPG key is also in a file while
  `rpmsign` runs, which starts `gpg` itself: only the user can read it, in a temporary folder. All of them are
  removed when the job ends, even when it fails.
- With Azure Artifact Signing, no key or password reaches GitHub or the runner. The job gets a
  short-lived token from GitHub, `azure/login` exchanges it for an Azure sign-in, and that sign-in
  works only for a job of the environment `signing-windows` (the federated credential's subject). The
  identity's role lets it sign with the one certificate profile, nothing else. `azure/login` signs out again when the job ends.
- GitHub masks secrets in the logs. `scripts/workflow-*` masks them again in its own log, which each
  run uploads as the artifact `workflow-log-<os>`.
- The secrets are in environments that only main may use, and a job gets them after an approval. A
  workflow changed on another branch does not receive them, and GitHub gives no secrets to workflows
  started from forks.
- Three passwords appear as command-line arguments on the runner:
  - the `.pfx` password (signtool `/p`);
  - the `.p12` password (`security import -P`);
  - the app-specific password (notarytool `--password`).

  The runner is a GitHub-hosted machine made for the job and discarded after it.

## Checking a release

```console
> Get-AuthenticodeSignature .\kompou.exe | Format-List Status, SignerCertificate, TimeStamperCertificate
$ spctl --assess --type open --context context:primary-signature --verbose=2 kompou-<version>-macos-universal.dmg
$ xcrun stapler validate kompou-<version>-macos-universal.dmg
$ spctl --assess --type execute --verbose=2 kompou-gui.app        # "source=Notarized Developer ID"
$ xcrun stapler validate kompou-gui.app
$ gpg --verify SHA256SUMS-linux.txt.asc SHA256SUMS-linux.txt
$ sha256sum --check --ignore-missing SHA256SUMS-linux.txt
$ rpm --checksig kompou-<version>-1.x86_64.rpm        # "digests signatures OK", after: sudo rpm --import kompou.asc
$ gh attestation verify <file> --repo cocotone/kompou --signer-workflow cocotone/kompou/.github/workflows/release-<os>.yml --source-ref refs/heads/main
```

The last one works for every file of the releases after 1.3.2, the checksum files included. `<os>` is
the OS of the file, also when release.yml made the release: the workflow that signs is the one it
calls. `--source-ref` requires that the workflow file was main's: without it, a run of a changed copy on another
branch passes too. The attestation names the commit of main that the run started on. That is not the commit that was
built when the run built a tag's or a draft's commit after main had moved; `prepare` shows that one in its log.

Each workflow checks its own packages the same way before it uploads them (the `verify` step of the
scripts, and the `rpmkeys --checksig` and `gpg --verify` of release-linux.yml).
