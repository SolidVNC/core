// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#pragma once

#include <cstddef>
#include <cstdint>

namespace solidvnc {

/**
 * A heap for old systems, in one or more memory areas.
 *
 * The C library of DOS has one list of the free blocks, and examines it from
 * the start for each allocation. The C library of the classic Mac OS asks the
 * system for each block, which is also slow. A program with windows has
 * thousands of blocks. This heap has a list for each size class and a bit map of the lists
 * that are not empty (the TLSF algorithm). Thus the time for an allocation
 * does not depend on the number of blocks.
 *
 * The class is not thread-safe. The threads of these systems are cooperative.
 */
class BlockHeap {
public:
    /**
     * Get more memory for the heap.
     * @param size  The number of bytes.
     * @return The address, or null. Memory that follows the last memory joins it.
     */
    using Grow = void* (*)(std::size_t size);

    /** The alignment of each block. */
    static constexpr std::size_t kAlignment = 8;

    /**
     * Make an empty heap.
     * @param grow    The source of the memory.
     * @param growth  The heap grows by this size or more, because each growth is slow.
     */
    explicit constexpr BlockHeap(Grow grow, std::size_t growth = 64 * 1024) noexcept : grow_(grow), growth_(growth) {}

    BlockHeap(const BlockHeap&) = delete;
    BlockHeap& operator=(const BlockHeap&) = delete;

    /**
     * Get a block.
     * @param size       The number of bytes.
     * @param alignment  The alignment, a power of two.
     * @return The block, or null if there is not sufficient memory.
     */
    void* allocate(std::size_t size, std::size_t alignment = kAlignment);

    /**
     * Give a block back.
     * @param memory  The block, or null.
     */
    void release(void* memory);

    /**
     * Change the size of a block. The contents can move.
     * @param memory  The block, or null.
     * @param size    The new number of bytes, not 0.
     * @return The block, or null. After null, the old block stays.
     */
    void* resize(void* memory, std::size_t size);

    /**
     * Get the number of bytes that a block can hold.
     * @param memory  The block.
     */
    static std::size_t capacity(const void* memory);

private:
    /** The start of each block. A free block also has the two links. */
    struct Block {
        Block* before;          ///< The adjacent block at the lower address, or null.
        std::size_t sizeAndUse; ///< The bytes for the user. Bit 0 tells that the block is free.
        Block* next;            ///< The next free block of this class.
        Block* previous;        ///< The previous free block of this class.

        bool isFree() const noexcept { return (sizeAndUse & 1) != 0; }
        std::size_t size() const noexcept { return sizeAndUse & ~std::size_t{1}; }
        char* memory() noexcept { return reinterpret_cast<char*>(this) + kHeader; }
        Block* after() noexcept { return reinterpret_cast<Block*>(memory() + size()); }
    };

    static constexpr std::size_t kHeader = 2 * sizeof(void*);
    static constexpr std::size_t kSmallest = 2 * sizeof(void*);
    static constexpr int kStepBits = 3;  ///< Each power of two has 8 classes.
    static constexpr int kSteps = 1 << kStepBits;
    static constexpr int kPowers = 32;
    static constexpr std::size_t kLargest = std::size_t{1} << 30;

    /** The position of a list. */
    struct Class {
        int power;
        int step;
    };

    static Block* blockOf(void* memory) noexcept {
        return reinterpret_cast<Block*>(static_cast<char*>(memory) - kHeader);
    }
    static Class classOf(std::size_t size) noexcept;

    Block* find(std::size_t size);
    Block* extend(std::size_t size);
    void insert(Block* block);
    void remove(Block* block);
    void trim(Block* block, std::size_t size);
    Block* join(Block* block);

    Grow grow_;
    std::size_t growth_;
    Block* end_ = nullptr;  ///< The end of the last area. It has no bytes, and is never free.
    std::uint32_t powers_ = 0;
    std::uint8_t steps_[kPowers] = {};
    Block* lists_[kPowers][kSteps] = {};
};

}  // namespace solidvnc
