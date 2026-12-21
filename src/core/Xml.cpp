#include "core/Xml.h"

#include <stdexcept>

namespace kompou::xml {

namespace {

constexpr int kMaxDepth = 200;

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }
bool isNameChar(char c) {
    return !isSpace(c) && c != '>' && c != '/' && c != '=' && c != '<' && c != '"' && c != '\'' && c != '?' && c != '!';
}

void appendUtf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += char(cp);
    } else if (cp < 0x800) {
        out += char(0xC0 | (cp >> 6));
        out += char(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += char(0xE0 | (cp >> 12));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    } else {
        out += char(0xF0 | (cp >> 18));
        out += char(0x80 | ((cp >> 12) & 0x3F));
        out += char(0x80 | ((cp >> 6) & 0x3F));
        out += char(0x80 | (cp & 0x3F));
    }
}

class Parser {
public:
    explicit Parser(std::string_view s) : s_(s) {}

    Node document() {
        skipMisc();
        if (!at("<")) fail("no root element");
        Node root = element(0);
        skipMisc();
        if (pos_ != s_.size()) fail("text after the root element");
        return root;
    }

private:
    [[noreturn]] void fail(const std::string& what) const {
        throw std::runtime_error("XML: " + what + " at byte " + std::to_string(pos_));
    }
    bool at(std::string_view t) const { return s_.compare(pos_, t.size(), t) == 0; }
    void expect(std::string_view t) {
        if (!at(t)) fail("expected '" + std::string(t) + "'");
        pos_ += t.size();
    }
    void skipSpace() {
        while (pos_ < s_.size() && isSpace(s_[pos_])) ++pos_;
    }
    void skipPast(std::string_view end) {
        auto e = s_.find(end, pos_);
        if (e == std::string_view::npos) fail("'" + std::string(end) + "' missing");
        pos_ = e + end.size();
    }
    /// Comments, processing instructions, the document type and white space.
    void skipMisc() {
        for (;;) {
            skipSpace();
            if (at("<?")) {
                skipPast("?>");
            } else if (at("<!--")) {
                skipPast("-->");
            } else if (at("<!DOCTYPE")) {
                // An internal subset in brackets may hold '>'.
                int depth = 0;
                for (; pos_ < s_.size(); ++pos_) {
                    if (s_[pos_] == '[') ++depth;
                    else if (s_[pos_] == ']') --depth;
                    else if (s_[pos_] == '>' && depth <= 0) break;
                }
                if (pos_ >= s_.size()) fail("unterminated DOCTYPE");
                ++pos_;
            } else {
                return;
            }
        }
    }
    std::string name() {
        size_t start = pos_;
        while (pos_ < s_.size() && isNameChar(s_[pos_])) ++pos_;
        if (pos_ == start) fail("a name is missing");
        return std::string(s_.substr(start, pos_ - start));
    }
    /// Text up to `end` (not included), with entities resolved.
    std::string decode(size_t end) {
        std::string out;
        while (pos_ < end) {
            char c = s_[pos_];
            if (c != '&') {
                out += c;
                ++pos_;
                continue;
            }
            auto semi = s_.find(';', pos_);
            if (semi == std::string_view::npos || semi > end || semi - pos_ > 12) fail("a bad entity");
            std::string_view ent = s_.substr(pos_ + 1, semi - pos_ - 1);
            if (ent == "amp") out += '&';
            else if (ent == "lt") out += '<';
            else if (ent == "gt") out += '>';
            else if (ent == "quot") out += '"';
            else if (ent == "apos") out += '\'';
            else if (ent.size() > 1 && ent[0] == '#') {
                uint32_t cp = 0;
                bool hex = ent[1] == 'x' || ent[1] == 'X';
                for (size_t i = hex ? 2 : 1; i < ent.size(); ++i) {
                    char d = ent[i];
                    uint32_t v = d >= '0' && d <= '9' ? uint32_t(d - '0')
                                 : hex && d >= 'a' && d <= 'f' ? uint32_t(d - 'a' + 10)
                                 : hex && d >= 'A' && d <= 'F' ? uint32_t(d - 'A' + 10)
                                                                : 99;
                    if (v >= (hex ? 16u : 10u) || cp > 0x10FFFF) fail("a bad character reference");
                    cp = cp * (hex ? 16 : 10) + v;
                }
                if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) fail("a bad character reference");
                appendUtf8(out, cp);
            } else {
                fail("an unknown entity &" + std::string(ent) + ";");
            }
            pos_ = semi + 1;
        }
        return out;
    }
    Node element(int depth) {
        if (depth > kMaxDepth) fail("elements nested too deep");
        expect("<");
        Node n;
        n.name = name();
        for (;;) {
            skipSpace();
            if (at("/>")) {
                pos_ += 2;
                return n;
            }
            if (at(">")) {
                ++pos_;
                break;
            }
            std::string key = name();
            skipSpace();
            expect("=");
            skipSpace();
            if (pos_ >= s_.size() || (s_[pos_] != '"' && s_[pos_] != '\'')) fail("an attribute value without quotes");
            char quote = s_[pos_++];
            auto end = s_.find(quote, pos_);
            if (end == std::string_view::npos) fail("an unterminated attribute value");
            std::string value = decode(end);
            pos_ = end + 1;
            n.attributes.emplace_back(std::move(key), std::move(value));
        }
        for (;;) {
            if (pos_ >= s_.size()) fail("<" + n.name + "> is not closed");
            if (at("</")) {
                pos_ += 2;
                if (name() != n.name) fail("</" + n.name + "> expected");
                skipSpace();
                expect(">");
                return n;
            }
            if (at("<![CDATA[")) {
                pos_ += 9;
                auto end = s_.find("]]>", pos_);
                if (end == std::string_view::npos) fail("an unterminated CDATA section");
                n.text.append(s_.substr(pos_, end - pos_));
                pos_ = end + 3;
            } else if (at("<!--")) {
                skipPast("-->");
            } else if (at("<?")) {
                skipPast("?>");
            } else if (at("<")) {
                n.children.push_back(element(depth + 1));
            } else {
                auto end = s_.find('<', pos_);
                if (end == std::string_view::npos) end = s_.size();
                n.text += decode(end);
            }
        }
    }

    std::string_view s_;
    size_t pos_ = 0;
};

} // namespace

const std::string* Node::attribute(std::string_view key) const {
    for (auto& [k, v] : attributes)
        if (k == key) return &v;
    return nullptr;
}

std::string Node::attributeOr(std::string_view key, std::string fallback) const {
    auto* v = attribute(key);
    return v ? *v : fallback;
}

const Node* Node::child(std::string_view key) const {
    for (auto& c : children)
        if (c.name == key) return &c;
    return nullptr;
}

std::vector<const Node*> Node::all(std::string_view key) const {
    std::vector<const Node*> out;
    for (auto& c : children)
        if (c.name == key) out.push_back(&c);
    return out;
}

Node parse(std::string_view text) {
    if (text.size() >= 3 && text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.remove_prefix(3);  // a byte order mark
    return Parser(text).document();
}

std::string escape(std::string_view s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default: out += c;
        }
    }
    return out;
}

} // namespace kompou::xml
