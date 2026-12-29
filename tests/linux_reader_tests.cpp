// Unit tests of `kompou import` and `kompou diff` of .deb and .rpm files (linuxpkg/Import, Compare) and their readers
// (linuxpkg/TarReader, DebReader, RpmReader, RpmHeader, OtherTools, Unpack): what the writers make is read back, what a definition cannot say about a package of another tool is
// named, and packages that are damaged or made to do harm are refused before anything is written. The crafted packages come from the
// writers of Kompou, which write any path they are given, or are put together here as other tools write them; damaged ones come from a
// fixed sequence of random numbers, so every run tests the same.
//
//   kompou_linux_reader_tests <work dir>
//   kompou_linux_reader_tests <folder> --other-tools    writes other.deb and other.rpm there, for tests/linux/ImportOther.cmake
#include "core/Compress.h"
#include "core/Diagnostics.h"
#include "core/Text.h"
#include "linuxpkg/Compare.h"
#include "linuxpkg/Deb.h"
#include "linuxpkg/DebReader.h"
#include "linuxpkg/Import.h"
#include "linuxpkg/OtherTools.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/RpmHeader.h"
#include "linuxpkg/RpmReader.h"
#include "linuxpkg/RpmTags.h"
#include "linuxpkg/Tar.h"
#include "linuxpkg/TarReader.h"
#include "linuxpkg/Unpack.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <tuple>
#include <typeinfo>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace kompou;
using namespace kompou::linuxpkg;

namespace {

int g_failures = 0;
int g_checks = 0;
fs::path g_work;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(cond)) {                                                                     \
            ++g_failures;                                                                  \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                  \
    } while (0)

/// `f` must throw std::runtime_error, and no other exception, with `part` in its message.
#define CHECK_REFUSED(part, ...)                                                                                   \
    do {                                                                                                           \
        ++g_checks;                                                                                                \
        std::string why = refusal([&] { __VA_ARGS__; });                                                           \
        if (why.find(part) == std::string::npos) {                                                                 \
            ++g_failures;                                                                                          \
            std::fprintf(stderr, "%s(%d): expected \"%s\", got \"%s\"\n", __FILE__, __LINE__, part, why.c_str()); \
        }                                                                                                          \
    } while (0)

std::string refusal(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::runtime_error& e) {
        return e.what();
    } catch (const std::exception& e) {
        return std::string("<another exception> ") + typeid(e).name();
    }
    return "<not refused>";
}

std::string file(const std::string& name) { return (g_work / fs::u8path(name)).u8string(); }

std::string write(const std::string& name, const std::string& bytes) {
    std::ofstream out(fs::u8path(file(name)), std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    return file(name);
}

std::string readBytes(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

constexpr int64_t kTime = 1700000000;

// ------------------------------------------------------------------ tar and the header of an .rpm

/// "f ./a 644 data", one line per entry.
std::string listing(const std::string& tar, size_t piece = 4096) {
    std::string out;
    TarReader reader(
        [&](const TarEntry& e) {
            char mode[16];
            std::snprintf(mode, sizeof mode, "%o", unsigned(e.mode));
            out += std::string(1, "fdlhs"[int(e.kind)]) + " " + e.path + " " + mode + (e.target.empty() ? "" : " -> " + e.target) + " ";
        },
        [&](const char* p, size_t n) { out.append(p, n); }, [&] { out += "\n"; });
    for (size_t at = 0; at < tar.size(); at += piece) reader.write(tar.data() + at, std::min(piece, tar.size() - at));
    reader.finish();
    return out;
}

std::string tarOf(const std::function<void(TarWriter&)>& fill) {
    std::string tar;
    TarWriter w([&](const char* p, size_t n) { tar.append(p, n); }, kTime);
    fill(w);
    w.finish();
    return tar;
}

/// A header block with these bytes at these places, and its checksum.
std::string block(std::vector<std::pair<size_t, std::string>> fields) {
    std::string b(512, '\0');
    b.replace(100, 8, std::string("0000644\0", 8));
    for (auto& [at, bytes] : fields) b.replace(at, bytes.size(), bytes);
    b.replace(148, 8, 8, ' ');
    unsigned sum = 0;
    for (char c : b) sum += uint8_t(c);
    char digits[8];
    std::snprintf(digits, sizeof digits, "%06o", sum);
    return b.replace(148, 7, std::string(digits, 7));
}

void testTar() {
    const std::string name = "./" + std::string(150, 'n'), target(120, 't');
    const auto tar = tarOf([&](TarWriter& w) {
        w.directory("./", 0755);
        w.file("./a", 0644, "one");
        w.file("./empty", 0755, "");
        w.link("./l", "a");
        w.file(name, 0644, std::string(512, 'x'));
        w.link(name + "l", target);
        w.directory(name + "d/", 0700);
    });
    const std::string expected = "d ./ 755 \nf ./a 644 one\nf ./empty 755 \nl ./l 777 -> a \nf " + name + " 644 " + std::string(512, 'x') + "\nl " + name + "l 777 -> " +
                                 target + " \nd " + name + "d/ 700 \n";
    for (size_t piece : {size_t(1), size_t(511), size_t(513), tar.size()}) CHECK(listing(tar, piece) == expected);

    // What other tools write: a prefix of ustar, a binary size, a hard link, the old format.
    const std::string zeros(1024, '\0'), ustar("ustar\0" "00", 8);
    CHECK(listing(block({{0, "name"}, {257, ustar}, {345, "some/folder"}, {156, "0"}}) + zeros) == "f some/folder/name 644 \n");
    CHECK(listing(block({{0, "b"}, {124, "\x80" + std::string(10, '\0') + "\x03"}}) + "abc" + std::string(509, '\0') + zeros) == "f b 644 abc\n");
    CHECK(listing(block({{0, "h"}, {156, "1"}, {157, "./a"}}) + zeros) == "h h 644 -> ./a \n");
    CHECK(listing(block({{0, "c"}, {156, "3"}}) + zeros) == "s c 644 \n");
    CHECK(listing(tar + std::string(10240, '\0')) == expected);

    CHECK_REFUSED("ends early", listing(tar.substr(0, tar.size() - 1024)));
    CHECK_REFUSED("ends early", listing(tar.substr(0, 1000)));
    CHECK_REFUSED("ends early", listing(""));
    CHECK_REFUSED("data after the end", listing(tar + "x"));
    CHECK_REFUSED("data after the end", listing(tar + std::string(2 << 20, '\0')));
    CHECK_REFUSED("not a tar archive", listing([&] {
        auto changed = tar;
        changed[0] = '-';
        return changed;
    }()));
    CHECK_REFUSED("a damaged header", listing(std::string(512, 'a')));
    CHECK_REFUSED("of a kind", listing(block({{0, "x"}, {156, "x"}}) + zeros));
    CHECK_REFUSED("without a name", listing(block({}) + zeros));
    CHECK_REFUSED("data of an entry", listing(block({{0, "l"}, {156, "2"}, {124, "00000000001"}}) + zeros));
    CHECK_REFUSED("too large", listing(block({{0, "l"}, {124, std::string(12, '\xFF')}}) + zeros));
    CHECK_REFUSED("a damaged header", listing(block({{0, "l"}, {124, "12x"}}) + zeros));
    const auto longName = block({{0, "././@LongLink"}, {156, "L"}, {124, "00000000003"}});
    auto padded = [](std::string s) { return s + std::string(512 - s.size(), '\0'); };
    CHECK_REFUSED("long name", listing(longName + padded("abc") + zeros));                             // no zero byte at the end
    CHECK_REFUSED("long name", listing(longName + padded("ab") + longName + padded("ab") + zeros));    // two for one entry
    CHECK_REFUSED("long name", listing(longName + padded("ab") + zeros));                              // and none
    CHECK_REFUSED("long name", listing(block({{0, "x"}, {156, "L"}, {124, "00000100000"}}) + zeros));  // too long
}

void testHeader() {
    RpmHeader h;
    h.string(1000, "name");
    h.strings(1001, {"a", "", "c"});
    h.text(1002, "text");
    h.int16(1003, {1, 65535});
    h.int32(1004, {7, 0xFFFFFFFF});
    h.int64(1005, 1ull << 40);
    const auto bytes = h.bytes(kHeaderRegion);
    auto read = RpmHeader::parse(bytes, kHeaderRegion);
    CHECK(read && read->bytes(kHeaderRegion) == bytes);
    CHECK((read->stringValues(1001) == std::vector<std::string>{"a", "", "c"}) && read->stringValues(1002)[0] == "text" && read->stringValues(1000).size() == 1);
    CHECK((read->numbers(1003) == std::vector<uint64_t>{1, 65535}) && (read->numbers(1004) == std::vector<uint64_t>{7, 0xFFFFFFFF}) && read->numbers(1005)[0] == 1ull << 40);
    CHECK(read->numbers(1000).empty() && read->stringValues(1004).empty() && read->numbers(5).empty() && read->stringValues(5).empty());
    // Many entries with the same data: far more memory than the structure has bytes.
    auto number = [](uint32_t v) { return std::string{char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; };
    std::string shared("\x8E\xAD\xE8\x01\0\0\0\0", 8);
    shared += number(100) + number(10000);
    for (uint32_t i = 0; i < 100; ++i) shared += number(2000 + i) + number(7) + number(0) + number(10000);
    shared += std::string(10000, 'x');
    CHECK(!RpmHeader::parse(shared, kHeaderRegion));
}

// ------------------------------------------------------------------ xz and zstd

std::string little(uint64_t v, int bytes) {
    std::string out;
    for (int i = 0; i < bytes; ++i) out += char(v >> 8 * i);
    return out;
}

/// `data` as an .xz file that compresses nothing: a program that compresses is not needed for a test. `dictionary`: the size that
/// the header asks for, as LZMA2 writes it (22 is 8 MB, 28 is 64 MB).
std::string xzOf(const std::string& data, char dictionary = 22) {
    auto pad = [](std::string s) { return s + std::string((4 - s.size() % 4) % 4, '\0'); };
    auto summed = [](const std::string& s) { return s + little(crc32(s), 4); };
    auto number = [](uint64_t v) {
        std::string out;
        for (; v >= 0x80; v >>= 7) out += char(v | 0x80);
        return out + char(v);
    };
    const std::string flags("\0\x01", 2);  // the check of the data is a CRC-32
    std::string block = summed(std::string("\x02\0\x21\x01", 4) + dictionary + std::string(3, '\0'));
    for (size_t at = 0; at < data.size(); at += 1 << 16) {
        const auto piece = data.substr(at, 1 << 16);
        block += std::string(1, at ? '\x02' : '\x01') + char((piece.size() - 1) >> 8) + char(piece.size() - 1) + piece;
    }
    block += '\0';
    const auto index = summed(pad(std::string("\0\x01", 2) + number(block.size() + 4) + number(data.size())));
    const auto end = little(index.size() / 4 - 1, 4) + flags;
    return std::string("\xFD" "7zXZ\0", 6) + summed(flags) + pad(block) + little(crc32(data), 4) + index + little(crc32(end), 4) + end + "YZ";
}

/// The same as a zstd frame. `window`: the logarithm of the window that the header asks for.
std::string zstdOf(const std::string& data, int window = 20) {
    std::string out = std::string("\x28\xB5\x2F\xFD\0", 5) + char((window - 10) << 3);
    for (size_t at = 0; at < data.size(); at += 1 << 16) {
        const auto piece = data.substr(at, 1 << 16);
        out += little(piece.size() << 3, 3) + piece;
    }
    return out + std::string("\x01\0\0", 3);  // the last block, empty
}

/// The text of the packed data below, made by `xz -9e`, `xz -6 --check=sha256` (the check of rpmbuild) and `zstd -19 --check`.
std::string packedText() {
    std::string out;
    for (int i = 0; i < 12000; ++i)
        out += std::to_string(i % 40 * 7919 % 1009) + " " + std::string("installed files").substr(size_t(i % 7)) + (i % 1500 ? "" : " " + std::to_string(i * 7)) + "\n";
    return out;
}
const char* const kXz =
    "fd377a585a000004e6d6b44604c0ea06b5ae0c21011c00000000000069d6ae6de3173403625d00180809a79a183e45a08cd72d819e20f425371945eb607fe58880bcde8aea6a"
    "787c4bf0ffae22a2a82bf624358603f353e504528bbcccb2dcbd66c4a907305d6fb25d03cb20e48c3b33e6eb6fbb2d16652ec5fc880a46b5ceb29370d3421cc467bb759bdf31"
    "213cd3164f13c6d747cc21536cca692858d22ea8d14c6f57d9ebefcf7dfd2dcdd62e77c0097104af36e3508812856990449bf9666e5a95c5d542110e4500f60719db02c223df"
    "9172e6f49d0285c212189aba1b7737d6e0406920701a3c1d1c629d5624956c42d5a48d9d3da11695b961994300805e20ccdcff70ff8e30c5f1c12f078764282304057db26fcf"
    "cca0b6c48bfbddba2d8e28ab7b8a36ffc8da35671267539c329014482f92d32cba3f541daab704e9ed6b0c7294f2e5dc9c15f9818b51d6b01213ebc972c33122f9d9a49d1388"
    "04aea9d0dde6e46da70a179a94dc3c36b39b145ff7e95b88b209032f846b5f07c7ef51a57b370e41f76239f0dbc5c1bde313fffacb3cdcf069a174ac7d9d3c918abf3fb29c2d"
    "14350eec48864b2fd85b5fadbd5c2b3e5866050d4b1acbeff56593f2d9abafcf078a7fe9d97407bce5c5b58cba872307bb6970512f5708d066286a08ad0dfaf8db985fd5cb28"
    "f8efe3f1c8f98aeb106ea600b3b2d4dd02827901c4225cb48ae054ab1805040b8724cf866d3ed0c6b96fdcf78d01e90fc8b25d956f8c1524dc76c425b0b3f997a0ff5d20f0ab"
    "b53fbc38ec0adf431d6f15f739eed0136ed1dd14fe23a4d5bfef072362f68b7db0f787a5b5f9d3fc435f2f52745a9aacc1b108e8b1eb4a120d597d1e1d8b9c138c45e7e4eb15"
    "220685c9d5e0c8907d47fd245789599ed5372cec33fcd02a271a336bf79a95fdb94d0e2bf57d342e4c10768ee1e0012c89c5f89685218b8d20fb30aef1b1d9229de69203c9f8"
    "7895d9b67bc116080829298b634f1a72e0a6d2184ebbdcb1db01fe5f237e8b53aae8db5ff6afc8298c3e059444f704819db4c73e21d651c5c278959f933416ab561738a2d1da"
    "bdc0c1774066fc5f3cd14f6a3eaa6c850d7e038a4ca8866f18ed6103ecaed8cfe01527a907785e27f27e2a1b65b3e11fcb4897020d2295be5082f5695524ca492cd2403229a6"
    "3f78d9a11f2d8c3291f4fe2db95e485f6744712e52bb61c7c294c01b52831ef70eec744439d532d5a3a7b72fb8c93d9c421ff4947d2d34b2a3488736f3034b950000000017bf"
    "ce7fec9ae0b900018607b5ae0c00c67e63ecb1c467fb020000000004595a";
const char* const kXzSha256 =
    "fd377a585a00000ae1fb0ca104c0f006b5ae0c210116000000000000d06f5b7de3173403685d00180809a79a183e45a08cd72d819e20f425371945eb607fe58880bcde8aea6a"
    "787c4bf0ffae22a2a82bf624358603f353e504528bbcccb2dcbd66c4a907305d6fb25d03cb20e48c3b33e6eb6fbb2d16652ec5fc880a46b5ceb29370d3421cc467bb759bdf31"
    "213cd3164f13c6d747cc21536cca692858d22ea8d14c6f57d9ebefcf7dfd2dcdd62e77c0097104af36e3508812856990449bf9666e5a95c5d542110e4500f60719db02c223df"
    "9172e6f49d0285c212189aba1b7737d6e0406920701a3c1d1c629d5624956c42d5a48d9d3da11695b961994300805e20ccdcff70ff8e30c5f1c12f078764282304057db26fcf"
    "cca0b6c48bfbddba2d8e28ab7b8a36ffc8da35671267539c329014482f92d32cba3f541daab704e9ed6b0c7294f2e5dc9c15f9818b51d6b01213ebc972c33122f9d9a49d1388"
    "04aea9d0dde6e46da70a179a94dc3c36b39b145ff7e95b88b209032f846b5f07c7ef51a57b370e41f76239f0dbc5c1bde313fffacb3cdcf069a174ac7d9d3c918abf3fb29c2d"
    "14350eec48864b2fd85b5fadbd5c2b3e5866050d4b1acbeff56593f2d9abafcf078a7fe9d97407bce5c5b58cba872307bb6970512f5708d066286a08ad0dfaf8db985fd5cb28"
    "f8efe3f1c8f98aeb106ea600b3b2d4dd02827901c4225cb48ae054ab1805040b8724cf866d3ed0c6b96fdcf78d01e90fc8b25d956f8c1524dc76c425b0b3f997a0ff5d20f0ab"
    "b53fbc38ec0adf431d6f15f739eed0136ed1dd14fe23a4d5bfef072362f68b7db0f787a5b5f9d3fc435f2f52745a9aacc1b108e8b1eb4a120d597d1e1d8b9c138c45e7e4eb15"
    "220685c9d5e0c8907d47fd245789599ed5372cec33fcd02a271a336bf79a95fdb94d0e2bf57d342e4c10768ee1e0012c89c5f89685218b8d20fb30aef1b1d9229de69203c9f8"
    "7895d9b67bc116080829298b634f1a72e0a6d2184ebbdcb1db01fe5f237e8b53aae8db5ff6afc8298c3e059444f704819db4c73e21d651c5c278959f933416ab561738a2d1da"
    "bdc0c1774066fc5f3cd14f6a3eaa6c850d7e038a4ca8866f18ed6103ecaed8cfe01527a907785e27f27ea12cff513423e4474d6105e3257a36c7494628985c6a965a665d3888"
    "570edfd70521b9a498cf51c916b34221f5749673d9a700bb0d6dca2586efbe9c294777b8d4ab3f82e289bfd77ef78368e69f0859abe850c511fd4b2c96453d1385c18fc57bde"
    "58002f32d50681d15197b26f377faaf6345e1bfc6d4503b01a3f70bc1ed14be1c8770001a407b5ae0c00fbda07a6b6e9df1c02000000000a595a";
const char* const kZstd =
    "28b52ffd04686c1400b69d3e14b025c5068eed04b6b0872988eceede69d6ece4623e0037003700471f9bd6277e67c46a2ab18d2d14e516c5a9ae8f3afd6a1e6376bf79c24c2c"
    "245743097d1439eb829d61b406d2d850120c0a0401060c0a0580028201021b76bf9925e71356275ad4b2cae38264eee833ad4ffcd26a2ab18d2d14e516c5a9ae8f3a9d6376bf"
    "79c24c58723e6175482dab3c2e48e602f4497526cab2cae38264ee885653d1168a728be27c8c194b8ed4b2cae38264eee833adf9ce88d554621b5b28ca2d8a535d4ffad53cc6"
    "02ed7cd8f6c2761c6cebb39d9afc5048c5a3599ed0c6661f753ec6ec7ef3047d526c59e571c1774668630b459957bcdf3c6126968122a8c10da7a7fd339159910427da853112"
    "f80a8609c48cd7a2f2ff3f0b6366c1c152e9d988b395a9f46cc4d982547a36e26c4daad1b31127c5552d36084fb46f643c1f1b0fe5fe4f94c878a79f7a753fedb27dadff334b"
    "e93e056f7e9dd7e31abb9fe2f6af946f680ddd2772ef5fe6fa48fb7f53baee09d4f009ad51ee53db6bc6b97ed1fe7dd4c3d2fe2bb45f1783bfbd1a6e535ea5d44f4b6a63caee"
    "4163dc4390fa93a41ce8f553defbd2fc94d67e20e5a5b4fa694985d83be872b406c77a713ff3492a47118d30a44d1f53ff3ad0c1dd0aec0d682e462ac5f65378a73fdaff7f79"
    "05af3ec56ea387d2fa556abfaae441db7fa7cb3eee33b70bb3f69fdb7ff877942e02947e17ee051ca59e573ce1a07557872b750fdd33053384a491f71c7e2849a684a43c9629"
    "22c6602da8f2e8ada49ee70821673b3c11458293b94442e0dc90c2855d3d563c01f9fd466d12ff3985c3980adc18efefcaa15475bb224c525ddd98100d78ca97d3be2cd6ad57"
    "747184e6bc8b70278f32754cae648f8af080270fd07948e939554f7e50fa5401150100c38001ed44b16d100307f088fa01238ebb4afdb311c75da4fe4727db3ec14f54b5081f"
    "ce30ce";

std::string bytesOfHex(const std::string& hex) {
    std::string out;
    for (size_t i = 0; i < hex.size(); i += 2) out += char(std::stoi(hex.substr(i, 2), nullptr, 16));
    return out;
}

/// What `packed` has, read from the middle of a file.
std::string unpacked(const std::string& packed, Compression expected) {
    std::string out;
    const auto path = write("packed", "before" + packed + "after");
    CHECK(unpack(path, 6, packed.size(), "it", nullptr, [&](const char* p, size_t n) { out.append(p, n); }) == expected);
    return out;
}

void testCompression() {
    const auto text = packedText();
    const std::string large = text + text + text;
    const struct {
        Compression compression;
        std::string packed, own, empty;
    } kinds[] = {{Compression::Xz, bytesOfHex(kXz), xzOf(large), xzOf("")}, {Compression::Zstd, bytesOfHex(kZstd), zstdOf(large), zstdOf("")}};
    CHECK(unpacked(bytesOfHex(kXzSha256), Compression::Xz) == text);
    CHECK(unpacked(gzipCompress(text), Compression::Gzip) == text);
    for (auto& [c, packed, own, empty] : kinds) {
        CHECK(unpacked(packed, c) == text && unpacked(own, c) == large && unpacked(empty, c).empty());
        // Several after one another are one, as the programs read them.
        CHECK(unpacked(packed + own + empty + packed, c) == text + large + text);
        // Damaged at any place: refused, but for a byte that changes nothing (the size of the window in a zstd header). Or not whole.
        for (size_t at = 6; at < packed.size(); at += 3) {
            auto changed = packed;
            changed[at] = char(changed[at] ^ 0x10);
            const auto why = refusal([&] { CHECK(unpacked(changed, c) == text); });
            CHECK(startsWith(why, "it: ") || (why == "<not refused>" && c == Compression::Zstd));
        }
        for (size_t size : {size_t(6), size_t(7), size_t(20), packed.size() / 2, packed.size() - 1}) CHECK_REFUSED("ends early", unpacked(packed.substr(0, size), c));
        CHECK_REFUSED("ends early", unpacked(own.substr(0, own.size() - 1), c));
        CHECK_REFUSED("it: ", unpacked(packed + "x", c));
        // The limit of the caller.
        CHECK_REFUSED("enough", unpack(write("packed", own), 0, own.size(), "it", nullptr, [](auto, auto) { throw std::runtime_error("enough"); }));
    }
    CHECK(unpacked(xzOf("a") + std::string(8, '\0'), Compression::Xz) == "a");  // the padding of a stream
    CHECK(unpacked(zstdOf("a") + std::string("\x50\x2A\x4D\x18\x02\0\0\0xx", 10), Compression::Zstd) == "a");  // a frame to skip
    // The memory that the header asks for.
    CHECK(unpacked(xzOf("a", 28), Compression::Xz) == "a" && unpacked(zstdOf("a", 27), Compression::Zstd) == "a");
    CHECK_REFUSED("more than 64 MB of memory", unpacked(xzOf("a", 29), Compression::Xz));
    CHECK_REFUSED("more than 64 MB of memory", unpacked(xzOf("a", 39), Compression::Xz));
    CHECK_REFUSED("options of xz", unpacked(xzOf("a", 40), Compression::Xz));
    CHECK_REFUSED("more than 128 MB of memory", unpacked(zstdOf("a", 28), Compression::Zstd));
    CHECK_REFUSED("more than 128 MB of memory", unpacked(zstdOf("a", 41), Compression::Zstd));
    CHECK_REFUSED("compressed with bzip2, which Kompou does not read", unpacked("BZh91AY", Compression::Gzip));
    CHECK_REFUSED("compressed with lzma, which Kompou does not read", unpacked(std::string("\x5D\0\0\x80\0\xFF", 6), Compression::Gzip));
    CHECK_REFUSED("not compressed with gzip, xz or zstd", unpacked("", Compression::Gzip));
}

// ------------------------------------------------------------------ kompou import

struct Imported {
    bool ok = false;
    std::string codes, message, text;  // the errors and warnings; the definition
    ImportReport report;
};

/// Imports into the folder `out` of the work folder, which is emptied first unless `keep`.
Imported import(const std::string& package, const std::string& out, bool keep = false, const std::function<void(ImportOptions&)>& change = {}) {
    std::error_code ec;
    if (!keep) fs::remove_all(g_work / out, ec);
    ImportOptions opt;
    opt.packagePath = package;
    opt.outPath = file(out + "/installer.ts");
    opt.force = keep;
    if (change) change(opt);
    Imported r;
    Diagnostics d;
    r.ok = importPackage(opt, r.report, d);
    for (auto& i : d.items) {
        // Only some users of Windows can make links. By its text: tests/diagnostics-untested.txt lists the code, which no test checks.
        if (kWindows && startsWith(i.message, "cannot make the symbolic link")) continue;
        r.codes += i.code + " ";
        r.message += i.message + "\n";
    }
    r.text = readBytes(opt.outPath);
    return r;
}

/// Whether the definition has this text, or a note says it.
bool has(const Imported& r, const std::string& part) { return r.text.find(part) != std::string::npos; }

/// The package is refused with this code before anything is written.
#define CHECK_IMPORT_REFUSED(code, part, ...)                                                                                  \
    do {                                                                                                                       \
        auto got = import(__VA_ARGS__, "refused");                                                                             \
        ++g_checks;                                                                                                            \
        if (got.ok || got.codes != std::string(code) + " " || got.message.find(part) == std::string::npos || fs::exists(g_work / "refused")) { \
            ++g_failures;                                                                                                      \
            std::fprintf(stderr, "%s(%d): expected %s \"%s\", got %s\"%s\"\n", __FILE__, __LINE__, code, part, got.codes.c_str(), got.message.c_str()); \
        }                                                                                                                      \
    } while (0)

struct File {
    std::string path, data;
    char kind = 'f';  // f file, l link (`data` is its target), d folder
    uint32_t mode = 0;
};

/// A product as linuxpkg::lower gives it, with these files and the folders above them.
Product productOf(const std::vector<File>& files) {
    Product p;
    p.name = "unit";
    p.version = "1.0";
    p.vendor = "Unit";
    p.maintainer = "Unit <unit@example.com>";
    p.summary = "A unit test";
    p.rpm.license = "MIT";
    std::map<std::string, Item> items;
    int n = 0;
    for (auto& f : files) {
        Item i;
        i.path = f.path;
        i.directory = f.kind == 'd';
        i.mode = f.mode ? f.mode : f.kind == 'd' ? 0755 : f.kind == 'l' ? 0777 : filePermissions(f.data.substr(0, 64));
        i.config = f.kind == 'f' && startsWith(f.path, "/etc/");
        if (f.kind == 'l') i.link = f.data;
        if (f.kind == 'f') i.source = write("source-" + std::to_string(n++), f.data), i.size = f.data.size();
        items[f.path] = i;
        for (auto above = f.path.substr(0, f.path.rfind('/')); !above.empty() && !items.count(above); above = above.substr(0, above.rfind('/'))) {
            items[above].path = above;
            items[above].directory = true;
            items[above].mode = 0755;
        }
    }
    for (auto& [path, i] : items) p.items.push_back(i);
    return p;
}

std::string build(const Product& p, const std::string& kind) {
    static int n = 0;
    const auto path = file("unit-" + std::to_string(n++) + "." + kind);
    Diagnostics d;
    CHECK((kind == "deb" ? buildDeb : buildRpm)(p, path, kTime, d));
    return path;
}

/// A .deb of these archives, as they are.
std::string debOf(const std::string& control, const std::string& data, const std::string& controlName = "control.tar.gz", const std::string& dataName = "data.tar.gz") {
    std::string out = "!<arch>\n";
    for (auto& [name, bytes] : {std::pair<std::string, std::string>{"debian-binary", "2.0\n"}, {controlName, control}, {dataName, data}}) {
        char h[61];
        std::snprintf(h, sizeof h, "%-16s%-12lld%-6s%-6s%-8s%-10zu`\n", name.c_str(), static_cast<long long>(kTime), "0", "0", "100644", bytes.size());
        out += h + bytes + (bytes.size() % 2 ? "\n" : "");
    }
    return write("crafted.deb", out);
}

/// A member of an ar archive with this name.
std::string member(const std::string& name, const std::string& bytes) {
    char h[61];
    std::snprintf(h, sizeof h, "%-16s%-12s%-6s%-6s%-8s%-10zu`\n", name.c_str(), "1700000000", "0", "0", "100644", bytes.size());
    return h + bytes + (bytes.size() % 2 ? "\n" : "");
}

const std::string kFolder = "/opt/unit/";

void testImport() {
    for (std::string kind : {"deb", "rpm"}) {
        auto p = productOf({{kFolder + "a.txt", "a"}, {kFolder + "run", "#!/bin/sh\n"}, {kFolder + "near", "a.txt", 'l'}, {"/usr/bin/unit", kFolder + "run", 'l'},
                            {"/etc/unit.conf", "c"}, {kFolder + "empty", "", 'd'}});
        p.libraries = {"libc.so.6()(64bit)", "libc.so.6(GLIBC_2.34)(64bit)"};
        const auto package = build(p, kind);
        auto r = import(package, "plain");
        CHECK(r.ok && r.codes.empty() && r.report.files == 3 && r.report.links == 2 && r.report.time == kTime && r.report.rpm == (kind == "rpm"));
        CHECK(readBytes(file("plain/files/opt/unit/a.txt")) == "a" && r.text.find("links: { \"/usr/bin/unit\": \"/opt/unit/run\" }") != std::string::npos);
        CHECK(r.text.find("packageName: \"unit\"") != std::string::npos && r.text.find("configFiles") == std::string::npos);
        if (!kWindows) CHECK(fs::read_symlink(g_work / "plain/files/opt/unit/near") == "a.txt" && !fs::exists(g_work / "plain/files/usr"));
        // Again into the same folder, over what is there; and not without --force.
        write("plain/files/opt/unit/a.txt", "changed");
        CHECK(import(package, "plain", true).ok && readBytes(file("plain/files/opt/unit/a.txt")) == "a");
        r = import(package, "plain", true, [](auto& o) { o.force = false; });
        CHECK(!r.ok && r.codes == "KOMPOU8002 ");

        // The scripts of the definition, also with what Kompou writes around them.
        const std::string body = "x() (\nset +e\n)\ncase \"$1\" in\nesac\n(\n)\n";
        for (auto& [script, back] : {std::pair<std::string, std::string>{"#!/bin/sh\n" + body, "#!/bin/sh\n" + body}, {"#!/bin/sh -e\nexit 0", "#!/bin/sh\nset -e\nexit 0\n"},
                                     {"#!/bin/sh\n", "#!/bin/sh\n"}, {"#!/bin/sh\n)\n", "#!/bin/sh\n)\n"}, {"#!/bin/sh\n\n\n", "#!/bin/sh\n\n\n"}}) {
            p.preinstall = p.postinstall = p.preremove = p.postremove = script;
            r = import(build(p, kind), "scripts");
            CHECK(r.ok);
            for (auto* name : {"preinstall", "postinstall", "preremove", "postremove"}) CHECK(readBytes(file(std::string("scripts/linux/") + name)) == back);
        }

        // Paths and links that lead elsewhere.
        auto with = [&](const std::vector<File>& files) { return build(productOf(files), kind); };
        for (auto* path : {"/../evil", "/opt/../../evil", "/opt//evil", "/opt/./evil", "/opt/a\nb"}) {
            auto q = productOf({{kFolder + "a", "a"}});
            q.items.back().path = path;
            CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad path", build(q, kind));
        }
        for (auto* target : {"../../..", "../../../evil", "a/../../../../evil", "/../evil", "/etc/../x"}) CHECK_IMPORT_REFUSED("KOMPOU8001", "leads out of the package", with({{kFolder + "a", target, 'l'}}));
        CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file or link", with({{"/opt/a", "/opt", 'l'}, {"/opt/a/evil", "evil"}}));
        auto twice = productOf({{kFolder + "a", "a"}});
        twice.items.push_back(twice.items.back());
        CHECK_IMPORT_REFUSED("KOMPOU8001", "there twice", build(twice, kind));
        // What Kompou does not write: other permissions, another order, a missing folder, no folder of a definition.
        r = import(with({{kFolder + "a", "a", 'f', 04755}}), "crafted");
        CHECK(r.ok && r.codes.empty() && r.report.otherTool.empty() && has(r, "modes: { \"/opt/unit/a\": \"4755\" }"));
        auto system = productOf({{kFolder + "a", "a"}, {"/usr/share/kompou/a", "a"}});
        for (auto& item : system.items)
            if (item.path == "/opt/unit" || (item.path == "/usr/share" && std::string(kind) == "deb")) item.mode = 0700;
        r = import(build(system, kind), "other");
        CHECK(r.ok && r.codes.empty() && has(r, "modes: { \"/opt/unit\": \"0700\" }"));
        CHECK(std::string(kind) == "rpm" ? r.report.otherTool.empty() : r.report.otherTool == "the permissions of /usr/share" && has(r, "folders of the system, whose permissions a definition does not set: /usr/share 0700"));
        auto turned = productOf({{kFolder + "a", "a"}, {kFolder + "b", "b"}});
        std::swap(turned.items[turned.items.size() - 1], turned.items[turned.items.size() - 2]);
        r = import(build(turned, kind), "other");
        CHECK(r.ok && r.codes.empty() && r.report.otherTool.find("the order of the files") != std::string::npos && r.report.files == 2);
        turned = productOf({{kFolder + "a", "a"}});
        turned.items.erase(turned.items.end() - 2);
        r = import(build(turned, kind), "other");
        CHECK(r.ok && r.codes.empty() && r.report.otherTool.find("the folders") != std::string::npos);
        CHECK_IMPORT_REFUSED("KOMPOU8005", "no files that a definition can have: it has /srv (1 item)", with({{"/srv/a", "a"}}));
        auto named = productOf({{kFolder + "a", "a"}});
        named.name = "Unit";
        r = import(build(named, kind), "other");
        CHECK(r.ok && r.codes == "KOMPOU8014 " && r.report.otherTool == "the name, version or maintainer" && has(r, "packageName: \"unit\"") && has(r, "name Unit -> unit"));
        named.name = "u";
        CHECK_IMPORT_REFUSED("KOMPOU8001", "its name 'u' is none", build(named, kind));

        // Names that Windows takes as paths or devices, or does not allow, are ordinary ones elsewhere.
        for (auto* name : {"..\\..\\evil", "C:evil", "NUL", "con.txt", "a \"b\"", "a?", "a*", "<a>", "a|b"}) {
            if (kWindows) CHECK_IMPORT_REFUSED("KOMPOU8004", "Windows does not allow", with({{kFolder + name, "evil"}}));
            else CHECK(import(with({{kFolder + name, "evil"}}), "name").ok && readBytes(file(std::string("name/files/opt/unit/") + name)) == "evil");
        }
        // "A" and "a" are one file on most Macs and on Windows, and so are the two ways to write an accent.
        for (auto& [one, other] : {std::pair<std::string, std::string>{"A", "a"}, {"\xC3\xA9", "e\xCC\x81"}})
            for (char what : {'f', 'l'}) {
                r = import(with({{kFolder + "x", "x"}, {kFolder + one, "x", what}, {kFolder + other, "x", what}}), "case");
                const auto there = std::distance(fs::directory_iterator(g_work / "case/files/opt/unit"), {});
                CHECK(r.ok ? there == 3 || kWindows : r.codes == "KOMPOU8004 " && r.message.find("the same file") != std::string::npos);
            }
        // Links that are in the output folder already.
        fs::create_directories(g_work / "outside");
        write("outside/kept.txt", "kept");
        std::error_code ec;
        for (auto* where : {"files", "files/opt", "files/opt/unit/a.txt", "installer.ts"}) {
            fs::remove_all(g_work / "linked", ec);
            fs::create_directories((g_work / "linked" / where).parent_path());
            if (std::string(where).find('.') == std::string::npos) fs::create_directory_symlink(g_work / "outside", g_work / "linked" / where, ec);
            else fs::create_symlink(g_work / "outside/kept.txt", g_work / "linked" / where, ec);
            if (ec) break;  // Windows without the right to make them
            r = import(package, "linked", true);
            CHECK(!r.ok && r.codes == "KOMPOU8004 ");
            CHECK(readBytes(file("outside/kept.txt")) == "kept" && std::distance(fs::directory_iterator(g_work / "outside"), {}) == 1);
        }
        // Far more data than the package has.
        const auto large = with({{kFolder + "zeros", std::string(3 << 20, '\0')}});
        auto limit = [](uint64_t bytes) { return [bytes](ImportOptions& o) { o.maxFiles = bytes, o.maxGrowth = 1; }; };
        r = import(large, "large", false, limit(2 << 20));
        CHECK(!r.ok && r.codes == "KOMPOU8001 " && r.message.find("far more than the package") != std::string::npos && !fs::exists(g_work / "large"));
        CHECK(import(large, "large", false, limit(4 << 20)).ok);
        CHECK_IMPORT_REFUSED("KOMPOU8001", "cannot read", write("short." + kind, readBytes(package).substr(0, readBytes(package).size() / 2)));
    }
}

void testOtherTools() {
    // A .deb that dpkg-deb or another tool wrote.
    const auto p = productOf({{kFolder + "a", "a"}});
    const auto control = debControlTar(p, kTime);
    auto data = [&](uint32_t mode = 0644) {
        return tarOf([&](TarWriter& w) {
            w.directory("./", 0755);
            w.directory("./opt/", 0755);
            w.directory("./opt/unit/", 0755);
            w.file("./opt/unit/a", mode, "a");
        });
    };
    /// Imported as a package of another tool, for this reason and with these warnings.
    auto other = [&](const std::string& reason, const std::string& codes, const std::string& package) {
        const auto r = import(package, "other");
        const bool as = r.ok && r.codes == codes && r.report.otherTool.find(reason) != std::string::npos && has(r, "// Another tool built the package (");
        if (!as) std::fprintf(stderr, "expected \"%s\" and %s, got \"%s\" and %s: %s", reason.c_str(), codes.c_str(), r.report.otherTool.c_str(), r.codes.c_str(), r.message.c_str());
        return as && readBytes(file("other/files/opt/unit/a")) == "a";
    };
    auto r = import(debOf(gzipCompress(control), gzipCompress(data())), "crafted");
    CHECK(r.ok && r.report.otherTool.empty() && has(r, "it gives the same bytes"));
    r = import(debOf(gzipCompress(control), gzipCompress(data(0600))), "crafted");
    CHECK(r.ok && r.report.otherTool.empty() && has(r, "modes: { \"/opt/unit/a\": \"0600\" }") && has(r, "it gives the same bytes"));
    // The same contents, stored in another way; and parts that dpkg does not read.
    const std::string otherBytes = "a rebuilt one has the same contents, and other bytes", otherParts = "parts of the file that dpkg does not read, such as a signature: ";
    CHECK(!has(r, otherBytes) && !has(r, otherParts));
    r = import(debOf(gzipCompress(control), gzipCompress(data(), 1)), "crafted");
    CHECK(r.ok && r.codes.empty() && r.report.otherTool.empty() && has(r, otherBytes));
    r = import(debOf(gzipCompress(control, 1), gzipCompress(data())), "crafted");
    CHECK(r.ok && r.report.otherTool.empty() && has(r, otherBytes));
    const auto plain = readBytes(debOf(gzipCompress(control), gzipCompress(data())));
    r = import(write("crafted.deb", plain + member("_gpgorigin", "abc") + member("more/", "")), "crafted");
    CHECK(r.ok && r.codes.empty() && r.report.otherTool.empty() && has(r, otherParts + "_gpgorigin, more") && !has(r, otherBytes));
    r = import(write("crafted.deb", plain.substr(0, 72) + member("_early", "x") + plain.substr(72)), "crafted");
    CHECK(r.ok && r.report.otherTool.empty() && has(r, otherParts + "_early"));
    CHECK(has(import(write("crafted.deb", plain + "abc"), "crafted"), otherParts + "(data after the last one)"));
    auto controlOf = [&](const std::string& text) { return gzipCompress(tarOf([&](TarWriter& w) { w.directory("./", 0755); w.file("./control", 0644, text); })); };
    CHECK(other("the control file", "KOMPOU8015 ", debOf(controlOf(debControl(p) + "Multi-Arch: same\n"), gzipCompress(data()))));
    CHECK(other("the processor all", "KOMPOU8014 ", debOf(controlOf(replaceAll(debControl(p), "amd64", "all")), gzipCompress(data()))));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "for the processor 'riscv64'", debOf(controlOf(replaceAll(debControl(p), "amd64", "riscv64")), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "its control file is damaged", debOf(controlOf("no field\n"), gzipCompress(data())));
    CHECK(other("the scripts", "KOMPOU8011 ",
                debOf(gzipCompress(tarOf([&](TarWriter& w) { w.directory("./", 0755); w.file("./control", 0644, debControl(p)); w.file("./postinst", 0755, "#!/bin/sh\n"); })),
                      gzipCompress(data()))));
    // Owners and times that Kompou does not write.
    auto owned = data();
    owned.replace(3 * 512, 512, block({{0, "./opt/unit/a"}, {108, "0000764"}, {116, "0000764"}, {124, "00000000001"}, {136, "14524770400"}, {156, "0"}, {257, "ustar  "}}));
    CHECK(other("the owners, times or order", "KOMPOU8016 ", debOf(gzipCompress(control), gzipCompress(owned))));
    owned.replace(3 * 512, 1024, block({{0, "./opt/unit/a"}, {156, "1"}, {157, "./opt/b"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a hard link to nothing", debOf(gzipCompress(control), gzipCompress(owned)));
    // Other compressions; and what is no .deb.
    CHECK(other("compressed with xz", "", debOf(xzOf(control), xzOf(data()), "control.tar.xz", "data.tar.xz")));
    CHECK(other("compressed with xz", "", debOf(gzipCompress(control), xzOf(data()), "control.tar.gz", "data.tar.xz")));
    CHECK(other("compressed with zstd", "", debOf(zstdOf(control), zstdOf(data()), "control.tar.zst", "data.tar.zst")));
    CHECK(other("compressed with zstd", "", debOf(zstdOf(control), gzipCompress(data()), "control.tar.zst")));
    CHECK(other("compressed with nothing", "", debOf(control, data(), "control.tar", "data.tar")));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "data.tar.xz: the compressed data ends early", debOf(gzipCompress(control), xzOf(data()).substr(0, 3000), "control.tar.gz", "data.tar.xz"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "data.tar.bz2 is compressed with bzip2, which Kompou does not read", debOf(gzipCompress(control), "BZh9", "control.tar.gz", "data.tar.bz2"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not compressed with gzip, xz or zstd", debOf(control, gzipCompress(data()), "control.tar.gz"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "tar: the archive ends early", debOf(gzipCompress(control), gzipCompress(data()), "control.tar.gz", "data.tar"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "unexpected member", debOf(gzipCompress(control), gzipCompress(data()), "control.tar.gz", "more"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "larger than 16 MB", debOf(zstdOf(tarOf([](TarWriter& w) { w.file("./postinst", 0755, std::string(20 << 20, '\0')); })), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "larger than 16 MB", debOf(gzipCompress(tarOf([](TarWriter& w) { w.file("./postinst", 0755, std::string(20 << 20, '\0')); })), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "no control or data archive", write("only.deb", readBytes(debOf(gzipCompress(control), "")).substr(0, 72)));

    // An .rpm with a signature: the same definition, and a note.
    const auto package = build(p, "rpm");
    auto rpm = readRpm(package);
    CHECK(!rpm.isSigned());
    rpm.signature.binary(268, "signature");
    const auto bytes = readBytes(package);
    r = import(write("signed.rpm", rpm.lead + rpm.signature.paddedBytes(kSignatureRegion) + rpm.header + bytes.substr(size_t(rpm.payload))), "signed");
    CHECK(r.ok && r.report.otherTool.empty() && has(r, "the package was signed"));
    // One with another header: its release, its compression, a description of the build.
    std::string payload = bytes.substr(size_t(rpm.payload));
    auto changed = [&](const std::function<void(RpmHeader&)>& change) {
        auto h = *RpmHeader::parse(rpm.header, kHeaderRegion);
        change(h);
        RpmHeader none;
        none.int32(1000, {1});
        return write("changed.rpm", rpm.lead + none.paddedBytes(kSignatureRegion) + h.bytes(kHeaderRegion) + payload);
    };
    CHECK(import(changed([](RpmHeader&) {}), "unchanged").report.otherTool.empty());
    CHECK(has(import(changed([](RpmHeader&) {}), "unchanged"), otherBytes) && !has(import(package, "unchanged"), otherBytes) && !has(r, otherBytes));  // another signature structure
    CHECK(other("the header", "KOMPOU8015 ", changed([](RpmHeader& h) { h.string(1002, "2.fc45_1"); })));  // it provides the version before
    r = import(changed([](RpmHeader& h) { h.string(1002, "2.fc45_1"), h.int32(1003, {4}); }), "other");
    CHECK(has(r, "epoch: 4,") && has(r, "revision: \"2.fc45_1\"") && has(r, "the version is that of the original, 4:1.0-2.fc45_1: raise linux.revision"));
    CHECK(has(import(changed([](RpmHeader& h) { h.string(1007, "x"); }), "other"), "the version is that of the original, 1.0-1:") && !has(import(changed([](RpmHeader& h) { h.string(1007, "x"); }), "other"), "revision: "));
    CHECK(has(import(changed([](RpmHeader& h) { h.int32(1003, {0xFFFFFFFF}); }), "other"), "version 4294967295:1.0-1 -> 1.0-1"));
    // Versions of a .deb: one that the definition keeps, an epoch of 0, and what dpkg does not take.
    auto versioned = [&](const std::string& version) { return debOf(controlOf(replaceAll(debControl(p), "Version: 1.0\n", "Version: " + version + "\n")), gzipCompress(data())); };
    r = import(versioned("12:1.0-2~x+1"), "crafted");
    CHECK(r.ok && r.report.otherTool.empty() && has(r, "epoch: 12,") && has(r, "revision: \"2~x+1\"") && has(r, "it gives the same bytes"));
    CHECK(other("the control file", "", versioned("0:1.0")) && other("the name, version or maintainer", "KOMPOU8014 ", versioned("x:1.0")));
    CHECK(other("the name, version or maintainer", "KOMPOU8014 ", versioned("99999999999999999999:1.0-1")) && other("the name, version or maintainer", "KOMPOU8014 ", versioned("1.0-2-3_4")));
    CHECK(other("the header", "", changed([](RpmHeader& h) { h.string(1007, "builder.example.com"); })));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "compressed with gzip, and not as the header says", changed([](RpmHeader& h) { h.string(1125, "zstd"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the payload does not match its SHA-256", changed([](RpmHeader& h) { h.strings(5092, {std::string(64, '0')}); }));
    CHECK(other("the processor noarch", "KOMPOU8014 ", changed([](RpmHeader& h) { h.string(1022, "noarch"); })));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "for the processor 's390x'", changed([](RpmHeader& h) { h.string(1022, "s390x"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a source package", changed([](RpmHeader& h) { h.remove(1044); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "4 GiB or larger", changed([](RpmHeader& h) { h.int64(5008, 5ull << 30); }));
    CHECK(other("the header", "", changed([](RpmHeader& h) { h.remove(1125); })));
    CHECK(other("the time", "", changed([](RpmHeader& h) { h.remove(1006); })));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a damaged list of files", changed([](RpmHeader& h) { h.remove(1118); h.string(1007, "x"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not those of its header", changed([](RpmHeader& h) { h.int32(1028, {0, 7}); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a damaged list of packages", changed([](RpmHeader& h) { h.int32(1048, {8}); }));
    std::string cpio;
    unpack(package, rpm.payload, payload.size(), "it", nullptr, [&](const char* b, size_t n) { cpio.append(b, n); });
    auto packed = [&](const std::string& bytesOf, const char* name) {
        payload = bytesOf;
        return changed([&](RpmHeader& h) { h.string(1125, name), h.strings(5092, {sign::sha256Hex(payload)}); });
    };
    r = import(packed(gzipCompress(cpio, 1), "gzip"), "packed");
    CHECK(r.ok && r.codes.empty() && r.report.otherTool.empty() && has(r, otherBytes));
    CHECK(other("compressed with xz", "", packed(xzOf(cpio), "xz")));
    CHECK(other("compressed with zstd", "", packed(zstdOf(cpio), "zstd")));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "does not match its SHA-256", write("digest.rpm", replaceAll(bytes, "A unit test", "A unit Test")));

    CHECK(isUtf8("a\xC3\xA9\xE2\x82\xAC\xF0\x9F\x98\x80") && !isUtf8("\xE9") && !isUtf8("\xC0\x80") && !isUtf8("\xED\xA0\x80") && !isUtf8("\xE2\x82") && !isUtf8("\xF5\x80\x80\x80"));
    CHECK(plainText("caf\xE9\n\x1b") == "caf\xC3\xA9  " && plainText("a\nb", true) == "a\nb");
    CHECK(shortList({"1", "2", "3", "4", "5", "6"}) == "1, 2, 3, 4, 5 and 1 more" && shortList({"1"}, 9) == "1 and 8 more" && shortList({}).empty());
}

/// An entry of a tar archive as GNU tar writes it. `kind`: 0 file, 1 hard link, 2 link, 3 device, 5 folder.
std::string tarEntry(const std::string& path, char kind, const std::string& data = {}, const std::string& mode = "0000644", const std::string& owner = "root",
                     const std::string& group = {}) {
    const std::string body = kind == '0' ? data : std::string();
    char size[16];
    std::snprintf(size, sizeof size, "%011zo", body.size());
    return block({{0, path}, {100, mode}, {124, size}, {136, "14524770400"}, {156, std::string(1, kind)}, {157, kind == '0' ? "" : data}, {257, "ustar  "}, {265, owner}, {297, group.empty() ? owner : group}}) +
           body + std::string((512 - body.size() % 512) % 512, '\0');
}

const std::string kUnit = "[Service]\nExecStart=/usr/bin/unit\n[Install]\nWantedBy=multi-user.target\n";

/// What dpkg-deb makes of a package that uses what a definition of Kompou cannot say.
std::string otherDeb() {
    const std::string control =
        "Package: unit-tool\nSource: unit\nVersion: 1:2.0-3~deb12u1\nArchitecture: all\nMaintainer: Unit Team\nInstalled-Size: 9\n"
        "Pre-Depends: init-system-helpers (>= 1.54~)\nDepends: libc6 (>= 2.34),\n python3:any , Bad_Name\nBreaks: unit-old (<< 2)\nReplaces: unit-old (<< 2)\n"
        "Suggests: unit-doc\nSection: Unit Things\nPriority: extra\nHomepage: https://example.com/unit\n"
        "Description: tool of a unit test\n It has\ttwo lines.\n .\n   And caf\xE9.\n";
    std::string c, d;
    c += tarEntry("./", '5', "", "0000755") + tarEntry("./control", '0', control) + tarEntry("./conffiles", '0', "/etc/unit.conf\n/usr/share/unit/unit.conf\nremove-on-upgrade /etc/old\n") +
         tarEntry("./md5sums", '0', "") + tarEntry("./triggers", '0', "# comment\ninterest /usr/share/unit\n") + tarEntry("./shlibs", '0', "libunit 1\n") +
         tarEntry("./postinst", '0', "#! /bin/bash\nadduser unit\n", "0000755") + tarEntry("./prerm", '0', "#!/bin/sh\nexit 0\n", "0000755");
    for (auto* folder : {"./", "./usr/", "./usr/bin/", "./usr/bin/", "./usr/games/", "./usr/sbin/", "./usr/lib/", "./usr/lib/x86_64-linux-gnu/", "./usr/share/", "./usr/share/unit/", "./usr/share/unit/empty/", "./etc/", "./lib/", "./lib/systemd/",
                         "./lib/systemd/system/", "./bin/", "./var/", "./var/log/", "./var/log/unit/", "./var/tmp/unit/", "./srv/", "./run/"})
        d += tarEntry(folder, '5', "", "0000755");
    d += tarEntry("./var/lib/unit/", '5', "", "0000750", "unit");
    d += tarEntry("./usr/bin/unit", '0', "#!/bin/sh\necho unit\n", "0004755") + tarEntry("./usr/bin/unit-again", '1', "./usr/bin/unit", "0004755");
    d += tarEntry("./usr/share/unit/third", '1', "./usr/bin/unit-again", "0000755");
    d += tarEntry("./bin/unit-sh", '0', "#!/bin/sh\n", "0000755") + tarEntry("./bin/unit", '2', "/usr/bin/unit") + tarEntry("./lib/systemd/system/unit.service", '0', kUnit);
    d += tarEntry("./lib/systemd/system/alias.service", '2', "unit.service") + tarEntry("./lib/unit-up", '2', "../usr/bin/unit") + tarEntry("./usr/share/unit/up", '2', "../../bin/unit");
    d += tarEntry("./usr/games/unitd", '0', "#!/bin/sh\n", "0000755") + tarEntry("./usr/games/unit-link", '2', "../bin/unit") + tarEntry("./usr/games/unit-again", '2', "unit-link");
    d += tarEntry("./usr/sbin/unit-admin", '0', "#!/bin/sh\n", "0000755") + tarEntry("./usr/sbin/unit-too", '2', "../bin/unit") + tarEntry("./usr/lib/x86_64-linux-gnu/libunit.so.1", '0', "library");
    d += tarEntry("./usr/share/unit/copy-of-daemon", '1', "./usr/games/unitd", "0000755") + tarEntry("./usr/share/unit/outside", '2', "/etc/alternatives/unit");
    d += tarEntry("./usr/share/unit/folder-of-links", '2', "../../games") + tarEntry("./srv/data", '0', "data") + tarEntry("./etc/unit.conf", '0', "a=1\n");
    d += tarEntry("./etc/unit.d", '0', "b") + tarEntry("./usr/share/unit/unit.conf", '0', "c=1\n") + tarEntry("./usr/share/unit/run-me", '0', "data", "0000755");
    d += tarEntry("./usr/share/unit/as-unit", '0', "#!/bin/sh\n", "0006755", "unit", "root") + tarEntry("./usr/share/unit/as-group", '0', "#!/bin/sh\n", "0006755", "root", "unit") +
         tarEntry("./usr/share/unit/as-both", '0', "#!/bin/sh\n", "0006755", "unit", "unit");
    // Folders whose names mean something else in a definition.
    d += tarEntry("./usr/share/unit/__proto__/a", '0', "p") + tarEntry("./opt/FontsFolder/unit/a", '0', "f") + tarEntry("./opt/MacFontsFolder/unit/a", '0', "m");
    // ".." after a link to a folder is what is above that folder, and not above the link.
    d += tarEntry("./usr/share/unit/now", '2', "releases/2") + tarEntry("./usr/share/unit/releases/2/a", '0', "2") + tarEntry("./usr/share/unit/releases/note", '0', "right") +
         tarEntry("./usr/share/unit/note", '0', "wrong") + tarEntry("./usr/bin/unit-note", '2', "/usr/share/unit/now/../note") + tarEntry("./usr/share/unit/near-note", '2', "now/../note");
    d += tarEntry("./usr/share/unit/secret", '0', "s", "0000640", "unit") + tarEntry("./usr/share/unit/null", '3') + tarEntry("./usr/share/unit/caf\xE9", '0', "latin");
    const std::string end(1024, '\0');
    return debOf(xzOf(c + end), zstdOf(d + end), "control.tar.xz", "data.tar.zst");
}

void testOtherDeb() {
    auto r = import(otherDeb(), "other");
    CHECK(r.ok && r.codes == "KOMPOU8014 KOMPOU8012 KOMPOU8011 KOMPOU8015 KOMPOU8016 " && r.report.otherTool == "compressed with xz");
    auto at = [](const std::string& path) { return readBytes(file("other/files" + path)); };
    auto says = [&](const std::string& part) {
        ++g_checks;
        if (r.message.find(part) != std::string::npos || has(r, part)) return;
        ++g_failures;
        std::fprintf(stderr, "the import does not say \"%s\"\n", part.c_str());
    };
    // The name, version and texts.
    for (auto* part : {"packageName: \"unit-tool\"", "version: \"2.0\"", "epoch: 1,", "revision: \"3~deb12u1\"", "the version is that of the original, 1:2.0-3~deb12u1", "architecture all (every processor) -> x64",
                       "maintainer: \"Unit Team <unknown@example.invalid>\"", "manufacturer: \"Unit Team\"", "summary: \"tool of a unit test\"",
                       "description: \"It has two lines.\\n\\n  And caf\xC3\xA9.\"", "homepage: \"https://example.com/unit\"", "not UTF-8 are read as Latin-1"})
        says(part);
    // The relations, and what has no key.
    CHECK(has(r, "\"init-system-helpers (>= 1.54~)\", \"libc6 (>= 2.34)\", \"python3:any\"") && has(r, "replaces: [\"unit-old (<< 2)\"]"));
    for (auto* part : {"Depends: Bad_Name", "Breaks: unit-old (<< 2)", "Suggests: unit-doc", "Section: Unit Things", "triggers: interest /usr/share/unit",
                       "conffiles: remove-on-upgrade /etc/old", "of the control file: Priority, Source", "of the control archive: shlibs, md5sums", "the packages of Pre-Depends"})
        says(part);
    // The scripts are there, and nothing runs them.
    CHECK(readBytes(file("other/linux/scripts/postinst")) == "#! /bin/bash\nadduser unit\n" && !has(r, "postinstall:") && !has(r, "preremove:"));
    says("does not run the scripts of the package: postinst, prerm, in linux/scripts/");
    // The files, those of /bin and /lib in /usr, and the other names of one.
    for (auto* path : {"/usr/bin/unit", "/usr/bin/unit-again", "/usr/share/unit/third"}) CHECK(at(path) == "#!/bin/sh\necho unit\n");
    CHECK(at("/usr/bin/unit-sh") == "#!/bin/sh\n" && at("/usr/share/unit/copy-of-daemon") == "#!/bin/sh\n" && at("/usr/lib/systemd/system/unit.service") == kUnit);
    CHECK(!fs::exists(g_work / "other/files/usr/games") && !fs::exists(g_work / "other/files/lib") && !fs::exists(g_work / "other/files/srv"));
    for (auto* part : {"3 files are another name", "of /bin and /lib are in /usr/bin and /usr/lib", "enable and start the units unit.service",
                       "/run (1 item), /srv (1 item), /usr/games (1 item), /var/tmp (1 item)", "/usr/share/unit/null (a device or pipe)", "(its name is not UTF-8)",
                       "/usr/share/unit/outside (a link to /etc/alternatives/unit)", "/usr/share/unit/folder-of-links (a link to ../../games)", "is without 8 items"})
        says(part);
    // The folders that are not the same in both formats, and links that stay as they are.
    CHECK(at("/usr/sbin/unit-admin") == "#!/bin/sh\n" && has(r, "directory: \"LinuxUsrSbinFolder\"") && at("/usr/lib/x86_64-linux-gnu/libunit.so.1") == "library" && has(r, "directory: \"LinuxLibraryFolder\""));
    if (!kWindows) CHECK(fs::read_symlink(g_work / "other/files/usr/sbin/unit-too") == "../bin/unit");
    // The links: one that lost its place gets an absolute target.
    if (!kWindows) CHECK(fs::read_symlink(g_work / "other/files/usr/share/unit/up") == "../../bin/unit" && fs::read_symlink(g_work / "other/files/usr/lib/systemd/system/alias.service") == "unit.service");
    CHECK(has(r, "\"/usr/lib/unit-up\": \"/usr/bin/unit\"") && has(r, "\"/usr/games/unit-link\": \"/usr/bin/unit\"") && has(r, "\"/usr/games/unit-again\": \"/usr/games/unit-link\""));
    CHECK(!has(r, "\"/usr/bin/unit\": \"/") && has(r, "configFiles: [\"/usr/share/unit/unit.conf\"]"));
    // The empty folders, and modes.
    CHECK(has(r, "name: \"empty\"") && !has(r, "name: \"tmp\"") && has(r, "parent: \"LinuxVarLogFolder\", name: \"unit\""));
    for (auto* part : {"/var/lib/unit 0750 unit:unit -> 0750 root:root", "\"/usr/bin/unit\": \"4755\"", "/usr/share/unit/secret 0640 unit:unit -> 0640 root:root", "\"/usr/share/unit/run-me\": \"0755\"",
                       "\"/var/lib/unit\": \"0750\"", "\"/usr/share/unit/secret\": \"0640\"", "/usr/share/unit/as-unit 6755 unit:root -> 2755 root:root", "\"/usr/share/unit/as-unit\": \"2755\"",
                       "/usr/share/unit/as-group 6755 root:unit -> 4755 root:root", "/usr/share/unit/as-both 6755 unit:unit -> 0755 root:root",
                       "become configuration files, whose changes an upgrade keeps: /etc/unit.d"})
        says(part);

    CHECK(at("/usr/share/unit/__proto__/a") == "p" && has(r, "[\"__proto__\"]: { parent:") && has(r, "FontsFolder_2: {") && has(r, "MacFontsFolder_2: {"));
    CHECK(has(r, "\"/usr/bin/unit-note\": \"/usr/share/unit/releases/note\"") && has(r, "\"/usr/share/unit/near-note\": \"/usr/share/unit/releases/note\""));

    // Paths without "./", as some tools write them, a second folder, and an item below a file.
    const auto control = gzipCompress(debControlTar(productOf({{kFolder + "a", "a"}}), kTime));
    const std::string end(1024, '\0');
    auto with = [&](const std::string& entries) { return debOf(control, gzipCompress(entries + end)); };
    for (auto* prefix : {"", "/"}) CHECK(import(with(tarEntry(std::string(prefix) + "opt/unit/a", '0', "a")), "other").ok && at("/opt/unit/a") == "a");
    for (auto* path : {"../evil", "./opt/../../evil", "opt//evil"}) CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad path", with(tarEntry(path, '0', "evil")));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "there twice", with(tarEntry("opt/a", '0', "a") + tarEntry("./opt/a", '0', "b")));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file or link", with(tarEntry("opt/a", '2', "/etc") + tarEntry("opt/a/evil", '0', "evil")));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file or link", with(tarEntry("opt/a/b/evil", '0', "evil") + tarEntry("opt/a", '2', "/etc")));
    // The same file of /bin and /usr/bin: the first one stays.
    r = import(with(tarEntry("bin/a", '0', "a") + tarEntry("usr/bin/a", '0', "b")), "other");
    CHECK(r.ok && r.codes == "KOMPOU8012 " && at("/usr/bin/a") == "a" && r.message.find("/usr/bin/a (it is also at /usr/bin/a)") != std::string::npos);
    // Links in a circle lead nowhere, and links that go above the root end there.
    r = import(with(tarEntry("opt/a", '2', "b") + tarEntry("opt/b", '2', "a") + tarEntry("opt/c", '0', "c") + tarEntry("opt/d", '2', "../../../opt/c")), "other");
    CHECK(r.ok && r.codes == "KOMPOU8012 " && r.message.find("2 items") != std::string::npos && has(r, "\"/opt/d\": \"/opt/c\""));
    // A link to itself; and one through a folder that the package does not have.
    r = import(with(tarEntry("opt/a", '2', "a") + tarEntry("opt/b", '0', "b") + tarEntry("usr/bin/c", '2', "/usr/lib/../../opt/b")), "other");
    CHECK(r.ok && r.codes == "KOMPOU8012 " && r.message.find("/opt/a (a link to a)") != std::string::npos && has(r, "\"/usr/bin/c\": \"/opt/b\""));
    // Links that take long to follow, in a small package.
    std::string many = tarEntry("opt/d/e", '0', "e"), far;
    for (int i = 0; i < 800; ++i) far += "d/../";
    auto longLink = [&](int i, const std::string& to) {
        const auto tar = tarOf([&](TarWriter& w) { w.link("opt/c" + std::to_string(i), far + to); });
        return tar.substr(0, tar.find_last_not_of('\0') / 512 * 512 + 512);  // without the end of the archive
    };
    for (int i = 0; i < 38; ++i) many += longLink(i, i < 37 ? "c" + std::to_string(i + 1) : "d/e");
    for (int i = 0; i < 4000; ++i) many += tarEntry("opt/n" + std::to_string(i), '2', "c0");
    CHECK_IMPORT_REFUSED("KOMPOU8001", "too many links", with(many));
    // Other names of one large file count as files of their own.
    std::string names = tarEntry("opt/large", '0', std::string(1 << 20, 'x'));
    for (int i = 0; i < 8; ++i) names += tarEntry("opt/" + std::to_string(i), '1', "opt/large");
    auto limit = [](uint64_t bytes) { return [bytes](ImportOptions& o) { o.maxFiles = bytes, o.maxGrowth = 1; }; };
    r = import(with(names), "names", false, limit(8 << 20));
    CHECK(!r.ok && r.message.find("far more than the package") != std::string::npos && !fs::exists(g_work / "names"));
    CHECK(import(with(names), "names", false, limit(10 << 20)).ok && fs::file_size(g_work / "names/files/opt/7") == 1 << 20);
}

struct RpmEntry {
    std::string path;
    uint32_t mode = 0100644;
    std::string data;
    uint32_t inode = 0, links = 1;  // of a file with several names
    uint32_t flags = 0;
    std::string owner = "root", capabilities = {};
    std::string whole = {};  // the data of the file, when it comes with another name
};

/// An .rpm as rpmbuild writes it.
std::string rpmOf(const std::vector<RpmEntry>& entries, const std::function<void(RpmHeader&)>& more = {}) {
    std::string cpio;
    auto add = [&](const std::string& name, uint32_t inode, uint32_t mode, uint32_t links, const std::string& data) {
        char h[111];
        std::snprintf(h, sizeof h, "070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X", inode, mode, 0u, 0u, links, 1700000000u, unsigned(data.size()), 0u, 1u, 0u, 0u,
                      unsigned(name.size() + 1), 0u);
        cpio += h + name + '\0';
        cpio.resize((cpio.size() + 3) / 4 * 4);
        cpio += data;
        cpio.resize((cpio.size() + 3) / 4 * 4);
    };
    std::vector<std::string> names, folders, links, owners, capabilities;
    std::vector<uint32_t> indexes, sizes, flags;
    std::vector<uint16_t> modes;
    uint32_t inode = 1000;
    for (auto& e : entries) {
        const bool link = (e.mode & 0170000) == 0120000, ghost = e.flags & rpmtag::kGhost;
        if (!ghost) add("." + e.path, e.inode ? e.inode : ++inode, e.mode, e.links, e.data);
        const auto slash = e.path.rfind('/') + 1;
        indexes.push_back(uint32_t(folders.size())), folders.push_back(e.path.substr(0, slash)), names.push_back(e.path.substr(slash));
        links.push_back(link ? e.data : ""), owners.push_back(e.owner), capabilities.push_back(e.capabilities), flags.push_back(e.flags), modes.push_back(uint16_t(e.mode));
        sizes.push_back(uint32_t(e.whole.empty() ? e.data.size() : e.whole.size()));
    }
    add("TRAILER!!!", 0, 0, 1, "");
    const auto payload = zstdOf(cpio);
    RpmHeader h;
    h.string(1000, "Unit_Tool"), h.string(1001, "2.0^git1"), h.string(1002, "1"), h.string(1021, "linux"), h.string(1022, "x86_64");
    h.text(1004, "Tool of a unit test"), h.text(1005, "Tool of a unit test"), h.string(1014, "MIT"), h.string(1044, "unit-2.0-1.src.rpm"), h.int32(1006, {1700000000});
    h.string(1124, "cpio"), h.string(1125, "zstd"), h.strings(5092, {sign::sha256Hex(payload)}), h.int32(5093, {8});
    if (!entries.empty()) {
        h.strings(1117, names), h.strings(1118, folders), h.int32(1116, indexes), h.int32(1028, sizes), h.int16(1030, modes), h.strings(1036, links), h.int32(1037, flags);
        h.strings(1039, owners), h.strings(1040, owners), h.strings(5010, capabilities);
    }
    if (more) more(h);
    RpmHeader none;
    none.int32(1000, {1});
    return write("rpmbuild.rpm", std::string("\xED\xAB\xEE\xDB\x03", 5) + std::string(91, '\0') + none.paddedBytes(kSignatureRegion) + h.bytes(kHeaderRegion) + payload);
}

void relationsOf(RpmHeader& h, const rpmtag::RelationTags& tags, const std::vector<std::tuple<std::string, uint32_t, std::string>>& list) {
    std::vector<std::string> names, versions;
    std::vector<uint32_t> flags;
    for (auto& [name, flag, version] : list) names.push_back(name), flags.push_back(flag), versions.push_back(version);
    h.strings(tags.name, names), h.int32(tags.flags, flags), h.strings(tags.version, versions);
}

/// The .rpm that goes with otherDeb().
std::string otherRpm() {
    using namespace rpmtag;
    const std::string script = "#!/bin/sh\necho unit\n";
    return rpmOf(
        {{"/etc/unit.conf", 0100644, "a=1\n", 0, 1, kConfig},
         {"/etc/unit.keys", 0100600, "k", 0, 1, kConfig | kNoReplace},
         {"/usr/bin/a", 0100755, "", 7, 3, 0, "root", "", script},
         {"/usr/bin/b", 0100755, "", 7, 3, 0, "root", "", script},
         {"/usr/bin/ping", 0100755, script, 0, 1, 0, "root", "cap_net_raw=ep"},
         {"/usr/bin/z", 0100755, script, 7, 3},
         {"/usr/lib/.build-id/12/34", 0120777, "../../../../usr/games/unitd"},
         {"/usr/lib/systemd/system/unit.service", 0100644, kUnit},
         {"/usr/lib64/libunit.so.1", 0100755, "\x7F" "ELF"},
         {"/usr/libexec/unit/helper", 0100755, script},
         {"/usr/local/bin/unit", 0100755, script},
         {"/usr/sbin/unit-admin", 0100755, script},
         {"/usr/src/unit.c", 0100644, "int x;"},
         {"/usr/games/unitd", 0100755, script},
         {"/usr/share/unit", 0040755},
         {"/usr/share/unit/empty", 0100644, "", 8, 2},
         {"/usr/share/unit/empty-too", 0100644, "", 8, 2},
         {"/var/log/unit.log", 0100644, "", 0, 1, kGhost}},
        [](RpmHeader& h) {
            h.string(kVendor, "Unit"), h.string(kPackager, "Unit Team <team@example.com>, Other <other@example.com>");
            h.string(kPostIn, "echo post\n"), h.string(kPostInProg, "/bin/sh"), h.string(kPostUnProg, "/sbin/ldconfig"), h.string(kPreTrans, "print('x')"), h.string(kPreTransProg, "<lua>");
            h.strings(kTriggerScripts, {"echo trigger\n"}), h.strings(kTriggerScriptProg, {"/bin/sh"}), h.strings(kPrefixes, {"/usr"});
            relationsOf(h, kTriggers, {{"bash", 1u << 16, ""}});
            relationsOf(h, kProvides, {{"Unit_Tool", kEqual, "2.0^git1-1"}, {"Unit_Tool(x86-64)", kEqual, "2.0^git1-1"}, {"libunit.so.1()(64bit)", 1u << 15, ""}, {"config(Unit_Tool)", kConfigRelation | kEqual, "1"}});
            relationsOf(h, kRequires, {{"/bin/sh", kInterpreter | kScriptPreIn << 1, ""}, {"/usr/bin/sh", kFoundRequires, ""}, {"bad name", 0, ""}, {"config(Unit_Tool)", kConfigRelation | kEqual, "1"},
                                       {"filesystem", kGreater | kEqual, "3"}, {"libc.so.6(GLIBC_2.34)(64bit)", kFoundRequires, ""}, {"libold.so.1", kFoundRequires, ""},
                                       {"maybe", kMissingOk, ""}, {"rpmlib(PayloadIsZstd)", kRpmlib | kLess | kEqual, "5.4.18-1"}, {"rtld(GNU_HASH)", kFoundRequires, ""},
                                       {"systemd", kScriptPreIn << 1, ""}});
            relationsOf(h, kSuggests, {{"unit-doc", 0, ""}});
            relationsOf(h, kObsoletes, {{"unit-old", kLess, "2"}});
        });
}

void testOtherRpm() {
    using namespace rpmtag;
    auto r = import(otherRpm(), "other");
    CHECK(r.ok && r.codes == "KOMPOU8014 KOMPOU8012 KOMPOU8011 KOMPOU8015 KOMPOU8016 " && r.report.otherTool == "compressed with zstd");
    auto at = [](const std::string& path) { return readBytes(file("other/files" + path)); };
    auto says = [&](const std::string& part) {
        ++g_checks;
        if (r.message.find(part) != std::string::npos || has(r, part)) return;
        ++g_failures;
        std::fprintf(stderr, "the import does not say \"%s\"\n", part.c_str());
    };
    for (auto* part : {"packageName: \"unit-tool\"", "name Unit_Tool -> unit-tool", "version 2.0^git1-1 -> 2.0+git1-1", "version: \"2.0+git1\"", "manufacturer: \"Unit\"",
                       "maintainer: \"Unit Team <team@example.com>\"", "the first one of: Unit Team <team@example.com>, Other", "license: \"MIT\"",
                       "requires: [\"/usr/bin/sh\", \"filesystem >= 3\", \"libold.so.1\", \"systemd\"]", "obsoletes: [\"unit-old < 2\"]", "the build finds them again",
                       "such as Requires(post), are in linux.rpm.requires as those of the package: systemd", "Requires(missingok): maybe", "Requires: bad name",
                       "Provides: libunit.so.1()(64bit)", "Suggests: unit-doc", "Prefix: /usr", "trigger on bash",
                       "post, postun (runs /sbin/ldconfig), pretrans (for <lua>), trigger-1, in linux/scripts/", "2 files are another name",
                       "/usr/games (1 item), /usr/lib/.build-id (1 item), /usr/src (1 item); /var/log/unit.log (%ghost)", "is without 4 items",
                       "/usr/bin/ping 0755 root:root cap_net_raw=ep -> 0755 root:root", "\"/etc/unit.keys\": \"0600\"", "that an upgrade no longer replaces: /etc/unit.conf"})
        says(part);
    CHECK(!has(r, "Provides: Unit_Tool") && !has(r, "config(") && !has(r, "description:"));
    for (auto* path : {"/usr/bin/a", "/usr/bin/b", "/usr/bin/z"}) CHECK(at(path) == "#!/bin/sh\necho unit\n");
    CHECK(fs::exists(g_work / "other/files/usr/share/unit/empty") && at("/usr/share/unit/empty-too").empty());
    CHECK(readBytes(file("other/linux/scripts/post")) == "echo post\n" && readBytes(file("other/linux/scripts/trigger-1")) == "echo trigger\n" && !fs::exists(g_work / "other/linux/scripts/postun"));

    // No vendor, packager or license; a version without a digit; and no files at all, but relations.
    r = import(rpmOf({}, [](RpmHeader& h) { h.remove(kLicense), h.string(kVersion, "beta"), h.string(kName, "unit"), relationsOf(h, kRequires, {{"unit-tool", 0, ""}}); }), "other");
    CHECK(r.ok && r.codes == "KOMPOU8014 " && has(r, "license: \"LicenseRef-Unknown\"") && has(r, "manufacturer: \"unit\"") && has(r, "maintainer: \"unit <unknown@example.invalid>\"") &&
          has(r, "version beta-1 -> 0-1") && has(r, "requires: [\"unit-tool\"]"));
    // Many names that it provides.
    r = import(rpmOf({}, [](RpmHeader& h) {
        std::vector<std::tuple<std::string, uint32_t, std::string>> names;
        for (int i = 0; i < 300; ++i) names.push_back({"perl(Unit" + std::to_string(i) + ")", 0, ""});
        relationsOf(h, kProvides, names);
    }), "other");
    CHECK(r.ok && r.report.notes.size() < 120 && has(r, "left out: 200 more of these properties") && r.message.find("and 295 more") != std::string::npos);
    CHECK_IMPORT_REFUSED("KOMPOU8005", "/usr/games (1 item)", rpmOf({{"/usr/games/unitd", 0100755, "x"}}));
    // A name whose data is nowhere, and files that the header does not have.
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not those of its header", rpmOf({{"/opt/a", 0100644, "", 7, 2, 0, "root", "", "data"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not those of its header", rpmOf({{"/opt/a", 0100644, "a"}}, [](RpmHeader& h) { h.strings(kBaseNames, {"b"}); }));
    // The archive shows other files than those that rpm installs: the header counts, and a difference in kind or target is refused.
    r = import(rpmOf({{"/opt/a", 0100644, "a"}}, [](RpmHeader& h) { h.int16(kFileModes, {uint16_t(0104755)}); }), "other");
    CHECK(r.ok && has(r, "modes: { \"/opt/a\": \"4755\" }"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not those of its header", rpmOf({{"/opt/a", 0100644, "a"}}, [](RpmHeader& h) { h.int16(kFileModes, {uint16_t(0020644)}); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not those of its header", rpmOf({{"/opt/a", 0100644, "a"}, {"/opt/b", 0120777, "a"}}, [](RpmHeader& h) { h.strings(kFileLinkTos, {"", "/etc/shadow"}); }));
    // Names that look like that of the package, another processor of the same kind, and what the files are marked as.
    r = import(rpmOf({{"/opt/a", 0100644, "a", 0, 1, 1u << 1}, {"/opt/b", 0100644, "b", 0, 1, 1u << 1 | 1u << 7}, {"/etc/c", 0100644, "c", 0, 1, kConfig | 1u << 3}}, [](RpmHeader& h) {
        h.string(kName, "unit"), h.string(kVersion, "2"), h.string(kArch, "i586"), h.int32(kEpoch, {1}), h.strings(kFileLangs, {"", "de", ""});
        relationsOf(h, kProvides, {{"unit", kEqual, "1:2-1"}, {"unit(x86-32)", kEqual, "1:2-1"}, {"unit(engine)", kEqual, "18"}, {"unit", kEqual, "7"}});
    }), "other");
    CHECK(r.ok && r.codes == "KOMPOU8014 KOMPOU8015 " && has(r, "architecture i586 -> i686") && has(r, "left out: Provides: unit(engine) = 18") && has(r, "left out: Provides: unit = 7") &&
          !has(r, "1:2-1\n") && has(r, "marks files as: missingok (1 file), doc (2 files), license (1 file), lang (1 file)"));
    // An epoch of 0 is none, and some tools write it in one place only.
    for (auto* version : {"2-1", "0:2-1"})
        CHECK(import(rpmOf({{"/opt/a", 0100644, "a"}}, [&](RpmHeader& h) {
            h.string(kName, "unit"), h.string(kVersion, "2"), h.int32(kEpoch, {0});
            relationsOf(h, kProvides, {{"unit", kEqual, version}, {"unit(x86-64)", kEqual, version}});
        }), "other").codes.empty());
    // One long folder that many files share, in a small header.
    auto shared = [](size_t length, int files) {
        std::vector<RpmEntry> entries;
        for (int i = 0; i < files; ++i) entries.push_back({"/opt/" + std::to_string(i), 0100644, "", 0, 1, kGhost});
        return rpmOf(entries, [=](RpmHeader& h) { h.strings(kDirNames, {"/" + std::string(length, 'x') + "/"}), h.int32(kDirIndexes, std::vector<uint32_t>(size_t(files), 0)); });
    };
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a path that is too long", shared(100000, 2));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "too many files", shared(4000, 20000));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "too many scripts", rpmOf({}, [](RpmHeader& h) { h.strings(kTriggerScripts, std::vector<std::string>(2000, "x")); }));
}

// ------------------------------------------------------------------ kompou diff

/// The differences of two packages, or the codes of the errors with their files.
std::string diff(const std::string& a, const std::string& b) {
    PackageDiff r;
    Diagnostics d;
    if (diffPackages(a, b, r, d)) {
        CHECK((r.changes == 0) == (r.text == "no differences\n"));
        return r.text;
    }
    std::string codes;
    for (auto& i : d.items) codes += i.code + " " + i.where + ": " + i.message + "\n";
    return codes;
}

#define CHECK_DIFF(expected, ...)                                                                                              \
    do {                                                                                                                       \
        const std::string got = diff(__VA_ARGS__);                                                                             \
        ++g_checks;                                                                                                            \
        if (got != (expected)) {                                                                                               \
            ++g_failures;                                                                                                      \
            std::fprintf(stderr, "%s(%d): got\n%s", __FILE__, __LINE__, got.c_str());                                          \
        }                                                                                                                      \
    } while (0)

/// The crafted packages have the same name each time: this one keeps its bytes. Call it in a statement of its own: which argument of
/// a call is made first depends on the compiler.
std::string keep(const std::string& name, const std::string& package) { return write(name, readBytes(package)); }

void testDiff() {
    using namespace rpmtag;
    // Two releases of a product.
    auto p = productOf({{kFolder + "a.txt", "one"}, {kFolder + "gone", "x"}, {kFolder + "near", "a.txt", 'l'}, {"/etc/unit.conf", "c"}});
    p.deb.depends = {"libc6 (>= 2.34)", "zlib1g"};
    p.rpm.requires_ = {"glibc >= 2.34", "zlib"};
    p.description = "One line.\nAnother one.";
    p.postinstall = "#!/bin/sh\necho one\necho two\n";
    const auto deb = build(p, "deb"), rpm = build(p, "rpm");  // before productOf() writes other sources
    auto q = productOf({{kFolder + "a.txt", "two"}, {kFolder + "near", "/etc/unit.conf", 'l'}, {kFolder + "new", "long"}, {"/etc/unit.conf", "cc", 'f', 0600}});
    q.version = "1.1";
    q.epoch = 2;
    q.homepage = "https://example.com";
    q.deb.depends = {"zlib1g", "libc6 (>= 2.36)"};
    q.rpm.requires_ = {"zlib", "glibc >= 2.36"};
    q.description = "One line.\nThe other one.";
    q.postinstall = "#!/bin/sh\necho one\necho three\n";
    const std::string files = "files\n"
                              "  ~ /etc/unit.conf  mode 0644 -> 0600, size 1 byte -> 2 bytes\n"
                              "  ~ /opt/unit/a.txt  content\n"
                              "  - /opt/unit/gone  file 0644 root:root, 1 byte\n"
                              "  ~ /opt/unit/near  target a.txt -> /etc/unit.conf\n"
                              "  + /opt/unit/new  file 0644 root:root, 4 bytes\n";
    CHECK_DIFF("no differences\n", deb, deb);
    CHECK_DIFF("no differences\n", rpm, rpm);
    CHECK_DIFF("control\n"
               "  + Homepage: https://example.com\n"
               "  ~ Version: 1.0 -> 2:1.1\n"
               "  - Depends: libc6 (>= 2.34)\n"
               "  + Depends: libc6 (>= 2.36)\n"
               "control, Description\n"
               "  - Another one.\n"
               "  + The other one.\n"
               "script postinst\n"
               "  - echo two\n"
               "  + echo three\n" + files, deb, build(q, "deb"));
    CHECK_DIFF("header\n"
               "  + Epoch: 2\n"
               "  + URL: https://example.com\n"
               "  ~ Version: 1.0 -> 1.1\n"
               "  - Requires: glibc >= 2.34\n"
               "  + Requires: glibc >= 2.36\n"
               "header, Description\n"
               "  - Another one.\n"
               "  + The other one.\n"
               "script post\n"
               "  - echo two\n"
               "  + echo three\n" + files, rpm, build(q, "rpm"));

    // A .deb of another tool: the compression, the relations in one field over several lines, the files of the control archive.
    const std::string end(1024, '\0');
    auto crafted = [&](const std::string& name, const std::string& control, const std::string& more, const std::string& data) {
        return keep(name, debOf(gzipCompress(tarEntry("./control", '0', control) + more + end), gzipCompress(data + end)));
    };
    const std::string control = "Package: unit\nVersion: 1\nDepends: a, b (>= 1),\n c | d\n";
    const auto once = crafted("once.deb", control, "", tarEntry("./opt/a", '0', "a"));
    CHECK_DIFF("no differences\n", once, crafted("order.deb", "package: unit\nDepends: c | d,b  (>= 1), a\nVersion: 1\n", "", tarEntry("opt/a", '0', "a")));
    CHECK_DIFF("archive\n  ~ control.tar.gz -> control.tar.xz\n  ~ data.tar.gz -> data.tar.zst\n", once,
               debOf(xzOf(tarEntry("./control", '0', control) + end), zstdOf(tarEntry("./opt/a", '0', "a") + end), "control.tar.xz", "data.tar.zst"));
    CHECK_DIFF("control\n  + Pre-Depends: a\n  + a list of MD5 sums (md5sums)\n  + conffiles: /opt/a\n  + triggers: interest /opt\nscript config\n  + added, 3 bytes\n", once,
               crafted("more.deb", control + "Pre-Depends: a\n", tarEntry("./conffiles", '0', "/opt/a\n") + tarEntry("./triggers", '0', "# why\ninterest  /opt\n") + tarEntry("./md5sums", '0', "x") + tarEntry("./config", '0', "abc"),
                       tarEntry("./opt/a", '0', "a")));
    // Owners, kinds, a path that is there twice, and names that a terminal would act on.
    CHECK_DIFF("files\n  ~ /opt/a  mode 0644 -> 4755, owner root:root -> unit:staff\n", once, crafted("owner.deb", control, "", tarEntry("./opt/a", '0', "a", "0004755", "unit", "staff")));
    CHECK_DIFF("files\n  ~ /opt/a  file 0644 root:root, 1 byte -> link 0644 root:root -> b\n", once, crafted("link.deb", control, "", tarEntry("./opt/a", '2', "b")));
    CHECK_DIFF("files\n  ~ /opt/a  file 0644 root:root, 1 byte -> character device 0644 root:root\n", once, crafted("device.deb", control, "", tarEntry("./opt/a", '3')));
    CHECK_DIFF("files\n  ~ /opt/a  block device 0644 root:root -> pipe 0644 root:root\n", crafted("block.deb", control, "", tarEntry("./opt/a", '4')), crafted("pipe.deb", control, "", tarEntry("./opt/a", '6')));
    CHECK_DIFF("files\n  + /opt/a (number 2 with this path)  file 0644 root:root, 3 bytes\n", once, crafted("twice.deb", control, "", tarEntry("./opt/a", '0', "a") + tarEntry("opt/a", '0', "two")));
    CHECK_DIFF("files\n  + /opt/\\u001b[2J\\u000a  link 0644 root:root -> \\u0007\n", once, crafted("escape.deb", control, "", tarEntry("./opt/a", '0', "a") + tarEntry("./opt/\x1b[2J\n", '2', "\x07")));
    // Another name of a file: which one the archive has first says nothing.
    const auto copies = crafted("copies.deb", control, "", tarEntry("./opt/a", '0', "a") + tarEntry("./opt/b", '0', "a"));
    const auto hard = crafted("hard.deb", control, "", tarEntry("./opt/a", '0', "a") + tarEntry("./opt/b", '1', "./opt/a"));
    CHECK_DIFF("files\n  ~ /opt/b  another name of none -> /opt/a\n", copies, hard);
    CHECK_DIFF("no differences\n", hard, crafted("hard2.deb", control, "", tarEntry("./opt/b", '0', "a") + tarEntry("./opt/a", '1', "opt/b")));
    CHECK(diff(once, crafted("nothing.deb", control, "", tarEntry("./opt/b", '1', "./opt/a"))).find("a hard link to nothing: ./opt/b -> ./opt/a") != std::string::npos);

    // An .rpm of another tool. rpmbuild writes the version of the package into it several times.
    const std::string data = "data";
    const std::vector<RpmEntry> entries = {{"/etc/a.conf", 0100644, "a", 0, 1, kConfig}, {"/usr/bin/a", 0100755, "", 7, 2, 0, "root", "", data}, {"/usr/bin/b", 0100755, data, 7, 2}, {"/var/log/a", 0100644, "", 0, 1, kGhost}};
    auto header = [&](const std::string& version, const std::function<void(RpmHeader&)>& more = {}) {
        return [=](RpmHeader& h) {
            h.string(kVersion, version);
            relationsOf(h, kProvides, {{"Unit_Tool", kEqual, version + "-1"}, {"Unit_Tool(x86-64)", kEqual, version + "-1"}, {"config(Unit_Tool)", kEqual | kConfigRelation, version + "-1"}});
            relationsOf(h, kRequires, {{"/bin/sh", kInterpreter | kScriptPreIn << 1, ""}, {"lib", kEqual, "1-1"}});
            h.string(kPostIn, "echo post"), h.string(kPostInProg, "/bin/sh");
            if (more) more(h);
        };
    };
    const auto first = keep("first.rpm", rpmOf(entries, header("1")));
    CHECK_DIFF("header\n  ~ Version: 1 -> 2\n", first, keep("second.rpm", rpmOf(entries, header("2"))));
    CHECK_DIFF("header\n  + Provides: Unit_Tool = 0\n  - Provides: Unit_Tool = the version of the package\n  - Provides: Unit_Tool(x86-64) = the version of the package\n"
               "  - Provides: config(Unit_Tool) = the version of the package\n  - Requires(post): /bin/sh\n  + Requires(pre,post): /bin/sh\n  - Requires: lib = 1-1\n"
               "script post\n  ~ run by /bin/sh -> <lua>\n  - echo post\n  + print(1)\nscript trigger-1\n  + added, 1 byte, run by /bin/sh\n",
               first, rpmOf(entries, header("1", [&](RpmHeader& h) {
                   relationsOf(h, kProvides, {{"Unit_Tool", kEqual, "0"}});
                   relationsOf(h, kRequires, {{"/bin/sh", kInterpreter | kScriptPreIn | kScriptPreIn << 1, ""}});
                   h.string(kPostIn, "print(1)"), h.string(kPostInProg, "<lua>"), h.strings(kTriggerScripts, {"t"});
               })));
    auto changed = entries;
    changed[0].flags = kConfig | kNoReplace;
    changed[1] = {"/usr/bin/a", 0100755, data, 0, 1, 0, "root", "cap_net_raw=ep"};
    changed[2] = {"/usr/bin/b", 0100755, data};
    changed[3].flags = 0;
    CHECK_DIFF("files\n  ~ /etc/a.conf  flags config -> config noreplace\n  ~ /usr/bin/a  capabilities none -> cap_net_raw=ep\n  ~ /usr/bin/b  another name of /usr/bin/a -> none\n  ~ /var/log/a  flags ghost -> none\n",
               first, rpmOf(changed, header("1")));
    CHECK_DIFF("archive\n  ~ a package to install -> a source package\n", first, rpmOf(entries, header("1", [](RpmHeader& h) { h.remove(kSourceRpm); })));
    CHECK(diff(first, rpmOf({{"/opt/a", 0100644, "a"}}, [](RpmHeader& h) { h.strings(kBaseNames, {"b"}); })).find("its files are not those of its header: /opt/a") != std::string::npos);
    CHECK(diff(first, rpmOf({{"/opt/a", 0100644, "a"}, {"/opt/a", 0100644, "b"}})).find("there twice") != std::string::npos);

    // What starts a trigger and which script it runs, the flags and priorities of scripts, and requirements of a weaker kind.
    auto triggers = [&](uint32_t flag, std::vector<uint32_t> index, uint32_t options, uint32_t priority) {
        return rpmOf(entries, header("1", [=](RpmHeader& h) {
            h.strings(kTriggerScripts, {"one", "two"}), h.strings(kTriggerScriptProg, {"/bin/sh", "/bin/sh"}), h.int32(kTriggerIndex, index);
            relationsOf(h, kTriggers, {{"bash", flag, ""}, {"dash", 1u << 16, ""}});
            h.strings(kFileTriggerScripts, {"three"}), h.strings(kFileTriggerScriptProg, {"/bin/sh"}), h.int32(kFileTriggerIndex, {0}), h.int32(kFileTriggerPriorities, {priority});
            relationsOf(h, kFileTriggers, {{"/usr/lib", 1u << 16, ""}});
            h.int32(kPostInFlags, {options});
        }));
    };
    const auto trigger = keep("trigger.rpm", triggers(1u << 16, {0, 1}, 0, 1000000));
    CHECK_DIFF("no differences\n", trigger, triggers(1u << 16, {0, 1}, 0, 1000000));
    CHECK_DIFF("header\n  - trigger-1(in): bash\n  + trigger-1(un): bash\n", trigger, triggers(1u << 17, {0, 1}, 0, 1000000));
    CHECK_DIFF("header\n  - trigger-1(in): bash\n  + trigger-1(in): dash\n  + trigger-2(in): bash\n  - trigger-2(in): dash\n", trigger, triggers(1u << 16, {1, 0}, 0, 1000000));
    CHECK_DIFF("script filetrigger-1\n  ~ flags none -> priority 5\nscript post\n  ~ flags none -> expand, critical\n", trigger, triggers(1u << 16, {0, 1}, 5, 5));
    auto needs = [&](uint32_t flag) { return rpmOf(entries, header("1", [=](RpmHeader& h) { relationsOf(h, kRequires, {{"a", flag, ""}}); })); };
    const auto needed = keep("needed.rpm", needs(0));
    CHECK_DIFF("header\n  + Requires(meta): a\n  - Requires: a\n", needed, needs(1u << 29));
    CHECK_DIFF("header\n  + Requires(preuntrans): a\n  - Requires: a\n", needed, needs(1u << 20));
    // Devices of an .rpm, and an archive that shows another link than the header.
    const auto device = keep("device.rpm", rpmOf({{"/opt/a", 0020644}}));
    CHECK_DIFF("files\n  ~ /opt/a  character device 0644 root:root -> pipe 0644 root:root\n", device, rpmOf({{"/opt/a", 0010644}}));
    CHECK(diff(first, rpmOf({{"/opt/a", 0120777, "b"}}, [](RpmHeader& h) { h.strings(kFileLinkTos, {"c"}); })).find("its files are not those of its header: /opt/a") != std::string::npos);
    // Parts of a .deb that dpkg does not read.
    CHECK_DIFF("archive\n  + _gpgorigin\n", once, write("parts.deb", readBytes(once) + member("_gpgorigin", "abc")));

    // Files that cannot be read: each is named.
    const auto bad = write("bad.deb", "!<arch>\ndebian-binary   ");
    CHECK_DIFF("KOMPOU6020 " + bad + ": cannot read the package: it ends too early\nKOMPOU6020 " + bad + ": cannot read the package: it ends too early\n", bad, bad);
    // Many files in a small package.
    CHECK(diff(once, debOf(gzipCompress(tarEntry("./control", '0', control) + end), gzipCompress(tarOf([](TarWriter& w) {
        for (int i = 0; i < 1000001; ++i) w.directory("./" + std::to_string(i) + "/", 0755);
    })))).find("the package has too many files") != std::string::npos);
}

void testDamaged() {
    // Whatever is changed, the import ends with a definition or with an error of its own, and writes nothing outside. `kompou diff` ends
    // with differences, none or an error.
    std::mt19937 random(20261228);
    auto damage = [&](std::string s, size_t from) {
        const int changes = 1 + int(random() % 4);
        for (int i = 0; i < changes && s.size() > from; ++i) {
            const size_t at = from + random() % (s.size() - from);
            switch (random() % 4) {
            case 0: s[at] = char(random()); break;
            case 1: s[at] = '\xFF'; break;
            case 2: s.replace(at, std::min<size_t>(4, s.size() - at), std::string(std::min<size_t>(4, s.size() - at), random() % 2 ? '\0' : '\xFF')); break;
            default: s.resize(random() % 8 ? s.size() : at); break;
            }
        }
        return s;
    };
    auto p = productOf({{kFolder + "a.txt", "a"}, {kFolder + "near", "a.txt", 'l'}, {"/etc/unit.conf", "c"}});
    p.postinstall = "#!/bin/sh\nexit 0\n";
    p.description = "More\n\nabout it";
    const auto deb = readBytes(build(p, "deb")), rpm = readBytes(build(p, "rpm"));
    const auto control = debControlTar(p, kTime);
    std::string data;
    const auto debFile = readDeb(write("whole.deb", deb));
    readDebData(file("whole.deb"), debFile, [](auto&) {}, [](auto, auto) {}, [] {}, [&](const char* b, size_t n) { data.append(b, n); });
    auto parsed = readRpm(write("whole.rpm", rpm));
    RpmHeader none;
    none.int32(1000, {1});
    const auto start = parsed.lead + none.paddedBytes(kSignatureRegion);
    const auto kept = std::distance(fs::directory_iterator(g_work), {});
    size_t refused = 0, read = 0, notCompared = 0, compared = 0;
    auto check = [&](const std::string& name, const std::string& bytes) {
        std::error_code ec;
        const auto r = import(write(name, bytes), "damaged");
        ++(r.ok ? read : refused);
        // With warnings, it is read as a package of another tool.
        CHECK(r.ok ? r.codes.find("KOMPOU800") == std::string::npos : r.codes == "KOMPOU8001 " || r.codes == "KOMPOU8004 " || r.codes == "KOMPOU8005 ");
        fs::remove_all(g_work / "damaged", ec);
        const auto text = diff(file(name == "damaged.deb" ? "whole.deb" : "whole.rpm"), file(name));
        ++(startsWith(text, "KOMPOU6020 ") ? notCompared : compared);
    };
    for (int i = 0; i < 700; ++i) {
        check("damaged.deb", damage(deb, 0));
        check("damaged.deb", readBytes(debOf(gzipCompress(damage(control, 0)), gzipCompress(data))));
        check("damaged.deb", readBytes(debOf(gzipCompress(control), gzipCompress(damage(data, 0)))));
        check("damaged.deb", readBytes(debOf(damage(xzOf(control), 6), zstdOf(data))));
        check("damaged.deb", readBytes(debOf(gzipCompress(control), damage(i % 2 ? xzOf(data) : zstdOf(data), 6))));
        check("damaged.rpm", damage(rpm, 0));
        check("damaged.rpm", start + damage(parsed.header, 0) + rpm.substr(size_t(parsed.payload)));
    }
    std::printf("damaged packages: %zu refused, %zu read; %zu not compared, %zu compared\n", refused, read, notCompared, compared);
    CHECK(refused > 1000 && notCompared > 1000 && compared > 100 && std::distance(fs::directory_iterator(g_work), {}) <= kept + 3);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2 && !(argc == 3 && argv[2] == std::string("--other-tools"))) return 2;
    g_work = fs::u8path(argv[1]);
    std::error_code ec;
    if (argc == 3) {
        fs::create_directories(g_work);
        write("other.deb", readBytes(otherDeb()));
        write("other.rpm", readBytes(otherRpm()));
        return 0;
    }
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);
    const std::pair<const char*, void (*)()> tests[] = {
        {"tar", testTar}, {"header", testHeader}, {"compression", testCompression}, {"import", testImport}, {"other tools", testOtherTools}, {"a .deb of another tool", testOtherDeb}, {"an .rpm of another tool", testOtherRpm}, {"diff", testDiff}, {"damaged packages", testDamaged}};
    for (auto& [name, run] : tests) {
        const int before = g_failures;
        try {
            run();
        } catch (const std::exception& e) {
            ++g_failures;
            std::fprintf(stderr, "%s: %s\n", name, e.what());
        }
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    if (!g_failures) fs::remove_all(g_work, ec);
    return g_failures ? 1 : 0;
}
