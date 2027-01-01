// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <initializer_list>
#include <span>

#include "little_endian.h"

namespace solidvnc::test {

/**
 * Adds the functions for bytes and numbers to a class that makes data.
 * @tparam Derived  The class. Each function returns it, so that calls can be in a chain.
 */
template <class Derived>
class ByteScript {
public:
    /**
     * Add bytes.
     * @param values  The bytes.
     */
    Derived& bytes(std::initializer_list<int> values) {
        for (const int value : values) data_.push_back(static_cast<std::uint8_t>(value));
        return self();
    }

    /**
     * Add bytes.
     * @param values  The bytes.
     */
    Derived& bytes(std::span<const std::uint8_t> values) {
        data_.insert(data_.end(), values.begin(), values.end());
        return self();
    }

    /**
     * Add a little-endian number.
     * @param value  The number.
     * @param count  The number of bytes.
     */
    Derived& number(std::uint32_t value, int count) {
        ica::putNumber(data_, value, count);
        return self();
    }

    /** Get the data. */
    const ica::Bytes& data() const { return data_; }

private:
    /** Get the object of the full class. */
    Derived& self() { return static_cast<Derived&>(*this); }

    ica::Bytes data_;
};

}  // namespace solidvnc::test
