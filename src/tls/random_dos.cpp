// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Random numbers for DOS, which has no source of its own. The program collects
// noise until it has sufficient bits. docs/encryption.md tells the method.
// The header shows its functions only with this name.
#define MBEDTLS_DECLARE_PRIVATE_IDENTIFIERS
#include <cpuid.h>
#include <dos.h>
#include <mbedtls/private/sha256.h>
#include <unistd.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <stdexcept>
#include <string_view>

#include "crypto.h"
#include "solidvnc/base/files.h"

namespace solidvnc::tls {
namespace {

using Hash = std::array<unsigned char, 32>;

/** The random bits that a hash needs. */
constexpr double kWantedBits = 256;

/**
 * The part of the calculated noise that the program accepts. An attacker can
 * know a large part of the behavior of the clocks.
 */
constexpr double kAcceptedPart = 1.0 / 16;

/** The number of measurements in one test, and the maximum number of tests. */
constexpr int kMeasurements = 2048;
constexpr int kMaximumTests = 16;

constexpr std::string_view kSeedFile = "random.dat";

/** Calculates a SHA-256 value of many parts. The PSA functions need random numbers first. */
class Mixer {
public:
    Mixer() {
        mbedtls_sha256_init(&context_);
        good_ = mbedtls_sha256_starts(&context_, 0) == 0;
    }
    ~Mixer() { mbedtls_sha256_free(&context_); }
    Mixer(const Mixer&) = delete;
    Mixer& operator=(const Mixer&) = delete;

    /**
     * Add bytes.
     * @param data  The first byte.
     * @param size  The number of bytes.
     */
    void add(const void* data, std::size_t size) {
        good_ = good_ && mbedtls_sha256_update(&context_, static_cast<const unsigned char*>(data), size) == 0;
    }

    /**
     * Get the result.
     * @param hash  Receives the hash.
     * @return False after a failure.
     */
    bool finish(Hash& hash) { return good_ && mbedtls_sha256_finish(&context_, hash.data()) == 0; }

private:
    mbedtls_sha256_context context_;
    bool good_ = false;
};

/** Read the timer of the PC, which counts down at 1.19 MHz. */
std::uint16_t readTimer() {
    outportb(0x43, 0);  // Hold the value of channel 0.
    const unsigned low = inportb(0x40);
    return static_cast<std::uint16_t>(low | static_cast<unsigned>(inportb(0x40)) << 8);
}

/**
 * Measure a constant quantity of work with the timer. The processor and the
 * timer have different oscillators, thus the result changes.
 * @param mixer  Receives the results.
 * @return The number of random bits that the program accepts.
 */
double addClockNoise(Mixer& mixer) {
    std::array<std::uint16_t, kMeasurements> times{};
    std::uint16_t last = readTimer();
    for (std::uint16_t& time : times) {
        for (volatile int i = 0; i < 100; i = i + 1) {}
        const std::uint16_t now = readTimer();
        time = static_cast<std::uint16_t>(last - now);
        last = now;
    }
    mixer.add(times.data(), sizeof times);
    // The most frequent result gives the smallest number of bits.
    std::sort(times.begin(), times.end());
    std::ptrdiff_t most = 0;
    for (auto start = times.begin(); start != times.end();) {
        const auto end = std::upper_bound(start, times.end(), *start);
        most = std::max(most, end - start);
        start = end;
    }
    return -std::log2(static_cast<double>(most) / kMeasurements) * kMeasurements * kAcceptedPart;
}

/**
 * Use the random numbers of the processor, if it has them.
 * @param mixer  Receives the numbers.
 * @return The number of random bits.
 */
double addProcessorNoise(Mixer& mixer) {
    unsigned a = 0, b = 0, c = 0, d = 0;
    if (__get_cpuid(1, &a, &b, &c, &d) == 0 || (c & bit_RDRND) == 0) return 0;
    double bits = 0;
    for (int i = 0; i < 16; ++i) {
        std::uint32_t value = 0;
        unsigned char good = 0;
        __asm__ volatile("rdrand %0; setc %1" : "=r"(value), "=qm"(good) : : "cc");
        mixer.add(&value, sizeof value);
        if (good != 0) bits += 32;
    }
    return bits;
}

/**
 * Use the noise of the last times that the program operated, and keep a new
 * value for the next time. The program does not count bits for the file,
 * because a different person can know it.
 * @param mixer  Receives the old value.
 */
void addSeedFile(Mixer& mixer) {
    const auto old = readFile(joinPath(settingsDirectory(), kSeedFile));
    if (old) mixer.add(old->data(), old->size());
}

/**
 * Write the file for the next time.
 * @param state  The secret value of this time.
 */
void writeSeedFile(const Hash& state) {
    constexpr std::string_view kPurpose = "seed file";
    Mixer mixer;
    mixer.add(state.data(), state.size());
    mixer.add(kPurpose.data(), kPurpose.size());
    Hash seed{};
    if (!mixer.finish(seed)) return;
    try {
        writeFile(joinPath(settingsDirectory(), kSeedFile),
                  {reinterpret_cast<const char*>(seed.data()), seed.size()});
    } catch (const std::runtime_error&) {
        // The disk can be read-only. The file is only an addition.
    }
}

/**
 * Collect noise from all sources.
 * @param state  Receives the secret value.
 * @return False if there is not sufficient noise.
 */
bool collect(Hash& state) {
    Mixer mixer;
    addSeedFile(mixer);
    // The C library adds the time and the time stamp counter.
    std::array<unsigned char, 256> noise{};
    if (getentropy(noise.data(), noise.size()) == 0) mixer.add(noise.data(), noise.size());
    double bits = addProcessorNoise(mixer);
    for (int i = 0; i < kMaximumTests && (i == 0 || bits < kWantedBits); ++i) bits += addClockNoise(mixer);
    return bits >= kWantedBits && mixer.finish(state);
}

}  // namespace

bool systemRandom(std::span<unsigned char> out) {
    Hash state{};
    if (!collect(state)) return false;
    writeSeedFile(state);
    for (std::uint32_t block = 0; !out.empty(); ++block) {
        Mixer mixer;
        mixer.add(state.data(), state.size());
        mixer.add(&block, sizeof block);
        Hash hash{};
        if (!mixer.finish(hash)) return false;
        const std::size_t size = std::min(out.size(), hash.size());
        std::memcpy(out.data(), hash.data(), size);
        out = out.subspan(size);
    }
    return true;
}

}  // namespace solidvnc::tls
