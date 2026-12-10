#include "Sql.h"

#include <cctype>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <utility>

namespace kompou_backend::sql {

namespace {

struct Token {
    enum class Kind { Identifier, Quoted, Number, Punct, End } kind = Kind::End;
    std::string text;
};

bool isIdentStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_'; }
bool isIdentChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.'; }

class Parser {
public:
    Parser(std::string_view sql, std::string& error) : s_(sql), error_(error) {}

    std::optional<Statement> statement() {
        if (!next()) return std::nullopt;
        std::optional<Statement> result;
        if (keyword("CREATE")) result = create();
        else if (keyword("SELECT")) result = select();
        else return fail("only CREATE TABLE and SELECT are supported");
        if (!result) return std::nullopt;
        if (tok_.kind != Token::Kind::End) return fail("unexpected '" + tok_.text + "' (WHERE, ORDER BY and others are not supported)");
        return result;
    }

private:
    std::string_view s_;
    size_t pos_ = 0;
    Token tok_;
    std::string& error_;

    std::nullopt_t fail(const std::string& message) {
        if (error_.empty()) error_ = message;
        return std::nullopt;
    }

    bool next() {
        while (pos_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[pos_]))) ++pos_;
        tok_ = {};
        if (pos_ >= s_.size()) return true;
        char c = s_[pos_];
        if (c == '`') {
            size_t end = s_.find('`', pos_ + 1);
            if (end == std::string_view::npos) {
                fail("unterminated `identifier`");
                return false;
            }
            tok_ = {Token::Kind::Quoted, std::string(s_.substr(pos_ + 1, end - pos_ - 1))};
            pos_ = end + 1;
        } else if (isIdentStart(c)) {
            size_t start = pos_;
            while (pos_ < s_.size() && isIdentChar(s_[pos_])) ++pos_;
            tok_ = {Token::Kind::Identifier, std::string(s_.substr(start, pos_ - start))};
        } else if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t start = pos_;
            while (pos_ < s_.size() && std::isdigit(static_cast<unsigned char>(s_[pos_]))) ++pos_;
            tok_ = {Token::Kind::Number, std::string(s_.substr(start, pos_ - start))};
        } else if (c == ',' || c == '(' || c == ')' || c == '*') {
            tok_ = {Token::Kind::Punct, std::string(1, c)};
            ++pos_;
        } else {
            fail(std::string("unexpected character '") + c + "'");
            return false;
        }
        return true;
    }

    bool keyword(const char* word) const {
        if (tok_.kind != Token::Kind::Identifier) return false;
        std::string_view w(word);
        if (tok_.text.size() != w.size()) return false;
        for (size_t i = 0; i < w.size(); ++i)
            if (std::toupper(static_cast<unsigned char>(tok_.text[i])) != w[i]) return false;
        return true;
    }

    bool punct(char c) const { return tok_.kind == Token::Kind::Punct && tok_.text[0] == c; }

    bool expectKeyword(const char* word) {
        if (!keyword(word)) {
            fail(std::string("expected ") + word);
            return false;
        }
        return next();
    }

    bool expectPunct(char c) {
        if (!punct(c)) {
            fail(std::string("expected '") + c + "'");
            return false;
        }
        return next();
    }

    std::optional<std::string> identifier() {
        if (tok_.kind != Token::Kind::Quoted && tok_.kind != Token::Kind::Identifier) {
            fail("expected a name");
            return std::nullopt;
        }
        std::string name = tok_.text;
        if (name.empty()) {
            fail("empty name");
            return std::nullopt;
        }
        if (!next()) return std::nullopt;
        return name;
    }

    std::optional<Statement> create() {
        if (!next() || !expectKeyword("TABLE")) return std::nullopt;
        Create c;
        auto table = identifier();
        if (!table) return std::nullopt;
        c.table = *table;
        if (!expectPunct('(')) return std::nullopt;
        // `a` CHAR(72) NOT NULL, `b` SHORT PRIMARY KEY `a`: no comma before PRIMARY KEY, as in msi.dll's grammar.
        for (;;) {
            auto def = column();
            if (!def) return std::nullopt;
            c.columns.push_back(*def);
            if (keyword("PRIMARY")) break;
            if (!expectPunct(',')) return std::nullopt;
        }
        if (!next() || !expectKeyword("KEY")) return std::nullopt;
        for (;;) {
            auto key = identifier();
            if (!key) return std::nullopt;
            c.keys.push_back(*key);
            if (!punct(',')) break;
            if (!next()) return std::nullopt;
        }
        if (!expectPunct(')')) return std::nullopt;
        if (c.columns.empty()) return fail("a table needs columns");
        return Statement{std::move(c)};
    }

    std::optional<ColumnDef> column() {
        ColumnDef d;
        auto name = identifier();
        if (!name) return std::nullopt;
        d.name = *name;
        if (keyword("CHAR") || keyword("CHARACTER")) {
            d.type = Type::Char;
            if (!next()) return std::nullopt;
            if (punct('(')) {
                if (!next()) return std::nullopt;
                if (tok_.kind != Token::Kind::Number) return fail("expected a length");
                d.width = std::atoi(tok_.text.c_str());
                if (d.width < 0 || d.width > 255) return fail("string length out of range");
                if (!next() || !expectPunct(')')) return std::nullopt;
            }
        } else if (keyword("LONGCHAR")) {
            d.type = Type::Char;
            if (!next()) return std::nullopt;
        } else if (keyword("SHORT") || keyword("INT") || keyword("INTEGER")) {
            d.type = Type::Short;
            if (!next()) return std::nullopt;
        } else if (keyword("LONG")) {
            d.type = Type::Long;
            if (!next()) return std::nullopt;
        } else if (keyword("OBJECT")) {
            d.type = Type::Object;
            if (!next()) return std::nullopt;
        } else {
            return fail("unknown column type '" + tok_.text + "'");
        }
        if (keyword("NOT")) {
            if (!next() || !expectKeyword("NULL")) return std::nullopt;
            d.notNull = true;
        }
        if (keyword("TEMPORARY")) {
            d.temporary = true;
            if (!next()) return std::nullopt;
        }
        if (keyword("LOCALIZABLE")) {
            d.localizable = true;
            if (!next()) return std::nullopt;
        }
        return d;
    }

    std::optional<Statement> select() {
        if (!next()) return std::nullopt;
        Select s;
        if (punct('*')) {
            s.all = true;
            if (!next()) return std::nullopt;
        } else {
            for (;;) {
                auto col = identifier();
                if (!col) return std::nullopt;
                s.columns.push_back(*col);
                if (!punct(',')) break;
                if (!next()) return std::nullopt;
            }
        }
        if (!expectKeyword("FROM")) return std::nullopt;
        auto table = identifier();
        if (!table) return std::nullopt;
        s.table = *table;
        return Statement{std::move(s)};
    }
};

} // namespace

std::optional<Statement> parse(std::string_view sql, std::string& error) {
    error.clear();
    Parser p(sql, error);
    auto result = p.statement();
    if (!result && error.empty()) error = "syntax error";
    return result;
}

} // namespace kompou_backend::sql
