#include "sign/Detect.h"

#include "core/Text.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <vector>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

/// Reads `size` bytes at `offset`; fewer when the file ends.
std::string readAt(std::ifstream& f, uint64_t offset, size_t size) {
    std::string out(size, '\0');
    f.clear();
    f.seekg(std::streamoff(offset));
    if (!f) return {};
    f.read(out.data(), std::streamsize(size));
    out.resize(size_t(f.gcount()));
    return out;
}

uint64_t fileSize(const std::string& path) {
    std::error_code ec;
    auto n = fs::file_size(fs::u8path(path), ec);
    return ec ? 0 : uint64_t(n);
}

uint32_t u16(const std::string& b, size_t o) {
    return o + 2 <= b.size() ? uint32_t(uint8_t(b[o])) | uint32_t(uint8_t(b[o + 1])) << 8 : 0;
}
uint32_t u32(const std::string& b, size_t o) {
    return o + 4 <= b.size() ? u16(b, o) | u16(b, o + 2) << 16 : 0;
}
uint64_t u64(const std::string& b, size_t o) { return uint64_t(u32(b, o)) | uint64_t(u32(b, o + 4)) << 32; }

/// The UTF-16LE form of ASCII text.
std::string utf16(const std::string& ascii) {
    std::string out;
    for (char c : ascii) {
        out += c;
        out += '\0';
    }
    return out;
}

// ---- DER (just enough of X.690 to walk a PKCS#7 SignedData)

struct Tlv {
    uint8_t tag = 0;
    size_t start = 0;    // first byte of the tag
    size_t content = 0;  // first byte of the content
    size_t end = 0;      // one past the last byte of the content
    bool ok = false;
};

Tlv readTlv(const std::string& d, size_t pos, size_t limit) {
    Tlv t;
    if (pos + 2 > limit) return t;
    t.start = pos;
    t.tag = uint8_t(d[pos]);
    if ((t.tag & 0x1F) == 0x1F) return t;  // multi-byte tags do not occur in these structures
    size_t p = pos + 1;
    size_t len = uint8_t(d[p++]);
    if (len & 0x80) {
        size_t n = len & 0x7F;
        if (n == 0 || n > 4 || p + n > limit) return t;  // indefinite length (BER) is not DER
        len = 0;
        for (size_t i = 0; i < n; ++i) len = len << 8 | uint8_t(d[p++]);
    }
    if (p + len > limit) return t;
    t.content = p;
    t.end = p + len;
    t.ok = true;
    return t;
}

/// The children of a constructed TLV.
std::vector<Tlv> children(const std::string& d, const Tlv& parent) {
    std::vector<Tlv> out;
    for (size_t p = parent.content; p < parent.end;) {
        Tlv c = readTlv(d, p, parent.end);
        if (!c.ok) return {};
        out.push_back(c);
        p = c.end;
    }
    return out;
}

const std::string kSignedDataOid = "\x06\x09\x2A\x86\x48\x86\xF7\x0D\x01\x07\x02";

/// The SignedData SEQUENCE of a ContentInfo.
Tlv signedData(const std::string& der) {
    Tlv root = readTlv(der, 0, der.size());
    if (!root.ok || root.tag != 0x30) return {};
    auto top = children(der, root);
    if (top.size() < 2 || der.compare(top[0].start, top[0].end - top[0].start, kSignedDataOid) != 0 || top[1].tag != 0xA0)
        return {};
    auto inner = children(der, top[1]);
    if (inner.empty() || inner[0].tag != 0x30) return {};
    return inner[0];
}

// ---- compound file (the container of a Windows Installer package): "[MS-CFB]"

class CompoundFile {
public:
    explicit CompoundFile(const std::string& path) : f_(fs::u8path(path), std::ios::binary) {
        header_ = readAt(f_, 0, 512);
        if (header_.size() < 512 || header_.compare(0, 8, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1") != 0) return;
        shift_ = u16(header_, 0x1E);
        miniShift_ = u16(header_, 0x20);
        if (shift_ != 9 && shift_ != 12) return;
        size_ = size_t(1) << shift_;
        cutoff_ = u32(header_, 0x38);
        // The FAT: its sectors are listed by the DIFAT (109 entries in the header, then a chain).
        std::vector<uint32_t> fatSectors;
        for (size_t i = 0; i < 109; ++i) {
            uint32_t s = u32(header_, 0x4C + 4 * i);
            if (s < 0xFFFFFFFA) fatSectors.push_back(s);
        }
        uint32_t difat = u32(header_, 0x44);
        for (uint32_t n = 0; difat < 0xFFFFFFFA && n < 1u << 20; ++n) {
            std::string s = sector(difat);
            if (s.size() < size_) return;
            for (size_t i = 0; i + 4 < size_; i += 4) {
                uint32_t v = u32(s, i);
                if (v < 0xFFFFFFFA) fatSectors.push_back(v);
            }
            difat = u32(s, size_ - 4);
        }
        for (uint32_t s : fatSectors) {
            std::string data = sector(s);
            for (size_t i = 0; i + 4 <= data.size(); i += 4) fat_.push_back(u32(data, i));
        }
        directory_ = chain(u32(header_, 0x30), fat_, false);
        ok_ = !directory_.empty();
    }

    /// The content of a stream that is a direct child of the root storage, or "".
    std::string rootStream(const std::u16string& name) {
        if (!ok_) return {};
        std::string root = entry(0);
        if (root.empty()) return {};
        // The children of a storage form a tree through the left/right sibling ids.
        std::vector<uint32_t> stack{u32(root, 76)};
        size_t guard = 0;
        while (!stack.empty() && ++guard < 100000) {
            uint32_t id = stack.back();
            stack.pop_back();
            if (id >= 0xFFFFFFFA) continue;
            std::string e = entry(id);
            if (e.empty()) continue;
            stack.push_back(u32(e, 68));
            stack.push_back(u32(e, 72));
            size_t nameBytes = std::min<size_t>(u16(e, 64), 64);
            std::u16string n;
            for (size_t i = 0; i + 1 < nameBytes; i += 2) {
                char16_t c = char16_t(u16(e, i));
                if (c) n += c;
            }
            if (uint8_t(e[66]) != 2 || n != name) continue;
            uint64_t size = shift_ == 9 ? u32(e, 120) : u64(e, 120);
            if (size > (uint64_t(1) << 31)) return {};
            uint32_t start = u32(e, 116);
            std::string data;
            if (size < cutoff_) {
                // A small stream lives in the mini stream (the root entry's data), in 64-byte sectors.
                std::vector<uint32_t> miniFat;
                std::string mf = chain(u32(header_, 0x3C), fat_, false);
                for (size_t i = 0; i + 4 <= mf.size(); i += 4) miniFat.push_back(u32(mf, i));
                std::string mini = chain(u32(root, 116), fat_, false);
                size_t miniSize = size_t(1) << miniShift_;
                for (uint32_t s = start, n2 = 0; s < 0xFFFFFFFA && data.size() < size && n2 < (1u << 24); ++n2) {
                    if (uint64_t(s + 1) * miniSize > mini.size()) return {};
                    data += mini.substr(size_t(s) * miniSize, miniSize);
                    s = s < miniFat.size() ? miniFat[s] : 0xFFFFFFFE;
                }
            } else {
                data = chain(start, fat_, false);
            }
            if (data.size() < size) return {};
            data.resize(size_t(size));
            return data;
        }
        return {};
    }

private:
    std::string sector(uint32_t id) { return readAt(f_, (uint64_t(id) + 1) << shift_, size_); }

    std::string chain(uint32_t start, const std::vector<uint32_t>& table, bool) {
        std::string out;
        for (uint32_t s = start, n = 0; s < 0xFFFFFFFA && n < (1u << 24); ++n) {
            std::string data = sector(s);
            if (data.size() < size_) break;
            out += data;
            s = s < table.size() ? table[s] : 0xFFFFFFFE;
        }
        return out;
    }

    std::string entry(uint32_t id) {
        if (uint64_t(id + 1) * 128 > directory_.size()) return {};
        return directory_.substr(size_t(id) * 128, 128);
    }

    std::ifstream f_;
    std::string header_, directory_;
    std::vector<uint32_t> fat_;
    unsigned shift_ = 0, miniShift_ = 6;
    size_t size_ = 512;
    uint32_t cutoff_ = 4096;
    bool ok_ = false;
};

} // namespace

const char* kindName(Kind k) {
    switch (k) {
    case Kind::Pe: return "pe";
    case Kind::Script: return "script";
    case Kind::Msi: return "msi";
    case Kind::Cab: return "cab";
    case Kind::MachO: return "macho";
    case Kind::Bundle: return "bundle";
    case Kind::Pkg: return "pkg";
    case Kind::Dmg: return "dmg";
    case Kind::Rpm: return "rpm";
    default: return "none";
    }
}

bool isPkcs7SignedData(const std::string& der) { return signedData(der).ok; }

std::string signerCertificate(const std::string& pkcs7) {
    Tlv sd = signedData(pkcs7);
    if (!sd.ok) return {};
    auto parts = children(pkcs7, sd);
    std::vector<Tlv> certificates;
    Tlv signerInfos;
    for (auto& p : parts) {
        if (p.tag == 0xA0) certificates = children(pkcs7, p);  // [0] IMPLICIT CertificateSet
        if (p.tag == 0x31) signerInfos = p;                    // the last SET: SignerInfos
    }
    if (certificates.empty()) return {};
    auto whole = [&](const Tlv& t) { return pkcs7.substr(t.start, t.end - t.start); };
    if (signerInfos.ok) {
        auto infos = children(pkcs7, signerInfos);
        if (!infos.empty()) {
            auto info = children(pkcs7, infos[0]);
            // SignerInfo ::= SEQUENCE { version, sid IssuerAndSerialNumber | [0] SubjectKeyIdentifier, ... }
            if (info.size() > 1 && info[1].tag == 0x30) {
                auto sid = children(pkcs7, info[1]);
                if (sid.size() == 2) {
                    std::string issuer = whole(sid[0]), serial = whole(sid[1]);
                    for (auto& cert : certificates) {
                        auto c = children(pkcs7, cert);
                        if (c.empty()) continue;
                        auto tbs = children(pkcs7, c[0]);
                        size_t i = !tbs.empty() && tbs[0].tag == 0xA0 ? 1 : 0;  // [0] version is optional
                        if (tbs.size() > i + 2 && whole(tbs[i]) == serial && whole(tbs[i + 2]) == issuer) return whole(cert);
                    }
                }
            }
        }
    }
    return whole(certificates[0]);
}

PeInfo inspectPe(const std::string& path) {
    PeInfo info;
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return info;
    std::string dos = readAt(f, 0, 64);
    if (dos.size() < 64 || dos[0] != 'M' || dos[1] != 'Z') return info;
    uint32_t pe = u32(dos, 0x3C);
    uint64_t total = fileSize(path);
    if (pe < 64 || uint64_t(pe) + 24 > total) return info;
    std::string coff = readAt(f, pe, 24);
    if (coff.size() < 24 || coff.compare(0, 4, std::string("PE\0\0", 4)) != 0) return info;
    uint32_t sections = u16(coff, 6);
    uint32_t symbolTable = u32(coff, 12), symbols = u32(coff, 16);
    uint32_t optionalSize = u16(coff, 20);
    std::string opt = readAt(f, uint64_t(pe) + 24, optionalSize);
    if (opt.size() < optionalSize || optionalSize < 2) return info;
    uint32_t magic = u16(opt, 0);
    size_t countAt = magic == 0x10b ? 92 : magic == 0x20b ? 108 : 0;
    if (!countAt || opt.size() < countAt + 4) return info;
    info.isPe = true;
    info.kernelMode = u16(opt, 68) == 1;  // IMAGE_SUBSYSTEM_NATIVE

    // The Security directory (index 4): a file offset, not an RVA.
    uint32_t certOffset = 0, certSize = 0;
    if (u32(opt, countAt) > 4 && opt.size() >= countAt + 4 + 5 * 8) {
        certOffset = u32(opt, countAt + 4 + 4 * 8);
        certSize = u32(opt, countAt + 4 + 4 * 8 + 4);
    }
    if (certOffset && certSize >= 8 && uint64_t(certOffset) + certSize <= total) {
        std::string head = readAt(f, certOffset, 8);
        uint32_t length = u32(head, 0);
        if (u16(head, 4) == 0x0200 && u16(head, 6) == 0x0002 && length > 8 && length <= certSize) {
            info.signature = readAt(f, uint64_t(certOffset) + 8, length - 8);
            info.hasSignature = isPkcs7SignedData(info.signature);
        }
    }

    // Data after the end of the last section that is neither the certificate table nor the COFF symbols.
    uint64_t end = uint64_t(pe) + 24 + optionalSize + uint64_t(sections) * 40;
    std::string table = readAt(f, uint64_t(pe) + 24 + optionalSize, size_t(sections) * 40);
    for (uint32_t i = 0; i < sections && (i + 1) * 40 <= table.size(); ++i) {
        uint32_t rawSize = u32(table, i * 40 + 16), rawPtr = u32(table, i * 40 + 20);
        if (rawPtr) end = std::max<uint64_t>(end, uint64_t(rawPtr) + rawSize);
    }
    if (symbolTable) {
        uint64_t strings = uint64_t(symbolTable) + uint64_t(symbols) * 18;
        std::string n = readAt(f, strings, 4);
        end = std::max<uint64_t>(end, strings + (n.size() == 4 ? u32(n, 0) : 0));
    }
    uint64_t overlayEnd = certOffset && certSize ? certOffset : total;
    uint64_t afterCert = certOffset && certSize ? uint64_t(certOffset) + certSize : total;
    // Up to 8 bytes of alignment padding before or after the certificate table are not data.
    info.appendedData = (overlayEnd > end + 8) || (total > afterCert + 8);
    return info;
}

bool isScriptExtension(const std::string& ext, bool includeJs) {
    if (ext == ".ps1" || ext == ".psm1" || ext == ".psd1" || ext == ".vbs" || ext == ".wsf") return true;
    return includeJs && ext == ".js";
}

bool scriptHasSignature(const std::string& path) {
    std::string ext = toLowerAscii(fs::u8path(path).extension().u8string());
    std::vector<std::string> markers;
    if (ext == ".vbs") markers = {"'' SIG '' Begin signature block"};
    else if (ext == ".js") markers = {"// SIG // Begin signature block"};
    else if (ext == ".wsf") markers = {"<signature>", "** SIG ** Begin signature block"};
    else markers = {"# SIG # Begin signature block"};
    // The block is at the end of the file: reading the last 64 KB is enough and keeps large scripts cheap.
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return false;
    uint64_t total = fileSize(path);
    uint64_t from = total > 65536 ? total - 65536 : 0;
    std::string tail = readAt(f, from, size_t(total - from));
    for (auto& m : markers)
        if (tail.find(m) != std::string::npos || tail.find(utf16(m)) != std::string::npos) return true;
    return false;
}

std::string cabinetSignature(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return {};
    std::string h = readAt(f, 0, 60);
    if (h.size() < 40 || h.compare(0, 4, "MSCF") != 0) return {};
    if (!(u16(h, 30) & 0x0004)) return {};  // cfhdrRESERVE_PRESENT
    uint32_t reserve = u16(h, 36);
    // The reserved area of a signed cabinet: 4 bytes, then the offset and the size of the signature.
    if (reserve < 12 || h.size() < 52) return {};
    uint32_t offset = u32(h, 44), size = u32(h, 48);
    uint64_t total = fileSize(path);
    if (!offset || !size || uint64_t(offset) + size > total) return {};
    std::string sig = readAt(f, offset, size);
    return isPkcs7SignedData(sig) ? sig : std::string();
}

std::string packageSignature(const std::string& path) {
    CompoundFile cf(path);
    std::string sig = cf.rootStream(u"\x05" u"DigitalSignature");
    return isPkcs7SignedData(sig) ? sig : std::string();
}

bool hasSignature(const std::string& path, Kind kind, bool adHocCounts) {
    auto enough = [&](AppleSignature s) { return s == AppleSignature::Certificate || (adHocCounts && s == AppleSignature::AdHoc); };
    switch (kind) {
    case Kind::MachO: return enough(inspectMachO(path).signature);
    case Kind::Bundle: return enough(bundleSignature(path));
    case Kind::Pkg: return pkgHasSignature(path);
    case Kind::Dmg: return enough(dmgSignature(path));
    case Kind::Pe: return inspectPe(path).hasSignature;
    case Kind::Script: return scriptHasSignature(path);
    case Kind::Cab: return !cabinetSignature(path).empty();
    case Kind::Msi: return !packageSignature(path).empty();
    default: return false;
    }
}

} // namespace kompou::sign
