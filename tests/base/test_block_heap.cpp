// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <random>
#include <vector>

#include "block_heap.h"

using solidvnc::BlockHeap;

namespace {

constexpr std::size_t kMemory = 4 * 1024 * 1024;
alignas(16) char memory[kMemory];
std::size_t used = 0;

/** Give the next bytes of the test memory. Refer to BlockHeap::Grow. */
void* grow(std::size_t size) {
    if (size > kMemory - used) return nullptr;
    char* const start = memory + used;
    used += size;
    return start;
}

/** Tell if an address has an alignment. */
bool isAligned(const void* address, std::size_t alignment) {
    return reinterpret_cast<std::uintptr_t>(address) % alignment == 0;
}

/** A block and the value of all its bytes. */
struct Allocation {
    unsigned char* start = nullptr;
    std::size_t size = 0;
    unsigned char value = 0;

    void fill() const { std::memset(start, value, size); }

    /** Tell if the first bytes did not change. */
    bool isGood(std::size_t count) const {
        for (std::size_t i = 0; i < count; ++i) {
            if (start[i] != value) return false;
        }
        return true;
    }
};

}  // namespace

TEST_CASE("The heap for old systems uses the memory of a released block again") {
    used = 3;  // The first address can have a wrong alignment.
    BlockHeap heap(grow);
    void* const first = heap.allocate(100);
    void* const second = heap.allocate(100);
    void* const third = heap.allocate(100);
    REQUIRE(third != nullptr);
    CHECK(isAligned(first, BlockHeap::kAlignment));
    CHECK(BlockHeap::capacity(first) >= 100);
    // Two adjacent free blocks become one, thus a larger block fits.
    heap.release(first);
    heap.release(second);
    CHECK(heap.allocate(200) == first);
    heap.release(nullptr);
    CHECK(heap.allocate(0) != heap.allocate(0));
}

TEST_CASE("The heap for old systems gives null when the memory is full") {
    used = 0;
    BlockHeap heap(grow);
    CHECK(heap.allocate(kMemory) == nullptr);
    CHECK(heap.allocate(~std::size_t{0}) == nullptr);
    void* const block = heap.allocate(kMemory - 1024);
    REQUIRE(block != nullptr);
    CHECK(heap.resize(block, kMemory) == nullptr);
    heap.release(block);
    CHECK(heap.allocate(kMemory / 2) != nullptr);
}

TEST_CASE("The heap for old systems joins only adjacent memory") {
    used = 0;
    BlockHeap heap(grow);
    void* const first = heap.allocate(100000);
    used += 64;  // A different part of the program took memory.
    void* const second = heap.allocate(100000);
    REQUIRE(second != nullptr);
    heap.release(first);
    heap.release(second);
    CHECK(heap.allocate(100000) != nullptr);
    const std::size_t before = used;
    CHECK(heap.allocate(150000) != nullptr);
    CHECK(used > before);
}

TEST_CASE("The heap for old systems keeps the contents of all blocks") {
    used = 0;
    BlockHeap heap(grow);
    std::mt19937 random(1);
    std::vector<Allocation> blocks(400);
    for (int step = 0; step < 60000; ++step) {
        Allocation& block = blocks[random() % blocks.size()];
        const std::size_t size = random() % (random() % 16 == 0 ? 40000 : 300) + 1;
        const unsigned action = random() % 8;
        if (block.start == nullptr) {
            const std::size_t alignment = action == 0 ? std::size_t{8} << random() % 8 : 8;
            block = {static_cast<unsigned char*>(heap.allocate(size, alignment)), size,
                     static_cast<unsigned char>(step)};
            REQUIRE(block.start != nullptr);
            REQUIRE(isAligned(block.start, alignment));
            block.fill();
        } else if (action < 2) {
            block.start = static_cast<unsigned char*>(heap.resize(block.start, size));
            REQUIRE(block.start != nullptr);
            REQUIRE(block.isGood(std::min(size, block.size)));
            block.size = size;
            block.fill();
        } else {
            REQUIRE(block.isGood(block.size));
            heap.release(block.start);
            block.start = nullptr;
        }
    }
    for (const Allocation& block : blocks) heap.release(block.start);
    // All the parts joined again.
    CHECK(heap.allocate(used / 2) != nullptr);
}
