// What the two comparisons of `kompou diff` that read packages of anyone share: macOS packages (pkg/Compare.h) and Linux packages
// (linuxpkg/Compare.h). How the differences are written, and the limits of what is read.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace kompou {

struct PackageDiff {
    std::string text;    // what differs, in sections; "no differences\n" when nothing does
    size_t changes = 0;  // the lines, paths and files that differ
};

constexpr size_t kMaxDiffText = 1u << 20;  // a longer text is compared as bytes

/// What reading a package may still take.
struct DiffBudget {
    static constexpr uint64_t kItemCost = 1024;        // what an item counts at least, for `data`
    static constexpr uint64_t kMaxTexts = 64u << 20;   // the scripts of a package that are kept as text

    /// 1 GB of data, and 200 times the size of the file `package`.
    explicit DiffBudget(const std::string& package);
    /// Both throw std::runtime_error when nothing is left.
    void takeData(uint64_t n);
    void takeItem(uint64_t pathBytes);

    uint64_t data = 0;
    uint64_t paths = 256u << 20;  // of the paths and the targets of the links, together
    uint64_t texts = kMaxTexts;
    size_t items = 1000000;
};

/// Whether the lines of `s` can be shown: it is UTF-8, without zeros, and not too long.
bool isDiffText(const std::string& s);
/// "1 item", "2 items".
std::string counted(uint64_t n, const std::string& what);
std::string byteCount(uint64_t n);

/// Calls f(key, old, new) for the keys of both maps in their order, with null for a value that one does not have.
template <class Map, class F>
void forBoth(const Map& a, const Map& b, F f) {
    const typename Map::mapped_type* none = nullptr;
    auto i = a.begin(), j = b.begin();
    while (i != a.end() || j != b.end()) {
        if (j == b.end() || (i != a.end() && i->first < j->first)) {
            f(i->first, &i->second, none);
            ++i;
        } else if (i == a.end() || j->first < i->first) {
            f(j->first, none, &j->second);
            ++j;
        } else {
            f(i->first, &i->second, &j->second);
            ++i;
            ++j;
        }
    }
}

/// Writes the differences in sections. What comes from a package goes through printable().
class DiffWriter {
public:
    explicit DiffWriter(PackageDiff& diff) : out_(diff) {}

    /// The heading of the lines that follow, printed with the first one.
    void section(std::string title);
    /// `sign`: '+' added, '-' removed, '~' changed.
    void line(char sign, const std::string& s);
    void changed(const std::string& s) { line('~', s); }
    /// The differences of two texts, or that they differ when one is no text.
    void texts(const std::string& a, const std::string& b);
    /// The lines of `a` that are not in `b`, and those of `b` that are not in `a`, in their order.
    void lines(const std::string& a, const std::string& b);
    /// Says so when nothing differs.
    void finish();

private:
    PackageDiff& out_;
    std::string title_;
    uint64_t pairs_ = 200000000;  // pairs of lines that may still be matched, of all texts
};

} // namespace kompou
