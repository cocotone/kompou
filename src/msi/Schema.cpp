#include "msi/Schema.h"

#include <map>

namespace kompou::msi {

namespace {

struct RawColumn {
    const char* table;
    const char* column;
    unsigned type;
    const char* nullable;
    const char* minValue;
    const char* maxValue;
    const char* keyTable;
    const char* keyColumn;
    const char* category;
    const char* set;
};

const RawColumn kRawColumns[] = {
#define KOMPOU_COLUMN(t, c, ty, n, mn, mx, kt, kc, cat, set) {t, c, ty, n, mn, mx, kt, kc, cat, set},
#include "msi/StandardSchema.generated.inc"
#undef KOMPOU_COLUMN
};

ColumnDef decodeColumn(const RawColumn& r) {
    // _Columns type encoding: width 0x00FF, localizable 0x0200, 0x0800 => string/object,
    // 0x0400 together with 0x0800 => string, nullable 0x1000, primary key 0x2000.
    ColumnDef c;
    c.name = r.column;
    c.width = int(r.type & 0xFF);
    if (r.type & 0x0800)
        c.kind = (r.type & 0x0400) ? ColumnKind::String : ColumnKind::Binary;
    else
        c.kind = ColumnKind::Integer;
    c.localizable = (r.type & 0x0200) != 0;
    c.nullable = (r.type & 0x1000) != 0;
    c.primaryKey = (r.type & 0x2000) != 0;
    c.vMinValue = r.minValue;
    c.vMaxValue = r.maxValue;
    c.vKeyTable = r.keyTable;
    c.vKeyColumn = r.keyColumn;
    c.vCategory = r.category;
    c.vSet = r.set;
    return c;
}

struct Registry {
    std::vector<TableDef> tables;
    std::map<std::string, size_t, std::less<>> index;

    Registry() {
        for (auto& r : kRawColumns) {
            auto it = index.find(r.table);
            if (it == index.end()) {
                index.emplace(r.table, tables.size());
                tables.push_back(TableDef{r.table, {}});
                it = index.find(r.table);
            }
            tables[it->second].columns.push_back(decodeColumn(r));
        }
    }
};

const Registry& registry() {
    static const Registry r;
    return r;
}

} // namespace

std::string ColumnDef::idtType() const {
    char letter = 's';
    switch (kind) {
    case ColumnKind::String: letter = localizable ? 'l' : 's'; break;
    case ColumnKind::Integer: letter = 'i'; break;
    case ColumnKind::Binary: letter = 'v'; break;
    }
    if (nullable) letter = char(letter - 'a' + 'A');
    return std::string(1, letter) + std::to_string(width);
}

int TableDef::columnIndex(std::string_view column) const {
    for (size_t i = 0; i < columns.size(); ++i)
        if (columns[i].name == column) return int(i);
    return -1;
}

std::string TableDef::createSql() const {
    // Windows Installer SQL syntax: "CREATE TABLE" (see "SQL Syntax" in the reference).
    std::string sql = "CREATE TABLE `" + name + "` (";
    std::string keys;
    for (size_t i = 0; i < columns.size(); ++i) {
        auto& c = columns[i];
        if (i) sql += ", ";
        sql += "`" + c.name + "` ";
        switch (c.kind) {
        case ColumnKind::String: sql += c.width == 0 ? "LONGCHAR" : "CHAR(" + std::to_string(c.width) + ")"; break;
        case ColumnKind::Integer: sql += c.width == 4 ? "LONG" : "SHORT"; break;
        case ColumnKind::Binary: sql += "OBJECT"; break;
        }
        if (!c.nullable) sql += " NOT NULL";
        if (c.localizable) sql += " LOCALIZABLE";
        if (c.primaryKey) {
            if (!keys.empty()) keys += ", ";
            keys += "`" + c.name + "`";
        }
    }
    sql += " PRIMARY KEY " + keys + ")";
    return sql;
}

const TableDef* findStandardTable(std::string_view name) {
    auto& r = registry();
    auto it = r.index.find(name);
    return it == r.index.end() ? nullptr : &r.tables[it->second];
}

const std::vector<TableDef>& standardTables() { return registry().tables; }

std::optional<ColumnDef> parseIdtType(std::string_view name, std::string_view type) {
    if (type.size() < 2) return std::nullopt;
    ColumnDef c;
    c.name = std::string(name);
    char t = type[0];
    c.nullable = (t >= 'A' && t <= 'Z');
    char lower = c.nullable ? char(t - 'A' + 'a') : t;
    switch (lower) {
    case 's': c.kind = ColumnKind::String; break;
    case 'l': c.kind = ColumnKind::String; c.localizable = true; break;
    case 'i': c.kind = ColumnKind::Integer; break;
    case 'v': c.kind = ColumnKind::Binary; break;
    default: return std::nullopt;
    }
    int width = 0;
    for (char ch : type.substr(1)) {
        if (ch < '0' || ch > '9') return std::nullopt;
        width = width * 10 + (ch - '0');
    }
    if (c.kind == ColumnKind::Integer && width != 2 && width != 4) return std::nullopt;
    if (c.kind == ColumnKind::String && width > 255) return std::nullopt;
    c.width = width;
    return c;
}

} // namespace kompou::msi
