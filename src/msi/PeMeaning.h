// What a PE image in a stream (the CA host in the Binary table, an icon's DLL, ...) means, apart from how its
// resource section is laid out, for the JSON of `kompou dump` and `kompou build --dump-tables`.
//
// Resource writers lay the same resources out differently: Windows' UpdateResourceW and the Win32 compatibility
// layer of porting/ (porting/common/winapi/src/Pe.cpp) align the data differently, fill the gaps differently and
// write other values in fields the loader does not use (directory MajorVersion, entry CodePage), and the headers
// that follow from the section's size (SizeOfInitializedData, SizeOfImage, CheckSum) differ with them. The meaning is
// what the loader uses:
//
//   machine      the COFF Machine
//   entry        AddressOfEntryPoint, as a section and an offset in it (null when 0)
//   directories  the data directories other than the resources and the certificates (which is a file offset), each
//                as a section and an offset in it, and its size
//   sections     every section but the one with the resources, in file order: name, Characteristics, and the
//                SHA-1 of its data (VirtualSize bytes, at most SizeOfRawData; the rest is padding)
//   resources    every resource in the order of the tree (the loader's): type, name (a number, or the string), language,
//                size, SHA-1 of the data
//
// The formats are those of the PE/COFF specification ("PE Format", learn.microsoft.com: the optional header, the
// section table, ".rsrc Section").
#pragma once

#include <string>
#include <string_view>

namespace kompou::msi {

/// The meaning of `data` as a JSON object (one line), or "" when it is not a well-formed PE image.
std::string peMeaningJson(std::string_view data);

} // namespace kompou::msi
