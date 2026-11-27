# Ratchet — VST3 Glitch FX Implementation Design

Nov 13, 2026 · @Matt Skalicky

Ratchet is a tempo-locked buffer-repeat effect: it records incoming audio into a ring buffer and replays slices of it as accelerating, pitched or granular repeats. Repeats fire from the host grid, a step pattern, MIDI notes or a sidechain signal. Build it in C++20 on JUCE 8 as a VST3-only target for Windows 11 x64.

## At a glance

&#91;embedded content: signal path · 3 inputs, 7 processing blocks\]

The dry signal bypasses the engine and meets the wet path at the mixer. In Capture mode the ring buffer records the sidechain instead of the main input.

## Toolchain and project setup

Use JUCE 9 with CMake and MSVC. JUCE wraps the VST3 SDK, the sidechain bus and the host transport, so the work that remains is the DSP.

| Item | Choice | Note |
| --- | --- | --- |
| Framework | JUCE 9.0.x (9.0.5 released 2 Nov 2026) | AGPLv3, or the JUCE licence: Starter tier is free up to US$20,000 revenue |
| Format | VST3 only | The VST3 SDK is MIT-licensed since 3.8: no fee, no agreement to sign |
| Compiler | Visual Studio 2022 or later, x64, C++20 | JUCE's floor is VS 2019 and C++17 |
| Build | CMake `juce_add_plugin`, `FORMATS VST3` | `IS_SYNTH FALSE`, `NEEDS_MIDI_INPUT TRUE`, `VST3_CATEGORIES Fx` |
| Code layout | `ratchet_dsp` static library, plug-in target, test target | The engine has no GUI dependency, so tests feed it WAV files headless |
| Validation | pluginval at strictness 10 after every build | Catches bus, state and threading faults before Sonar does |
| Install | `C:\Program Files\Common Files\VST3\Ratchet.vst3` | While developing, add the build folder to Sonar's VST scan paths instead (no admin rights needed) |

The bus layout is one main stereo pair in and out plus an optional sidechain input. Declaring the sidechain as a second input bus is what makes JUCE expose it to the host as a VST3 aux bus.

```cpp
RatchetProcessor::RatchetProcessor()
  : AudioProcessor (BusesProperties()
      .withInput  ("Input",     juce::AudioChannelSet::stereo(), true)
      .withOutput ("Output",    juce::AudioChannelSet::stereo(), true)
      .withInput  ("Sidechain", juce::AudioChannelSet::stereo(), false)) {}

bool RatchetProcessor::isBusesLayoutSupported (const BusesLayout& l) const
{
    const auto main = l.getMainInputChannelSet();
    if (main != l.getMainOutputChannelSet()) return false;
    if (main != juce::AudioChannelSet::mono()
     && main != juce::AudioChannelSet::stereo()) return false;

    const auto sc = l.getChannelSet (true, 1);
    return sc.isDisabled()
        || sc == juce::AudioChannelSet::mono()
        || sc == juce::AudioChannelSet::stereo();
}
```

The plug-in reports zero latency. It only ever replays audio it has already received, so it needs no lookahead.

## Tempo sync

Every block, the engine re-derives its position from the host's PPQ value and splits the block at each grid line. Every repeat therefore starts on the exact sample, at any buffer size.

1. Read `getPlayHead()->getPosition()` for BPM, PPQ position, last bar start, time signature and the playing flag. Each field is optional, so fall back to the last known value.
2. Convert the block to a PPQ span using `samplesPerQuarter = sampleRate * 60 / bpm`.
3. Find each grid line inside that span and convert it to a sample offset.
4. Render in sub-blocks split at those offsets, firing the pattern step at each one.

```cpp
const double spq      = sampleRate * 60.0 / bpm;
const double ppqStart = hostPpq;                       // start of this block
const double ppqEnd   = ppqStart + numSamples / spq;
const double grid     = divisionInQuarters;            // 1/16 = 0.25
const double barLen   = timeSigNum * 4.0 / timeSigDen; // in quarter notes

for (auto i = (int64_t) std::ceil (ppqStart / grid); i * grid < ppqEnd; ++i)
{
    const double k        = i * grid;
    const int    offset   = (int) std::llround ((k - ppqStart) * spq);
    const double barPhase = std::fmod (k - ppqOfLastBarStart, barLen);
    const int    step     = (int) std::llround (barPhase / grid) % patternLength;
    events.push ({ offset, step });
}
```

Slice length in quarter notes is `4 / denominator`, from 1/1 down to 1/128, times 1.5 for dotted or 2/3 for triplet.

- **Drift:** never accumulate a private clock while the host plays. Host PPQ is the truth at the top of every block.
- **Jumps and loops:** if a block's PPQ differs from the predicted value by more than one sample, treat it as a jump. Fade active voices over 3 ms and restart the pattern from the new bar phase.
- **Tempo changes:** an event's lengths are fixed in samples when it fires. The next event picks up the new tempo.
- **Transport stopped:** free-run an internal PPQ counter at the last host tempo, so live input can still be ratcheted. The pattern restarts at step 0 on play.
- **Swing:** delay every second grid line by up to a third of a step, which is full triplet feel.
- **Odd metres:** the pattern wraps on the bar, so 7/8 or 5/4 stay aligned.

## Capture buffer and ratchet engine

A ratchet event takes one slice from an always-recording ring buffer and plays it N times across a gate window. Each play is a short-lived voice with its own rate, gain and fade.

**Ring buffer.** Stereo float, recording continuously unless Hold is on. Size it for 8 quarter notes at 30 BPM (16 s), rounded up to a power of two so wrapping is a bit-mask. That is 1,048,576 samples at 48 kHz and 4,194,304 at 192 kHz (32 MiB for stereo). Allocate it in `prepareToPlay`. Track positions as a 64-bit running sample count and mask on access.

**Capture modes.**

| Mode | Slice taken from | Result |
| --- | --- | --- |
| Retro | The slice that ended at the trigger | Stutter starts instantly, repeating what was just heard |
| Live | The slice that starts at the trigger | First hit is the live input; later hits repeat it, as in a classic beat repeat |

**Hit timing.** For a gate window of `S` samples and `N` repeats, hit `i` starts at `S × (i/N)^γ`. γ = 1 spaces hits evenly, γ < 1 accelerates and γ > 1 decelerates. The Curve control (-1 to +1) maps to `γ = 4^(-curve)`. Each hit sounds for its own interval, so an accelerating event shortens its slices as it goes. At 32 or 64 repeats the tail of the event crosses into audio-rate buzz.

```cpp
struct Voice
{
    double readPos;   // running sample index into the capture stream
    double rate;      // 1 = original pitch, negative = reverse
    int    length;    // hit length in samples
    int    age;       // samples played so far
    float  gain, panL, panR;
    bool   active;
};

void Engine::fire (int64_t now, const StepParams& p)
{
    const double S = p.gateQuarters  * spq;     // whole event
    const double L = p.sliceQuarters * spq;     // one slice
    const auto sliceStart = p.retro ? now - (int64_t) L : now;

    for (int i = 0; i < p.repeats; ++i)
    {
        const double t0 = S * std::pow ((double)  i      / p.repeats, p.gamma);
        const double t1 = S * std::pow ((double) (i + 1) / p.repeats, p.gamma);
        const double rate = std::exp2 (i * p.pitchStep / 12.0)
                          * (p.reverse ? -1.0 : 1.0);

        hits.push ({ now + (int64_t) t0,                 // start time
                     (int) ((t1 - t0) * p.gateLength),   // sounding length
                     sliceStart + (p.reverse ? L : 0.0) + i * p.scan * L,
                     rate,
                     std::pow (p.decay, (float) i) });   // gain
    }
}
```

- **Reading:** 4-point Hermite interpolation at fractional positions, with `readPos` advancing by `rate`. A voice wraps inside its slice and never reads within 4 samples of the write head.
- **Order:** write the input to the ring first, then render voices. A Live-mode first hit then reads the sample just written, with zero delay.
- **De-click:** every hit gets a raised-cosine fade in and out, the shorter of the Smooth setting and 25% of the hit. The dry signal crossfades out and back with the same ramp.
- **Per-hit shaping:** gain is `decay^i`, pitch moves by Pitch Step semitones per hit, pan alternates by Spread, and the slice start advances by Scan per hit.
- **Voices:** a fixed pool of 32. Sequential hits need two for their overlap; grains use the rest. When the pool is full, steal the oldest with a 1 ms fade.
- **Mix:** `out = dry × dryGain + wet × mix`. At 100% the event replaces the dry signal for its duration.

## Granularity

One Granularity control runs the slice length from a full bar down to 1 ms. That range carries the effect through three regimes: rhythm, pitched buzz and grain cloud.

| Regime | Slice length | Heard as | Engine behaviour |
| --- | --- | --- | --- |
| Rhythm | 1 bar down to about 50 ms | Distinct repeats | Sequential hits |
| Buzz | 50 ms down to 1 ms | A tone at `sampleRate / sliceLength` (20 Hz to 1 kHz) | Sequential hits, optional Pitch Snap |
| Cloud | 5 to 200 ms grains, overlapped | Texture, smear, freeze | Overlapping grains drawn from the slice |

Slice length is set in note values (1/1 to 1/128) or in milliseconds (1 to 500), switched by a Sync toggle.

**Pitch Snap.** In the buzz regime the slice length is the pitch. Snap quantises it to the nearest note of a chosen key and scale using `L = sampleRate / f(note)`. A1 at 55 Hz gives 18.18 ms, or 872.7 samples at 48 kHz. The loop length is fractional; the double-precision read position handles that without rounding to whole samples, so the buzz stays in tune.

**Grain mode.** The event spawns overlapping grains from inside the slice instead of playing sequential hits.

| Control | Range | Effect |
| --- | --- | --- |
| Size | 5 to 200 ms | Grain length |
| Density | 1 to 8 × overlap | Spawn interval is size / density |
| Spray | 0 to 100% | Random start offset within the slice |
| Pitch scatter | 0 to 12 semitones | Random rate per grain, optionally scale-quantised |
| Reverse chance | 0 to 100% | Share of grains read backwards |
| Window | Hann, Tukey, Pluck, Swell | Grain envelope. Pluck is an exponential decay; Swell is its mirror |
| Spread | 0 to 100% | Random pan per grain |

Each window shape is a 1,024-point lookup table read with linear interpolation. Scale grain output by `1 / sqrt(density)` so loudness holds as overlap rises. Hold plus grain mode gives a granular freeze of the last slice.

## Sidechain

The sidechain input feeds a detector with two outputs, a continuous envelope and sample-accurate onsets. Five modes use them.

```cpp
auto mainIO = getBusBuffer (buffer, true, 0);
const auto* scBus = getBus (true, 1);
const bool hasKey = scBus != nullptr && scBus->isEnabled()
                 && scBus->getNumberOfChannels() > 0;
auto key = hasKey ? getBusBuffer (buffer, true, 1) : mainIO;   // else self-key
```

**Detector.**

1. Sum the key to mono. With no sidechain connected, key from the main input, so transient triggering works without routing.
2. Filter it with adjustable low and high cuts (20 Hz to 20 kHz) to isolate a kick or a hat.
3. Run two peak followers: fast (0.5 ms attack, 20 ms release) and slow (20 ms attack, 200 ms release).
4. Envelope output: the fast follower, mapped through Threshold and Range to 0–1.
5. Onset output: fires when `fast > slow × (1 + sensitivity)` and fast is above Threshold. It re-arms when fast falls below slow, with a 30 to 500 ms holdoff.

Onsets go into the same event queue as grid triggers, at their exact sample offset.

| Mode | Uses | What it does | Example |
| --- | --- | --- | --- |
| Trigger | Onsets | Each onset fires a ratchet event, optionally quantised to the next 1/16 or 1/32 | Kick-triggered stutters on a pad |
| Gate | Envelope | Grid events fire only while the key is above Threshold | Ratchets only where the snare plays |
| Duck | Envelope | Grid events are suppressed while the key is above Threshold, and the wet level dips with it | Stutters fill the gaps between kicks |
| Modulate | Envelope | Drives up to two targets: repeats, slice length, mix, filter cutoff or crush | A louder key gives a faster ratchet |
| Capture | Key audio | The ring buffer records the sidechain instead of the main input | Drum-bus stutters injected into a vocal track |

A Key Listen button sends the filtered key to the output for setup.

**In Sonar.** [Sonar has supported plug-in sidechaining for VST since version 7](https://noelborthwick.com/?p=1494). The plug-in's Sidechain input appears as a destination for another track's output or send. Cakewalk's Noel Borthwick has noted that [a plug-in which does not follow the VST3 spec for exposing sidechains](https://discuss.cakewalk.com/topic/89081-configuring-korgs-microkorg-vst-for-vocoder-mode-anyone-have-success-in-sonar) fails there. Use the standard aux bus shown under Toolchain and nothing custom.

## Glitch extras

These additions turn a tempo-synced repeater into a glitch instrument. Each one rides on the existing event and voice model, so none needs a new signal path.

| Feature | What it does | Implementation |
| --- | --- | --- |
| Step pattern | 1 to 32 steps, each holding on/off, repeats, slice, pitch, reverse and chance | An array of plain structs read at each grid event. A 3+3+2 accent across eight steps makes a good first preset |
| Chance | Probability per step, and for reverse and scatter | PRNG seeded from bar number, step index and a user Seed, so every pass and every bounce is identical |
| Reverse | Hits read backwards | Negative `rate`, starting at the slice end |
| Pitch ramp | Hits step up or down in semitones | `rate = 2^(i × step / 12)`, already in `fire()` |
| Tape stop | Playback slows to a halt across the event | Multiply `rate` by a curve falling from 1 to 0. Invert it for a tape start |
| Crush | Bit depth 16 down to 2 and sample-rate hold ÷1 to ÷64, ramped across the event | Quantise and sample-hold on the wet path only |
| Filter sweep | Low-, high- or band-pass cutoff glides from Start to End across the event | One `juce::dsp::StateVariableTPTFilter` per channel on the wet path |
| Scatter | Each hit takes its slice from a random earlier grid position in the last bar | Offset `sliceStart` by a whole number of grid steps |
| Feedback | Wet output is written back into the ring at 0 to 90% | Repeats of repeats; each generation picks up crush and filter again |
| Hold | Momentary freeze of the write head | Voices keep reading the frozen slice |
| MIDI performance | Held notes fire events: the key picks the slice division, velocity sets the wet level, release fades out. Mod wheel moves Granularity | Note-ons enter the event queue at their sample offset |
| Output safety | Soft clipper on the output | Overlapping grains can sum past full scale |

## MIDI routing

A MIDI track routed to the plug-in places each glitch as a note. The note start fires the event, the note length sets its duration, and pitch and velocity choose the sound. This is the main way to use Ratchet at specific points in a song.

**In Sonar.**

1. Insert Ratchet in the FX rack of the audio track you want to glitch.
2. Open the VST3 drop-down in the plug-in window header and turn on [Enable MIDI Input](https://discuss.cakewalk.com/topic/48811-route-midi-track-to-an-audio-plugin-waves-harmony-on-audio-track). Ratchet then appears in MIDI track output lists.
3. Insert a MIDI track and set its output to Ratchet.
4. Draw notes where you want glitches. To play them live from a keyboard, [turn on Input Echo](https://discuss.cakewalk.com/topic/45814-sending-midi-to-a-vst-effect-in-real-time) on the MIDI track.

**In the plug-in.** `NEEDS_MIDI_INPUT TRUE` gives the VST3 an event input. Each message arrives with its sample position inside the block, so it goes straight into the event queue and fires sample-accurately.

```cpp
for (const auto meta : midi)
{
    const auto msg = meta.getMessage();

    if (msg.isNoteOn())
        events.push ({ meta.samplePosition, Event::noteOn,
                       msg.getNoteNumber(), msg.getFloatVelocity() });
    else if (msg.isNoteOff())
        events.push ({ meta.samplePosition, Event::noteOff,
                       msg.getNoteNumber(), 0.0f });
    else if (msg.isController())
        handleController (msg.getControllerNumber(), msg.getControllerValue());
    else if (msg.isPitchWheel())
        handlePitchBend (msg.getPitchWheelValue());
}
midi.clear();   // an effect passes no MIDI on
```

**Note map.** Notes are given as MIDI numbers because note names depend on the host's octave setting.

| Notes | Zone | While held |
| --- | --- | --- |
| 24, 26, 28 | Modifiers | Hold, Reverse, Tape stop |
| 36 to 47, white keys | Slice, straight | Loops a slice of 1/2, 1/4, 1/8, 1/16, 1/32, 1/64 or 1/128 |
| 36 to 47, black keys | Slice, triplet | Loops a slice of 1/4T, 1/8T, 1/16T, 1/32T or 1/64T |
| 48 to 63 | Presets | Fires preset 1 to 16 of the current bank without changing the panel, re-firing every gate length |

**Behaviour.**

- **Duration:** a slice key loops its slice until note-off. Release fades over the Smooth time and the dry signal returns.
- **Velocity:** sets the wet level of that event, scaled by `mix`.
- **Priority:** the newest note wins. Releasing it returns to any note still held.
- **Pattern:** a held note overrides the step pattern. With an empty pattern (the MIDI Keys preset) the plug-in stays dry until a note arrives.
- **Quantise:** `midiQuantise` delays a note-on to the next 1/32 or 1/16 for live playing. Leave it off for notes drawn on the grid.
- **Controllers:** mod wheel (CC1) moves Granularity, pitch bend shifts repeats by up to 12 semitones, sustain (CC64) engages Hold. All channels are accepted.
- **Capture:** in Retro mode, put the note where the repeats should begin. In Live mode, put it at the start of the audio to grab.

## Parameters

All parameters live in one `juce::AudioProcessorValueTreeState`, so every one is automatable in Sonar. Treat the IDs as permanent: saved projects and automation lanes depend on them.

| ID | Range | Default | Controls |
| --- | --- | --- | --- |
| `division` | 1/1 to 1/128, straight, dotted, triplet | 1/16 | Trigger grid |
| `gate` | 1/16 to 4 quarter notes | 1/4 | Length of one event |
| `slice` | 1/1 to 1/128, or 1 to 500 ms | 1/16 | Granularity |
| `sync` | On, Off | On | Slice in note values or milliseconds |
| `repeats` | 1 to 64 | 4 | Hits per event |
| `curve` | -1 to +1 | 0 | Decelerate to accelerate |
| `gateLength` | 5 to 100% | 100% | Sounding share of each hit |
| `decay` | 0 to 100% | 0% | Level drop per hit |
| `pitchStep` | -12 to +12 semitones | 0 | Pitch change per hit |
| `scan` | -100 to +100% | 0% | Slice start movement per hit |
| `reverse` | 0 to 100% | 0% | Chance a hit plays backwards |
| `capture` | Retro, Live | Retro | Which slice is taken |
| `smooth` | 0.5 to 20 ms | 3 ms | Fade length |
| `swing` | 0 to 100% | 0% | Grid swing |
| `mode` | Hits, Grains | Hits | Engine mode |
| `snapKey`, `snapScale` | Off, 12 keys; 8 scales | Off | Pitch Snap |
| `grainSize`, `density`, `spray`, `pitchScatter`, `window`, `spread` | See Granularity | 40 ms, 2×, 0%, 0, Hann, 0% | Grain mode |
| `scMode` | Off, Trigger, Gate, Duck, Modulate, Capture | Off | Sidechain mode |
| `scThreshold` | -60 to 0 dB | -24 dB | Detector threshold |
| `scSens` | 0 to 100% | 50% | Onset sensitivity |
| `scHoldoff` | 30 to 500 ms | 60 ms | Minimum gap between onsets |
| `scLowCut`, `scHighCut` | 20 Hz to 20 kHz | 20 Hz, 20 kHz | Key filter |
| `scQuantise` | Off, 1/32, 1/16 | Off | Snap onsets to the grid |
| midiQuantise | Off, 1/32, 1/16 | Off | Snap MIDI note-ons to the grid |
| `modTarget1`, `modDepth1` (and 2) | 5 targets; -100 to +100% | None, 0% | Envelope modulation |
| `crushBits`, `crushRate` | 16 to 2 bits; ÷1 to ÷64 | 16, ÷1 | Crush at event end |
| `filterType`, `filterStart`, `filterEnd` | LP, HP, BP; 20 Hz to 20 kHz | Off | Filter sweep |
| `tapeStop` | 0 to 100% | 0% | Slow-down depth across the event |
| `scatter` | 0 to 100% | 0% | Chance of a random slice position |
| `feedback` | 0 to 90% | 0% | Wet signal fed back to the ring |
| `seed` | 0 to 999 | 0 | Random sequence |
| `hold` | On, Off | Off | Freeze the write head |
| `mix` | 0 to 100% | 100% | Wet level during events |
| `bypass` | On, Off | Off | Host bypass, crossfaded |

Continuous parameters are smoothed over 20 ms. Discrete ones (division, repeats, mode) are latched when an event fires and never change mid-hit. The step pattern is not a set of parameters; it is saved in the plug-in state (see below).

## Factory presets (requirement)

Ratchet must ship with a factory bank of 16 presets that covers every engine mode and every sidechain mode. A new user should get a usable glitch from each one without touching a control.

| Preset | Group | Key settings | Result |
| --- | --- | --- | --- |
| Init | Basic | All defaults; 16-step pattern with step 13 on | Beat 4 of each bar repeats in sixteenths |
| Bar-End Fill | Basic | Step 13 on, gate 1/4, repeats 8, curve +0.6 | Accelerating roll into the next bar |
| Tresillo | Basic | 8-step pattern with steps 1, 4, 7 on (3+3+2), repeats 2, decay 30% | Syncopated double hits |
| Bouncing Ball | Shaped | Gate 1/2, repeats 12, curve +0.8, decay 15% | Repeats speed up and die away |
| Tape Stop | Shaped | Step 15 on, gate 1/8, repeats 1, tape stop 100% | Audio slows to a halt before the bar line |
| Riser | Shaped | Gate 4 quarters, repeats 16, curve +0.5, pitch step +1, high-pass sweep 200 Hz to 4 kHz | Rising build over one bar |
| Reverse Echo | Shaped | Steps 5 and 13 on, repeats 3, reverse 100%, decay 40% | Backwards repeats on beats 2 and 4 |
| Zipper | Buzz | Gate 1/4, repeats 64, curve +1 | Stutter that accelerates into a buzz |
| Tuned Buzz | Buzz | Sync off, slice 18 ms, repeats 32, Pitch Snap to A minor pentatonic | Pitched buzz that stays in key |
| Grain Cloud | Grain | Grain mode, size 60 ms, density 4×, spray 60%, spread 80%, gate 4 quarters | Wide smeared texture of the last bar |
| Frozen Shimmer | Grain | Grain mode, size 120 ms, density 6×, pitch scatter 12, reverse chance 50%, Swell window | Octave-scattered pad; engage Hold to sustain it |
| Kick Chaser | Sidechain | Trigger mode, key high cut 150 Hz, quantise 1/16, slice 1/32, repeats 3 | A short stutter after every kick |
| Gap Filler | Sidechain | Duck mode, all 16 steps on, repeats 2 | Stutters only between key hits |
| Drum Injector | Sidechain | Capture mode, steps 4, 8, 12, 16 on, slice 1/32, repeats 4 | Ratchets of the keyed track dropped into this one |
| Broken Shuffle | Destruction | All 16 steps on at 60% chance, scatter 100%, reverse 25%, crush 6 bits ÷8, feedback 40% | Reshuffled, degraded beat |
| MIDI Keys | Performance | Empty pattern, mix 100% | Silent until notes are held; each key picks a slice division |

**Rules.**

- **Format:** a preset stores every parameter and the step pattern in the same versioned format as project state. One loader serves both.
- **Factory bank:** embedded in the binary and read-only. Init equals the parameter defaults.
- **User presets:** saved as files under `%APPDATA%\Ratchet\Presets`, with Save, Save As and Delete in the editor.
- **Tempo-relative:** factory presets use note values, so each works from 60 to 180 BPM. Tuned Buzz is the one exception.
- **Sidechain presets:** each must self-key when nothing is routed, so it still sounds when auditioned.
- **Loading:** a preset change fades active voices over 10 ms and applies at the next event. It never changes `bypass`.
- **Host access:** report the bank through `getNumPrograms()` and `setCurrentProgram()` too, so hosts that list plug-in programs can step through it.

**Acceptance.** Each factory preset loads under pluginval, survives a save and reload unchanged, bounces identically twice, and keeps the output under full scale with a -6 dBFS input.

## Real-time safety and state

The audio callback allocates nothing, takes no locks and does no I/O. Everything it touches is sized in `prepareToPlay`.

- **Memory:** the ring buffer, voice pool, 64-entry event queue and window tables are allocated in `prepareToPlay`, and again there on any sample-rate change.
- **Block size:** never assume it. Hosts send short or variable blocks around automation and loop points; sub-block rendering already copes.
- **Denormals:** `juce::ScopedNoDenormals` at the top of `processBlock`.
- **Parameters:** read each atomic value once per block, then smooth or latch as described above.
- **Pattern hand-off:** the editor pushes a complete copy of the `Pattern` struct into a small single-producer, single-consumer FIFO. The audio thread pops the newest copy at the start of a block.
- **Display data:** the audio thread pushes hit markers and decimated peaks into a second FIFO. The editor polls it at 30 Hz to draw the buffer and the active slice.
- **State:** `getStateInformation` writes the parameter tree, the pattern and a `stateVersion` attribute. `setStateInformation` migrates older versions.
- **Bypass:** expose `bypass` through `getBypassParameter()`, crossfade over 10 ms, and keep the ring recording so un-bypassing is seamless.
- **Determinism:** no wall-clock time and no unseeded randomness. Every random draw is a hash of seed, bar, step and hit index, so an offline bounce matches real-time playback sample for sample.

## Build order and tests

Build in eight phases, each ending in something audible in Sonar and a test that proves it. Phases 1 to 3 give a usable ratchet; everything after adds character.

| Phase | Build | Done when |
| --- | --- | --- |
| 1 | Skeleton: CMake project, buses, parameters, pass-through | pluginval passes at strictness 10; it loads in Sonar and the sidechain input shows as a routing destination and a MIDI track can target the plug-in |
| 2 | Clock and basic ratchet: host sync, grid events, Retro capture, fixed repeats, fades | A rendered click track ratchets with onsets within 1 sample of the grid; a sine input produces no clicks; mix 0% nulls against dry |
| 3 | Shaping: Curve, Live capture, gate length, decay, pitch, reverse, scan | Tempo changes and loop jumps are click-free |
| 4 | Sidechain: detector and the five modes | A kick on another track fires events; self-keying works when nothing is routed |
| 5 | Granularity: millisecond mode, Pitch Snap, grain mode | Buzz pitch measures within 5 cents of the snapped note |
| 6 | Step pattern, chance, MIDI performance | Two bounces of the same region are bit-identical |
| 7 | Crush, filter sweep, tape stop, scatter, feedback, soft clip | Feedback at 90% stays under full scale |
| 8 | Editor, presets, state versioning | A saved project reopens with every control and the pattern restored; all 16 factory presets pass their acceptance checks |

The editor needs four things: a preset bar with previous, next and save, a waveform strip of the ring buffer with the active slice highlighted, a 32-step pattern row, and panels for Ratchet, Grain and Sidechain.

**Test matrix.** Run the `ratchet_dsp` unit tests (Catch2) headless, then check in Sonar across:

- Sample rates 44.1 to 192 kHz and buffer sizes 32 to 2,048
- Tempos 30 to 300 BPM, including a mid-song tempo change
- Transport stop, start, loop and scrub
- Offline bounce against real-time playback
- 4/4 and an odd metre such as 7/8
- Mono and stereo tracks, with and without a sidechain routed

## Open decisions

- [ ] **Language:** this design assumes C++ on JUCE. Say if you would rather weigh Rust (nih-plug) or iPlug2 before starting.
- [ ] **Licence:** closed source on the free JUCE Starter tier, or open source under AGPLv3?
- [ ] **Audience:** personal tool or public release? A release adds an installer and code signing.
- [ ] **MIDI into an effect:** the Sonar steps are now under MIDI routing. Check them on your Sonar version in phase 1, since phase 6 depends on them.
- [ ] **Limits:** slice and event length are capped at 4 quarter notes. Raise the cap if you want multi-bar repeats; memory grows in step.
- [ ] **Name:** Ratchet is a working title.

## Sources

- [VST 3 licence (Steinberg developer portal)](https://steinbergmedia.github.io/vst3_dev_portal/pages/VST+3+Licensing/VST3+License): MIT since 3.8, no fees or agreements
- [JUCE releases (GitHub)](https://github.com/juce-framework/JUCE/releases): 9.0.5 is the latest release
- [JUCE README](https://github.com/juce-framework/JUCE/blob/master/README.md): build requirements and dual licensing
- [JUCE 9: no pricing or EULA changes](https://forum.juce.com/t/juce-9-no-pricing-or-eula-changes/69000): JUCE 8 tiers carry over
- [JUCE 8 licence tiers](https://forum.juce.com/t/amendments-to-the-juce-end-user-licence-agreement-for-juce-8/61265): Starter is free up to US$20,000
- [The Fine Print III: Sidechaining in SONAR](https://noelborthwick.com/?p=1494): VST sidechain support since SONAR 7
- [Cakewalk forum: VST3 sidechain exposure](https://discuss.cakewalk.com/topic/89081-configuring-korgs-microkorg-vst-for-vocoder-mode-anyone-have-success-in-sonar): plug-ins must follow the VST3 spec

The DSP design itself (clock, engine, detector, grain model) is original to this document and has not been built or measured yet.
