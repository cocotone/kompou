#include "core/Uuid.h"

#include <windows.h>
#include <bcrypt.h>

#include <algorithm>
#include <stdexcept>

#pragma comment(lib, "bcrypt.lib")

namespace kompou {

std::array<uint8_t, 20> sha1(std::string_view data) {
    std::array<uint8_t, 20> out{};
    NTSTATUS st = BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), ULONG(data.size()), out.data(),
                             ULONG(out.size()));
    if (st != 0) throw std::runtime_error("BCryptHash(SHA1) failed");
    return out;
}

Uuid uuidV5(const Uuid& ns, std::string_view name) {
    std::string buf(reinterpret_cast<const char*>(ns.data()), ns.size());
    buf.append(name);
    auto h = sha1(buf);
    Uuid u{};
    std::copy_n(h.begin(), 16, u.begin());
    u[6] = uint8_t((u[6] & 0x0F) | 0x50); // version 5
    u[8] = uint8_t((u[8] & 0x3F) | 0x80); // RFC variant
    return u;
}

Uuid uuidV4() {
    Uuid u{};
    if (BCryptGenRandom(nullptr, u.data(), ULONG(u.size()), BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0)
        throw std::runtime_error("BCryptGenRandom failed");
    u[6] = uint8_t((u[6] & 0x0F) | 0x40);
    u[8] = uint8_t((u[8] & 0x3F) | 0x80);
    return u;
}

std::string formatGuid(const Uuid& u) {
    static const char* hex = "0123456789ABCDEF";
    std::string s = "{";
    for (size_t i = 0; i < 16; ++i) {
        if (i == 4 || i == 6 || i == 8 || i == 10) s += '-';
        s += hex[u[i] >> 4];
        s += hex[u[i] & 15];
    }
    s += '}';
    return s;
}

std::optional<Uuid> parseGuid(std::string_view s) {
    if (s.size() == 38 && s.front() == '{' && s.back() == '}') s = s.substr(1, 36);
    if (s.size() != 36) return std::nullopt;
    Uuid u{};
    size_t bi = 0;
    for (size_t i = 0; i < 36;) {
        if (i == 8 || i == 13 || i == 18 || i == 23) {
            if (s[i] != '-') return std::nullopt;
            ++i;
            continue;
        }
        auto nib = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            return -1;
        };
        int a = nib(s[i]), b = nib(s[i + 1]);
        if (a < 0 || b < 0) return std::nullopt;
        u[bi++] = uint8_t(a * 16 + b);
        i += 2;
    }
    return u;
}

std::optional<std::string> normalizeGuid(std::string_view s) {
    auto u = parseGuid(s);
    if (!u) return std::nullopt;
    return formatGuid(*u);
}

} // namespace kompou
