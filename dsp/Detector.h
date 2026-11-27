#pragma once

// Sidechain detector: key filter, fast and slow peak followers, envelope and
// onset outputs. The function signatures and the DetectorSettings/DetectorOutput
// structs are a frozen contract with the engine. The contents of struct Detector
// belong to the detector implementation.

namespace ratchet
{

struct DetectorSettings
{
    float thresholdDb;   // -60..0
    float sensitivity;   // 0..1; onset fires when fast > slow * (2 - sensitivity), so higher is more sensitive
    float holdoffMs;     // 30..500 minimum gap between onsets
    float lowCutHz;      // 20..20000
    float highCutHz;     // 20..20000
};

struct DetectorOutput
{
    float envelope;      // 0..1; greater than 0 exactly when the key is above threshold
    bool onset;          // true on the single sample an onset fires
    float filteredKey;   // the key after the low and high cuts, for Key Listen
};

/** All detector state. Default-constructible. */
struct Detector
{
    /** Second-order section in transposed direct form II. */
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;
    };

    double sampleRate = 48000.0;
    bool hasSettings = false;
    DetectorSettings settings { -60.0f, 0.0f, 30.0f, 20.0f, 20000.0f };

    Biquad lowCut;                    // high-pass stage
    Biquad highCut;                   // low-pass stage
    bool lowCutActive = false;        // stages at their extreme setting are bypassed
    bool highCutActive = false;

    double thresholdLinear = 0.0;
    int holdoffSamples = 0;

    double fastAttack = 0.0, fastRelease = 0.0;   // one-pole coefficients, set by prepareDetector
    double slowAttack = 0.0, slowRelease = 0.0;
    double fast = 0.0, slow = 0.0;                // follower states

    bool armed = true;
    int holdoffRemaining = 0;
};

/** Sets the sample rate and clears state. Not called from the audio thread. */
void prepareDetector (Detector& detector, double sampleRate);

/** Clears followers, filters and the holdoff timer. Real-time safe. */
void resetDetector (Detector& detector);

/** Applies settings; call once per block before ticking. Real-time safe. */
void configureDetector (Detector& detector, const DetectorSettings& settings);

/** Advances the detector by one sample of mono key signal. Real-time safe. */
DetectorOutput tickDetector (Detector& detector, float keyMono);

} // namespace ratchet
