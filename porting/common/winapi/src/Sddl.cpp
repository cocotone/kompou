// Win32 compatibility layer: SDDL to a self-relative security descriptor. See Sddl.h.
//
// The formats are those of learn.microsoft.com: "Security Descriptor String Format", "ACE Strings", "SID Strings",
// "Well-known SIDs", and of the structures SECURITY_DESCRIPTOR_RELATIVE, ACL, ACE_HEADER, ACCESS_ALLOWED_ACE,
// ACCESS_ALLOWED_OBJECT_ACE and SID. Standard C++ only: the Windows job builds this file with MSVC too.
#include "Sddl.h"

#include <iterator>
#include <optional>
#include <vector>

namespace winapi::sddl {

namespace {

struct Failure {
    uint32_t code;
};

void put16(std::string& s, size_t o, uint16_t v) {
    s[o] = char(v & 0xFF);
    s[o + 1] = char(v >> 8);
}

void put32(std::string& s, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) s[o + size_t(i)] = char((v >> (8 * i)) & 0xFF);
}

void append32(std::string& s, uint32_t v) {
    s.append(4, '\0');
    put32(s, s.size() - 4, v);
}

struct Alias {
    const char16_t* name;
    const char* sid;  // nullptr: a SID of the domain or the machine (out of range)
};

// "SID Strings" (learn.microsoft.com, sddl.h): the aliases and the well-known SIDs they stand for.
constexpr Alias kAliases[] = {
    {u"AA", "S-1-5-32-579"}, {u"AC", "S-1-15-2-1"},   {u"AN", "S-1-5-7"},       {u"AO", "S-1-5-32-548"},
    {u"AS", "S-1-18-1"},     {u"AU", "S-1-5-11"},     {u"BA", "S-1-5-32-544"},  {u"BG", "S-1-5-32-546"},
    {u"BO", "S-1-5-32-551"}, {u"BU", "S-1-5-32-545"}, {u"CD", "S-1-5-32-574"},  {u"CG", "S-1-3-1"},
    {u"CO", "S-1-3-0"},      {u"CY", "S-1-5-32-569"}, {u"ED", "S-1-5-9"},       {u"ER", "S-1-5-32-573"},
    {u"ES", "S-1-5-32-576"}, {u"HA", "S-1-5-32-578"}, {u"HI", "S-1-16-12288"},  {u"IS", "S-1-5-32-568"},
    {u"IU", "S-1-5-4"},      {u"LS", "S-1-5-19"},     {u"LU", "S-1-5-32-559"},  {u"LW", "S-1-16-4096"},
    {u"ME", "S-1-16-8192"},  {u"MP", "S-1-16-8448"},  {u"MS", "S-1-5-32-577"},  {u"MU", "S-1-5-32-558"},
    {u"NO", "S-1-5-32-556"}, {u"NS", "S-1-5-20"},     {u"NU", "S-1-5-2"},       {u"OW", "S-1-3-4"},
    {u"PO", "S-1-5-32-550"}, {u"PS", "S-1-5-10"},     {u"PU", "S-1-5-32-547"},  {u"RA", "S-1-5-32-575"},
    {u"RC", "S-1-5-12"},     {u"RD", "S-1-5-32-555"}, {u"RE", "S-1-5-32-552"},  {u"RM", "S-1-5-32-580"},
    {u"RU", "S-1-5-32-554"}, {u"SI", "S-1-16-16384"}, {u"SO", "S-1-5-32-549"},  {u"SS", "S-1-18-2"},
    {u"SU", "S-1-5-6"},      {u"SY", "S-1-5-18"},     {u"UD", "S-1-5-84-0-0-0-0-0"}, {u"WD", "S-1-1-0"},
    {u"WR", "S-1-5-33"},
    // Relative to the domain or the machine.
    {u"AP", nullptr}, {u"CA", nullptr}, {u"CN", nullptr}, {u"DA", nullptr}, {u"DC", nullptr}, {u"DD", nullptr},
    {u"DG", nullptr}, {u"DU", nullptr}, {u"EA", nullptr}, {u"EK", nullptr}, {u"KA", nullptr}, {u"LA", nullptr},
    {u"LG", nullptr}, {u"PA", nullptr}, {u"RO", nullptr}, {u"RS", nullptr}, {u"SA", nullptr},
};

struct Code {
    const char16_t* name;
    uint32_t value;
};

// "ACE Strings": the rights.
constexpr Code kRights[] = {
    {u"GA", 0x10000000}, {u"GR", 0x80000000}, {u"GW", 0x40000000}, {u"GX", 0x20000000}, {u"RC", 0x00020000},
    {u"SD", 0x00010000}, {u"WD", 0x00040000}, {u"WO", 0x00080000}, {u"RP", 0x00000010}, {u"WP", 0x00000020},
    {u"CC", 0x00000001}, {u"DC", 0x00000002}, {u"LC", 0x00000004}, {u"SW", 0x00000008}, {u"LO", 0x00000080},
    {u"DT", 0x00000040}, {u"CR", 0x00000100}, {u"FA", 0x001F01FF}, {u"FR", 0x00120089}, {u"FW", 0x00120116},
    {u"FX", 0x001200A0}, {u"KA", 0x000F003F}, {u"KR", 0x00020019}, {u"KW", 0x00020006}, {u"KX", 0x00020019},
    {u"NR", 0x00000002}, {u"NW", 0x00000001}, {u"NX", 0x00000004},
};

// "ACE Strings": the ACE flags.
constexpr Code kAceFlags[] = {
    {u"OI", 0x01}, {u"CI", 0x02}, {u"NP", 0x04}, {u"IO", 0x08}, {u"ID", 0x10}, {u"SA", 0x40}, {u"FA", 0x80},
};

struct AceType {
    const char16_t* name;
    uint8_t value;
    bool object;
};

// "ACE Strings": the ACE types within the range of Sddl.h.
constexpr AceType kAceTypes[] = {
    {u"A", 0x00, false},  {u"D", 0x01, false}, {u"AU", 0x02, false}, {u"AL", 0x03, false},
    {u"OA", 0x05, true},  {u"OD", 0x06, true}, {u"OU", 0x07, true},  {u"OL", 0x08, true},
    {u"ML", 0x11, false},
};

constexpr const char16_t* kOutOfRangeAceTypes[] = {u"XA", u"XD", u"ZA", u"XU", u"RA", u"SP", u"SA", u"TL", u"FL", u"CA"};

bool isDigit(char16_t c) { return c >= u'0' && c <= u'9'; }
bool isHex(char16_t c) { return isDigit(c) || (c >= u'a' && c <= u'f') || (c >= u'A' && c <= u'F'); }
int hexValue(char16_t c) { return isDigit(c) ? c - u'0' : (c | 0x20) - u'a' + 10; }

std::u16string trim(std::u16string_view s) {
    size_t b = 0, e = s.size();
    while (b < e && s[b] == u' ') ++b;
    while (e > b && s[e - 1] == u' ') --e;
    return std::u16string(s.substr(b, e - b));
}

/// A number as wcstoul with base 0 reads it: 0x hex, a leading 0 octal, otherwise decimal. The whole text.
std::optional<uint64_t> number(std::u16string_view s) {
    if (s.empty()) return std::nullopt;
    int base = 10;
    size_t i = 0;
    if (s.size() > 2 && s[0] == u'0' && (s[1] == u'x' || s[1] == u'X')) {
        base = 16;
        i = 2;
    } else if (s.size() > 1 && s[0] == u'0') {
        base = 8;
        i = 1;
    }
    uint64_t v = 0;
    for (; i < s.size(); ++i) {
        int d = base == 16 ? (isHex(s[i]) ? hexValue(s[i]) : -1) : (isDigit(s[i]) ? s[i] - u'0' : -1);
        if (d < 0 || d >= base) return std::nullopt;
        v = v * uint64_t(base) + uint64_t(d);
        if (v > 0xFFFFFFFFFFFFull) return std::nullopt;
    }
    return v;
}

/// A SID string ("S-1-5-32-544") to its binary form.
std::string sidFromString(std::u16string_view s) {
    if (s.size() < 4 || (s[0] != u'S' && s[0] != u's') || s[1] != u'-') throw Failure{kErrorInvalidSid};
    std::vector<std::u16string_view> parts;
    size_t start = 2;
    for (;;) {
        size_t dash = s.find(u'-', start);
        parts.push_back(s.substr(start, dash == std::u16string_view::npos ? std::u16string_view::npos : dash - start));
        if (dash == std::u16string_view::npos) break;
        start = dash + 1;
    }
    if (parts.size() < 2 || parts.size() > 2 + 15) throw Failure{kErrorInvalidSid};
    auto revision = number(parts[0]);
    auto authority = number(parts[1]);
    // Windows takes any revision that fits the byte, 0 too ("S-2-5-18", "S-0-5-18"): the SID is then not valid, but
    // the conversion succeeds.
    if (!revision || *revision > 0xFF || !authority) throw Failure{kErrorInvalidSid};
    std::string sid;
    sid += char(*revision);
    sid += char(parts.size() - 2);
    for (int i = 5; i >= 0; --i) sid += char((*authority >> (8 * i)) & 0xFF);
    for (size_t i = 2; i < parts.size(); ++i) {
        auto sub = number(parts[i]);
        if (!sub || *sub > 0xFFFFFFFFull) throw Failure{kErrorInvalidSid};
        append32(sid, uint32_t(*sub));
    }
    return sid;
}

std::string sid(std::u16string_view text) {
    std::u16string t = trim(text);
    if (t.size() == 2 && !(t[0] == u'S' && t[1] == u'-')) {
        for (auto& a : kAliases)
            if (t == a.name) {
                if (!a.sid) throw Failure{kErrorNoneMapped};
                std::string s(a.sid);
                return sidFromString(std::u16string(s.begin(), s.end()));
            }
        throw Failure{kErrorInvalidSid};
    }
    return sidFromString(t);
}

/// "{...}" or "8-4-4-4-12" hex to the 16 bytes of a GUID.
std::string guid(std::u16string_view text) {
    std::u16string t = trim(text);
    if (t.size() != 36 || t[8] != u'-' || t[13] != u'-' || t[18] != u'-' || t[23] != u'-') throw Failure{kErrorInvalidParameter};
    auto hex = [&](size_t at, size_t n) {
        uint64_t v = 0;
        for (size_t i = 0; i < n; ++i) {
            if (!isHex(t[at + i])) throw Failure{kErrorInvalidParameter};
            v = v << 4 | uint64_t(hexValue(t[at + i]));
        }
        return v;
    };
    std::string g(16, '\0');
    put32(g, 0, uint32_t(hex(0, 8)));
    put16(g, 4, uint16_t(hex(9, 4)));
    put16(g, 6, uint16_t(hex(14, 4)));
    g[8] = char(hex(19, 2));
    g[9] = char(hex(21, 2));
    for (size_t i = 0; i < 6; ++i) g[10 + i] = char(hex(24 + 2 * i, 2));
    return g;
}

uint32_t codes(std::u16string_view text, const Code* table, size_t count, uint32_t error) {
    std::u16string t = trim(text);
    if (t.size() % 2) throw Failure{error};
    uint32_t v = 0;
    for (size_t i = 0; i < t.size(); i += 2) {
        std::u16string_view c(t.data() + i, 2);
        bool found = false;
        for (size_t k = 0; k < count && !found; ++k)
            if (c == table[k].name) {
                v |= table[k].value;
                found = true;
            }
        if (!found) throw Failure{error};
    }
    return v;
}

/// One ACE: "type;flags;rights;object guid;inherit object guid;sid".
std::string ace(std::u16string_view text, bool& objectAce) {
    std::vector<std::u16string_view> f;
    size_t start = 0;
    for (;;) {
        size_t semi = text.find(u';', start);
        f.push_back(text.substr(start, semi == std::u16string_view::npos ? std::u16string_view::npos : semi - start));
        if (semi == std::u16string_view::npos) break;
        start = semi + 1;
    }
    std::u16string type = trim(f[0]);
    for (auto* x : kOutOfRangeAceTypes)
        if (type == x) throw Failure{kErrorInvalidParameter};
    if (f.size() != 6) throw Failure{kErrorInvalidParameter};
    const AceType* t = nullptr;
    for (auto& a : kAceTypes)
        if (type == a.name) t = &a;
    if (!t) throw Failure{kErrorInvalidDatatype};
    uint8_t flags = uint8_t(codes(f[1], kAceFlags, std::size(kAceFlags), kErrorInvalidFlags));
    std::u16string rightsText = trim(f[2]);
    uint32_t rights = 0;
    if (!rightsText.empty() && isDigit(rightsText[0])) {
        auto n = number(rightsText);
        if (!n || *n > 0xFFFFFFFFull) throw Failure{kErrorInvalidAcl};
        rights = uint32_t(*n);
    } else {
        rights = codes(rightsText, kRights, std::size(kRights), kErrorInvalidAcl);
    }
    std::u16string objectGuid = trim(f[3]), inheritGuid = trim(f[4]);
    if (!t->object && (!objectGuid.empty() || !inheritGuid.empty())) throw Failure{kErrorInvalidAcl};
    std::string body;
    append32(body, rights);
    if (t->object) {
        objectAce = true;
        uint32_t objectFlags = (objectGuid.empty() ? 0 : 1) | (inheritGuid.empty() ? 0 : 2);
        append32(body, objectFlags);
        if (!objectGuid.empty()) body += guid(objectGuid);
        if (!inheritGuid.empty()) body += guid(inheritGuid);
    }
    body += sid(f[5]);
    std::string a(4, '\0');
    a[0] = char(t->value);
    a[1] = char(flags);
    a += body;
    put16(a, 2, uint16_t(a.size()));
    return a;
}

struct Acl {
    bool present = false;
    bool null = false;  // NO_ACCESS_CONTROL
    uint16_t control = 0;
    std::string bytes;
};

/// "flags(ace)(ace)..." of D: or S:.
Acl acl(std::u16string_view text, bool sacl) {
    Acl r;
    r.present = true;
    size_t i = 0;
    std::u16string flags;
    while (i < text.size() && text[i] != u'(') flags += text[i++];
    flags = trim(flags);
    for (size_t k = 0; k < flags.size();) {
        if (flags.compare(k, 17, u"NO_ACCESS_CONTROL") == 0) {
            r.null = true;
            k += 17;
        } else if (flags[k] == u'P') {
            r.control |= sacl ? 0x2000 : 0x1000;  // SE_SACL_PROTECTED / SE_DACL_PROTECTED
            k += 1;
        } else if (flags.compare(k, 2, u"AI") == 0) {
            r.control |= sacl ? 0x0800 : 0x0400;  // SE_SACL_AUTO_INHERITED / SE_DACL_AUTO_INHERITED
            k += 2;
        } else if (flags.compare(k, 2, u"AR") == 0) {
            r.control |= sacl ? 0x0200 : 0x0100;  // SE_SACL_AUTO_INHERIT_REQ / SE_DACL_AUTO_INHERIT_REQ
            k += 2;
        } else {
            throw Failure{kErrorInvalidDatatype};
        }
    }
    std::string aces;
    uint16_t count = 0;
    bool object = false;
    while (i < text.size()) {
        if (text[i] == u' ') {
            ++i;
            continue;
        }
        if (text[i] != u'(') throw Failure{kErrorInvalidParameter};
        size_t close = text.find(u')', i);
        if (close == std::u16string_view::npos) throw Failure{kErrorInvalidAcl};
        aces += ace(text.substr(i + 1, close - i - 1), object);
        ++count;
        i = close + 1;
    }
    if (r.null) {
        if (count) throw Failure{kErrorInvalidParameter};
        return r;
    }
    r.bytes.assign(8, '\0');
    r.bytes[0] = char(object ? 4 : 2);  // ACL_REVISION_DS / ACL_REVISION
    r.bytes += aces;
    put16(r.bytes, 2, uint16_t(r.bytes.size()));
    put16(r.bytes, 4, count);
    return r;
}

} // namespace

bool toSecurityDescriptor(std::u16string_view text, std::string& out, uint32_t& error) {
    try {
        std::optional<std::string> owner, group;
        Acl dacl, sacl;
        // The components "O:", "G:", "D:", "S:": each runs to the next one.
        auto isComponent = [&](size_t i) {
            return i + 1 < text.size() && text[i + 1] == u':' &&
                   (text[i] == u'O' || text[i] == u'G' || text[i] == u'D' || text[i] == u'S');
        };
        size_t i = 0;
        // An empty text is an empty descriptor (no owner, group or ACL), as Windows converts it.
        while (i < text.size() && text[i] == u' ') ++i;
        while (i < text.size()) {
            if (!isComponent(i)) throw Failure{kErrorInvalidParameter};
            char16_t which = text[i];
            size_t start = i + 2, end = start;
            int depth = 0;
            while (end < text.size()) {
                if (text[end] == u'(') ++depth;
                else if (text[end] == u')') --depth;
                else if (depth == 0 && isComponent(end) && (which == u'D' || which == u'S' || end > start)) {
                    // A SID ends at the next component; "S-1-..." is a SID, not a component ("S:" needs the colon).
                    break;
                }
                ++end;
            }
            std::u16string_view value = text.substr(start, end - start);
            switch (which) {
            case u'O':
                if (owner) throw Failure{kErrorInvalidParameter};
                owner = sid(value);
                break;
            case u'G':
                if (group) throw Failure{kErrorInvalidParameter};
                group = sid(value);
                break;
            case u'D':
                if (dacl.present) throw Failure{kErrorInvalidParameter};
                dacl = acl(value, false);
                break;
            default:
                if (sacl.present) throw Failure{kErrorInvalidParameter};
                sacl = acl(value, true);
                break;
            }
            i = end;
        }

        // SECURITY_DESCRIPTOR_RELATIVE, then the SACL, the DACL, the owner and the group.
        std::string sd(20, '\0');
        sd[0] = 1;  // SECURITY_DESCRIPTOR_REVISION
        uint16_t control = 0x8000 | dacl.control | sacl.control;  // SE_SELF_RELATIVE
        if (sacl.present) {
            control |= 0x0010;  // SE_SACL_PRESENT
            if (!sacl.null) {
                put32(sd, 12, uint32_t(sd.size()));
                sd += sacl.bytes;
            }
        }
        if (dacl.present) {
            control |= 0x0004;  // SE_DACL_PRESENT
            if (!dacl.null) {
                put32(sd, 16, uint32_t(sd.size()));
                sd += dacl.bytes;
            }
        }
        if (owner) {
            put32(sd, 4, uint32_t(sd.size()));
            sd += *owner;
        }
        if (group) {
            put32(sd, 8, uint32_t(sd.size()));
            sd += *group;
        }
        put16(sd, 2, control);
        out = std::move(sd);
        return true;
    } catch (const Failure& f) {
        error = f.code;
        return false;
    }
}

} // namespace winapi::sddl
