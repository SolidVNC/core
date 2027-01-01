// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// The memory functions of C for DOS and the classic Mac OS. They replace those
// of the C library in all the code of a program. block_heap.h tells why.
#include <cerrno>
#include <cstddef>
#include <cstring>

#include "block_heap.h"
#include "system.h"

#ifdef SOLIDVNC_CLASSIC_MAC
#include <Memory.h>
#else
#include <unistd.h>
#endif

namespace {

static_assert(solidvnc::BlockHeap::kAlignment >= alignof(std::max_align_t));
static_assert(solidvnc::BlockHeap::kAlignment >= __STDCPP_DEFAULT_NEW_ALIGNMENT__);

#ifdef SOLIDVNC_CLASSIC_MAC
/** The memory in the partition of the program that stays for the windows, the threads and the network. */
constexpr long kReserve = 1536 * 1024;

/** Each growth, because memory areas of the system are never adjacent. */
constexpr std::size_t kGrowth = 256 * 1024;

/**
 * Get memory from the partition of the program, or from the free memory of the computer.
 * @param size  The number of bytes.
 */
void* grow(std::size_t size) {
    const auto bytes = static_cast<Size>(size);
    if (FreeMem() >= bytes + kReserve) {
        if (Ptr memory = NewPtr(bytes)) return memory;
    }
    // The system releases this memory when the program stops.
    OSErr result = noErr;
    const Handle memory = TempNewHandle(bytes, &result);
    if (memory == nullptr || result != noErr) return nullptr;
    HLock(memory);
    return *memory;
}
#else
constexpr std::size_t kGrowth = 64 * 1024;

/**
 * Get memory from DOS.
 * @param size  The number of bytes.
 */
void* grow(std::size_t size) {
    void* const memory = ::sbrk(static_cast<std::ptrdiff_t>(size));
    return memory == reinterpret_cast<void*>(-1) ? nullptr : memory;
}
#endif

// This object has no constructor code, because the functions are necessary
// before the first constructor of the program.
constinit solidvnc::BlockHeap heap(grow, kGrowth);

/**
 * Set the error code if there is no memory.
 * @param memory  The result of an allocation.
 */
void* checked(void* memory) {
    if (memory == nullptr) errno = ENOMEM;
    return memory;
}

}  // namespace

extern "C" {

void* malloc(std::size_t size) { return checked(heap.allocate(size)); }

void free(void* memory) { heap.release(memory); }

void* realloc(void* memory, std::size_t size) {
    if (size != 0 || memory == nullptr) return checked(heap.resize(memory, size));
    heap.release(memory);
    return nullptr;
}

void* calloc(std::size_t count, std::size_t size) {
    std::size_t bytes = 0;
    if (__builtin_mul_overflow(count, size, &bytes)) return checked(nullptr);
    void* const memory = malloc(bytes);
    return memory == nullptr ? nullptr : std::memset(memory, 0, bytes);
}

void* aligned_alloc(std::size_t alignment, std::size_t size) { return checked(heap.allocate(size, alignment)); }

void* memalign(std::size_t alignment, std::size_t size) { return aligned_alloc(alignment, size); }

int posix_memalign(void** memory, std::size_t alignment, std::size_t size) {
    *memory = heap.allocate(size, alignment);
    return *memory == nullptr ? ENOMEM : 0;
}

std::size_t malloc_usable_size(void* memory) {
    return memory == nullptr ? 0 : solidvnc::BlockHeap::capacity(memory);
}

}  // extern "C"
