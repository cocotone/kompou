// GUID helpers. Windows Installer stores GUIDs as uppercase registry-format
// strings with braces, e.g. {12345678-1234-1234-1234-123456789ABC}
// (see the "GUID" column data type in the Windows Installer reference).
#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kompou {

using Uuid = std::array<uint8_t, 16>;

/// Namespace for all Kompou name-based (v5) GUIDs. Never change this value:
/// doing so would change every generated component GUID and break upgrades.
inline constexpr Uuid kKompouNamespace = {0x6b, 0x3e, 0x5f, 0x0e, 0x8c, 0x2a, 0x4d, 0x71,
                                         0x9a, 0x43, 0x1f, 0x7b, 0x52, 0x60, 0xd8, 0x19};

/// RFC 9562 UUID version 5 (SHA-1, name-based).
Uuid uuidV5(const Uuid& ns, std::string_view name);
/// RFC 9562 UUID version 4 (random).
Uuid uuidV4();

/// Formats as {XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX} (uppercase), the form MSI expects.
std::string formatGuid(const Uuid& u);

/// Parses "{...}" or bare "xxxxxxxx-xxxx-..." (any case). Returns nullopt if malformed.
std::optional<Uuid> parseGuid(std::string_view s);

/// Normalises a GUID string to the MSI form, or returns nullopt if malformed.
std::optional<std::string> normalizeGuid(std::string_view s);

/// SHA-1 digest via Windows CNG.
std::array<uint8_t, 20> sha1(std::string_view data);

} // namespace kompou
