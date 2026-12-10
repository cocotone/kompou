# Code signing

`kompou build --signing signing.json` signs everything Windows checks in an installer: the programs
and scripts the package installs, Kompou's custom action host, the external cabinets and the
package itself. Kompou decides **what** is signed and **in which order**. A signing tool that you
choose does the signing: jsign, signtool, or any command. Kompou never holds a certificate, a
private key or cloud credentials.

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

`"$schema"` points at `signing.schema.json` (next to `kompou.exe` in the release zip,
`types/signing.schema.json` in the repository), which gives editors completion and checks for
signing.json. JSON has no comments: write them as `"$comment"` keys.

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
| `signer` | `"jsign"` (default), `"signtool"` or `"command"` |
| `jsign` | `jar` (or the `KOMPOU_JSIGN_JAR` environment variable), `java` (default: `JAVA_HOME`, then `PATH`), or `executable` for a jsign launcher |
| `signtool` | `path` of signtool.exe (default: `PATH`, then the newest Windows SDK) |
| `command` | `sign` and optionally `timestamp`: argument templates (see [Any signing command](#any-signing-command)) |
| `keystore` | the key, for jsign and signtool: `type` `"pkcs12"`, `"certStore"`, `"artifactSigning"` or `"esigner"` |
| `timestamp` | `{ "urls": [...], "retries": 3, "retryWait": 10 }`, or `"none"` |
| `verify` | an extra check run on every signed file, e.g. `["osslsigncode", "verify", "-CAfile", "root.pem", "-in", "{file}"]` |

Which keystore each signer takes:

| `keystore.type` | jsign | signtool | Keys |
| --------------- | ----- | -------- | ---- |
| `pkcs12` | yes | yes (`KOMPOU0425`) | `file`, `passwordEnv`, `keyPasswordEnv`, `alias` |
| `certStore` | no | yes | `thumbprint`, `store` (default `My`), `machineStore` |
| `artifactSigning` | yes | yes, with `dlib` | `endpoint`, `account`, `profile`; jsign: `accessTokenEnv`; signtool: `dlib` |
| `esigner` | yes | no | `credentialId`, `usernameEnv`, `passwordEnv`, `totpSecretEnv`, `endpoint` |

jsign is the default because it runs everywhere Java runs (Windows, macOS, Linux, any CI image), reads
passwords from the environment, and covers PE files, scripts, cabinets and packages with one tool.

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
| `{kind}` | `pe`, `script`, `cab` or `msi` |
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
- External tools get their arguments as an array, never through a shell, and Kompou changes no
  certificate store.

## Timestamps

A signature without a timestamp stops being valid when the certificate expires; with one, it stays
valid. A timestamp is therefore required: signing.json without `timestamp` is an error (`KOMPOU0404`).
`"timestamp": "none"` must be written out, and is reported on every build (`KOMPOU0405`): for test
certificates only.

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
- **Diagnostics** of signing are `KOMPOU0400`–`0499`: see [diagnostics.md](diagnostics.md#code-signing-kompou0400kompou0499).
