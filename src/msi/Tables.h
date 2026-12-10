// In-memory form of an MSI database: tables, rows, extra streams and summary
// information. The middle layer (Lower.cpp) fills this; Writer.cpp persists it
// with msi.dll.
#pragma once

#include "core/Diagnostics.h"
#include "msi/Schema.h"

#include <cstdint>
#include <initializer_list>
#include <map>
#include <string>
#include <variant>
#include <vector>

namespace kompou::msi {

/// A binary cell is streamed from a file on disk.
struct StreamSource {
    std::string path;
};

using Cell = std::variant<std::monostate, int, std::string, StreamSource>;
using Row = std::vector<Cell>;

struct Table {
    TableDef def;
    std::vector<Row> rows;
    std::vector<std::string> rowOrigins;  // diagnostic location per row ("" for generated)

    /// Adds a row by column name; unspecified columns are null.
    Row& add(std::initializer_list<std::pair<const char*, Cell>> cells, std::string origin = {});
    Row& addRow(Row row, std::string origin = {});

    /// Finds the first row whose primary key equals `key` (single-column keys only).
    const Row* findByKey(const std::string& key) const;
};

struct SummaryInfo {
    int codepage = 1252;
    std::string title = "Installation Database";
    std::string subject;
    std::string author;
    std::string keywords = "Installer";
    std::string comments;
    std::string templ;          // PID_TEMPLATE  "x64;1033"
    std::string lastAuthor;
    std::string revisionNumber; // PID_REVNUMBER = package code
    int pageCount = 200;        // PID_PAGECOUNT = minimum installer version (schema)
    int wordCount = 2;          // PID_WORDCOUNT: bit 1 compressed, bit 3 no elevation prompt
    std::string appName;
    int security = 2;           // read-only recommended
    int64_t fileTime = 0;       // FILETIME for create/last-save; 0 = now
};

struct Database {
    std::map<std::string, Table> tables;
    std::vector<std::pair<std::string, std::string>> streams;  // _Streams name -> file path
    SummaryInfo summary;
    int codepage = 1252;

    /// Returns the table, creating it from the standard schema if needed.
    /// Throws FatalError if the table is not a standard table.
    Table& table(const std::string& name);
    /// Creates a custom table with the given definition (or returns the existing one).
    Table& customTable(const TableDef& def);
    bool has(const std::string& name) const { return tables.count(name) != 0; }

    /// Checks types, nullability, widths, duplicate keys and foreign keys
    /// declared in _Validation. Adds diagnostics; returns false on errors.
    bool validate(Diagnostics& diags) const;
};

std::string cellToString(const Cell& c);

} // namespace kompou::msi
