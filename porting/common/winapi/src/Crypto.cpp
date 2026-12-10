// Win32 compatibility layer: BCryptHash (SHA-1 only, for UUID v5) and BCryptGenRandom (for UUID v4); core/Uuid.cpp.
// MsiGetFileHashW (MD5, for the MsiFileHash table; msi/Lower.cpp): both backends need it, and libmsi has none.
//
// SHA-1 follows FIPS 180-4 and MD5 RFC 1321 (no external dependency). The porting tests check them
// against the test vectors of FIPS and RFC 1321; the root's unit test checks UUID v5 against RFC 9562.
#include "Internal.h"

#include <bcrypt.h>
#include <msi.h>

#include <algorithm>
#include <array>
#include <cstring>

#include <cerrno>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <sys/random.h>
#endif

namespace {

class Sha1 {
public:
    void update(const uint8_t* p, size_t n) {
        total_ += n;
        while (n > 0) {
            size_t take = std::min(n, size_t(64) - used_);
            std::memcpy(block_.data() + used_, p, take);
            used_ += take;
            p += take;
            n -= take;
            if (used_ == 64) {
                compress(block_.data());
                used_ = 0;
            }
        }
    }

    std::array<uint8_t, 20> finish() {
        uint64_t bits = total_ * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (used_ != 56) update(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (56 - 8 * i));
        update(len, 8);
        std::array<uint8_t, 20> out{};
        for (int i = 0; i < 5; ++i)
            for (int j = 0; j < 4; ++j) out[size_t(i * 4 + j)] = uint8_t(h_[i] >> (24 - 8 * j));
        return out;
    }

private:
    uint32_t h_[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::array<uint8_t, 64> block_{};
    size_t used_ = 0;
    uint64_t total_ = 0;

    static uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

    void compress(const uint8_t* b) {
        uint32_t w[80];
        for (int t = 0; t < 16; ++t)
            w[t] = uint32_t(b[4 * t]) << 24 | uint32_t(b[4 * t + 1]) << 16 | uint32_t(b[4 * t + 2]) << 8 | b[4 * t + 3];
        for (int t = 16; t < 80; ++t) w[t] = rotl(w[t - 3] ^ w[t - 8] ^ w[t - 14] ^ w[t - 16], 1);
        uint32_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3], e = h_[4];
        for (int t = 0; t < 80; ++t) {
            uint32_t f, k;
            if (t < 20) {
                f = (bb & c) | (~bb & d);
                k = 0x5A827999;
            } else if (t < 40) {
                f = bb ^ c ^ d;
                k = 0x6ED9EBA1;
            } else if (t < 60) {
                f = (bb & c) | (bb & d) | (c & d);
                k = 0x8F1BBCDC;
            } else {
                f = bb ^ c ^ d;
                k = 0xCA62C1D6;
            }
            uint32_t temp = rotl(a, 5) + f + e + k + w[t];
            e = d;
            d = c;
            c = rotl(bb, 30);
            bb = a;
            a = temp;
        }
        h_[0] += a;
        h_[1] += bb;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
    }
};

class Md5 {
public:
    void update(const uint8_t* p, size_t n) {
        total_ += n;
        while (n > 0) {
            size_t take = std::min(n, size_t(64) - used_);
            std::memcpy(block_.data() + used_, p, take);
            used_ += take;
            p += take;
            n -= take;
            if (used_ == 64) {
                compress(block_.data());
                used_ = 0;
            }
        }
    }

    std::array<uint8_t, 16> finish() {
        uint64_t bits = total_ * 8;
        uint8_t pad = 0x80;
        update(&pad, 1);
        uint8_t zero = 0;
        while (used_ != 56) update(&zero, 1);
        uint8_t len[8];
        for (int i = 0; i < 8; ++i) len[i] = uint8_t(bits >> (8 * i));  // little-endian, unlike SHA-1
        update(len, 8);
        std::array<uint8_t, 16> out{};
        for (int i = 0; i < 4; ++i)
            for (int j = 0; j < 4; ++j) out[size_t(i * 4 + j)] = uint8_t(h_[i] >> (8 * j));
        return out;
    }

private:
    uint32_t h_[4] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476};
    std::array<uint8_t, 64> block_{};
    size_t used_ = 0;
    uint64_t total_ = 0;

    static uint32_t rotl(uint32_t x, int n) { return (x << n) | (x >> (32 - n)); }

    void compress(const uint8_t* b) {
        // RFC 1321 3.4: the shift amounts and T[i] = floor(2^32 * abs(sin(i + 1))).
        static const int s[64] = {7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22,
                                  5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20, 5, 9,  14, 20,
                                  4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23,
                                  6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21};
        static const uint32_t t[64] = {
            0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
            0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
            0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
            0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
            0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
            0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
            0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
            0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
        uint32_t m[16];
        for (int i = 0; i < 16; ++i)
            m[i] = uint32_t(b[4 * i]) | uint32_t(b[4 * i + 1]) << 8 | uint32_t(b[4 * i + 2]) << 16 |
                   uint32_t(b[4 * i + 3]) << 24;
        uint32_t a = h_[0], bb = h_[1], c = h_[2], d = h_[3];
        for (int i = 0; i < 64; ++i) {
            uint32_t f;
            int g;
            if (i < 16) {
                f = (bb & c) | (~bb & d);
                g = i;
            } else if (i < 32) {
                f = (d & bb) | (~d & c);
                g = (5 * i + 1) % 16;
            } else if (i < 48) {
                f = bb ^ c ^ d;
                g = (3 * i + 5) % 16;
            } else {
                f = c ^ (bb | ~d);
                g = (7 * i) % 16;
            }
            uint32_t next = bb + rotl(a + f + t[i] + m[g], s[i]);
            a = d;
            d = c;
            c = bb;
            bb = next;
        }
        h_[0] += a;
        h_[1] += bb;
        h_[2] += c;
        h_[3] += d;
    }
};

} // namespace

extern "C" {

// As msi.dll (Wine's dlls/msi/tests/msi.c, test_MsiGetFileHash, records it against Windows): the 16 bytes of the MD5
// as four little-endian DWORDs, all zeros for an empty file, ERROR_FILE_NOT_FOUND for a file that cannot be opened,
// ERROR_PATH_NOT_FOUND for an empty path, ERROR_INVALID_PARAMETER for a null path or hash, options other than 0 and a
// dwFileHashInfoSize smaller than the structure.
UINT WINAPI MsiGetFileHashW(LPCWSTR filePath, DWORD options, PMSIFILEHASHINFO hash) {
    if (!filePath) return ERROR_INVALID_PARAMETER;
    if (!*filePath) return ERROR_PATH_NOT_FOUND;
    if (options != 0 || !hash || hash->dwFileHashInfoSize < sizeof(MSIFILEHASHINFO)) return ERROR_INVALID_PARAMETER;
    int fd = open(winapi::pathToUtf8(filePath).c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return ERROR_FILE_NOT_FOUND;
    struct stat st {};
    if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {  // CreateFileW does not open a folder either
        close(fd);
        return ERROR_FILE_NOT_FOUND;
    }
    Md5 md5;
    uint8_t buf[65536];
    uint64_t total = 0;
    for (;;) {
        ssize_t n = read(fd, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            close(fd);
            return ERROR_FUNCTION_FAILED;
        }
        if (n == 0) break;
        md5.update(buf, size_t(n));
        total += uint64_t(n);
    }
    close(fd);
    if (total == 0) {
        std::memset(hash->dwData, 0, sizeof hash->dwData);
        return ERROR_SUCCESS;
    }
    auto digest = md5.finish();
    for (int i = 0; i < 4; ++i)
        hash->dwData[i] = ULONG(digest[size_t(4 * i)]) | ULONG(digest[size_t(4 * i + 1)]) << 8 |
                          ULONG(digest[size_t(4 * i + 2)]) << 16 | ULONG(digest[size_t(4 * i + 3)]) << 24;
    return ERROR_SUCCESS;
}

NTSTATUS WINAPI BCryptHash(BCRYPT_ALG_HANDLE algorithm, PUCHAR secret, ULONG secretLength, PUCHAR input,
                           ULONG inputLength, PUCHAR output, ULONG outputLength) {
    if (algorithm != BCRYPT_SHA1_ALG_HANDLE) return STATUS_NOT_SUPPORTED;
    if (secret || secretLength || (inputLength && !input) || !output || outputLength != 20) return STATUS_INVALID_PARAMETER;
    Sha1 h;
    h.update(input, inputLength);
    auto digest = h.finish();
    std::memcpy(output, digest.data(), digest.size());
    return STATUS_SUCCESS;
}

NTSTATUS WINAPI BCryptGenRandom(BCRYPT_ALG_HANDLE algorithm, PUCHAR buffer, ULONG length, ULONG flags) {
    if (algorithm || flags != BCRYPT_USE_SYSTEM_PREFERRED_RNG || (length && !buffer)) return STATUS_INVALID_PARAMETER;
    while (length > 0) {  // getentropy() gives at most 256 bytes per call
        size_t n = length < 256 ? length : 256;
        if (getentropy(buffer, n) != 0) return STATUS_UNSUCCESSFUL;
        buffer += n;
        length -= ULONG(n);
    }
    return STATUS_SUCCESS;
}

} // extern "C"
