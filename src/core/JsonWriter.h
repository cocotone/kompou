// A small streaming JSON writer for documents that can be large (one entry per file of a package),
// where building a choc::value tree first would be slow.
//
//   JsonWriter w;
//   w.beginObject();
//   w.key("name").value("App");
//   w.key("files").beginArray().value(1).value(2).endArray();
//   w.endObject();
//   std::string text = w.str();
#pragma once

#include "core/Text.h"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kompou {

class JsonWriter {
public:
    JsonWriter& beginObject() { open('{'); return *this; }
    JsonWriter& endObject() { close('}'); return *this; }
    JsonWriter& beginArray() { open('['); return *this; }
    JsonWriter& endArray() { close(']'); return *this; }

    JsonWriter& key(std::string_view k) {
        comma();
        out += jsonQuote(k);
        out += ':';
        afterKey = true;
        return *this;
    }

    JsonWriter& value(std::string_view s) { return raw(jsonQuote(s)); }
    JsonWriter& value(const std::string& s) { return raw(jsonQuote(s)); }
    JsonWriter& value(const char* s) { return raw(jsonQuote(s)); }
    JsonWriter& value(bool b) { return raw(b ? "true" : "false"); }
    JsonWriter& value(int v) { return raw(std::to_string(v)); }
    JsonWriter& value(long long v) { return raw(std::to_string(v)); }
    JsonWriter& value(unsigned long long v) { return raw(std::to_string(v)); }
    JsonWriter& value(unsigned v) { return raw(std::to_string(v)); }
    // size_t is unsigned long on macOS / Linux (porting/); without these a size_t argument is ambiguous there.
    JsonWriter& value(long v) { return raw(std::to_string(v)); }
    JsonWriter& value(unsigned long v) { return raw(std::to_string(v)); }
    JsonWriter& null() { return raw("null"); }
    /// Writes a string, or null when it is empty.
    JsonWriter& stringOrNull(const std::string& s) { return s.empty() ? null() : value(s); }
    JsonWriter& optionalBool(std::optional<bool> b) { return b ? value(*b) : null(); }
    /// Inserts already-serialized JSON.
    JsonWriter& raw(std::string_view json) {
        comma();
        out += json;
        return *this;
    }

    /// Shorthand for key(k).value(v).
    template <typename T>
    JsonWriter& field(std::string_view k, const T& v) {
        key(k);
        return value(v);
    }

    const std::string& str() const { return out; }
    std::string take() { return std::move(out); }

private:
    std::string out;
    std::vector<bool> hasItems;  // per open container: an element was written
    bool afterKey = false;

    void comma() {
        if (afterKey) {
            afterKey = false;
            return;
        }
        if (!hasItems.empty()) {
            if (hasItems.back()) out += ',';
            hasItems.back() = true;
        }
    }
    void open(char c) {
        comma();
        out += c;
        hasItems.push_back(false);
    }
    void close(char c) {
        out += c;
        if (!hasItems.empty()) hasItems.pop_back();
    }
};

} // namespace kompou
