#pragma once

// Stateless random numbers for the engine. Every draw is a pure hash of its
// coordinates (seed, bar, step, hit, purpose), never a running generator, so
// two renders of the same region are bit-identical whatever the block size.

#include <cstdint>

namespace ratchet
{

/** What a draw is used for. Keeps the draws belonging to one hit independent of each other. */
enum class RandomTag : std::uint64_t
{
    stepChance = 1,
    hitReverse,
    hitScatter,
    scatterSteps,
    grainSpray,
    grainPitch,
    grainReverse,
    grainPan
};

/** SplitMix64 finaliser: a bijective 64-bit mixer. */
constexpr std::uint64_t mixBits (std::uint64_t value)
{
    value ^= value >> 30;
    value *= 0xBF58476D1CE4E5B9ull;
    value ^= value >> 27;
    value *= 0x94D049BB133111EBull;
    return value ^ (value >> 31);
}

/** Uniform draw in [0, 1) for one (seed, bar, step, hit, tag) coordinate. Pure function. */
constexpr float randomUnit (int seed, std::int64_t bar, int step, int hit, RandomTag tag)
{
    std::uint64_t hash = mixBits (static_cast<std::uint64_t> (seed) + 0x9E3779B97F4A7C15ull);
    hash = mixBits (hash ^ static_cast<std::uint64_t> (bar));
    hash = mixBits (hash ^ static_cast<std::uint64_t> (step));
    hash = mixBits (hash ^ static_cast<std::uint64_t> (hit));
    hash = mixBits (hash ^ static_cast<std::uint64_t> (tag));
    return static_cast<float> (hash >> 40) * (1.0f / 16777216.0f);
}

} // namespace ratchet
