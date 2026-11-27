#include "dsp/Scales.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <initializer_list>

// Pitch Snap: nearest scale note in cents, A4 = 440 Hz equal temperament.

namespace ratchet
{

namespace
{

constexpr double referenceHz = 440.0;
constexpr int referenceMidiNote = 69;
constexpr int semitonesPerOctave = 12;

/** Bit n set = the scale contains the note n semitones above the root. */
constexpr unsigned semitoneMask (std::initializer_list<int> semitones)
{
    unsigned mask = 0;
    for (const int semitone : semitones)
        mask |= 1u << semitone;
    return mask;
}

constexpr std::array<unsigned, 8> scaleMasks {
    semitoneMask ({ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11 }),   // chromatic
    semitoneMask ({ 0, 2, 4, 5, 7, 9, 11 }),                    // major
    semitoneMask ({ 0, 2, 3, 5, 7, 8, 10 }),                    // minor
    semitoneMask ({ 0, 2, 4, 7, 9 }),                           // majorPentatonic
    semitoneMask ({ 0, 3, 5, 7, 10 }),                          // minorPentatonic
    semitoneMask ({ 0, 3, 5, 6, 7, 10 }),                       // blues
    semitoneMask ({ 0, 2, 3, 5, 7, 9, 10 }),                    // dorian
    semitoneMask ({ 0, 2, 4, 5, 7, 9, 10 }),                    // mixolydian
};

bool inScale (int midiNote, int keyRoot, unsigned mask)
{
    const int degree = ((midiNote - keyRoot) % semitonesPerOctave + semitonesPerOctave) % semitonesPerOctave;
    return (mask >> degree & 1u) != 0;
}

} // namespace

double snapFrequencyToScale (double frequencyHz, int keyRoot, SnapScale scale)
{
    const unsigned mask = scaleMasks[static_cast<std::size_t> (scale)];
    const double midi = referenceMidiNote + semitonesPerOctave * std::log2 (frequencyHz / referenceHz);

    // Scales repeat every octave and have a gap of at most 3 semitones, so a +/-12 search window always contains the nearest note.
    const int centre = static_cast<int> (std::floor (midi));
    int best = centre;
    double bestDistance = 1.0e9;
    for (int note = centre - semitonesPerOctave; note <= centre + semitonesPerOctave; ++note)
    {
        const double distance = std::fabs (static_cast<double> (note) - midi);
        if (inScale (note, keyRoot, mask) && distance < bestDistance)
        {
            best = note;
            bestDistance = distance;
        }
    }
    return referenceHz * std::exp2 (static_cast<double> (best - referenceMidiNote) / semitonesPerOctave);
}

} // namespace ratchet
