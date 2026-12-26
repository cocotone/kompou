// Reading an MSI back: a structured snapshot of all tables (used by `kompou dump`,
// `kompou diff` and `kompou build --baseline`) and its stable JSON form.
#pragma once

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace kompou::msi {

struct DumpOptions {
    bool includeValidation = false;  // _Validation is large and generated; skipped by default
    bool includeVolatile = false;    // package code and timestamps change on every build
    /// Bytes of text the tables may have. A package stores a text once for all the cells that have it, so a small one can
    /// have tables of many gigabytes; those of the largest products are far below this.
    size_t maxText = size_t(256) * 1024 * 1024;
};

struct SnapshotCell {
    enum class Kind { Null, Integer, String, Stream } kind = Kind::Null;
    std::string text;  // integer/string value, or "<bytes>:<sha1>" for streams
    std::string pe;    // streams that are PE images: what they mean (msi/PeMeaning.h), as JSON; "" otherwise
    /// The JSON value; with `withPe`, a PE stream also carries "pe" (snapshotJson; `kompou diff` shows the bytes).
    std::string json(bool withPe = false) const;
    bool operator==(const SnapshotCell& o) const { return kind == o.kind && text == o.text; }
};

struct SnapshotTable {
    std::vector<std::string> columns;
    std::vector<std::string> types;  // MSICOLINFO_TYPES, e.g. "s72", "i2", "v0"
    std::vector<bool> isKey;
    /// Rows by primary key ("<key1>/<key2>" with raw values); std::map keeps them sorted.
    std::map<std::string, std::vector<SnapshotCell>> rows;

    int column(const std::string& name) const;
    /// Raw text of a cell ("" for null or missing).
    std::string get(const std::string& key, const std::string& column) const;
};

struct Snapshot {
    std::vector<std::pair<std::string, std::string>> summary;  // property name -> JSON value
    std::map<std::string, SnapshotTable> tables;

    const SnapshotTable* table(const std::string& name) const {
        auto it = tables.find(name);
        return it == tables.end() ? nullptr : &it->second;
    }
    /// Property table value ("" if absent).
    std::string property(const std::string& name) const;
};

/// Reads every table of an MSI via msi.dll.
Snapshot readSnapshot(const std::string& msiPath, const DumpOptions& opt = {});

/// The bytes of the named rows of the Binary table (absent names are skipped).
std::map<std::string, std::string> readBinaryStreams(const std::string& msiPath, const std::set<std::string>& names);

/// Stable JSON document:
///   { "summary": {...}, "tables": { "<Table>": { "columns": [...], "rows": [ {...} ] } } }
/// Rows are sorted by primary key so the output is suitable for diffs. A stream is { "bytes", "sha1" }, and a PE
/// image also has "pe", what it means apart from the layout of its resource section (msi/PeMeaning.h).
std::string snapshotJson(const Snapshot& s);

inline std::string dumpTablesJson(const std::string& msiPath, const DumpOptions& opt = {}) {
    return snapshotJson(readSnapshot(msiPath, opt));
}

} // namespace kompou::msi
