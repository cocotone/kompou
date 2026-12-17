#include "core/Json.h"

#include <choc/text/choc_JSON.h>

#include <cstdlib>
#include <functional>
#include <limits>
#include <stdexcept>
#include <unordered_set>

namespace kompou::json {

namespace {

using choc::text::UTF8Pointer;

/// The names of one object, to find one that appears twice: compared one by one while there are few.
class Names {
public:
    explicit Names(const Object& members) : members_(members), index_(0, Hash{&members}, Equal{&members}) {}

    /// Whether the name of the last member is new.
    bool addLast() {
        const size_t last = members_.size() - 1;
        if (members_.size() <= kFew) {
            for (size_t i = 0; i < last; ++i)
                if (members_[i].name == members_[last].name) return false;
            return true;
        }
        if (index_.empty())
            for (size_t i = 0; i < last; ++i) index_.insert(i);
        return index_.insert(last).second;
    }

private:
    static constexpr size_t kFew = 16;
    struct Hash {
        const Object* members;
        size_t operator()(size_t i) const { return std::hash<std::string>()((*members)[i].name); }
    };
    struct Equal {
        const Object* members;
        bool operator()(size_t a, size_t b) const { return (*members)[a].name == (*members)[b].name; }
    };

    const Object& members_;
    std::unordered_set<size_t, Hash, Equal> index_;  // of the members
};

/// Accepts exactly what choc's parser does (what follows the top-level value is ignored, for example), and stops at
/// the same place with the same message.
class Parser {
public:
    explicit Parser(UTF8Pointer text) : source(text), current(text) {}

    Value topLevel() {
        skipWhitespace();
        if (popIf('[')) return {array()};
        if (popIf('{')) return {object()};
        if (!current.empty()) fail("Expected an object or array");
        return {};
    }

private:
    UTF8Pointer source, current;

    bool popIf(char c) { return current.skipIfStartsWith(c); }
    bool popIf(const char* c) { return current.skipIfStartsWith(c); }
    static bool isWhitespace(uint32_t c) { return c == ' ' || (c >= 9 && c <= 13); }
    void skipWhitespace() {
        auto p = current;
        while (isWhitespace(p.popFirstChar())) current = p;
    }

    [[noreturn]] void fail(const char* error, UTF8Pointer at) { choc::json::throwParseError(error, source, at); }
    [[noreturn]] void fail(const char* error) { fail(error, current); }

    Array array() {
        Array result;
        auto start = current;
        skipWhitespace();
        if (popIf(']')) return result;
        for (;;) {
            skipWhitespace();
            if (current.empty()) fail("Unexpected EOF in array declaration", start);
            result.push_back(value());
            skipWhitespace();
            if (popIf(',')) continue;
            if (popIf(']')) return result;
            fail("Expected ',' or ']'");
        }
    }

    Object object() {
        Object result;
        Names names(result);
        auto start = current;
        skipWhitespace();
        if (popIf('}')) return result;
        for (;;) {
            skipWhitespace();
            if (current.empty()) fail("Unexpected EOF in object declaration", start);
            if (!popIf('"')) fail("Expected a name");
            auto at = current;
            auto name = string();
            if (name.empty()) fail("Property names cannot be empty", at);
            skipWhitespace();
            if (!popIf(':')) fail("Expected ':'");
            auto v = value();
            result.push_back({std::move(name), std::move(v)});
            if (!names.addLast()) throw std::runtime_error("This object already contains a member with the given name");
            skipWhitespace();
            if (popIf(',')) continue;
            if (popIf('}')) return result;
            fail("Expected ',' or '}'");
        }
    }

    Value value() {
        skipWhitespace();
        auto start = current;
        switch (current.popFirstChar()) {
        case '[': return {array()};
        case '{': return {object()};
        case '"': return {string()};
        case '-': skipWhitespace(); return number(true);
        case 'n': if (popIf("ull")) return {}; break;
        case 't': if (popIf("rue")) return {true}; break;
        case 'f': if (popIf("alse")) return {false}; break;
        case '0': case '1': case '2': case '3': case '4':
        case '5': case '6': case '7': case '8': case '9':
            current = start;
            return number(false);
        default: break;
        }
        fail("Syntax error", start);
    }

    Value number(bool negate) {
        auto start = current;
        bool isFloat = false, hadExponent = false;
        for (;;) {
            auto last = current;
            auto c = current.popFirstChar();
            if (c >= '0' && c <= '9') continue;
            if (c == '.' && !isFloat) {
                isFloat = true;
                continue;
            }
            if (!hadExponent && (c == 'e' || c == 'E')) {
                isFloat = hadExponent = true;
                popIf('-');
                continue;
            }
            if (isWhitespace(c) || c == ',' || c == '}' || c == ']' || c == 0) {
                current = last;
                char* end = nullptr;
                if (!isFloat) {
                    auto v = std::strtoll(start.data(), &end, 10);
                    if (end == last.data() && v != std::numeric_limits<long long>::max() &&
                        v != std::numeric_limits<long long>::min())
                        return {int64_t(negate ? -v : v)};
                }
                auto v = std::strtod(start.data(), &end);
                if (end == last.data()) return {negate ? -v : v};
            }
            fail("Syntax error in number", last);
        }
    }

    std::string string() {
        std::string s;
        for (;;) {
            auto start = current;
            auto c = current.popFirstChar();
            if (c == '"') return s;
            if (c == '\\') {
                auto at = current;
                c = current.popFirstChar();
                switch (c) {
                case 'a': c = '\a'; break;
                case 'b': c = '\b'; break;
                case 'f': c = '\f'; break;
                case 'n': c = '\n'; break;
                case 'r': c = '\r'; break;
                case 't': c = '\t'; break;
                case 'u': c = codeUnit(false); break;
                case 0: fail("Unexpected EOF in string constant", at);
                default: break;
                }
            }
            if (c == 0) fail("Unexpected EOF in string constant", start);
            choc::text::appendUTF8(s, c);
        }
    }

    /// The four digits after \u, and the low surrogate after a high one.
    uint32_t codeUnit(bool isLowSurrogate) {
        uint32_t result = 0;
        for (int i = 0; i < 4; ++i) {
            auto at = current;
            auto digit = current.popFirstChar();
            if (digit >= '0' && digit <= '9') digit -= '0';
            else if (digit >= 'a' && digit <= 'f') digit = 10 + (digit - 'a');
            else if (digit >= 'A' && digit <= 'F') digit = 10 + (digit - 'A');
            else fail("Syntax error in unicode character", at);
            result = (result << 4) + digit;
        }
        if (isLowSurrogate && !choc::text::isUnicodeLowSurrogate(result)) fail("Expected a unicode low surrogate codepoint");
        if (choc::text::isUnicodeHighSurrogate(result)) {
            if (!isLowSurrogate && popIf("\\u")) {
                auto low = codeUnit(true);
                return choc::text::createUnicodeFromHighAndLowSurrogates({result, low});
            }
            fail("Expected a unicode low surrogate codepoint");
        }
        return result;
    }
};

class Writer {
public:
    explicit Writer(bool useLineBreaks) : lineBreaks(useLineBreaks) {}

    std::string out;

    void write(const Value& v) {
        if (auto b = std::get_if<bool>(&v.data)) out += *b ? "true" : "false";
        else if (auto i = std::get_if<int64_t>(&v.data)) out += std::to_string(*i);
        else if (auto f = std::get_if<double>(&v.data)) out += choc::json::doubleToString(*f);
        else if (auto s = std::get_if<std::string>(&v.data)) out += choc::json::getEscapedQuotedString(*s);
        else if (auto a = std::get_if<Array>(&v.data)) list(*a, '[', ']', [&](const Value& item) { write(item); });
        else if (auto o = std::get_if<Object>(&v.data))
            list(*o, '{', '}', [&](const Member& m) {
                out += choc::json::getEscapedQuotedString(m.name) + ": ";
                write(m.value);
            });
        else out += "null";
    }

private:
    bool lineBreaks;
    size_t indent = 0;

    template <typename Items, typename WriteItem>
    void list(const Items& items, char open, char close, WriteItem&& item) {
        out += open;
        const bool lines = lineBreaks && !items.empty();
        if (lines) indent += 2;
        for (size_t i = 0; i < items.size(); ++i) {
            if (i) out += lines ? "," : ", ";
            if (lines) newLine();
            item(items[i]);
        }
        if (lines) {
            indent -= 2;
            newLine();
        }
        out += close;
    }
    void newLine() {
        out += '\n';
        out.append(indent, ' ');
    }
};

} // namespace

Value parse(const std::string& text) {
    if (auto invalid = choc::text::findInvalidUTF8Data(text.data(), text.size()))
        choc::json::throwParseError("Illegal UTF8 data", UTF8Pointer(text.c_str()), UTF8Pointer(invalid));
    return Parser(UTF8Pointer(text.c_str())).topLevel();
}

std::string toString(const Value& value, bool useLineBreaks) {
    Writer w(useLineBreaks);
    w.write(value);
    return std::move(w.out);
}

uint32_t View::size() const {
    if (isArray()) return uint32_t(std::get<Array>(v_->data).size());
    if (isObject()) return uint32_t(std::get<Object>(v_->data).size());
    return 0;
}

const Value* View::find(std::string_view name) const {
    if (isObject())
        for (auto& m : std::get<Object>(v_->data))
            if (m.name == name) return &m.value;
    return nullptr;
}

View View::operator[](std::string_view name) const {
    auto v = find(name);
    return v ? View(*v) : View();
}

} // namespace kompou::json
