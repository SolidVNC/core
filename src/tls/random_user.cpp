// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Random numbers for DOS and for the classic Mac OS, which have no source of
// their own. The noise comes from the user, one time. docs/encryption.md tells
// the method.
// The header shows its functions only with this name.
#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#ifdef __MSDOS__
#include <cpuid.h>
#include <dos.h>
#endif
#include <mbedtls/private/sha256.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <string_view>

#include "crypto.h"
#include "solidvnc/base/files.h"
#include "solidvnc/tls/random.h"

namespace solidvnc::tls {
namespace {

using Hash = std::array<unsigned char, 32>;

/** The steps of timerPosition(). */
#ifdef __MSDOS__
constexpr int kStepsPerSecond = 1193182;
#else
constexpr int kStepsPerSecond = 1000000;
#endif

/** The random bits that the program needs. */
constexpr int kWantedBits = 256;

/**
 * The random bits that the program counts for one event of the user. The time
 * of an event has more, but an attacker can know the habits of people.
 */
constexpr int kEventBits = 2;

/**
 * The minimum difference between two intervals, in steps of the timer (2 ms).
 * A key that stays down makes events at a constant rate, and these are not
 * random.
 */
constexpr int kDifference = kStepsPerSecond / 500;

constexpr std::string_view kSeedFile = "random.dat";

#ifdef __MSDOS__
/**
 * Read the position in the current BIOS tick, in steps of the timer. The clock
 * of the C library has only the ticks, 18.2 in one second.
 */
std::uint16_t timerPosition() {
    unsigned status = 0;
    unsigned value = 0;
    // At 0, the status and the value can be from different halves.
    while (value == 0) {
        outportb(0x43, 0xC2);  // Hold the status and the value of channel 0.
        status = inportb(0x40);
        value = inportb(0x40);
        value |= static_cast<unsigned>(inportb(0x40)) << 8;
    }
    // The value goes down. In mode 3 it does so two times in one tick, in
    // steps of 2, and bit 7 of the status tells which half it is.
    const unsigned elapsed = 0x10000 - value;
    if ((status & 0x06) != 0x06) return static_cast<std::uint16_t>(elapsed);
    return static_cast<std::uint16_t>(elapsed / 2 + ((status & 0x80) != 0 ? 0 : 0x8000));
}
#else
/** Read the lower bits of the clock, in microseconds. */
std::uint16_t timerPosition() {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint16_t>(std::chrono::duration_cast<std::chrono::microseconds>(now).count());
}
#endif

/**
 * Calculate a SHA-256 value of a purpose and some data. The PSA functions are
 * not possible here, because they need random numbers first.
 * @param purpose  A text. Different purposes give independent results.
 * @param parts    The data.
 * @throws std::runtime_error  The library failed.
 */
template <class... Parts>
Hash hash(std::string_view purpose, const Parts&... parts) {
    mbedtls_sha256_context context;
    mbedtls_sha256_init(&context);
    Hash result{};
    bool good = mbedtls_sha256_starts(&context, 0) == 0;
    const auto add = [&](const void* data, std::size_t size) {
        good = good && mbedtls_sha256_update(&context, static_cast<const unsigned char*>(data), size) == 0;
    };
    add(purpose.data(), purpose.size());
    (add(&parts, sizeof parts), ...);
    good = good && mbedtls_sha256_finish(&context, result.data()) == 0;
    mbedtls_sha256_free(&context);
    if (!good) throw std::runtime_error("SHA-256 failed.");
    return result;
}

/** The secret value that gives the random numbers. */
class Pool {
public:
    /** Get the pool of the program. */
    static Pool& instance() {
        static Pool pool;
        return pool;
    }

    /** Tell if the pool has sufficient noise. */
    bool ready() {
        const std::lock_guard lock(mutex_);
        return bits_ >= kWantedBits;
    }

    /**
     * Add an event of the user.
     * @param value  The data of the event.
     * @return The part of the necessary bits that the pool has.
     */
    double addEvent(std::uint32_t value) {
        const std::lock_guard lock(mutex_);
        // The numbers are 16 bits, thus the program looks only at the position
        // in a tick, and not at the number of ticks.
        const std::uint16_t now = timerPosition();
        const auto interval = static_cast<std::uint16_t>(now - lastTime_);
        const auto change = static_cast<std::int16_t>(interval - lastInterval_);
        const bool constantRate = std::abs(static_cast<int>(change)) < kDifference;
        lastTime_ = now;
        lastInterval_ = interval;
        state_ = hash("event", state_, value, now);
        if (!constantRate && bits_ < kWantedBits) {
            bits_ += kEventBits;
            // From now on, the program does not ask the user again.
            if (bits_ >= kWantedBits) writeSeed();
        }
        return std::min(1.0, static_cast<double>(bits_) / kWantedBits);
    }

    /**
     * Make random numbers.
     * @param out  The destination.
     * @return False if the pool does not have sufficient noise.
     */
    bool fill(std::span<unsigned char> out) {
        const std::lock_guard lock(mutex_);
        if (bits_ < kWantedBits) return false;
        addSystemNoise();
        for (std::uint32_t block = 0; !out.empty(); ++block) {
            const Hash part = hash("output", state_, block);
            const std::size_t size = std::min(out.size(), part.size());
            std::memcpy(out.data(), part.data(), size);
            out = out.subspan(size);
        }
        // A person who gets the new value cannot calculate the old numbers.
        state_ = hash("next", state_);
        return true;
    }

private:
    Pool() {
        addSystemNoise();
        addProcessorNumbers();
        readSeed();
    }

    /** Add the values of the clocks. The program counts no bits for them. */
    void addSystemNoise() {
        std::array<unsigned char, 64> noise{};
        if (getentropy(noise.data(), noise.size()) == 0) state_ = hash("system", state_, noise);
    }

    /** Add the random numbers of the processor, if it has them. */
    void addProcessorNumbers() {
#ifdef __MSDOS__
        unsigned a = 0, b = 0, c = 0, d = 0;
        if (__get_cpuid(1, &a, &b, &c, &d) == 0 || (c & bit_RDRND) == 0) return;
        for (int i = 0; i < 16; ++i) {
            std::uint32_t value = 0;
            unsigned char good = 0;
            __asm__ volatile("rdrand %0; setc %1" : "=r"(value), "=qm"(good) : : "cc");
            state_ = hash("processor", state_, value);
            if (good != 0) bits_ += 32;
        }
#endif
    }

    /**
     * Use the file from the last time. The program counts its bits only if it
     * can replace the file. If not, each start would use the same value.
     */
    void readSeed() {
        const auto old = readFile(joinPath(settingsDirectory(), kSeedFile));
        if (!old || old->size() < sizeof(Hash)) return;
        for (std::size_t i = 0; i + sizeof(Hash) <= old->size(); i += sizeof(Hash)) {
            Hash part{};
            std::memcpy(part.data(), old->data() + i, sizeof part);
            state_ = hash("seed", state_, part);
        }
        if (writeSeed()) bits_ += kWantedBits;
    }

    /**
     * Write the file for the next time.
     * @return False if this is not possible, for example on a read-only disk.
     */
    bool writeSeed() {
        const Hash seed = hash("file", state_);
        state_ = hash("next", state_);
        try {
            writeFile(joinPath(settingsDirectory(), kSeedFile),
                      {reinterpret_cast<const char*>(seed.data()), seed.size()});
            return true;
        } catch (const std::runtime_error&) {
            return false;
        }
    }

    std::mutex mutex_;
    Hash state_{};
    int bits_ = 0;
    std::uint16_t lastTime_ = 0;
    std::uint16_t lastInterval_ = 0;
};

}  // namespace

bool randomReady() { return Pool::instance().ready(); }

double addRandomEvent(std::uint32_t value) { return Pool::instance().addEvent(value); }

bool systemRandom(std::span<unsigned char> out) { return Pool::instance().fill(out); }

}  // namespace solidvnc::tls
