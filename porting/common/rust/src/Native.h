// The rust backend: C++ helpers over the C ABI of kompou-native (kompou_native.h).
#pragma once

#include "kompou_native.h"

namespace kompou_rust::Native {

/// Frees a kompoun_rows when it goes out of scope.
class Rows {
public:
    explicit Rows(kompoun_rows* rows) : rows_(rows) {}
    ~Rows() { kompoun_rows_free(rows_); }
    Rows(const Rows&) = delete;
    Rows& operator=(const Rows&) = delete;

private:
    kompoun_rows* rows_;
};

} // namespace kompou_rust::Native
