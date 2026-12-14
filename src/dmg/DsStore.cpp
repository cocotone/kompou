#include "dmg/DsStore.h"

#include "dmg/Hfs.h"

#include <algorithm>
#include <cstring>
#include <stdexcept>

namespace kompou::dmg {

namespace {

void put16(std::string& b, size_t o, uint16_t v) {
    b[o] = char(v >> 8);
    b[o + 1] = char(v);
}
void put32(std::string& b, size_t o, uint32_t v) {
    put16(b, o, uint16_t(v >> 16));
    put16(b, o + 2, uint16_t(v));
}
std::string be16(uint16_t v) {
    std::string b(2, '\0');
    put16(b, 0, v);
    return b;
}
std::string be32(uint32_t v) {
    std::string b(4, '\0');
    put32(b, 0, v);
    return b;
}
std::string be64(uint64_t v) { return be32(uint32_t(v >> 32)) + be32(uint32_t(v)); }

std::u16string utf16(const std::string& utf8) {
    // The names as the volume has them (decomposed), with the POSIX ':' kept.
    std::u16string s = hfsName(utf8);
    std::replace(s.begin(), s.end(), u'/', u':');
    return s;
}

std::string utf16Bytes(const std::u16string& s) {
    std::string b;
    for (char16_t c : s) b += be16(uint16_t(c));
    return b;
}

/// MacRoman for the fixed-size names of an alias record: ASCII as it is, anything else '?'; ':' (the
/// separator of classic paths) as '/'.
std::string macRoman(const std::string& utf8, size_t max) {
    std::string out;
    for (size_t i = 0; i < utf8.size() && out.size() < max; ++i) {
        unsigned char c = utf8[i];
        if (c < 0x80) out += c == ':' ? '/' : char(c);
        else if ((c & 0xC0) != 0x80) out += '?';
    }
    return out;
}

std::string pascal(const std::string& s, size_t field) {
    std::string b(field, '\0');
    b[0] = char(s.size());
    b.replace(1, s.size(), s);
    return b;
}

std::string lastName(const std::string& path) {
    auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

// ---- binary property list

std::string plistInt(uint8_t marker, uint64_t n) {
    if (n < 0x100) return std::string(1, char(marker | 0)) + char(n);
    if (n < 0x10000) return std::string(1, char(marker | 1)) + be16(uint16_t(n));
    if (n < 0x80000000ull) return std::string(1, char(marker | 2)) + be32(uint32_t(n));
    return std::string(1, char(marker | 3)) + be64(n);
}

/// A marker with a count in its low nibble, or 0xF and the count as an integer object after it.
std::string sized(uint8_t marker, size_t count) {
    if (count < 15) return std::string(1, char(marker | count));
    return std::string(1, char(marker | 0x0F)) + plistInt(0x10, count);
}

std::string plistObject(const PlistValue& v) {
    switch (v.type) {
    case PlistValue::Type::Bool: return std::string(1, char(v.b ? 0x09 : 0x08));
    case PlistValue::Type::Int:
        if (v.i < 0) return std::string(1, char(0x13)) + be64(uint64_t(v.i));
        return plistInt(0x10, uint64_t(v.i));
    case PlistValue::Type::Real: {
        uint64_t bits;
        std::memcpy(&bits, &v.r, 8);
        return std::string(1, char(0x23)) + be64(bits);
    }
    case PlistValue::Type::Data: return sized(0x40, v.s.size()) + v.s;
    case PlistValue::Type::String:
        if (std::all_of(v.s.begin(), v.s.end(), [](char c) { return uint8_t(c) < 0x80; })) return sized(0x50, v.s.size()) + v.s;
        std::u16string u;
        for (size_t i = 0; i < v.s.size();) {  // UTF-8 to UTF-16, not decomposed
            unsigned char c = v.s[i];
            uint32_t cp = c;
            size_t n = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            if (n > 1) cp &= (0x7F >> n);
            for (size_t k = 1; k < n && i + k < v.s.size(); ++k) cp = cp << 6 | (uint8_t(v.s[i + k]) & 0x3F);
            i += n;
            if (cp >= 0x10000) {
                cp -= 0x10000;
                u += char16_t(0xD800 + (cp >> 10));
                u += char16_t(0xDC00 + (cp & 0x3FF));
            } else {
                u += char16_t(cp);
            }
        }
        return sized(0x60, u.size()) + utf16Bytes(u);
    }
    return {};
}

// ---- .DS_Store records

struct Record {
    std::u16string name;
    std::string code;   // four characters
    std::string value;  // the data type and the value
    bool operator<(const Record& o) const {
        auto lower = [](std::u16string s) {
            for (auto& c : s)
                if (c >= u'A' && c <= u'Z') c = char16_t(c + 32);
            return s;
        };
        auto a = lower(name), b = lower(o.name);
        return a != b ? a < b : code < o.code;
    }
    std::string bytes() const { return be32(uint32_t(name.size())) + utf16Bytes(name) + code + value; }
};

std::string blob(const std::string& data) { return "blob" + be32(uint32_t(data.size())) + data; }

} // namespace

std::string binaryPlist(const std::vector<std::pair<std::string, PlistValue>>& dict) {
    auto sortedDict = dict;
    std::sort(sortedDict.begin(), sortedDict.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<std::string> objects;
    objects.push_back({});  // the dictionary, written below
    for (auto& [key, value] : sortedDict) {
        PlistValue k;
        k.type = PlistValue::Type::String;
        k.s = key;
        objects.push_back(plistObject(k));
    }
    for (auto& entry : sortedDict) objects.push_back(plistObject(entry.second));
    if (objects.size() > 255) throw std::length_error("too many objects for a property list of one-byte references");
    std::string d = sized(0xD0, sortedDict.size());
    for (size_t i = 0; i < 2 * sortedDict.size(); ++i) d += char(1 + i);  // the keys, then the values
    objects[0] = d;
    std::string out = "bplist00";
    std::vector<uint64_t> offsets;
    for (auto& o : objects) {
        offsets.push_back(out.size());
        out += o;
    }
    uint64_t tableOffset = out.size();
    uint8_t offsetSize = tableOffset < 0x100 ? 1 : tableOffset < 0x10000 ? 2 : 4;
    for (auto o : offsets) {
        if (offsetSize == 1) out += char(o);
        else if (offsetSize == 2) out += be16(uint16_t(o));
        else out += be32(uint32_t(o));
    }
    out += std::string(6, '\0');
    out += char(offsetSize);
    out += char(1);  // object reference size
    out += be64(objects.size()) + be64(0) + be64(tableOffset);
    return out;
}

std::string aliasRecord(const AliasTarget& t) {
    std::string parentPath = t.path.find('/') == std::string::npos ? "" : t.path.substr(0, t.path.rfind('/'));
    std::string fileName = lastName(t.path);
    std::string parentName = parentPath.empty() ? t.volumeName : lastName(parentPath);
    std::string b(150, '\0');
    put16(b, 6, 2);   // version
    put16(b, 8, 0);   // a file
    b.replace(10, 28, pascal(macRoman(t.volumeName, 27), 28));
    put32(b, 38, t.volumeCreated);
    b.replace(42, 2, "H+");
    put16(b, 44, 5);  // an ejectable disk
    put32(b, 46, t.parentId);
    b.replace(50, 64, pascal(macRoman(fileName, 63), 64));
    put32(b, 114, t.fileId);
    put32(b, 118, t.created);
    put16(b, 130, 0xFFFF);  // nlvlFrom, nlvlTo: -1
    put16(b, 132, 0xFFFF);
    auto tag = [&](uint16_t type, const std::string& data) {
        b += be16(type) + be16(uint16_t(data.size())) + data;
        if (data.size() % 2) b += '\0';
    };
    auto unicode = [](const std::string& s) {
        std::u16string u = utf16(s);
        return be16(uint16_t(u.size())) + utf16Bytes(u);
    };
    tag(0, macRoman(parentName, 255));                               // the parent folder's name
    tag(1, be32(t.parentId));                                        // the folder ids up to the root
    std::string carbon = macRoman(t.volumeName, 255);
    for (size_t start = 0; start <= t.path.size();) {                // "Volume:.background:back.png"
        size_t slash = t.path.find('/', start);
        if (slash == std::string::npos) slash = t.path.size();
        carbon += ":" + macRoman(t.path.substr(start, slash - start), 255);
        start = slash + 1;
    }
    tag(2, carbon);
    tag(14, unicode(fileName));
    tag(15, unicode(t.volumeName));
    tag(18, "/" + t.path);                                           // the path in the volume
    tag(19, "/Volumes/" + t.volumeName);                             // where the volume is mounted
    b += be16(0xFFFF) + be16(0);                                     // the end of the tags
    put16(b, 4, uint16_t(b.size()));
    return b;
}

std::string dsStore(const FinderWindow& w) {
    using T = PlistValue::Type;
    auto boolean = [](bool v) {
        PlistValue p;
        p.type = T::Bool;
        p.b = v;
        return p;
    };
    auto integer = [](int64_t v) {
        PlistValue p;
        p.type = T::Int;
        p.i = v;
        return p;
    };
    auto real = [](double v) {
        PlistValue p;
        p.type = T::Real;
        p.r = v;
        return p;
    };
    auto string = [](const std::string& v) {
        PlistValue p;
        p.type = T::String;
        p.s = v;
        return p;
    };
    auto data = [](const std::string& v) {
        PlistValue p;
        p.type = T::Data;
        p.s = v;
        return p;
    };
    std::string bounds = "{{" + std::to_string(w.left) + ", " + std::to_string(w.top) + "}, {" + std::to_string(w.width) + ", " +
                         std::to_string(w.height) + "}}";
    std::string bwsp = binaryPlist({{"ContainerShowSidebar", boolean(false)},
                                    {"PreviewPaneVisibility", boolean(false)},
                                    {"ShowPathbar", boolean(false)},
                                    {"ShowSidebar", boolean(false)},
                                    {"ShowStatusBar", boolean(false)},
                                    {"ShowTabView", boolean(false)},
                                    {"ShowToolbar", boolean(false)},
                                    {"SidebarWidth", integer(0)},
                                    {"WindowBounds", string(bounds)}});
    std::vector<std::pair<std::string, PlistValue>> view = {{"arrangeBy", string("none")},
                                                            {"backgroundColorBlue", real(1)},
                                                            {"backgroundColorGreen", real(1)},
                                                            {"backgroundColorRed", real(1)},
                                                            {"backgroundType", integer(w.backgroundAlias.empty() ? 0 : 2)},
                                                            {"gridOffsetX", real(0)},
                                                            {"gridOffsetY", real(0)},
                                                            {"gridSpacing", real(100)},
                                                            {"iconSize", real(w.iconSize)},
                                                            {"labelOnBottom", boolean(true)},
                                                            {"showIconPreview", boolean(true)},
                                                            {"showItemInfo", boolean(false)},
                                                            {"textSize", real(w.textSize)},
                                                            {"viewOptionsVersion", integer(1)}};
    if (!w.backgroundAlias.empty()) view.push_back({"backgroundImageAlias", data(w.backgroundAlias)});
    std::vector<Record> records = {{u".", "bwsp", blob(bwsp)},
                                   {u".", "icvp", blob(binaryPlist(view))},
                                   {u".", "icvl", "type" + std::string("icnv")},
                                   {u".", "vSrn", "long" + be32(1)}};
    for (auto& icon : w.icons) {
        std::string iloc = be32(uint32_t(icon.x)) + be32(uint32_t(icon.y)) + std::string(6, '\xFF') + std::string(2, '\0');
        records.push_back({utf16(icon.name), "Iloc", blob(iloc)});
    }
    std::sort(records.begin(), records.end());

    // One leaf node (page 4096) with every record.
    std::string leaf = be32(0) + be32(uint32_t(records.size()));
    for (auto& r : records) leaf += r.bytes();
    if (leaf.size() > 4096) throw std::length_error("the Finder records do not fit in one node");
    leaf.resize(4096, '\0');

    // Blocks of the buddy allocator, at offsets from byte 4 of the file; an address is the offset with
    // log2 of the size in its low 5 bits. 0..32 is the header, 32 the DSDB block, 2048 the info block,
    // 4096 the leaf; everything else up to 2^31 is free, as one block of each size.
    const uint32_t dsdb = 32, info = 2048, node = 4096;
    std::string dsdbBlock = be32(2) + be32(0) + be32(uint32_t(records.size())) + be32(1) + be32(4096);  // root block 2, a leaf
    dsdbBlock.resize(32, '\0');
    std::string infoBlock = be32(3) + be32(0);
    infoBlock += be32(info | 11) + be32(dsdb | 5) + be32(node | 12);
    infoBlock += std::string((256 - 3) * 4, '\0');
    infoBlock += be32(1) + std::string(1, char(4)) + "DSDB" + be32(1);  // the directory: DSDB is block 1
    for (uint32_t k = 0; k < 32; ++k) {
        bool free = (k >= 6 && k <= 10) || (k >= 13 && k <= 30);
        infoBlock += free ? be32(1) + be32(1u << k) : be32(0);
    }
    infoBlock.resize(2048, '\0');

    std::string file(4 + 8192, '\0');
    put32(file, 0, 1);
    file.replace(4, 4, "Bud1");
    put32(file, 8, info);
    put32(file, 12, 2048);
    put32(file, 16, info);
    file.replace(4 + dsdb, 32, dsdbBlock);
    file.replace(4 + info, 2048, infoBlock);
    file.replace(4 + node, 4096, leaf);
    return file;
}

std::pair<int, int> pngSize(const std::string& b) {
    if (b.size() < 24 || b.compare(0, 8, "\x89PNG\r\n\x1a\n") != 0 || b.compare(12, 4, "IHDR") != 0) return {0, 0};
    auto at = [&](size_t o) { return int(uint32_t(uint8_t(b[o])) << 24 | uint32_t(uint8_t(b[o + 1])) << 16 | uint32_t(uint8_t(b[o + 2])) << 8 | uint8_t(b[o + 3])); };
    return {at(16), at(20)};
}

} // namespace kompou::dmg
