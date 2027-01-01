// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Measures the memory functions with a synthetic load like that of a program
// with windows: many small blocks with different lives. On DOS, it compares
// BlockHeap with the C library. Refer to docs/benchmarks.md.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "block_heap.h"

using solidvnc::BlockHeap;

namespace {

/** The memory for BlockHeap. */
alignas(16) char area[8 << 20];
std::size_t used = 0;

/**
 * Give a part of the area to the heap.
 * @param size  The number of bytes.
 */
void* grow(std::size_t size) {
    if (size > sizeof area - used) return nullptr;
    void* const memory = area + used;
    used += size;
    return memory;
}

/**
 * Measure allocations when there are many blocks in use.
 * @param live      The number of blocks in use.
 * @param allocate  Gets a block of a size.
 * @param release   Gives a block back.
 * @return The time of one allocation and one release, in microseconds.
 */
template <class Allocate, class Release>
double measure(std::size_t live, Allocate allocate, Release release) {
    constexpr int kChanges = 20000;
    std::uint32_t random = 1;
    const auto next = [&] { return random = random * 1664525U + 1013904223U, random >> 8; };
    // Most blocks are small, and some are large.
    const auto size = [&] { return next() % 16 == 0 ? next() % 4000 + 1 : next() % 100 + 1; };
    std::vector<void*> blocks(live);
    for (void*& block : blocks) block = allocate(size());
    // Release each second block, thus there are many free blocks between the others.
    for (std::size_t i = 0; i < live; i += 2) {
        release(blocks[i]);
        blocks[i] = nullptr;
    }
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < kChanges; ++i) {
        void*& block = blocks[next() % live];
        if (block != nullptr) release(block);
        block = allocate(size());
    }
    const std::chrono::duration<double, std::micro> time = std::chrono::steady_clock::now() - start;
    for (void* block : blocks) release(block);
    return time.count() / kChanges;
}

}  // namespace

int main() {
    std::printf("%-8s %12s %12s\n", "Blocks", "C library", "BlockHeap");
    for (const std::size_t live : {500U, 2000U, 8000U}) {
        used = 0;
        BlockHeap heap(grow);
        const double library = measure(live, [](std::size_t size) { return std::malloc(size); }, std::free);
        const double own = measure(live, [&](std::size_t size) { return heap.allocate(size); },
                                   [&](void* block) { heap.release(block); });
        std::printf("%-8u %9.2f us %9.2f us\n", static_cast<unsigned>(live), library, own);
    }
}
