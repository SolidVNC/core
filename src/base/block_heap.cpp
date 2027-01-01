// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include "block_heap.h"

#include <algorithm>
#include <bit>
#include <cstring>

namespace solidvnc {
namespace {

/**
 * Increase a size to a multiple.
 * @param size      The size.
 * @param multiple  A power of two.
 */
constexpr std::size_t roundUp(std::size_t size, std::size_t multiple) {
    return (size + multiple - 1) & ~(multiple - 1);
}

}  // namespace

/**
 * Get the list for a free block.
 * @param size  The size of the block. It must be kSteps or more.
 */
BlockHeap::Class BlockHeap::classOf(std::size_t size) noexcept {
    const int power = static_cast<int>(std::bit_width(size)) - 1;
    return {power, static_cast<int>(size >> (power - kStepBits)) & (kSteps - 1)};
}

/** Add a block to the list of its class, and mark it as free. */
void BlockHeap::insert(Block* block) {
    const auto [power, step] = classOf(block->size());
    Block*& first = lists_[power][step];
    block->sizeAndUse |= 1;
    block->previous = nullptr;
    block->next = first;
    if (first != nullptr) first->previous = block;
    first = block;
    powers_ |= 1u << power;
    steps_[power] = static_cast<std::uint8_t>(steps_[power] | 1u << step);
}

/** Take a block out of its list, and mark it as used. */
void BlockHeap::remove(Block* block) {
    const auto [power, step] = classOf(block->size());
    block->sizeAndUse = block->size();
    if (block->next != nullptr) block->next->previous = block->previous;
    if (block->previous != nullptr) {
        block->previous->next = block->next;
        return;
    }
    lists_[power][step] = block->next;
    if (block->next != nullptr) return;
    steps_[power] = static_cast<std::uint8_t>(steps_[power] & ~(1u << step));
    if (steps_[power] == 0) powers_ &= ~(1u << power);
}

/**
 * Take a free block out of the lists.
 * @param size  The smallest size.
 * @return The block, or null.
 */
BlockHeap::Block* BlockHeap::find(std::size_t size) {
    // All blocks of the next class are sufficiently large. Thus the function
    // does not have to compare the blocks of a list.
    const std::size_t step = std::size_t{1} << (std::bit_width(size) - 1 - kStepBits);
    const Class first = classOf(size + step - 1);
    int power = first.power;
    unsigned steps = steps_[power] & (~0u << first.step);
    if (steps == 0) {
        const std::uint32_t powers = power + 1 < kPowers ? powers_ & (~0u << (power + 1)) : 0;
        if (powers == 0) return nullptr;
        power = std::countr_zero(powers);
        steps = steps_[power];
    }
    Block* const block = lists_[power][std::countr_zero(steps)];
    remove(block);
    return block;
}

/**
 * Make the memory of the heap larger.
 * @param size  The smallest size of the new block.
 * @return A used block, or null.
 */
BlockHeap::Block* BlockHeap::extend(std::size_t size) {
    // A new area also needs a header at its two ends, and its first address can be wrong.
    const std::size_t needed = size + 2 * kHeader + kAlignment;
    std::size_t growth = roundUp(needed, growth_);
    char* memory = static_cast<char*>(grow_(growth));
    if (memory == nullptr) {
        growth = needed;  // Use the last memory of the computer.
        memory = static_cast<char*>(grow_(growth));
        if (memory == nullptr) return nullptr;
    }
    char* const last = memory + growth;
    Block* block = end_;
    // The sizes are multiples of the alignment, thus an area can have some unused bytes at its end.
    if (block == nullptr || static_cast<std::size_t>(memory - block->memory()) >= kAlignment) {
        const auto address = reinterpret_cast<std::uintptr_t>(memory);
        block = reinterpret_cast<Block*>(memory + (roundUp(address, kAlignment) - address));
        block->before = nullptr;
    }
    block->sizeAndUse = static_cast<std::size_t>(last - block->memory() - kHeader) & ~(kAlignment - 1);
    end_ = block->after();
    end_->before = block;
    end_->sizeAndUse = 0;
    return join(block);
}

/**
 * Join a used block with the free blocks at its two sides.
 * @return The start of the full block, which is used.
 */
BlockHeap::Block* BlockHeap::join(Block* block) {
    if (Block* const after = block->after(); after->isFree()) {
        remove(after);
        block->sizeAndUse += kHeader + after->size();
    }
    if (Block* const before = block->before; before != nullptr && before->isFree()) {
        remove(before);
        before->sizeAndUse += kHeader + block->size();
        block = before;
    }
    block->after()->before = block;
    return block;
}

/**
 * Make a used block smaller. The other part becomes a free block.
 * @param size  The new size, a multiple of the alignment.
 */
void BlockHeap::trim(Block* block, std::size_t size) {
    if (block->size() < size + kHeader + kSmallest) return;
    const std::size_t rest = block->size() - size - kHeader;
    block->sizeAndUse = size;
    Block* const other = block->after();
    other->before = block;
    other->sizeAndUse = rest;
    other->after()->before = other;
    insert(join(other));
}

void* BlockHeap::allocate(std::size_t size, std::size_t alignment) {
    if (size > kLargest || alignment > kLargest) return nullptr;
    size = std::max(roundUp(size, kAlignment), kSmallest);
    // A larger alignment needs space for a free block before the memory.
    const std::size_t space = alignment > kAlignment ? alignment + kHeader + kSmallest : 0;
    Block* block = find(size + space);
    if (block == nullptr) block = extend(size + space);
    if (block == nullptr) return nullptr;
    if (space != 0) {
        const auto address = reinterpret_cast<std::uintptr_t>(block->memory());
        if (address % alignment != 0) {
            const std::uintptr_t start = roundUp(address + kHeader + kSmallest, alignment);
            Block* const before = block;
            block = blockOf(reinterpret_cast<void*>(start));
            block->before = before;
            block->sizeAndUse = before->size() - (start - address);
            block->after()->before = block;
            before->sizeAndUse = start - address - kHeader;
            insert(join(before));
        }
    }
    trim(block, size);
    return block->memory();
}

void BlockHeap::release(void* memory) {
    if (memory != nullptr) insert(join(blockOf(memory)));
}

void* BlockHeap::resize(void* memory, std::size_t size) {
    if (memory == nullptr) return allocate(size);
    if (size > kLargest) return nullptr;
    Block* const block = blockOf(memory);
    const std::size_t old = block->size();
    const std::size_t wanted = std::max(roundUp(size, kAlignment), kSmallest);
    if (wanted > old) {
        // Use the free block after this one, and do not move the contents.
        Block* const after = block->after();
        if (!after->isFree() || old + kHeader + after->size() < wanted) {
            void* const other = allocate(size);
            if (other == nullptr) return nullptr;
            std::memcpy(other, memory, old);
            release(memory);
            return other;
        }
        remove(after);
        block->sizeAndUse += kHeader + after->size();
        block->after()->before = block;
    }
    trim(block, wanted);
    return memory;
}

std::size_t BlockHeap::capacity(const void* memory) { return blockOf(const_cast<void*>(memory))->size(); }

}  // namespace solidvnc
