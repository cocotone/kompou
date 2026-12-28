// Unit tests of `kompou import` of .deb and .rpm files (linuxpkg/Import) and its readers (linuxpkg/TarReader, DebReader, RpmReader,
// RpmHeader, Unpack): what the writers make is read back, and packages that are damaged, made to do harm or built by another tool are
// refused before anything is written. The crafted packages come from the writers of Kompou, which write any path they are given;
// damaged ones come from a fixed sequence of random numbers, so every run tests the same.
//
//   kompou_linux_reader_tests <work dir>
#include "core/Compress.h"
#include "core/Diagnostics.h"
#include "core/Text.h"
#include "linuxpkg/Deb.h"
#include "linuxpkg/DebReader.h"
#include "linuxpkg/Import.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/RpmHeader.h"
#include "linuxpkg/RpmReader.h"
#include "linuxpkg/Tar.h"
#include "linuxpkg/TarReader.h"
#include "linuxpkg/Unpack.h"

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
        if (kWindows && i.code == "KOMPOU8009") continue;  // only some users of Windows can make links
        r.codes += i.code + " ";
        r.message += i.message + "\n";
    }
    r.text = readBytes(opt.outPath);
    return r;
}

/// The package is refused with this code before anything is written.
#define CHECK_IMPORT_REFUSED(code, part, ...)                                                                                  \
    do {                                                                                                                       \
        auto r = import(__VA_ARGS__, "refused");                                                                               \
        ++g_checks;                                                                                                            \
        if (r.ok || r.codes != std::string(code) + " " || r.message.find(part) == std::string::npos || fs::exists(g_work / "refused")) { \
            ++g_failures;                                                                                                      \
            std::fprintf(stderr, "%s(%d): expected %s \"%s\", got %s\"%s\"\n", __FILE__, __LINE__, code, part, r.codes.c_str(), r.message.c_str()); \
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
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the permissions of /opt/unit/a", with({{kFolder + "a", "a", 'f', 04755}}));
        auto turned = productOf({{kFolder + "a", "a"}, {kFolder + "b", "b"}});
        std::swap(turned.items[turned.items.size() - 1], turned.items[turned.items.size() - 2]);
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the order of the files", build(turned, kind));
        turned = productOf({{kFolder + "a", "a"}});
        turned.items.erase(turned.items.end() - 2);
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the folders", build(turned, kind));
        CHECK_IMPORT_REFUSED("KOMPOU8001", "below no folder", with({{"/srv/a", "a"}}));
        auto named = productOf({{kFolder + "a", "a"}});
        named.name = "Unit";
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the name, version or maintainer", build(named, kind));

        // Names that Windows takes as paths or devices are ordinary ones elsewhere.
        for (auto* name : {"..\\..\\evil", "C:evil", "NUL", "con.txt"}) {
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
    CHECK(import(debOf(gzipCompress(control), gzipCompress(data())), "crafted").ok);
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the permissions of /opt/unit/a", debOf(gzipCompress(control), gzipCompress(data(0600))));
    auto controlOf = [&](const std::string& text) { return gzipCompress(tarOf([&](TarWriter& w) { w.directory("./", 0755); w.file("./control", 0644, text); })); };
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the control file", debOf(controlOf(debControl(p) + "Multi-Arch: same\n"), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the processor all", debOf(controlOf(replaceAll(debControl(p), "amd64", "all")), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the scripts",
                         debOf(gzipCompress(tarOf([&](TarWriter& w) { w.directory("./", 0755); w.file("./control", 0644, debControl(p)); w.file("./postinst", 0755, "#!/bin/sh\n"); })),
                               gzipCompress(data())));
    // Owners and times that Kompou does not write.
    auto owned = data();
    owned.replace(3 * 512, 512, block({{0, "./opt/unit/a"}, {108, "0000764"}, {116, "0000764"}, {124, "00000000001"}, {136, "14524770400"}, {156, "0"}, {257, "ustar  "}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the owners, times or order", debOf(gzipCompress(control), gzipCompress(owned)));
    owned.replace(3 * 512, 1024, block({{0, "./opt/unit/a"}, {156, "1"}, {157, "./opt/b"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the kind of ./opt/unit/a", debOf(gzipCompress(control), gzipCompress(owned)));
    // Other compressions are read, but they are not what Kompou builds; and what is no .deb.
    const char *const xz = "(compressed with xz)", *const zstd = "(compressed with zstd)";
    CHECK_IMPORT_REFUSED("KOMPOU8001", xz, debOf(xzOf(control), xzOf(data()), "control.tar.xz", "data.tar.xz"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", xz, debOf(gzipCompress(control), xzOf(data()), "control.tar.gz", "data.tar.xz"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", zstd, debOf(zstdOf(control), zstdOf(data()), "control.tar.zst", "data.tar.zst"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", zstd, debOf(zstdOf(control), gzipCompress(data()), "control.tar.zst"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "data.tar.xz: the compressed data ends early", debOf(gzipCompress(control), xzOf(data()).substr(0, 3000), "control.tar.gz", "data.tar.xz"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "data.tar.bz2 is compressed with bzip2, which Kompou does not read", debOf(gzipCompress(control), "BZh9", "control.tar.gz", "data.tar.bz2"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not compressed with gzip, xz or zstd", debOf(control, gzipCompress(data()), "control.tar"));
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
    auto r = import(write("signed.rpm", rpm.lead + rpm.signature.paddedBytes(kSignatureRegion) + rpm.header + bytes.substr(size_t(rpm.payload))), "signed");
    CHECK(r.ok && r.text.find("the package was signed") != std::string::npos);
    // One with another header: its release, its compression, a description of the build.
    std::string payload = bytes.substr(size_t(rpm.payload));
    auto changed = [&](const std::function<void(RpmHeader&)>& change) {
        auto h = *RpmHeader::parse(rpm.header, kHeaderRegion);
        change(h);
        RpmHeader none;
        none.int32(1000, {1});
        return write("changed.rpm", rpm.lead + none.paddedBytes(kSignatureRegion) + h.bytes(kHeaderRegion) + payload);
    };
    CHECK(import(changed([](RpmHeader&) {}), "unchanged").ok);
    CHECK_IMPORT_REFUSED("KOMPOU8001", "(the header)", changed([](RpmHeader& h) { h.string(1002, "2.fc45"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "(the header)", changed([](RpmHeader& h) { h.string(1007, "builder.example.com"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "compressed with gzip, and not as the header says", changed([](RpmHeader& h) { h.string(1125, "zstd"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the processor noarch", changed([](RpmHeader& h) { h.string(1022, "noarch"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "(the time)", changed([](RpmHeader& h) { h.remove(1006); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a damaged list", changed([](RpmHeader& h) { h.remove(1048); }));
    std::string cpio;
    unpack(package, rpm.payload, payload.size(), "it", nullptr, [&](const char* b, size_t n) { cpio.append(b, n); });
    payload = xzOf(cpio);
    CHECK_IMPORT_REFUSED("KOMPOU8001", xz, changed([](RpmHeader& h) { h.string(1125, "xz"); }));
    payload = zstdOf(cpio);
    CHECK_IMPORT_REFUSED("KOMPOU8001", zstd, changed([](RpmHeader& h) { h.string(1125, "zstd"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "does not match its SHA-256", write("digest.rpm", replaceAll(bytes, "A unit test", "A unit Test")));
}

void testDamaged() {
    // Whatever is changed, the import ends with a definition or with an error of its own, and writes nothing outside.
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
    size_t refused = 0, read = 0;
    auto check = [&](const std::string& name, const std::string& bytes) {
        std::error_code ec;
        const auto r = import(write(name, bytes), "damaged");
        ++(r.ok ? read : refused);
        CHECK(r.ok ? r.codes.empty() : r.codes == "KOMPOU8001 " || r.codes == "KOMPOU8004 ");
        fs::remove_all(g_work / "damaged", ec);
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
    std::printf("damaged packages: %zu refused, %zu read\n", refused, read);
    CHECK(refused > 1000 && std::distance(fs::directory_iterator(g_work), {}) <= kept + 3);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    g_work = fs::u8path(argv[1]);
    std::error_code ec;
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);
    const std::pair<const char*, void (*)()> tests[] = {
        {"tar", testTar}, {"header", testHeader}, {"compression", testCompression}, {"import", testImport}, {"other tools", testOtherTools}, {"damaged packages", testDamaged}};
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
