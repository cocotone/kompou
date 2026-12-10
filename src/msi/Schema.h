// Table schema for the MSI back end.
//
// Standard table definitions come from StandardSchema.generated.inc (see
// tools/harvest-schema.py). Custom tables are declared with IDT column type
// notation (the format MsiDatabaseExport writes in the second line of an
// .idt file): s72 = string(72) NOT NULL, S255 = nullable string(255),
// L0 = nullable localizable long string, i2 = 16-bit int, I4 = nullable 32-bit int,
// v0 = binary stream.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kompou::msi {

enum class ColumnKind { String, Integer, Binary };

struct ColumnDef {
    std::string name;
    ColumnKind kind = ColumnKind::String;
    int width = 0;            // characters for strings, bytes (2/4) for integers
    bool nullable = false;
    bool primaryKey = false;
    bool localizable = false;

    // _Validation table data (Windows Installer reference: "_Validation Table")
    std::string vMinValue, vMaxValue, vKeyTable, vKeyColumn, vCategory, vSet;

    std::string idtType() const;  // e.g. "s72"
};

struct TableDef {
    std::string name;
    std::vector<ColumnDef> columns;

    int columnIndex(std::string_view column) const;  // -1 if absent
    std::string createSql() const;
};

/// Looks up a standard table by exact name. Returns nullptr if unknown.
const TableDef* findStandardTable(std::string_view name);

/// All standard tables (for docs and the d.ts generator).
const std::vector<TableDef>& standardTables();

/// Parses one IDT column type ("s72", "I2", ...). Returns nullopt on bad syntax.
std::optional<ColumnDef> parseIdtType(std::string_view name, std::string_view type);

} // namespace kompou::msi
