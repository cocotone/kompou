// Localization: one package per culture.
//
// A build has one culture ("ja-JP"): --culture, else product.language of the definition, else
// en-US. It gives the default ProductLanguage (LCID) and database code page, and selects the
// strings file <strings dir>/<culture>.json:
//
//   {
//     "culture": "de-DE",
//     "font": { "face": "Segoe UI", "size": 9 },
//     "strings": { "ProductName": "..." },   // loc("ProductName") / "!(loc.ProductName)"
//     "ui": { "Next": "&Weiter" },            // dialog texts (ids of docs/ui.md)
//     "uiText": { "bytes": "Bytes" }         // UIText table
//   }
//
// English (en-*) and Japanese (ja-*) dialog texts are built in; for other languages the file
// must give all of them (`kompou strings <culture>` writes a template).
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

#include <map>
#include <string>
#include <vector>

namespace kompou::ir {

struct Culture {
    std::string name;   // "ja-JP"
    int lcid = 0;       // 1041
    int codepage = 0;   // ANSI code page, 932; 0 = the locale has none
    bool requested = false;  // given with --culture (not derived from product.language)
};

/// Windows locale name -> LCID and ANSI code page. False for unknown names.
bool cultureFromName(const std::string& name, Culture& out);
/// LCID -> culture (false for unknown LCIDs).
bool cultureFromLcid(int lcid, Culture& out);
/// "en" or "ja" when the dialog texts of the culture's language are built in, else "".
std::string builtinTextLanguage(const std::string& culture);

struct StringFile {
    std::string path;   // the file that was read ("" = none)
    std::map<std::string, std::string> strings, ui, uiText;
    std::string fontFace;
    int fontSize = 0;
};

/// A loc() reference that was replaced, for the code page check after the package is read.
struct LocUse {
    std::string id, where, text;
};

/// The culture of a build: `requested` (--culture), else product.language in the evaluated
/// definition, else en-US.
bool resolveCulture(const std::string& requested, const std::string& definitionJson, Culture& out, Diagnostics& d);

/// Reads <dir>/<culture>.json, else <dir>/<language>.json ("de.json"). A missing file is not an
/// error (out.path stays empty).
bool loadStringFile(const std::string& dir, const Culture& c, StringFile& out, Diagnostics& d);

/// Replaces every "!(loc.Id)" in the strings of the definition (loc("Id") returns that token).
bool substituteLoc(std::string& definitionJson, const Culture& c, const StringFile& sf, const std::string& stringsDir,
                   std::vector<LocUse>& uses, Diagnostics& d);

/// After the definition is read: default ProductLanguage and code page from the culture, the
/// dialog texts and font of the strings file, and the code page check of the loc() texts.
void applyCulture(Package& pkg, const Culture& c, const StringFile& sf, const std::vector<LocUse>& uses, Diagnostics& d);

/// The strings file for `culture` with every dialog text id: the built-in texts of its language
/// (English for other languages), merged with `existing` (kept as they are). `added` counts the
/// texts that were not in `existing`.
std::string stringFileTemplate(const std::string& culture, const std::string& existing, int& added, Diagnostics& d);

} // namespace kompou::ir
