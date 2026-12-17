// The JSON tree of a definition. It reads and writes what choc::json does, with the same errors, but the cost of each
// step does not depend on the size of the document: choc::value computes the position of a member from the sizes of
// all members before it, and compares a new name with all names before it, which takes minutes for an object with
// 300,000 components (importDirectory() makes one per file). For small documents, choc::json is fine.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace kompou::json {

struct Member;
struct Value;
using Array = std::vector<Value>;
using Object = std::vector<Member>;  // in the order of the document

struct Value {
    std::variant<std::monostate, bool, int64_t, double, std::string, Array, Object> data;  // monostate: null
};

struct Member {
    std::string name;
    Value value;
};

/// Reads an object or an array (an empty text is null). Throws choc::json::ParseError for a syntax error, and another
/// std::exception for a name that appears twice in one object.
Value parse(const std::string& text);

/// The text that choc::json::toString() writes for the same document.
std::string toString(const Value& value, bool useLineBreaks = false);

/// A reference to a value of a tree, with the names of choc::value::ValueView. The tree must outlive it.
class View {
public:
    struct NameAndValue;

    View() = default;  // null
    View(const Value& v) : v_(&v) {}

    bool isVoid() const { return !v_ || is<std::monostate>(); }
    bool isBool() const { return is<bool>(); }
    bool isInt() const { return is<int64_t>(); }
    bool isFloat() const { return is<double>(); }
    bool isString() const { return is<std::string>(); }
    bool isArray() const { return is<Array>(); }
    bool isObject() const { return is<Object>(); }

    // Only for a value of that type.
    bool getBool() const { return std::get<bool>(v_->data); }
    int64_t getInt64() const { return std::get<int64_t>(v_->data); }
    double getFloat64() const { return std::get<double>(v_->data); }
    std::string_view getString() const { return std::get<std::string>(v_->data); }

    /// The number of elements or members (0 for any other value).
    uint32_t size() const;
    View operator[](uint32_t index) const { return std::get<Array>(v_->data).at(index); }
    inline NameAndValue getObjectMemberAt(uint32_t index) const;

    /// By name: goes through the members, so not for every member of a large object.
    bool hasObjectMember(std::string_view name) const { return find(name) != nullptr; }
    View operator[](std::string_view name) const;  // null when there is none
    View operator[](const char* name) const { return (*this)[std::string_view(name)]; }

private:
    template <typename T>
    bool is() const { return v_ && std::holds_alternative<T>(v_->data); }
    const Value* find(std::string_view name) const;

    const Value* v_ = nullptr;
};

struct View::NameAndValue {
    const std::string& name;
    View value;
};

inline View::NameAndValue View::getObjectMemberAt(uint32_t index) const {
    auto& m = std::get<Object>(v_->data).at(index);
    return {m.name, m.value};
}

} // namespace kompou::json
