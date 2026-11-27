#include "FactoryPresets.h"

#include <initializer_list>
#include <stdexcept>

namespace shell
{

namespace
{

struct Override
{
    ParamIndex index;
    float value;
};

constexpr int patternLength16 = 16;
constexpr float alwaysFires = 1.0f;

template <typename Enum>
float choiceOf (Enum value) { return static_cast<float> (static_cast<int> (value)); }

float gate (double quarters) { return static_cast<float> (gateIndex (quarters)); }
float straightDivision (int denominator) { return static_cast<float> (straightDivisionIndex (denominator)); }

/** Snap Key choice for a pitch class (0 = C .. 11 = B); choice 0 is Off. */
float snapKeyChoice (int pitchClass) { return static_cast<float> (pitchClass + 1); }

constexpr int pitchClassA = 9;

ratchet::Step neutralStep()
{
    return { .on = false, .repeats = std::nullopt, .sliceDivision = std::nullopt, .pitchSemitones = 0, .reverse = false, .chance = alwaysFires };
}

/** A pattern of the given length with the listed 1-based steps on, each firing with the given chance. */
ratchet::Pattern patternWithSteps (int length, std::initializer_list<int> oneBasedStepsOn, float chance)
{
    ratchet::Pattern pattern { .length = length, .steps = {} };
    pattern.steps.fill (neutralStep());

    for (const int stepNumber : oneBasedStepsOn)
    {
        ratchet::Step& step = pattern.steps.at (static_cast<std::size_t> (stepNumber - 1));
        step.on = true;
        step.chance = chance;
    }

    return pattern;
}

ratchet::Pattern patternWithAllSteps (int length, float chance)
{
    ratchet::Pattern pattern = patternWithSteps (length, {}, chance);

    for (int i = 0; i < length; ++i)
    {
        pattern.steps[static_cast<std::size_t> (i)].on = true;
        pattern.steps[static_cast<std::size_t> (i)].chance = chance;
    }

    return pattern;
}

ratchet::Pattern initPattern() { return patternWithSteps (patternLength16, { 13 }, alwaysFires); }

PluginState preset (const char* name, const ParameterValues& defaults, std::initializer_list<Override> overrides,
                    const ratchet::Pattern& pattern)
{
    ParameterValues values = defaults;

    for (const Override& change : overrides)
        values = withParameterValue (values, change.index, change.value);

    return { .values = values, .pattern = pattern, .presetName = name };
}

} // namespace

std::vector<PluginState> makeFactoryPresets (const ParameterValues& defaults)
{
    using P = ParamIndex;

    std::vector<PluginState> presets {
        preset ("Init", defaults, {}, initPattern()),

        preset ("Bar-End Fill", defaults,
                { { P::gate, gate (1.0) }, { P::repeats, 8.0f }, { P::curve, 0.6f } },
                patternWithSteps (patternLength16, { 13 }, alwaysFires)),

        preset ("Tresillo", defaults,
                { { P::repeats, 2.0f }, { P::decay, 30.0f } },
                patternWithSteps (8, { 1, 4, 7 }, alwaysFires)),

        preset ("Bouncing Ball", defaults,
                { { P::gate, gate (2.0) }, { P::repeats, 12.0f }, { P::curve, 0.8f }, { P::decay, 15.0f } },
                patternWithSteps (patternLength16, { 9 }, alwaysFires)),   // a half-bar event fills beats 3 and 4

        preset ("Tape Stop", defaults,
                { { P::gate, gate (0.5) }, { P::repeats, 1.0f }, { P::tapeStop, 100.0f } },
                patternWithSteps (patternLength16, { 15 }, alwaysFires)),

        preset ("Riser", defaults,
                { { P::gate, gate (4.0) }, { P::repeats, 16.0f }, { P::curve, 0.5f }, { P::pitchStep, 1.0f },
                  { P::filterType, choiceOf (ratchet::FilterType::highPass) }, { P::filterStart, 200.0f }, { P::filterEnd, 4000.0f } },
                patternWithSteps (patternLength16, { 1 }, alwaysFires)),   // a one-bar event starts on the bar line

        preset ("Reverse Echo", defaults,
                { { P::repeats, 3.0f }, { P::reverse, 100.0f }, { P::decay, 40.0f } },
                patternWithSteps (patternLength16, { 5, 13 }, alwaysFires)),

        preset ("Zipper", defaults,
                { { P::gate, gate (1.0) }, { P::repeats, 64.0f }, { P::curve, 1.0f } },
                initPattern()),

        preset ("Tuned Buzz", defaults,
                // Two long hits, each looping the 18 ms slice: the slice period sets the pitch only while
                // a hit is longer than its slice, which 32 repeats in a quarter note is not above ~103 BPM.
                { { P::sync, 0.0f }, { P::sliceMs, 18.0f }, { P::repeats, 2.0f },
                  { P::snapKey, snapKeyChoice (pitchClassA) }, { P::snapScale, choiceOf (ratchet::SnapScale::minorPentatonic) } },
                initPattern()),

        preset ("Grain Cloud", defaults,
                { { P::mode, choiceOf (ratchet::EngineMode::grains) }, { P::grainSize, 60.0f }, { P::density, 4.0f },
                  { P::spray, 60.0f }, { P::spread, 80.0f }, { P::gate, gate (4.0) },
                  { P::slice, straightDivision (1) } },   // grains are drawn from the whole last bar
                patternWithSteps (patternLength16, { 1 }, alwaysFires)),   // a one-bar event starts on the bar line

        preset ("Frozen Shimmer", defaults,
                { { P::mode, choiceOf (ratchet::EngineMode::grains) }, { P::grainSize, 120.0f }, { P::density, 6.0f },
                  { P::pitchScatter, 12.0f }, { P::reverse, 50.0f }, { P::window, choiceOf (ratchet::GrainWindow::swell) } },
                initPattern()),

        preset ("Kick Chaser", defaults,
                { { P::scMode, choiceOf (ratchet::SidechainMode::trigger) }, { P::scHighCut, 150.0f },
                  { P::scQuantise, choiceOf (ratchet::QuantiseGrid::sixteenth) }, { P::slice, straightDivision (32) }, { P::repeats, 3.0f } },
                initPattern()),

        preset ("Gap Filler", defaults,
                { { P::scMode, choiceOf (ratchet::SidechainMode::duck) }, { P::repeats, 2.0f } },
                patternWithAllSteps (patternLength16, alwaysFires)),

        preset ("Drum Injector", defaults,
                { { P::scMode, choiceOf (ratchet::SidechainMode::capture) }, { P::slice, straightDivision (32) }, { P::repeats, 4.0f } },
                patternWithSteps (patternLength16, { 4, 8, 12, 16 }, alwaysFires)),

        preset ("Broken Shuffle", defaults,
                { { P::scatter, 100.0f }, { P::reverse, 25.0f }, { P::crushBits, 6.0f }, { P::crushRate, 8.0f }, { P::feedback, 40.0f } },
                patternWithAllSteps (patternLength16, 0.6f)),

        preset ("MIDI Keys", defaults,
                { { P::mix, 100.0f } },
                patternWithSteps (patternLength16, {}, alwaysFires)),
    };

    if (presets.size() != static_cast<std::size_t> (ratchet::numPresetSlots))
        throw std::logic_error ("The factory bank must hold exactly ratchet::numPresetSlots presets");

    return presets;
}

std::array<ratchet::EngineParams, ratchet::numPresetSlots> makePresetBank (const std::vector<PluginState>& factoryPresets)
{
    if (factoryPresets.size() != static_cast<std::size_t> (ratchet::numPresetSlots))
        throw std::logic_error ("makePresetBank needs exactly ratchet::numPresetSlots factory presets");

    std::array<ratchet::EngineParams, ratchet::numPresetSlots> bank {};

    for (std::size_t i = 0; i < bank.size(); ++i)
        bank[i] = toEngineParams (factoryPresets[i].values);

    return bank;
}

} // namespace shell
