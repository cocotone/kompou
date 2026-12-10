// Win32 compatibility layer: the resources of PE files.
// Reads the resource tree of a PE image, writes a new one in its place, and walks a
// VS_VERSIONINFO block.
//
// Standard C++ only (no windows.h), so that the Windows job can build the same file with MSVC and compare it with
// LoadLibraryExW + FindResourceW, UpdateResourceW and GetFileVersionInfoW (porting/common/tests/windows/). The Win32
// functions on top of it are in Resources.cpp.
//
// Within what kompou uses: PE32 and PE32+ images whose resource directory starts its section. Writing also needs the
// sections after the resource section to be only .reloc (as MSVC links a DLL), no certificate table (kompou embeds
// into unsigned copies of the CA host and signs afterwards) and no data after the last section; anything else fails.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace winapi::pe {

/// A resource type or name: an integer ID, or a string (UTF-16, as stored in the image).
struct ResourceId {
    bool isId = true;
    uint16_t id = 0;
    std::u16string name;

    static ResourceId fromId(uint16_t v) { return ResourceId{true, v, {}}; }
    static ResourceId fromName(std::u16string v) { return ResourceId{false, 0, std::move(v)}; }
    /// As the loader compares them: IDs by value, names without regard to ASCII case.
    bool matches(const ResourceId& other) const;
};

struct Resource {
    ResourceId type;
    ResourceId name;
    uint16_t language = 0;
    uint32_t codePage = 0;  // IMAGE_RESOURCE_DATA_ENTRY.CodePage
    std::string data;
};

/// The resources of a PE image (the whole file in memory), in the order of the tree. False with `error` when the
/// image is not a PE or the tree is malformed; an image without a resource directory has none (true, empty).
bool readResources(std::string_view image, std::vector<Resource>& out, std::string& error);

/// Whether `image` is a PE image (the DOS and PE signatures and a known optional header).
bool isPe(std::string_view image);

/// Replaces the resource tree of `image` with `resources` (any order; the tree is sorted as the loader searches it,
/// and names are written in upper case, as UpdateResourceW writes them):
/// rewrites the resource section, moves a following .reloc section, and updates the headers (data directory, section
/// table, SizeOfImage, SizeOfInitializedData, CheckSum when it was set). False with `error`, leaving `image` as it
/// was, outside the range in Pe.h's comment.
bool writeResources(std::string& image, const std::vector<Resource>& resources, std::string& error);

/// The PE checksum of `image` (as MapFileAndCheckSum computes it; the CheckSum field counts as zero).
uint32_t checksum(std::string_view image);

/// VerQueryValue on a VS_VERSIONINFO block: the value at `path` ("\" for the root's VS_FIXEDFILEINFO, or
/// "\VarFileInfo\Translation"; components separated by '\', matched without regard to ASCII case). `offset` and
/// `length` (in bytes) locate the value in `block`; `text` tells whether it is a string (wType 1). False when the
/// path does not exist or the block is malformed.
bool versionValue(std::string_view block, std::u16string_view path, size_t& offset, size_t& length, bool& text);

} // namespace winapi::pe
