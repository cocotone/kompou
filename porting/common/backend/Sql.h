// Both backends: the part of Windows Installer SQL the root issues.
// The rust backend runs it itself; the gnome backend checks it here and hands the text to libmsi.
//
//   CREATE TABLE `T` (`c` <type> [NOT NULL] [TEMPORARY] [LOCALIZABLE], ... PRIMARY KEY `a`[, `b` ...])
//     <type>: CHAR[(n)], CHARACTER[(n)], LONGCHAR, SHORT, INT, INTEGER, LONG, OBJECT
//   SELECT * FROM `T`
//   SELECT `a`[, `b` ...] FROM `T`
//
// Anything else (WHERE, ORDER BY, INSERT, DELETE, DROP, parameters) is a syntax error here: the root uses it only in
// msi/Validate.cpp, which porting replaces. Identifiers may be quoted with backticks or bare.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace kompou_backend::sql {

enum class Type { Short, Long, Char, Object };

struct ColumnDef {
    std::string name;
    Type type = Type::Char;
    int width = 0;  // Char: maximum length, 0 for LONGCHAR / CHAR without a length
    bool notNull = false;
    bool temporary = false;
    bool localizable = false;
};

struct Create {
    std::string table;
    std::vector<ColumnDef> columns;
    std::vector<std::string> keys;
};

struct Select {
    std::string table;
    bool all = false;                  // SELECT *
    std::vector<std::string> columns;  // otherwise
};

using Statement = std::variant<Create, Select>;

/// Parses one statement. On failure returns nothing and sets `error`.
std::optional<Statement> parse(std::string_view sql, std::string& error);

} // namespace kompou_backend::sql
