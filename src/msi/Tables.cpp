#include "msi/Tables.h"

#include "core/Text.h"

#include <set>
#include <string_view>
#include <unordered_set>

namespace kompou::msi {

std::string cellToString(const Cell& c) {
    if (auto s = std::get_if<std::string>(&c)) return *s;
    if (auto i = std::get_if<int>(&c)) return std::to_string(*i);
    if (auto f = std::get_if<StreamSource>(&c)) return "<stream " + f->path + ">";
    return {};
}

Row& Table::add(std::initializer_list<std::pair<const char*, Cell>> cells, std::string origin) {
    Row row(def.columns.size());
    for (auto& [name, value] : cells) {
        int idx = def.columnIndex(name);
        if (idx < 0)
            throw FatalError("KOMPOU9001", "internal: table " + def.name + " has no column " + name,
                             "This is a bug in Kompou. Please report it with the definition that triggered it.");
        row[size_t(idx)] = value;
    }
    return addRow(std::move(row), std::move(origin));
}

Row& Table::addRow(Row row, std::string origin) {
    rows.push_back(std::move(row));
    rowOrigins.push_back(std::move(origin));
    return rows.back();
}

const Row* Table::findByKey(const std::string& key) const {
    for (auto& r : rows)
        if (auto s = std::get_if<std::string>(&r[0]); s && *s == key) return &r;
    return nullptr;
}

Table& Database::table(const std::string& name) {
    auto it = tables.find(name);
    if (it != tables.end()) return it->second;
    auto def = findStandardTable(name);
    if (!def)
        throw FatalError("KOMPOU2001", "unknown table '" + name + "'",
                         "Use a standard Windows Installer table name (case-sensitive, e.g. 'Property', 'Registry'),\n"
                         "or declare a custom table with columns: table(\"" + name +
                             "\", { columns: { Key: \"s72*\", Value: \"S255\" } }).");
    return tables.emplace(name, Table{*def, {}, {}}).first->second;
}

Table& Database::customTable(const TableDef& def) {
    auto it = tables.find(def.name);
    if (it != tables.end()) return it->second;
    return tables.emplace(def.name, Table{def, {}, {}}).first->second;
}

bool Database::validate(Diagnostics& diags) const {
    bool ok = true;
    for (auto& [name, t] : tables) {
        std::set<std::string> keys;
        for (size_t ri = 0; ri < t.rows.size(); ++ri) {
            auto& row = t.rows[ri];
            std::string where = t.rowOrigins[ri].empty() ? "table " + name : t.rowOrigins[ri];
            std::string key;
            for (size_t ci = 0; ci < t.def.columns.size(); ++ci) {
                auto& col = t.def.columns[ci];
                auto& cell = row[ci];
                bool isNull = std::holds_alternative<std::monostate>(cell) ||
                              (std::holds_alternative<std::string>(cell) && std::get<std::string>(cell).empty());
                if (isNull && !col.nullable) {
                    diags.error("KOMPOU2002", where,
                                "column " + name + "." + col.name + " is required (NOT NULL) but has no value",
                                "Set '" + col.name + "' on this row. Expected " +
                                    (col.kind == ColumnKind::Integer ? "an integer" : "a string") +
                                    (col.vCategory.empty() ? "" : " of category " + col.vCategory) + ".");
                    ok = false;
                    continue;
                }
                if (isNull) {
                    if (col.primaryKey) key += "\x1f";
                    continue;
                }
                switch (col.kind) {
                case ColumnKind::Integer:
                    if (!std::holds_alternative<int>(cell)) {
                        diags.error("KOMPOU2003", where,
                                    "column " + name + "." + col.name + " must be an integer, got '" + cellToString(cell) + "'",
                                    "Pass a number (not a string) for '" + col.name + "'.");
                        ok = false;
                    } else {
                        int v = std::get<int>(cell);
                        if (col.width == 2 && (v < -32767 || v > 32767)) {
                            diags.error("KOMPOU2004", where,
                                        "column " + name + "." + col.name + " is a 16-bit column; value " + std::to_string(v) +
                                            " is out of range",
                                        "Use a value between -32767 and 32767.");
                            ok = false;
                        }
                    }
                    break;
                case ColumnKind::String:
                    if (!std::holds_alternative<std::string>(cell)) {
                        diags.error("KOMPOU2003", where,
                                    "column " + name + "." + col.name + " must be a string, got '" + cellToString(cell) + "'",
                                    "Pass a string for '" + col.name + "' (wrap numbers in quotes).");
                        ok = false;
                    } else if (col.width > 0) {
                        auto w = widen(std::get<std::string>(cell)).size();
                        if (int(w) > col.width) {
                            diags.error("KOMPOU2005", where,
                                        "value of " + name + "." + col.name + " is " + std::to_string(w) +
                                            " characters long; the column allows " + std::to_string(col.width),
                                        "Shorten the value. Identifiers are limited to 72 characters.");
                            ok = false;
                        }
                    }
                    break;
                case ColumnKind::Binary:
                    if (!std::holds_alternative<StreamSource>(cell)) {
                        diags.error("KOMPOU2003", where, "column " + name + "." + col.name + " is a binary column",
                                    "Pass { file: \"path/to/file\" } for binary columns.");
                        ok = false;
                    }
                    break;
                }
                if (col.primaryKey) key += cellToString(cell) + "\x1f";
            }
            if (!key.empty() && !keys.insert(key).second) {
                diags.error("KOMPOU2006", where, "duplicate primary key in table " + name + ": " + replaceAll(key, "\x1f", "/"),
                            "Each row of a table needs a unique primary key. Rename one of the rows (ids are case-sensitive).");
                ok = false;
            }
        }
    }
    if (!ok) return false;

    // Foreign keys from _Validation (KeyTable / KeyColumn). Only checks single-table refs
    // whose target table is present; the ICE validation covers the rest.
    std::map<const Table*, std::unordered_set<std::string_view>> keysOf;  // the first column, as in findByKey()
    for (auto& [name, t] : tables)
        for (auto& col : t.def.columns)
            if (auto target = tables.find(col.vKeyTable); target != tables.end()) keysOf[&target->second];
    for (auto& [t, keys] : keysOf)
        for (auto& row : t->rows)
            if (auto s = std::get_if<std::string>(&row[0])) keys.insert(*s);
    for (auto& [name, t] : tables) {
        for (size_t ci = 0; ci < t.def.columns.size(); ++ci) {
            auto& col = t.def.columns[ci];
            if (col.vKeyTable.empty() || col.vKeyTable.find(';') != std::string::npos || col.vKeyColumn != "1") continue;
            if (col.vCategory != "Identifier") continue;
            auto target = tables.find(col.vKeyTable);
            for (size_t ri = 0; ri < t.rows.size(); ++ri) {
                auto s = std::get_if<std::string>(&t.rows[ri][ci]);
                if (!s || s->empty()) continue;
                if (col.vKeyTable == name && col.name.find("Parent") != std::string::npos && *s == cellToString(t.rows[ri][0]))
                    continue;  // self-reference (e.g. TARGETDIR)
                bool found = target != tables.end() && keysOf[&target->second].count(*s) != 0;
                if (!found) {
                    std::string where = t.rowOrigins[ri].empty() ? "table " + name : t.rowOrigins[ri];
                    diags.error("KOMPOU2007", where,
                                name + "." + col.name + " refers to '" + *s + "' which does not exist in table " + col.vKeyTable,
                                "Define '" + *s + "' (ids are case-sensitive) or fix the reference.");
                    ok = false;
                }
            }
        }
    }
    return ok;
}

} // namespace kompou::msi
