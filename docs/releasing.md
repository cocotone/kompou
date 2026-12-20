# Releasing

How a release is made on GitHub Actions, and how the signing certificates and passwords are given
to the workflows. To make the same packages on your own machine, see
[Local signed releases](build.md#local-signed-releases): the workflows run the same scripts.

- [The workflows](#the-workflows)
- [Making a release](#making-a-release)
- [The jobs](#the-jobs)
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

Every release workflow runs only when started by hand (Actions tab → the workflow → Run workflow).
The test workflows (ci.yml, porting.yml, porting-cross.yml, macos-pkg.yml) never publish anything; the release
workflows write to the GitHub release of a tag, and the install scripts read from it.

![The GitHub Actions workflows: tests, releases, the GitHub release and the install scripts](images/workflows-map.svg)

| Workflow | Started with | What it does | Signing |
| -------- | ------------ | ------------ | ------- |
| [release.yml](../.github/workflows/release.yml) | the branch and the version | builds and tests on Windows (x64, x86, ARM64), creates the tag `v<version>` on the commit it built and a GitHub release with the zips | none |
| [release-windows.yml](../.github/workflows/release-windows.yml) | main, and a tag | builds the tag with `scripts\workflow-windows.bat`, signs `kompou.exe` and `kompou-gui.exe`, checks the ARM64 zip on an Arm64 runner, uploads the zips and `SHA256SUMS.txt` to the tag's release | Authenticode |
| [release-macos.yml](../.github/workflows/release-macos.yml) | main, and a tag | builds and tests the tag for macOS, then `scripts/workflow-macos.sh` signs, notarizes and checks it; uploads `kompou-<version>-macos-universal.dmg` and `SHA256SUMS-macos.txt` | Developer ID, notarization |
| [release-linux.yml](../.github/workflows/release-linux.yml) | main, and a tag | builds, tests and packages the tag for Linux (static tar.gz, `-gui` tar.gz, `.deb`; x64 and arm64), installs the `.deb` on several systems, uploads the packages and `SHA256SUMS-linux.txt` | GPG (`.asc`) |
| [release-cahosts.yml](../.github/workflows/release-cahosts.yml) | (called by release-macos.yml and release-linux.yml) | checks the trigger and the tag, builds the three custom action hosts that the macOS and Linux packages embed, and checks the tables of `porting/common/data` against Windows (the font widths, tens of minutes, only with the input `font-tables`) | |

The three `release-<os>` workflows:

- **They wait for an approval.** The job that signs names an environment (`signing-windows`,
  `signing-macos`, `signing-linux`) and starts when a reviewer approves it ([The signing
  environments](#the-signing-environments)).
- **They run main's workflow file on the tag's code.** They refuse to run from another branch, so the
  workflow that receives the secrets is the reviewed one. The tag must be `v<major>.<minor>.<patch>`
  and must name the version in its own `CMakeLists.txt`. Tags made before `scripts/workflow-*`
  existed cannot be released with them.
- **Publishing:** with `publish` (the default), each uploads its files to the GitHub release of the
  tag. Files of the same name are replaced: release-windows.yml replaces release.yml's unsigned zips
  and `SHA256SUMS.txt`. When the tag has no release yet, the first workflow to finish creates it,
  with generated notes. Without `publish`, the files are only an artifact of the run (`release-<os>`).
- **They are independent:** run one, two or all three, at the same time or one after another. A
  failed one can be run again on its own.
- **The install scripts read these files.** [install.sh](../install.sh) and [install.ps1](../install.ps1)
  ([install.md](install.md)) install the release that `releases/latest` leads to, and expect its files
  under these names: `kompou-<version>-win-<cpu>.zip` with `SHA256SUMS.txt`,
  `kompou-<version>-macos-universal.dmg` with `SHA256SUMS-macos.txt` (install.sh falls back to the
  `.zip` of releases before the disk image), and
  `kompou-<version>-linux-<cpu>.tar.gz` with `SHA256SUMS-linux.txt`. Renaming them breaks the
  scripts, and the check for updates of kompou-gui, which looks for the package of its system by name
  (`updates.packages` in `src/gui/web/app.js`) (see [Making a release](#making-a-release) for when each one appears).

## Making a release

![Making a release: the steps, the files on the release after each one, and what the install scripts get](images/release-sequence.svg)

Before the release, run **macOS packages** (macos-pkg.yml) on main, without `only-signing`. It has to pass: the release workflows build `.pkg` and `.dmg`
files, but only macos-pkg.yml compares those of all the builds, installs them and checks signed ones
([macos.md](macos.md#how-the-packages-are-checked)).

1. Set the version with `scripts/bump-version.bat` (macOS, Linux: `scripts/bump-version.sh`) ([build.md](build.md#who-runs-what)) and merge it to main.
2. Run **Release** (release.yml) on main with that version. It builds, tests, creates the tag
   `v<version>` and the release with unsigned zips. Or create and push the tag yourself and skip this
   step.
3. Run **Release (Windows)**, **Release (macOS)** and **Release (Linux)**, each with *Use workflow
   from: main* and the tag `v<version>`.
4. Check the release: [Checking a release](#checking-a-release).

A release becomes "latest" as soon as step 2 publishes it. From then on, the install scripts take it
when no version is given: `install.ps1` gets the unsigned zip until step 3 replaces it, and
`install.sh` stops with "is there a … package in release v<version>?" on macOS until step 4 and on
Linux until step 5 has uploaded the packages. Start steps 3 to 5 right after step 2: they can run at the
same time. (Without step 2, the first `release-<os>` workflow to finish creates the release, and it is
"latest" from then on as well.) A user who pins a version (`--version`, `KOMPOU_VERSION`) is not
affected.

## The jobs

![The jobs of release-windows.yml, release-macos.yml and release-linux.yml, with release-cahosts.yml](images/release-jobs.svg)

Each box is a job and each arrow a `needs:`. A job starts when the jobs it needs have passed, so a
failed test stops the workflow before anything is signed or published.

- **release-windows.yml.** `build` checks the trigger (main, a tag `v<major>.<minor>.<patch>` that
  names the version of its `CMakeLists.txt`), then runs `scripts\workflow-windows.bat` twice:
  `--only build` builds and tests x64, x86 and ARM64 with the install tests, and `--skip build` signs,
  packages and verifies with the certificate. `arm64` runs the ARM64 `kompou.exe` of the signed zip on an Arm64
  runner, as release.yml does. `publish` uploads the zips and `SHA256SUMS.txt`.
- **release-cahosts.yml** is the first job of the other two (`workflow_call`). On `windows-latest`, it
  checks the trigger and the tag, builds the three custom action hosts with MSVC (artifact `cahost`),
  and makes the tables of `porting/common/data` again on Windows: when they differ from the committed
  ones, the release stops. The font width tables take tens of minutes, so they are made again only
  when the run is started with `font-tables` (off by default); otherwise the committed ones go into
  the packages as they are. Its output `version` names the files.
- **release-macos.yml.** `macos` builds and tests `macos-universal` (strict) with the hosts embedded,
  then `scripts/workflow-macos.sh --skip build` signs, notarizes, staples and verifies. `publish`
  uploads the `.dmg` and `SHA256SUMS-macos.txt`.
- **release-linux.yml.** `linux` builds the static packages in Alpine and runs them on Ubuntu.
  `linux-gui` builds the `-gui` tar.gz and the `.deb` on Ubuntu 22.04, the oldest system they are for.
  `linux-deb` installs the `.deb` with apt on Ubuntu 24.04 (x64, Arm64), Ubuntu 26.04, Debian 12 and
  Debian 13. Only then does `sign` write `SHA256SUMS-linux.txt` and the `.asc` signatures, and
  `publish` uploads them.

## How signing works

![Signing in the release workflows: from the secrets to the signed files, and what happens without them](images/release-signing.svg)

Each workflow takes its secrets in one step, writes them where the signing tool reads them (a `.pfx`
in `.secrets/`, a keychain made for the job, a GnuPG home in the runner's temporary folder), signs,
checks the signatures, and removes what it wrote in a step that runs even after a failure. The
sections below say how to make each secret, and [How the secrets are handled](#how-the-secrets-are-handled)
what protects them.

## Without secrets

Each workflow signs with what is set, and goes on without what is not:

| Not set | Result |
| ------- | ------ |
| the Azure Artifact Signing set and `KOMPOU_WINDOWS_CERTIFICATE` | the zips are made unsigned (Windows has no ad hoc signature): a warning. SmartScreen shows "Unknown publisher" |
| `KOMPOU_MACOS_CERTIFICATE` | signed ad hoc, not notarized: a warning. macOS asks before opening a downloaded copy ([platforms.md](platforms.md)) |
| the notarization secrets (with the certificate) | signed with the Developer ID, not notarized: a warning |
| `KOMPOU_GPG_PRIVATE_KEY` | no `.asc` signatures: a warning |

Half a set is an error, not a quiet fallback. This covers a certificate without its password or its
identity, half of a notarization pair, and part of the Azure Artifact Signing set: the run stops and
names the missing secret or variable. Both Windows sets at once is an error too.

## The signing environments

| Environment | Job that names it | Holds |
| ----------- | ----------------- | ----- |
| `signing-windows` | `build` of release-windows.yml (waits before the build) | `KOMPOU_AZURE_*` secrets and variables, or `KOMPOU_WINDOWS_*` |
| `signing-macos` | `macos` of release-macos.yml (waits before the build, after `cahosts`) | `KOMPOU_MACOS_*`, `KOMPOU_NOTARY_*` |
| | `sign`, `sign-windows` and `sign-apple` of macos-pkg.yml, a test of the macOS packages (wait after the checks when started from main, or after the builds with the input `only-signing`) | also `KOMPOU_MACOS_INSTALLER_CERTIFICATE` and its `_PASSWORD`, the "Developer ID Installer" certificate |
| `signing-linux` | `sign` of release-linux.yml (waits after the tests) | `KOMPOU_GPG_*` |

![Which job reads which secret and variable: the three signing environments, the repository variable, and the jobs and steps that read them](images/signing-references.svg)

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

Before you approve, check the tag (the run's name shows it) and the commit it points to: the job runs
that commit's code next to the secrets.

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

release-windows.yml signs with one of two sets: Azure Artifact Signing, or a `.pfx` file. Either way,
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

When both sets are there, the API key is used. macos-pkg.yml needs the API key to notarize what it signs on Linux and Windows: rcodesign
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
| `KOMPOU_DEB_MAINTAINER` | the `.deb`'s Maintainer field, `Name <address>` (Settings → Secrets and variables → Actions → Variables) |

```console
$ gpg --armor --export-secret-keys 0123456789ABCDEF0123456789ABCDEF01234567 | gh secret set KOMPOU_GPG_PRIVATE_KEY --env signing-linux
```

A key made for signing releases only (or a signing subkey, exported with
`--export-secret-subkeys <subkey>!`) limits what a leaked secret can do. Publish the public key where
users can find it apart from the release, for example in [SECURITY.md](../SECURITY.md): a key that
comes with the files it signs proves nothing.

The job signs `SHA256SUMS-linux.txt` and each package (`<file>.asc`, detached and armored), and checks
each signature. The `.deb` itself carries no signature: apt checks the signatures of repositories,
not of a `.deb` installed from a file.

## How the secrets are handled

- A secret is given only to the step that needs it, through that step's environment variables. No
  `run:` script contains `${{ secrets.* }}`, so a value is never pasted into a script's text.
- Certificates and keys are written to `.secrets/` (ignored by git), to a keychain made for the job,
  or to a GnuPG home in the runner's temporary folder. All of them are removed when the job ends,
  even when it fails.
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
```

Each workflow checks its own packages the same way before it uploads them (the `verify` step of the
scripts, and the `gpg --verify` of release-linux.yml).
