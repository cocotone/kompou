# Code signing

`kompou build --signing signing.json` signs everything Windows checks in an installer: the programs
and scripts the package installs, Kompou's custom action host, the external cabinets and the
package itself. Kompou decides **what** is signed and **in which order**. A signing tool that you
choose does the signing: jsign, signtool, or any command. Kompou never holds a certificate, a
private key or cloud credentials.

macOS installer packages (`--target pkg`) are signed the same way, with Apple's certificates and
notarization: see [macOS packages](#macos-packages). An `.rpm` (`--target rpm`, experimental) is signed with a GPG key:
see [linux.md](linux.md#signing). For a coding agent that sets up signing in a
project, [signing-agents.md](signing-agents.md) covers secrets, tool versions, what to ask the user
first and how to check the result.

- [The order](#the-order)
- [A first signed build](#a-first-signed-build)
- [What is signed: the definition's `signing`](#what-is-signed-the-definitions-signing)
- [Who signs: signing.json](#who-signs-signingjson)
- [Examples](#examples): [PFX file](#a-pfx-file-local-builds), [Azure Artifact Signing](#azure-artifact-signing), [SSL.com eSigner](#sslcom-esigner), [certificate store](#a-certificate-in-the-windows-certificate-store), [any command](#any-signing-command)
- [Secrets](#secrets)
- [Timestamps](#timestamps)
- [Checks after signing](#checks-after-signing)
- [Signing in a separate CI job](#signing-in-a-separate-ci-job)
- [External cabinets](#external-cabinets)
- [macOS packages](#macos-packages)
- [Notes](#notes)

## The order

![Signing order: payload, then cabinets, then the package](images/signing-order.svg)

1. **Payload.** Copies of the files to sign are made in a staging folder and signed there. The
   signed copies go into the package; the input files are never changed.
2. **Cabinets and the database.** Kompou builds the cabinets from the signed files. External
   cabinets are signed before the database is written, so that their signer certificate can be
   recorded in it.
3. **The package.** The finished `.msi` is signed last.

Kompou enforces this order: a file signed inside a finished package would change the package after
its signature, and a package built before its files are signed would contain unsigned files.

Before anything is signed, the definition is checked as for a normal build: a definition with
errors fails before any signing tool runs (or any cloud signing is paid for).

## A first signed build

A test certificate is enough to try it. With jsign and a PFX file:

```json
{
  "$schema": "C:/tools/kompou/signing.schema.json",
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": { "type": "pkcs12", "file": "codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
  "timestamp": { "urls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"] }
}
```

```console
> set CODESIGN_PFX_PASSWORD=...
> kompou build --signing signing.json --dry-run
> kompou build --signing signing.json
```

`--dry-run` prints the plan: every file of the package with what happens to it and why.

```text
signing plan for My App 1.2.0:
  sign  pe      bin/app.exe
  sign  pe      bin/core.dll
  copy  pe      bin/x64/core.dll                     same content as bin/core.dll (signed once)
  sign  script  scripts/setup.ps1
  skip  pe      vendor/thirdparty.dll                already signed (alreadySigned: "skip")
  skip  -       README.txt                           not a PE file or script
  sign  pe      [custom action host] cahost.dll      changed by Kompou; replaces any signature
  4 file(s) to sign, 1 copied from a signed file, 2 skipped
  then: the package C:\work\out\installer.msi (msi)
```

`"$schema"` points at `signing.schema.json`, which gives editors completion and checks for
signing.json. It is next to `kompou.exe` in the Windows zips, in the folder above `bin/` in the macOS and
Linux packages (from 1.4.2), in `/usr/share/kompou/` with the `.deb` and `.rpm`, and `types/signing.schema.json`
in the repository. JSON has no comments: write them as `"$comment"` keys.

## What is signed: the definition's `signing`

What to sign belongs to the product, so it is part of the definition:

```ts
export default defineProduct({
  // ...
  signing: {
    description: "My App",                      // shown by UAC for the package; default product.name
    url: "https://example.com/myapp",
    exclude: ["vendor/**"],                     // signed by their vendor
    include: ["web/launcher.js"],               // .js files are signed only when listed here
    alreadySigned: "skip",                      // "skip" (default) | "replace" | "append"
    verifyExternalCabinets: true,               // default true
  },
});
```

`signing` changes nothing without `--signing`: the same definition builds unsigned packages for
development.

**The candidates** are the files of the File table (every file the package installs) and of the
Binary table (DLLs that custom actions load). Kompou's custom action host is always signed: Kompou
writes the custom action scripts into it, which invalidates any signature it had.

**What is signed:**

| Kind | How Kompou recognizes it |
| ---- | ------------------------ |
| PE files (`.exe`, `.dll`, `.sys`, `.ocx`, `.cpl`, ... or any extension) | the `MZ` header and a valid PE header, not the extension |
| PowerShell scripts | `.ps1`, `.psm1`, `.psd1` |
| Windows Script Host scripts | `.vbs`, `.wsf`; `.js` only through `include` |

Other files are skipped. `.js` files are skipped unless `include` lists them, because most `.js`
files in a package are not Windows Script Host scripts (web content, Node.js programs) and signing
appends a comment block to them.

**Files that are signed already** (an Authenticode signature in the PE's certificate table, or a
script signature block):

| `alreadySigned` | Effect |
| --------------- | ------ |
| `"skip"` (default) | keep the vendor's signature |
| `"replace"` | replace it with yours; kernel-mode drivers keep theirs (`KOMPOU0415`): their signature comes from Microsoft's driver signing |
| `"append"` | add your signature after the existing one |

**Patterns** in `include` and `exclude` are globs matched against the file's source path relative to
installer.ts, with `/`: `*` and `?` within one folder name, `**` for any number of folders. A pattern
without `/` matches the file name in any folder (`"*.sys"`). Case is ignored. `exclude` wins over
`include`; a pattern that matches no file is reported (`KOMPOU0424`), since it is usually a typo.
`include` cannot add files that are neither PE files nor scripts (`KOMPOU0414`).

**Same content, signed once.** Files with the same content (and the same `alreadySigned` treatment)
are signed once; the other copies get the signed file. A DLL installed in three folders costs one
signing operation.

## Who signs: signing.json

Who signs depends on the machine and the CI job, so it lives outside the definition, in the file
given to `--signing`. Relative paths in it are relative to signing.json.

| Key | Meaning |
| --- | ------- |
| `signer` | **required.** `"jsign"`, `"signtool"` or `"command"`; for macOS packages `"rcodesign"`, `"apple"` or `"quill"` ([macOS packages](#macos-packages)); for an `.rpm` `"gpg"` ([experimental](compatibility.md#experimental); [linux.md](linux.md#signing)) |
| `jsign` | `jar` (or the `KOMPOU_JSIGN_JAR` environment variable), `java` (default: `JAVA_HOME`, then `PATH`), or `executable` for a jsign launcher |
| `signtool` | `path` of signtool.exe (default: `PATH`, then the newest Windows SDK) |
| `command` | `sign` and optionally `timestamp`: argument templates (see [Any signing command](#any-signing-command)) |
| `keystore` | the key, for jsign and signtool: `type` `"pkcs12"`, `"certStore"`, `"artifactSigning"` or `"esigner"` |
| `timestamp` | `{ "urls": [...], "retries": 3, "retryWait": 10 }`, or `"none"` |
| `developerIdApplication`, `developerIdInstaller`, `notarization`, `rcodesign`, `quill` | macOS packages: see [macOS packages](#macos-packages) |
| `gpg` | `key`, `path`, `homedir`, `passphraseEnv`, for an `.rpm`: see [linux.md](linux.md#signing) |
| `verify` | an extra check run on every signed file, e.g. `["osslsigncode", "verify", "-CAfile", "root.pem", "-in", "{file}"]` |

Which keystore each signer takes:

| `keystore.type` | jsign | signtool | Keys |
| --------------- | ----- | -------- | ---- |
| `pkcs12` | yes | yes (`KOMPOU0425`) | `file`, `passwordEnv`, `keyPasswordEnv`, `alias` |
| `certStore` | no | yes | `thumbprint`, `store` (default `My`), `machineStore` |
| `artifactSigning` | yes | yes, with `dlib` | `endpoint`, `account`, `profile`; jsign: `accessTokenEnv`; signtool: `dlib` |
| `esigner` | yes | no | `credentialId`, `usernameEnv`, `passwordEnv`, `totpSecretEnv`, `endpoint` |

jsign is the recommended signer for Windows files: it runs everywhere Java runs (Windows, macOS,
Linux, any CI image), reads passwords from the environment, and covers PE files, scripts, cabinets and
packages with one tool.

Signatures use SHA-256 (jsign `--alg SHA-256`, signtool `/fd SHA256`), and timestamps RFC 3161 with
SHA-256.

## Examples

### A PFX file (local builds)

jsign (recommended: the password stays in the environment):

```json
{
  "signer": "jsign",
  "jsign": { "jar": "C:/tools/jsign-7.6.jar" },
  "keystore": { "type": "pkcs12", "file": "C:/secure/codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
  "timestamp": { "urls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"] }
}
```

signtool, from the Windows SDK:

```json
{
  "signer": "signtool",
  "keystore": { "type": "pkcs12", "file": "C:/secure/codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
  "timestamp": { "urls": ["http://timestamp.digicert.com"] }
}
```

signtool takes the PFX password only on its command line (`/p`), where other processes of the same
user can read it while it runs; Kompou warns (`KOMPOU0425`) and masks the password in its own
output. Prefer jsign, or import the certificate and use `certStore`.

### Azure Artifact Signing

[Azure Artifact Signing](https://learn.microsoft.com/azure/artifact-signing/) (formerly Trusted
Signing) keeps the key in Azure. You need the account's region endpoint, the account name and the
certificate profile.

jsign, with an access token in the environment:

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "artifactSigning",
    "endpoint": "weu.codesigning.azure.net",
    "account": "contoso-signing",
    "profile": "contoso-public",
    "accessTokenEnv": "AZURE_CODESIGNING_TOKEN"
  },
  "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }
}
```

```console
> for /f %t in ('az account get-access-token --resource https://codesigning.azure.net --query accessToken -o tsv') do set AZURE_CODESIGNING_TOKEN=%t
> kompou build --signing signing.json
```

signtool, with Microsoft's dlib (from the Microsoft.ArtifactSigning.Client package). The dlib signs in
with the Azure identity of the environment (`az login`, `azure/login` in GitHub Actions, a managed
identity), so there is no token key:

```json
{
  "signer": "signtool",
  "keystore": {
    "type": "artifactSigning",
    "endpoint": "weu.codesigning.azure.net",
    "account": "contoso-signing",
    "profile": "contoso-public",
    "dlib": "tools/Microsoft.ArtifactSigning.Client/bin/x64/Azure.CodeSigning.Dlib.dll"
  },
  "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }
}
```

Kompou writes the dlib's metadata file (endpoint, account, profile) into its work folder and passes
it with `/dmdf`.

### SSL.com eSigner

[eSigner](https://www.ssl.com/guide/esigner-codesigning-tool-command-guide/) keeps the key at SSL.com;
signing needs the account's user name and password, the credential ID of the certificate and the
TOTP secret of the eSigner one-time passwords. jsign signs with it:

```json
{
  "signer": "jsign",
  "jsign": { "jar": "tools/jsign-7.6.jar" },
  "keystore": {
    "type": "esigner",
    "credentialId": "8b072e22-7685-4771-b5c6-48e46614915f",
    "usernameEnv": "ES_USERNAME",
    "passwordEnv": "ES_PASSWORD",
    "totpSecretEnv": "ES_TOTP_SECRET"
  },
  "timestamp": { "urls": ["http://ts.ssl.com"] }
}
```

For SSL.com's sandbox, add `"endpoint": "https://cs-try.ssl.com"`. jsign takes the user name and
password as one value; Kompou puts `user|password` into the environment of the jsign process only
(`KOMPOU_JSIGN_STOREPASS`), never on a command line.

### A certificate in the Windows certificate store

For a certificate on a hardware token or a smart card whose driver exposes it in the store:

```json
{
  "signer": "signtool",
  "keystore": { "type": "certStore", "thumbprint": "0123456789ABCDEF0123456789ABCDEF01234567" },
  "timestamp": { "urls": ["http://timestamp.digicert.com"] }
}
```

### Any signing command

`"signer": "command"` runs a program of your choice, for tools Kompou has no adapter for. The
template is an array of arguments (or one string split at spaces, with `"..."` or `'...'` grouping).
It runs without a shell: no `cmd.exe`, no quoting problems, no injection through file names.
`.bat` and `.cmd` files are refused (`KOMPOU0408`) because Windows would run them through cmd.exe;
call the program, or `powershell -File script.ps1`.

| Placeholder | Becomes |
| ----------- | ------- |
| `{files}` | as an argument of its own: one argument per file (several files per run) |
| `{file}` | one run per file, with this file |
| `{description}`, `{url}` | the definition's `signing.description` and `signing.url` |
| `{kind}` | `pe`, `script`, `cab` or `msi`; for macOS `macho`, `bundle`, `pkg` or `dmg`; `rpm` |
| `{timestampUrl}` | the timestamp server being tried |
| `{env:NAME}` | the environment variable NAME (masked in the log) |

```json
{
  "signer": "command",
  "command": {
    "sign": ["AzureSignTool", "sign", "-kvu", "https://contoso.vault.azure.net", "-kvc", "codesign",
             "-kvm", "-fd", "sha256", "-d", "{description}", "-du", "{url}",
             "-tr", "{timestampUrl}", "-td", "sha256", "{files}"]
  },
  "timestamp": { "urls": ["http://timestamp.digicert.com", "http://timestamp.sectigo.com"] }
}
```

The tool must sign the files in place. With `{timestampUrl}` in `sign`, a failed run is repeated
with the next server; with a separate `"timestamp"` template, only that one is.

## Secrets

- signing.json never holds a secret. Keys that would (`password`, `token`, `secret`, `pin`,
  `username`, ...) are refused (`KOMPOU0402`); keys ending in `Env` hold the **name** of the
  environment variable, and a value that is not a variable name is refused too.
- Kompou reads the variables when the signer starts (`KOMPOU0406` when one is not set) and masks
  their values (`***`) in everything it prints: the command lines it runs, the tools' output,
  the diagnostics.
- jsign gets passwords as `env:NAME` and reads them itself; nothing secret is on its command line.
- gpg reads the passphrase of `passphraseEnv` from a file that only the user can read, as rcodesign does with the password of a
  `.p12`. Kompou removes it when the run ends.
- External tools get their arguments as an array, never through a shell, and Kompou changes no
  certificate store.

## Timestamps

A signature without a timestamp stops being valid when the certificate expires; with one, it stays
valid. A timestamp is therefore required: signing.json without `timestamp` is an error (`KOMPOU0404`).
`"timestamp": "none"` must be written out, and is reported on every build (`KOMPOU0405`): for test
certificates only. The macOS signers use Apple's timestamp server when `timestamp` is left out. The `gpg` signer takes no
`timestamp`: rpm does not use one.

The servers are tried in order, each `retries + 1` times with `retryWait` seconds between attempts
(defaults 3 and 10). When every server fails, the build fails (`KOMPOU0410`). signtool signs first and
then adds the timestamp in a separate step, so a timestamp server that is down never repeats the
signing (which matters for cloud signing that is billed per signature).

| Service | Server |
| ------- | ------ |
| Azure Artifact Signing | `http://timestamp.acs.microsoft.com` |
| SSL.com | `http://ts.ssl.com` |
| DigiCert | `http://timestamp.digicert.com` |
| Sectigo | `http://timestamp.sectigo.com` |

## Checks after signing

Kompou does not trust a tool's exit code alone. After signing it reads the signatures itself:

- every file it signed has an Authenticode signature (PE certificate table, script signature block,
  cabinet reserve area, the package's `DigitalSignature` stream);
- the finished package contains the signed files: Kompou extracts every file from the cabinets
  (embedded and external) and the Binary table and compares them with the signed copies. A file that
  was to be signed but is in the package unsigned fails the build (`KOMPOU0412`), and so does any
  missing signature;
- `verify` in signing.json, when given, runs on every signed file (`KOMPOU0413` when it fails).

Kompou checks that the signatures are there and well-formed; whether Windows trusts the certificate
is up to the certificate. Check a release with `signtool verify /pa /all package.msi`.

## Signing in a separate CI job

A CI job that holds signing credentials should run as little as possible. `kompou stage` and
`kompou sign` split the build so that the signing job runs only Kompou's signing steps, on files
the build job produced:

```console
build job:    kompou stage installer.ts -o staging
signing job:  kompou sign --stage payload staging --signing signing.json
build job:    kompou build installer.ts -o out/app.msi --payload staging
signing job:  kompou sign --stage msi out/app.msi --payload staging --signing signing.json
```

- `kompou stage` checks the definition and copies the files to sign into `staging`, with the plan in
  `staging/kompou-stage.json`.
- `kompou sign --stage payload` reads only the staging folder: no definition, no esbuild, no custom
  action code runs in the signing job.
- `kompou build --payload` uses the signed copies. It fails if the payload is not signed yet
  (`KOMPOU0419`), or if the definition or a source file changed since staging (`KOMPOU0418`).
- Every step that reads a staging folder refuses one that leads outside itself: with a link in the path of a
  file to sign, or a link in a macOS bundle that leaves the bundle (`KOMPOU0417`).
- `kompou sign --stage msi` signs the external cabinets, records them in the package, signs the
  package and runs the checks. With `--payload`, it also checks that the package contains the signed
  files.

`kompou build --signing` runs the same steps in one process.

## External cabinets

With `media.layout: "external"`, the cabinets ship next to the package. Kompou signs them before
the database is written and, with `verifyExternalCabinets` (default), records each cabinet's signer
certificate in `MsiDigitalCertificate` and `MsiDigitalSignature`. Windows Installer then refuses a
cabinet that was changed or replaced by one signed with another certificate. The package's own
signature covers the database, and with it these records.

`kompou import` leaves the records out of the definition it writes, since a rebuilt package has new
cabinets: build it with `--signing` to record them again.

## macOS packages

A kompou can be built without the macOS targets ([macos.md](macos.md#a-kompou-without-the-macos-targets)). Every build reads
the macOS signers and keys of signing.json; with a `.msi` they are refused, as jsign and signtool are
for macOS code (`KOMPOU0421`).

`kompou build --target pkg --signing signing.json` signs a macOS installer package in the order that
Apple checks it (`--target dmg`: [disk images](#disk-images) below):

1. **Code.** Kompou copies the bundles (`.app`, `.vst3`, `.component`, `.clap`: any folder of the
   payload with `Contents/Info.plist`) and the Mach-O files outside bundles into the staging folder.
   The signer signs the copies with the Developer ID Application certificate, the hardened runtime and
   a timestamp. A bundle is signed as a whole, from the inside out, with the bundles and Mach-O files
   nested in it, frameworks too. Signing adds `Contents/_CodeSignature/CodeResources`, and the package gets
   the signed folder. A framework outside a bundle (in `/Library/Frameworks`) is not signed as a whole, only its
   Mach-O files: sign it before the build, and keep its signature with `alreadySigned: "skip"`.
2. **The package.** The `.pkg` built from the signed copies is signed with the Developer ID
   Installer certificate.
3. **Notarization.** With `notarization` in signing.json, the signed `.pkg` goes to Apple's notary
   service. Kompou waits for Apple's answer (`maxWaitSeconds`, default 1800) and staples the ticket to
   the `.pkg`, so that Gatekeeper accepts it without asking Apple. A rejection fails the build
   (`KOMPOU0422`); the notary log names the files that Apple rejected.

The definition's `signing` applies. `include` and `exclude` match the source path of a Mach-O file
or the folder of a bundle (`"plugins/Synth.vst3"`); a file inside a bundle is signed with its bundle,
and `include` cannot add a file that is neither (`KOMPOU0414`). A signature made with a certificate
counts as signed for `alreadySigned`. The ad hoc signature that the linker gives arm64 code does
not: it is replaced. Apple's code carries one signature, so `alreadySigned: "append"` is an error
for signed macOS code (`KOMPOU0421`). When one definition builds both targets, write
`alreadySigned: target() === "msi" ? "append" : "skip"`.

**Signers.**

| `signer` | Runs on | Signs | Notarizes |
| -------- | ------- | ----- | --------- |
| `rcodesign` | Windows, macOS, Linux | Mach-O files, bundles, the `.pkg`, the `.dmg` | yes, with an App Store Connect API key |
| `apple` | macOS: Xcode's `codesign`, `productsign`, `notarytool` and `stapler` | Mach-O files, bundles, the `.pkg`, the `.dmg` | yes, with an API key or a `keychainProfile` |
| `quill` ([experimental](compatibility.md#experimental)) | macOS, Linux | Mach-O files only; a bundle, the `.pkg` or the `.dmg` is `KOMPOU0421` | no |
| `command` | anywhere | what the command does; `{kind}` is `macho`, `bundle`, `pkg` or `dmg` | no |

[rcodesign](https://github.com/indygreg/apple-platform-rs) (apple-codesign) is the recommended
signer. It signs and notarizes on any system, so a Windows or Linux CI job can make a release
`.pkg`. Kompou is tested with version 0.29.0: put it on `PATH`, or give
`"rcodesign": { "path": "..." }`. jsign and signtool sign only Windows files, and the macOS signers
sign no Windows files (`KOMPOU0421`).

rcodesign, with `.p12` files and an App Store Connect API key:

```json
{
  "signer": "rcodesign",
  "developerIdApplication": { "type": "pkcs12", "file": "certs/developer-id-application.p12", "passwordEnv": "MACOS_APP_P12_PASSWORD" },
  "developerIdInstaller": { "type": "pkcs12", "file": "certs/developer-id-installer.p12", "passwordEnv": "MACOS_INSTALLER_P12_PASSWORD" },
  "notarization": { "issuer": "00000000-0000-0000-0000-000000000000", "keyId": "ABCDE12345", "keyFile": "certs/AuthKey_ABCDE12345.p8" }
}
```

apple, on a Mac, with identities in a keychain and the credentials that
`xcrun notarytool store-credentials` saved:

```json
{
  "signer": "apple",
  "developerIdApplication": { "type": "keychain", "identity": "Developer ID Application: Example Inc (TEAMID1234)" },
  "developerIdInstaller": { "type": "keychain", "identity": "Developer ID Installer: Example Inc (TEAMID1234)", "keychain": "build.keychain" },
  "notarization": { "keychainProfile": "kompou-notary" }
}
```

| Key | Meaning |
| --- | ------- |
| `developerIdApplication` | the certificate for code and for the `.dmg`. `"type": "pkcs12"` (rcodesign, quill): `file`, `passwordEnv`; `"type": "keychain"` (apple): `identity` (its name or SHA-1 hash), `keychain` |
| `developerIdInstaller` | the certificate for the `.pkg` (rcodesign, apple), with the same keys |
| `notarization` | `issuer`, `keyId` and `keyFile` (the `.p8` file of an App Store Connect API key), or `keychainProfile` (apple); `maxWaitSeconds` from 60 to 86400 (default 1800). It needs both certificates and timestamps (`KOMPOU0403`) |
| `timestamp` | optional: Apple's timestamp server by default; `urls` for other servers; `"none"` for tests only, and not with `notarization` |
| `rcodesign`, `quill` | `path` of the tool (default: `PATH`) |

The `keystore` of jsign and signtool is not used by the macOS signers (`KOMPOU0403`).

**Without certificates** the code is signed ad hoc: digests and the hardened runtime, but no
identity. That is enough for tests and for arm64 Macs to run the code, but Gatekeeper treats it as
unsigned. A `.pkg` cannot be signed ad hoc, so without `developerIdInstaller` it stays unsigned. Each
of these is a warning (`KOMPOU0423`), and so is a `.pkg` that is signed but not notarized. The
smallest signing.json signs ad hoc:

```json
{ "signer": "rcodesign" }
```

**Secrets.** rcodesign reads a `.p12` password only from its command line or from a file. Kompou
writes the password into a file that only the user can read, in a folder of its own, for one run of
rcodesign, and then overwrites and removes it. The API key takes the same path:
`rcodesign encode-app-store-connect-api-key` writes it into a private folder, which is removed after
the submission. quill gets the `.p12` and its password in its environment (`QUILL_SIGN_P12`,
`QUILL_SIGN_PASSWORD`).

**In separate steps**, as for `.msi` builds ([Signing in a separate CI job](#signing-in-a-separate-ci-job)):

```console
build job:    kompou stage installer.ts --target pkg -o staging
signing job:  kompou sign --stage payload staging --signing signing.json
build job:    kompou build installer.ts --target pkg -o out/plugin.pkg --payload staging
signing job:  kompou sign --stage pkg out/plugin.pkg --signing signing.json
signing job:  kompou sign --stage pkg "out/Uninstall plugin.pkg" --signing signing.json
```

The [uninstaller](macos.md#uninstalling) next to the package is a package of its own: `kompou build --signing`
signs and notarizes it too, as a second submission, and in separate steps it is signed like the first. The one in a
[disk image](#disk-images) is signed in the build and notarized with the image.

The staging folder has the symbolic links of the bundles. Pass it on as a `.tar`: an artifact of a CI service may have
the files that they point to instead, and the signature would not hold (`KOMPOU0418`).

`kompou sign --stage pkg` signs the `.pkg`, notarizes it and staples the ticket. A `.pkg` that is
signed already is refused (`KOMPOU0421`): build it again. A staging folder made for one target is
refused by the other (`KOMPOU0418`).

**Checks.** After signing, Kompou reads the signatures itself: every slice of a Mach-O file has a
code signature (made with a certificate, unless the code is signed ad hoc), every bundle has
`CodeResources` and a signed main executable, and the `.pkg` has a signature in its table of
contents (`KOMPOU0412`). The package is built from the signed copies (`KOMPOU0418` when a source
changed after staging). `verify` runs on every signed file and on the `.pkg`. Whether Apple accepts
the signatures is decided by notarization. Check a release on a Mac:

```console
pkgutil --check-signature out/plugin.pkg
spctl --assess --type install -vv out/plugin.pkg     # accepted, source=Notarized Developer ID
xcrun stapler validate out/plugin.pkg
```

### Entitlements

An `.app` or a command line tool that runs with the hardened runtime needs an entitlement for some things, such as the microphone
(`com.apple.security.device.audio-input`) or a JIT compiler (`com.apple.security.cs.allow-jit`). Plug-ins need none of
their own: they run with the entitlements of their host.

signing.json and the definition have no key for entitlements. Give them to the code before `kompou build`; an ad hoc signature is enough:

```console
codesign --force --sign - --entitlements Synth.entitlements Synth.app
```

Kompou replaces that signature by one with the certificate of signing.json, the hardened runtime and a timestamp. What becomes of the
entitlements depends on the signer:

- `rcodesign` and `apple` keep them, also `com.apple.security.get-task-allow`, which Xcode gives to builds for the debugger and
  notarization refuses: package a release build;
- for `command`, it depends on the command, and `quill` was not checked. Kompou compares the code before and after signing, and warns about each program that
  lost entitlements (`KOMPOU0426`). The build goes on.

An app that is already signed with a certificate stays as it is, with its entitlements (`alreadySigned: "skip"`, the default). For
notarization it needs a Developer ID Application certificate, the hardened runtime and a timestamp.

### Disk images

`kompou build --target dmg --signing signing.json` signs the code and the `.pkg` as above, and the
[uninstaller](macos.md#uninstalling) like the `.pkg`, puts both on the volume of the disk image, and then signs the `.dmg`:

1. **Code**, as for a `.pkg`.
2. **The package and the uninstaller**, signed with the Developer ID Installer certificate. They are not
   notarized on their own: the notarization of the disk image covers them. The ticket is stapled to the image only, so a Mac that
   opens a copy of one of them outside the image asks Apple for the ticket over the network.
3. **The disk image**, signed with the Developer ID Application certificate and a timestamp (a code
   signature in the image, which `codesign` and `spctl` read).
4. **Notarization.** With `notarization`, the `.dmg` goes to Apple's notary service, which checks the
   packages and the code inside it too, and the ticket is stapled to the `.dmg`.

Without `developerIdApplication` the `.dmg` stays unsigned (`KOMPOU0423`): an ad hoc signature of a
disk image is of no use to Gatekeeper. `--staging`, `--payload` and `--dry-run` work as for a
`.pkg`. A `.dmg` is signed in the build that writes it: there is no `kompou sign --stage dmg`; sign
the payload in a separate job and build the disk image with `--payload` and `--signing`.

Check a release on a Mac:

```console
codesign --verify --verbose=2 out/plugin.dmg
spctl --assess --type open --context context:primary-signature -vv out/plugin.dmg   # accepted, source=Notarized Developer ID
xcrun stapler validate out/plugin.dmg
```

## Notes

- **Drivers.** `.sys` files are signed like other PE files, but `alreadySigned: "replace"` never
  replaces the signature of a kernel-mode driver (`KOMPOU0415`). Drivers for Windows 10 and later
  need Microsoft's attestation or WHQL signature, which a code signing certificate cannot give.
- **Data after the last section.** Self-extracting archives and some packed programs keep data at
  the end of the file, where the signature is appended. Kompou warns (`KOMPOU0416`); test the signed
  file, or `exclude` it.
- **Scripts.** Signing appends a signature block to `.ps1`/`.vbs`/`.wsf` files. PowerShell checks it
  under the `AllSigned` and `RemoteSigned` policies.
- **The custom action host** is signed with the payload, after Kompou has written the scripts into
  it. Its signature is replaced even if it had one.
- **macOS and Linux.** jsign and command signers work; signtool does not (`KOMPOU0407`).
  `kompou build --signing` records external cabinets as on Windows, but `kompou sign --stage msi`
  would have to change a finished package, which the MSI layer of the port cannot do yet
  (`KOMPOU0420`): run that step on Windows, or set `verifyExternalCabinets: false`.
- **Diagnostics** of signing are `KOMPOU0400`–`0499`: see [diagnostics.md](diagnostics.md#code-signing-kompou04000499).
