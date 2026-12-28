#include "core/PackageDiff.h"

#include "core/Text.h"

#include <algorithm>
#include <filesystem>
#include <stdexcept>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kompou {

namespace {

constexpr uint64_t kMinData = uint64_t(1) << 30;  // the data of a package: this, and kMaxGrowth times its size
constexpr uint64_t kMaxGrowth = 200;
constexpr uint64_t kMaxPairs = 4000000;           // pairs of lines to match, of one text

} // namespace

DiffBudget::DiffBudget(const std::string& package) {
    const uint64_t size = std::filesystem::file_size(std::filesystem::u8path(package));
    data = size > (UINT64_MAX - kMinData) / kMaxGrowth ? UINT64_MAX : kMinData + size * kMaxGrowth;
}

void DiffBudget::takeData(uint64_t n) {
    if (n > data) throw std::runtime_error("its files take more than 1 GB and more than 200 times the size of the package");
    data -= n;
}

void DiffBudget::takeItem(uint64_t pathBytes) {
    if (!items || pathBytes > paths) throw std::runtime_error("the package has too many files");
    --items;
    paths -= pathBytes;
}

bool isDiffText(const std::string& s) { return s.size() <= kMaxDiffText && s.find('\0') == std::string::npos && narrow(widen(s)) == s; }

std::string counted(uint64_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }

std::string byteCount(uint64_t n) { return counted(n, "byte"); }

void DiffWriter::section(std::string title) { title_ = std::move(title); }

void DiffWriter::line(char sign, const std::string& s) {
    if (!title_.empty()) out_.text += printable(title_) + "\n";
    title_.clear();
    out_.text += std::string("  ") + sign + " " + printable(s) + "\n";
    ++out_.changes;
}

void DiffWriter::texts(const std::string& a, const std::string& b) {
    if (a == b) return;
    if (isDiffText(a) && isDiffText(b)) lines(a, b);
    else changed(a.size() == b.size() ? "content" : "size " + byteCount(a.size()) + " -> " + byteCount(b.size()));
}

void DiffWriter::lines(const std::string& a, const std::string& b) {
    if (a == b) return;
    const auto la = a.empty() ? std::vector<std::string>() : split(a, '\n'), lb = b.empty() ? std::vector<std::string>() : split(b, '\n');
    // The common lines at both ends first, so that the table below has only what changed.
    size_t head = 0, tail = 0;
    while (head < la.size() && head < lb.size() && la[head] == lb[head]) ++head;
    while (tail < la.size() - head && tail < lb.size() - head && la[la.size() - 1 - tail] == lb[lb.size() - 1 - tail]) ++tail;
    const size_t n = la.size() - head - tail, m = lb.size() - head - tail;
    const uint64_t size = uint64_t(n + 1) * (m + 1);
    if (size > kMaxPairs || size > pairs_)
        return changed(std::to_string(la.size()) + " lines -> " + std::to_string(lb.size()) + " lines, too many to compare one by one");
    pairs_ -= size;
    std::unordered_map<std::string_view, uint32_t> numbers;  // comparing numbers takes the same time for lines of any length
    auto numbered = [&](const std::vector<std::string>& all, size_t count) {
        std::vector<uint32_t> out;
        for (size_t i = head; i < head + count; ++i) out.push_back(numbers.emplace(all[i], uint32_t(numbers.size())).first->second);
        return out;
    };
    const auto x = numbered(la, n), y = numbered(lb, m);
    // The longest common subsequence of what is left from (i, j).
    std::vector<uint32_t> common(size_t(size), 0);
    auto at = [&](size_t i, size_t j) -> uint32_t& { return common[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;) at(i, j) = x[i] == y[j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    for (size_t i = 0, j = 0; i < n || j < m;) {
        if (i < n && j < m && x[i] == y[j]) ++i, ++j;
        else if (i < n && (j == m || at(i + 1, j) >= at(i, j + 1))) line('-', la[head + i++]);
        else line('+', lb[head + j++]);
    }
}

void DiffWriter::finish() {
    if (!out_.changes) out_.text = "no differences\n";
}

} // namespace kompou
