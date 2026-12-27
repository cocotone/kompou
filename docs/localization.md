# Localization

Kompou builds **one `.msi` per language**. The definition stays the same; the texts that differ
between languages live in a strings file per culture, and `kompou build --culture <name>` picks one. A macOS
package (`--target pkg`, `dmg`) can have all languages in one file: `macos.pkg.cultures`, with the same strings files
([macos.md](macos.md#several-languages)).

```text
installer.ts
strings/
  en-US.json
  ja-JP.json
  de-DE.json
```

```text
kompou build installer.ts --culture de-DE                 -> installer.msi (German)
kompou build installer.ts --culture en-US,ja-JP,de-DE     -> installer-en-US.msi, installer-ja-JP.msi, installer-de-DE.msi
```

Two complete examples in English, Japanese and German: [examples/localized-msi](../examples/localized-msi) builds an `.msi`
for each, [examples/localized-pkg](../examples/localized-pkg/installer.ts) one `.pkg` with all three.

![One definition, a strings file per culture, one .msi per language](images/localization.svg)

## The culture of a build

A culture is a Windows locale name with a region: `en-US`, `ja-JP`, `de-DE`, `fr-FR`, `zh-CN`, …
The build's culture is:

1. `--culture`, else
2. the culture of `product.language` in the definition (1041 → `ja-JP`), else
3. `en-US`.

The culture gives the defaults of two product settings, so leave them out of the definition:

| Setting | Default from the culture | Example (`ja-JP`) |
| ------- | ------------------------ | ----------------- |
| `product.language` | the culture's LCID (ProductLanguage) | 1041 |
| `product.codepage` | the culture's ANSI code page (the database code page) | 932 |

If the definition sets one of them to something else and `--culture` was given, the build warns
(`KOMPOU0307`). Cultures without an ANSI code page (Hindi, for example) need an explicit
`product.codepage` (`KOMPOU0304`); every text must then fit that code page.

The texts of a macOS package are UTF-8: there is no code page to set or to fit.

## Strings files

`strings/<culture>.json` next to the definition (`--strings <dir>` reads them from another
folder). When there is no file for the culture, `strings/<language>.json` (`de.json`) is used.

```json
{
  "culture": "de-DE",
  "font": { "face": "Segoe UI", "size": 9 },
  "strings": {
    "ProductName": "Beispiel",
    "License": "license/de.rtf"
  },
  "ui": { "Next": "&Weiter", "...": "..." },
  "uiText": { "bytes": "Bytes", "...": "..." }
}
```

| Key | |
| --- | - |
| `culture` | the culture of the file; a file for another culture is an error (`KOMPOU0306`) |
| `strings` | texts of the definition, used with `loc("Id")` |
| `ui` | dialog texts by id (the ids of [ui.md](ui.md#texts)) |
| `uiText` | texts Windows Installer shows in the feature tree, the disk space list and the progress dialog |
| `font` | dialog font for this language; `ui.font` of the definition takes precedence |
| `comment`, `$schema` | ignored |

The file is UTF-8 JSON (no comments, no trailing commas).

## loc()

`loc("Id")` is replaced by the text of `strings.Id` in the strings file of the build's culture. It
works in any string of the definition — names, descriptions, registry values, file paths — and
can be part of a longer string:

```ts
import { defineProduct, loc } from "kompou";

export default defineProduct({
  product: { name: loc("ProductName"), /* ... */ },
  directories: { INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: loc("FolderName") } },
  features: { Main: { title: loc("MainFeature"), description: `${loc("MainFeature")} (64-bit)` } },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: { source: loc("Readme"), id: "Readme" } },
  },
  ui: { dialogs: "features", license: loc("License") },
});
```

The token is replaced after the definition is evaluated, so `loc()` returns a placeholder
(`"!(loc.ProductName)"`) while the script runs: compare or transform the text in the strings file,
not in the script. An id that is not in the file is an error with a suggestion (`KOMPOU0301`);
`loc()` without a strings file for the culture is `KOMPOU0300`.

Keep ids (`id` of files, component and directory ids) out of the strings file: they must be the
same in every language, or the packages would not upgrade each other cleanly.

## Dialog texts

English (`en-*`) and Japanese (`ja-*`) dialog texts are built in. The `ui` and `uiText` sections of
the strings file change some of them, and `ui.strings` of the definition changes them for every
language.

For any other language the strings file gives **all** dialog texts; a missing one is an error
that lists the missing ids (`KOMPOU1211`). `kompou strings` writes the file to start from:

```text
kompou strings fr-FR -o strings/fr-FR.json
```

It contains every id with the English text (Japanese for `ja-*`), ready to translate. Run it again
after updating Kompou: the texts already in the file are kept, and new ids are added.

Translating, keep:

- the `&` before the access key, and a different key for each control of a dialog;
- `[ProductName]`, `[LogonUser]` and `[1]`…`[4]`: Windows Installer fills them in;
- the lengths close to the English ones: the controls do not grow. Check the result with
  `kompou preview` (see [ui.md](ui.md#previewing-dialogs)); the build warns about texts that do not
  fit their control (`KOMPOU1222`, [layout checks](ui.md#layout-checks)).

## Code pages

A package database has one code page, and every text in it — names, dialog texts, registry
values — must fit it. With the culture's code page (the default) this holds for the language's
own texts. A text that does not fit is reported where it comes from: the `loc()` id
(`KOMPOU0305`), the dialog text id (`KOMPOU1206`) or the table cell (`KOMPOU3001`).

| Cultures | Code page |
| -------- | --------- |
| English, German, French, Spanish, Italian, Dutch, Portuguese, Nordic languages | 1252 |
| Czech, Polish, Hungarian, Slovak, Slovenian, Croatian, Romanian | 1250 |
| Russian, Ukrainian, Bulgarian, Serbian (Cyrillic) | 1251 |
| Greek | 1253 |
| Turkish | 1254 |
| Japanese | 932 |
| Simplified Chinese | 936 |
| Korean | 949 |
| Traditional Chinese | 950 |

## Upgrades across languages

All languages share the upgrade code, so a newer version in any language upgrades the installed
one (the Upgrade table does not filter by language). Packages of the same version share the
derived ProductCode: a computer has one language of a version installed, and switching to another
language of the same version means uninstalling first.

## Not supported

One `.msi` with several languages — a base language plus embedded language transforms
(`.mst`) — is not built. Windows Installer does not pick such a transform by itself: a setup
program or the command line (`msiexec /i app.msi TRANSFORMS=:1031`) has to apply it, every
language has to be tested through that path, and a transform for a language with another code page
adds its own problems. A per-language package is simpler to build, test and install. To offer one
download for several languages, ship the per-language packages with a small launcher (or a
bootstrapper bundle) that picks one.

## Diagnostics

| Code | Problem |
| ---- | ------- |
| `KOMPOU0300` | `loc()` without a strings file for the culture |
| `KOMPOU0301` | `loc("Id")`: the id is not in the strings file (with a suggestion) |
| `KOMPOU0302` | the strings file is not valid JSON, a section is not an object of texts, `font` is not valid, or the file cannot be written (`kompou strings`) |
| `KOMPOU0303` | unknown culture (`--culture`, `kompou strings`) |
| `KOMPOU0304` | the culture has no ANSI code page; set `product.codepage` |
| `KOMPOU0305` | a `loc()` text does not fit the database code page |
| `KOMPOU0306` | unknown key in the strings file, or the file is for another culture |
| `KOMPOU0307` | `product.language` / `product.codepage` differ from the requested culture (warning) |
| `KOMPOU1206` | a dialog text does not fit the database code page |
| `KOMPOU1210` | `ui.language` (removed: the texts follow the culture) |
| `KOMPOU1211` | dialog texts missing for a culture without built-in texts |
