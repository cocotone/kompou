# Code signing with a coding agent

This page is for coding agents that use Kompou in a user's project, and for the engineers who work
with them. It covers how an agent sets up and runs signing without handling the user's secrets, and
when it should stop and ask first. What Kompou signs, and how, is in [signing.md](signing.md).

Kompou has no signing code of its own. It plans what is signed and in which order, and copies the
files into a staging folder. It then starts the tool that signing.json names as a separate process,
with an array of arguments and no shell: jsign, signtool, rcodesign, quill, Xcode's `codesign`,
`productsign`, `notarytool` and `stapler`, gpg, or any command. Afterwards it reads the signatures itself.
The tool holds the key, and it talks to the timestamp servers and to Apple's notary service.

- [What the agent changes](#what-the-agent-changes)
- [macOS packages](#macos-packages)
- [Secrets](#secrets)
- [Tool versions](#tool-versions)
- [Ask before signing for real or notarizing](#ask-before-signing-for-real-or-notarizing)
- [Checking the result](#checking-the-result)
- [Licenses of the signing tools](#licenses-of-the-signing-tools)

## What the agent changes

An agent works in two files:

- the definition's `signing` section: what is signed (`include`, `exclude`, `alreadySigned`,
  `description`, `url`, `verifyExternalCabinets`; [signing.md](signing.md#what-is-signed-the-definitions-signing));
- signing.json: who signs (`signer`, `keystore`, `developerIdApplication`, `developerIdInstaller`,
  `notarization`, `gpg`, `timestamp`, `verify`; [signing.md](signing.md#who-signs-signingjson)). Point
  `"$schema"` at `signing.schema.json` ([where it is](signing.md#a-first-signed-build)). Unknown
  keys are errors (`KOMPOU0401`).

The agent then runs `kompou build --signing`, or `kompou stage` and `kompou sign`. It does not run
the signing tool itself on files that Kompou would sign: that skips [the order](signing.md#the-order),
the staging folder and the checks after signing.

## macOS packages

A release before v1.3.0, and a kompou built without the macOS targets
([macos.md](macos.md#a-kompou-without-the-macos-targets)), stops with `KOMPOU0005` at `--target pkg`, `--target dmg`,
`kompou stage --target pkg` and `kompou sign --stage pkg`. When that happens, the agent tells the user. It does not sign or notarize the
package with rcodesign or Xcode's tools directly to get around it.

The signers `rcodesign`, `apple` and `quill` ([experimental](compatibility.md#experimental)) sign only macOS code and packages. jsign and signtool
sign only Windows files. A signer that cannot sign the target is `KOMPOU0421`, which `--dry-run`
reports too.

## Secrets

The secrets are the passwords of `.pfx` and `.p12` files, the `.p12` files themselves, the `.p8` file
of an App Store Connect API key (the key itself, with no password), private GPG keys and their
passphrases, cloud signing tokens and TOTP secrets.

- signing.json never holds a secret. Keys such as `password` or `token` are refused (`KOMPOU0402`).
  Keys ending in `Env` hold the **name** of an environment variable: `passwordEnv`, `keyPasswordEnv`,
  `accessTokenEnv`, `usernameEnv`, `totpSecretEnv`, `passphraseEnv`. A command template reads a variable as
  `{env:NAME}`. Kompou reads the variables only when a signer starts (`KOMPOU0406` when one is not
  set), and prints their values as `***`.
- Files are named by path: `keystore.file`, `developerIdApplication.file`,
  `developerIdInstaller.file`, `notarization.keyFile`. Keep them outside the repository, or in a
  folder that `.gitignore` lists. In CI, write them from the CI system's secrets into the job's
  temporary folder, and set the password variables from the secrets too.
- With the `apple` signer, the identities are in a keychain (`"type": "keychain"`, `identity`) and the
  notary credentials in a keychain profile (`notarization.keychainProfile`, saved by
  `xcrun notarytool store-credentials`). signing.json then holds no path to a key at all.
- With the `gpg` signer, the key is in a keyring of GnuPG and signing.json names its fingerprint
  ([linux.md](linux.md#signing)). In CI, import it into a keyring in the job's temporary folder (`gpg.homedir`).

What the agent does:

- It writes the variable names into signing.json, and never the values.
- It does not open, print, copy, encode or move key files or `.p8` files. It does not commit them,
  and does not add them to the repository.
- It does not ask the user to paste a secret into the conversation. It does not print the
  environment (`env`, `printenv`, `set`, `echo $VAR`) where secrets may be set.
- On `KOMPOU0406`, it names the variable that is missing, and the user sets it.
- When the user has no secrets set up, it uses a configuration that needs none (below).

## Tool versions

Kompou passes the arguments that a tool's version expects. Install the version that Kompou is tested
with, pinned by its version and SHA-256, and do not take "latest". Changing the version is the
user's decision.

| Tool | Version | How Kompou tests it |
| ---- | ------- | ------------------- |
| jsign | 7.6 | runs it with a throwaway certificate (ctest `sign.e2e`, [test.yml](../.github/workflows/test.yml) at the level `full`) |
| rcodesign (apple-codesign) | 0.29.0 | runs it with throwaway certificates (ctest `sign.pkg-e2e` and `sign.pkg-nested`, [macos-pkg.yml](../.github/workflows/macos-pkg.yml) on Windows and Linux), and with a Developer ID and notarization (macos-pkg.yml, after an approval) |
| osslsigncode | 2.16 | checks the signatures of `sign.e2e`; usable as `verify` |
| signtool | the Windows SDK's | runs it in `sign.e2e` when the SDK has it; no version is pinned |
| `codesign`, `productsign`, `notarytool`, `stapler` | none | runs them with a Developer ID and notarization, with an API key and with a `keychainProfile` (macos-pkg.yml, after an approval) |
| gpg (GnuPG) | none | runs it with throwaway keys (ctest `sign.rpm-gpg`), when it is installed |
| quill | none | checks the command lines that Kompou gives it, without running it |

jsign 7.6, the version that test.yml downloads:

```powershell
$jar = "tools\jsign-7.6.jar"
Invoke-WebRequest "https://repo1.maven.org/maven2/net/jsign/jsign/7.6/jsign-7.6.jar" -OutFile $jar
if ((Get-FileHash -Algorithm SHA256 $jar).Hash -ne "6CF58AA080E7FF82656F320CFF8D4A3BFF30408DF8766806DCBA3740DD839FA5") { throw "jsign-7.6.jar: wrong SHA-256" }
```

Then `"jsign": { "jar": "tools/jsign-7.6.jar" }` in signing.json, or the `KOMPOU_JSIGN_JAR` environment variable.

rcodesign 0.29.0, the archives that macos-pkg.yml downloads. On Windows (x64):

```powershell
$zip = "$env:TEMP\rcodesign.zip"
Invoke-WebRequest "https://github.com/indygreg/apple-platform-rs/releases/download/apple-codesign%2F0.29.0/apple-codesign-0.29.0-x86_64-pc-windows-msvc.zip" -OutFile $zip
if ((Get-FileHash -Algorithm SHA256 $zip).Hash -ne "54BB500E2DA7A8DE02FCAE0F331D1CAC6E6D7173B4281042FF9C528BA3159AAA") { throw "rcodesign.zip: wrong SHA-256" }
Expand-Archive $zip -DestinationPath tools\rcodesign
```

On Linux (x64):

```sh
curl -fsSL -o rcodesign.tar.gz \
  "https://github.com/indygreg/apple-platform-rs/releases/download/apple-codesign%2F0.29.0/apple-codesign-0.29.0-x86_64-unknown-linux-musl.tar.gz"
echo "dbe85cedd8ee4217b64e9a0e4c2aef92ab8bcaaa41f20bde99781ff02e600002  rcodesign.tar.gz" | sha256sum -c -
mkdir -p tools/rcodesign && tar -xzf rcodesign.tar.gz -C tools/rcodesign --strip-components=1
tools/rcodesign/rcodesign --version
```

Then `"rcodesign": { "path": "tools/rcodesign/rcodesign" }`, or put it on `PATH`. For a platform not
listed here, download the release archive of the same version once, record its SHA-256 next to the
version, and check it on every download. Kompou has no list of hashes for those archives.
`cargo install apple-codesign --version 0.29.0 --locked` builds the same version from source.

## Ask before signing for real or notarizing

`--dry-run` signs nothing. It reads signing.json and the definition (`kompou sign`: the staging
folder or the package), reports their errors (an unknown key, a secret in signing.json, a signer that
cannot sign the target), and prints the plan: every
file, what happens to it and why, and then the cabinets, the package and the notarization. It reads
no secret, starts no signing tool and builds no package.

```console
kompou build installer.ts --signing signing.json --dry-run
kompou build installer.ts --target pkg --signing signing.json --dry-run
kompou sign --stage payload staging --signing signing.json --dry-run
kompou sign --stage msi out/app.msi --payload staging --signing signing.json --dry-run
kompou sign --stage pkg out/plugin.pkg --signing signing.json --dry-run
```

The agent runs the dry run and shows the plan to the user. It waits for the user's approval before
a run that does any of the following:

- signs with the user's real certificate: a `.pfx`/`.p12`, a certificate store, a keychain identity,
  or a cloud signing service, which may be billed per signature;
- notarizes: with `notarization` in signing.json, `kompou build --target pkg|dmg --signing` and
  `kompou sign --stage pkg` upload the package to Apple's notary service and wait for the answer
  (`maxWaitSeconds`, default 1800);
- installs a signing tool or changes its version.

A signed build also contacts the timestamp servers in `timestamp.urls`, or Apple's when a macOS
signer has none.

Keep the release configuration in a file of its own (for example signing.release.json). Give the
agent a configuration for its test builds that holds no keys:

```json
{ "signer": "rcodesign" }
```

With `--target pkg`, that signs the code ad hoc and leaves the `.pkg`
unsigned (`KOMPOU0423` warnings). For `.msi`
builds, a throwaway certificate with `"timestamp": "none"` is reported on every build (`KOMPOU0405`).
Neither is a release.

## Checking the result

The agent does not report "signed" on its own judgment. It reports the exit code and the
diagnostics of Kompou, and the output of the platform's own checks.

- `--json-diagnostics` prints each diagnostic as a JSON line with `code`, `where`, `message` and
  `fix`. A failed run exits with a code other than 0.
- After signing, Kompou reads the signatures itself. A file that is not signed, or a package that
  contains a file unsigned that was to be signed, is `KOMPOU0412`. A rejection by the `verify` command
  of signing.json is `KOMPOU0413`, and a failed notarization `KOMPOU0422`. These fail the build.
- `KOMPOU0423` is a warning, but a package with it is not ready for release: ad hoc code, an unsigned
  `.pkg`, or a `.pkg` that is signed but not notarized. So is `KOMPOU0405` (no timestamp).
- `verify` in signing.json runs a checker of the user's choice on every signed file, for example
  `["osslsigncode", "verify", "-CAfile", "root.pem", "-in", "{file}"]`.

Kompou checks that the signatures are there and well formed. Whether Windows or Gatekeeper trusts
them is decided by the platform:

```console
signtool verify /pa /all out/app.msi
```

```console
pkgutil --check-signature out/plugin.pkg
spctl --assess --type install -vv out/plugin.pkg     # accepted, source=Notarized Developer ID
xcrun stapler validate out/plugin.pkg
codesign --verify --verbose=2 out/plugin.dmg
spctl --assess --type open --context context:primary-signature -vv out/plugin.dmg
```

For an `.rpm`, on a system with rpm that has the public key (`rpm --import`):

```console
rpm -Kv out/app.rpm
```

The macOS checks need a Mac. When the agent cannot run them, it says so; it does not count the build
as notarized without them.

## Licenses of the signing tools

The signing tools are not part of Kompou, and its release files do not contain them. The user
installs them, and Kompou starts them as separate programs. A user who ships a tool with their own
release (in an installer, a container image or a build kit that others download) has to meet that
tool's license: rcodesign is MPL-2.0. Check the license of each tool you ship. This page is not
legal advice.
