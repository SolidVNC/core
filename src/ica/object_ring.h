// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <vector>

#include "wire_reader.h"

namespace solidvnc::ica {

/**
 * Keeps the objects of the full-color format.
 *
 * The memory is a ring: a new object replaces the oldest ones. The server
 * knows the size of the ring, thus it knows which objects are available.
 * The number of an object is its position in the sequence of all objects.
 */
class ObjectRing {
public:
    ObjectRing() = default;

    /**
     * Make an empty ring.
     * @param memoryBits  The size of the memory, as a power of 2.
     * @param countBits   The maximum number of objects, as a power of 2.
     * @param largest     The size of the largest object.
     * @throws LimitError  The ring is too large.
     */
    ObjectRing(std::uint32_t memoryBits, std::uint32_t countBits, std::uint32_t largest);

    /**
     * Read a new object.
     * @param reader  The source: the length, and the data.
     */
    void add(WireReader& reader);

    /**
     * Read more data for the newest object.
     * @param reader  The source: the length, and the data.
     */
    void extend(WireReader& reader);

    /**
     * Remove the oldest objects. The objects that the server wants to keep
     * become new objects.
     * @param reader  The source: the number of objects, and one bit for each
     *                object. The bit is 1 for an object to keep.
     */
    void purge(WireReader& reader);

    /**
     * Get an object.
     * @param number  The low 16 bits of its number.
     * @return The data. It is correct until the next change of the ring.
     */
    std::span<const std::uint8_t> get(std::uint32_t number) const;

private:
    /** The location of an object in the memory. */
    struct Entry {
        std::uint32_t start = 0;
        std::uint32_t length = 0;
    };

    /**
     * Make the entry of a new object.
     * @param length  The number of bytes.
     * @return The location.
     */
    Entry allocate(std::uint32_t length);

    /**
     * Get the entry of an object.
     * @param number  The number of the object.
     */
    std::size_t index(std::uint32_t number) const;

    /**
     * Get a part of the memory.
     * @param start   The first byte.
     * @param length  The number of bytes.
     */
    std::span<std::uint8_t> part(std::uint32_t start, std::uint32_t length) {
        return std::span(memory_).subspan(start, length);
    }

    std::uint32_t size_ = 0;     ///< The size of the ring. An object can continue after the end.
    std::uint32_t largest_ = 0;  ///< The size of the largest object.
    std::uint32_t end_ = 0;      ///< The position after the newest object.
    std::uint32_t next_ = 0;     ///< The number of the next object.
    std::uint32_t oldest_ = 0;   ///< The number of the oldest object that purge() did not see.
    std::vector<std::uint8_t> memory_;
    std::vector<Entry> entries_;
};

}  // namespace solidvnc::ica
