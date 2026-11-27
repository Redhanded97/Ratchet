#pragma once

// The parameter set: layout for the AudioProcessorValueTreeState, a plain array of
// parameter values in parameter units, and the single mapping from those values to
// ratchet::EngineParams. The live panel and the factory presets both go through
// toEngineParams(), so the mapping exists exactly once.

#include <array>
#include <cstddef>

#include <juce_audio_processors/juce_audio_processors.h>

#include "dsp/Types.h"

namespace shell
{

/** Index of every parameter in a ParameterValues array. The order is internal to the
    shell (saved data is keyed by parameter ID, never by index). */
enum class ParamIndex
{
    division, gate, slice, sliceMs, sync, repeats, curve, gateLength, decay, pitchStep,
    scan, reverse, capture, smooth, swing, mode, snapKey, snapScale,
    grainSize, density, spray, pitchScatter, window, spread,
    scMode, scThreshold, scSens, scHoldoff, scLowCut, scHighCut, scQuantise, scListen,
    midiQuantise,
    modTarget1, modDepth1, modTarget2, modDepth2,
    crushBits, crushRate, filterType, filterStart, filterEnd, tapeStop, scatter, feedback,
    seed, hold, mix, bypass,
    count
};

inline constexpr std::size_t numParameters = static_cast<std::size_t> (ParamIndex::count);

/** One value per parameter, in parameter units: the value a host shows, not the
    normalised 0..1 value. Choices hold their index, bools 0 or 1, percentages 0..100. */
using ParameterValues = std::array<float, numParameters>;

/** Gate choices in quarter notes: 1/16, 1/8, 3/16, 1/4, 3/8, 1/2, 3/4, 1/1. */
inline constexpr std::array<double, 8> gateChoiceQuarters { 0.25, 0.5, 0.75, 1.0, 1.5, 2.0, 3.0, 4.0 };
inline constexpr int defaultGateIndex = 3;

/** The permanent parameter ID (from ParamIds.h) for an index. */
const char* parameterId (ParamIndex index);

/** Position of a parameter in a ParameterValues array. */
constexpr std::size_t slot (ParamIndex index) { return static_cast<std::size_t> (index); }

/** Division index of a straight note value 1/denominator (denominator 1, 2, 4 ... 128). */
int straightDivisionIndex (int denominator);

/** Index into gateChoiceQuarters of a gate length in quarter notes. Throws std::invalid_argument
    when the length is not one of the choices. */
int gateIndex (double quarters);

/** Every parameter, automatable, version hint 1. */
juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** The default of every parameter, in parameter units. */
ParameterValues defaultParameterValues();

/** A copy of values with one parameter replaced. */
ParameterValues withParameterValue (const ParameterValues& values, ParamIndex index, float value);

/** Maps parameter values to engine units. Pure; real-time safe. */
ratchet::EngineParams toEngineParams (const ParameterValues& values);

} // namespace shell
