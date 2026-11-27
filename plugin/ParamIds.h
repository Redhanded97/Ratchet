#pragma once

// Parameter IDs. These are permanent: saved projects and automation lanes
// depend on them. Shared by the parameter layout, the processor and the editor.

namespace paramid
{

inline constexpr const char* division     = "division";
inline constexpr const char* gate         = "gate";
inline constexpr const char* slice        = "slice";         // note value, used when sync is on
inline constexpr const char* sliceMs      = "sliceMs";       // milliseconds, used when sync is off
inline constexpr const char* sync         = "sync";
inline constexpr const char* repeats      = "repeats";
inline constexpr const char* curve        = "curve";
inline constexpr const char* gateLength   = "gateLength";
inline constexpr const char* decay        = "decay";
inline constexpr const char* pitchStep    = "pitchStep";
inline constexpr const char* scan         = "scan";
inline constexpr const char* reverse      = "reverse";
inline constexpr const char* capture      = "capture";
inline constexpr const char* smooth       = "smooth";
inline constexpr const char* swing        = "swing";
inline constexpr const char* mode         = "mode";
inline constexpr const char* snapKey      = "snapKey";
inline constexpr const char* snapScale    = "snapScale";

inline constexpr const char* grainSize    = "grainSize";
inline constexpr const char* density      = "density";
inline constexpr const char* spray        = "spray";
inline constexpr const char* pitchScatter = "pitchScatter";
inline constexpr const char* window       = "window";
inline constexpr const char* spread       = "spread";

inline constexpr const char* scMode       = "scMode";
inline constexpr const char* scThreshold  = "scThreshold";
inline constexpr const char* scSens       = "scSens";
inline constexpr const char* scHoldoff    = "scHoldoff";
inline constexpr const char* scLowCut     = "scLowCut";
inline constexpr const char* scHighCut    = "scHighCut";
inline constexpr const char* scQuantise   = "scQuantise";
inline constexpr const char* scListen     = "scListen";

inline constexpr const char* midiQuantise = "midiQuantise";

inline constexpr const char* modTarget1   = "modTarget1";
inline constexpr const char* modDepth1    = "modDepth1";
inline constexpr const char* modTarget2   = "modTarget2";
inline constexpr const char* modDepth2    = "modDepth2";

inline constexpr const char* crushBits    = "crushBits";
inline constexpr const char* crushRate    = "crushRate";
inline constexpr const char* filterType   = "filterType";
inline constexpr const char* filterStart  = "filterStart";
inline constexpr const char* filterEnd    = "filterEnd";
inline constexpr const char* tapeStop     = "tapeStop";
inline constexpr const char* scatter      = "scatter";
inline constexpr const char* feedback     = "feedback";
inline constexpr const char* seed         = "seed";
inline constexpr const char* hold         = "hold";
inline constexpr const char* mix          = "mix";
inline constexpr const char* bypass       = "bypass";

} // namespace paramid
