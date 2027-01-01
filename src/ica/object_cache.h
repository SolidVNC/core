// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstdint>
#include <span>
#include <vector>

namespace solidvnc::ica {

/** The block sizes of the cache. A handle is a block number, thus it needs the block size. */
enum class BlockSize : int { Bytes32 = 32, Bytes128 = 128, Bytes256 = 256, Bytes512 = 512, Bytes2048 = 2048 };

/**
 * Keeps the pictures, patterns and letters that the server uses again.
 *
 * The server controls this cache: it selects the block for each object, and
 * it knows which objects are available. An object that is larger than a
 * block continues in the blocks of other handles.
 */
class ObjectCache {
public:
    /** One object. */
    struct Object {
        std::uint64_t tag = 0;            ///< A value that the user of the cache selects.
        std::vector<std::uint8_t> data;  ///< The contents.
    };

    /**
     * Make an empty cache.
     * @param capacity  The size in bytes.
     * @param smallest  The smallest block that the cache has.
     */
    ObjectCache(std::size_t capacity, BlockSize smallest);

    /**
     * Keep an object. It replaces the objects that used the same blocks.
     * @param block    The block size.
     * @param handles  The blocks, in the sequence of the data.
     * @param object   The object.
     * @throws ProtocolError  A handle is not correct, or the blocks are too small.
     */
    void store(BlockSize block, std::span<const int> handles, const Object& object);

    /**
     * Keep an object that fits in one block.
     * @param block   The block size.
     * @param handle  The block.
     * @param object  The object.
     */
    void store(BlockSize block, int handle, const Object& object) {
        store(block, std::span(&handle, 1), object);
    }

    /**
     * Get an object.
     * @param block   The block size.
     * @param handle  The first block of the object.
     * @throws ProtocolError  There is no object.
     */
    Object load(BlockSize block, int handle) const;

private:
    /** What the cache knows about the object that starts in a unit. */
    struct Entry {
        std::uint64_t tag = 0;
        std::uint32_t length = 0;
        bool used = false;
    };

    std::size_t unit_;  ///< The size of the smallest block. All of the blocks start at a multiple of it.
    std::vector<std::uint8_t> memory_;
    std::vector<Entry> entries_;      ///< One entry for each unit.
    std::vector<std::uint32_t> next_;  ///< The next block of an object, for each block of 2048 bytes.
};

}  // namespace solidvnc::ica
