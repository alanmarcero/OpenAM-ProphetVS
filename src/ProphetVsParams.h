#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>

namespace pvsparams {

enum class ParamId : uint16_t {
    // Oscillators A-D (12)
    OscAWave = 0,
    OscBWave,
    OscCWave,
    OscDWave,
    OscACoarse,
    OscBCoarse,
    OscCCoarse,
    OscDCoarse,
    OscAFine,
    OscBFine,
    OscCFine,
    OscDFine,
    // CEM3379 Filter (3)
    FilterCutoff,
    FilterRes,
    FilterEnvAmt,
    // LFO 1 & 2 (4)
    Lfo1Shape,
    Lfo2Shape,
    Lfo1Rate,
    Lfo2Rate,
    // Amp Envelope (11)
    AmpRate1,
    AmpRate2,
    AmpRate3,
    AmpRate4,
    AmpRate4A,
    AmpLevel0,
    AmpLevel1,
    AmpLevel2,
    AmpLevel3,
    AmpLoop,
    AmpRepeat,
    // Filter Envelope (12)
    FilRate1,
    FilRate2,
    FilRate3,
    FilRate4,
    FilRate4A,
    FilLevel0,
    FilLevel1,
    FilLevel2,
    FilLevel3,
    FilLevel4,
    FilLoop,
    FilRepeat,
    // Mix Envelope (17)
    MixRate1,
    MixRate2,
    MixRate3,
    MixRate4,
    MixRate4A,
    MixX0,
    MixX1,
    MixX2,
    MixX3,
    MixX4,
    MixY0,
    MixY1,
    MixY2,
    MixY3,
    MixY4,
    MixLoop,
    MixRepeat,
    // Keyboard & Double Mode (5)
    KbMode,
    SplitPoint,
    LinkProgram,
    DoubleDetune,
    DoubleDelay,
    // Voice Control & BBD Chorus (6)
    UnisonDetune,
    Glide,
    ChorusMode,
    ChorusRate,
    ChorusDepth,
    ProgramVol,
    // Voice Pan 1-8 (8)
    VoicePan1,
    VoicePan2,
    VoicePan3,
    VoicePan4,
    VoicePan5,
    VoicePan6,
    VoicePan7,
    VoicePan8,
    // Arpeggiator (10)
    ArpRate,
    ArpMode,
    ArpScan,
    ArpOctaves,
    ArpRepeats,
    ArpSplit,
    ArpVoicing,
    ArpVelocity,
    ArpLayer,
    ArpRest,
    // Mod Matrix Amounts (6)
    ModAmtLfo1,
    ModAmtLfo2,
    ModAmtPressure,
    ModAmtVelocity,
    ModAmtKeyboard,
    ModAmtFilEnv,
    // Mod Matrix Routing Bits: LFO 1 (10: 0x0100..0x0109)
    ModLfo1FreqA,
    ModLfo1FreqB,
    ModLfo1FreqC,
    ModLfo1FreqD,
    ModLfo1Filter,
    ModLfo1MixX,
    ModLfo1MixY,
    ModLfo1Lfo2Rate,
    ModLfo1Lfo2Amt,
    ModLfo1Pan,
    // Mod Matrix Routing Bits: LFO 2 (10: 0x0110..0x0119)
    ModLfo2FreqA,
    ModLfo2FreqB,
    ModLfo2FreqC,
    ModLfo2FreqD,
    ModLfo2Filter,
    ModLfo2MixX,
    ModLfo2MixY,
    ModLfo2Lfo1Rate,
    ModLfo2Lfo1Amt,
    ModLfo2Pan,
    // Mod Matrix Routing Bits: Pressure (15: 0x0120..0x012E)
    ModPresFreqA,
    ModPresFreqB,
    ModPresFreqC,
    ModPresFreqD,
    ModPresFilter,
    ModPresMixX,
    ModPresMixY,
    ModPresLfo1Rate,
    ModPresLfo1Amt,
    ModPresLfo2Rate,
    ModPresLfo2Amt,
    ModPresAmp,
    ModPresPan,
    ModPresChorusRate,
    ModPresChorusDepth,
    // Mod Matrix Routing Bits: Velocity (5: 0x0130..0x0134)
    ModVelFilter,
    ModVelMixX,
    ModVelMixY,
    ModVelAmp,
    ModVelPan,
    // Mod Matrix Routing Bits: Keyboard (4: 0x0140..0x0143)
    ModKbdFilter,
    ModKbdMixX,
    ModKbdMixY,
    ModKbdPan,
    // Mod Matrix Routing Bits: Filter Env (2: 0x0150..0x0151)
    ModFEnvFreq,
    ModFEnvPan,
    // Mod Matrix Routing Bits: Mod Wheel (3: 0x0160..0x0162)
    ModWhlLfo1Amt,
    ModWhlLfo2Amt,
    ModWhlChorusDepth,

    Count
};

inline constexpr size_t kParamCount = static_cast<size_t>(ParamId::Count); // 94 scalar + 49 mod bits = 143
inline constexpr size_t kScalarParamCount = 94;
inline constexpr size_t kEditBufferBytes = 116; // $C000..$C073 (8 bytes 0x4E..0x55 = Program Name)
inline constexpr uint8_t kMaxValidNrpnLsbMsb0 = 0x65u; // Stock OS r1.2 $5132 has no < 0x66 guard!

enum class ControlKind : uint8_t {
    Knob,
    Toggle,
    Menu
};

enum class ParamFormat : uint8_t {
    Unsigned,
    WaveNum,
    Semitone,
    SignedInt,
    PanSigned,
    MixAxis,
    LfoShape,
    EnvLoop,
    EnvRepeat,
    KbMode,
    SplitNote,
    ChorusMode,
    ArpMode,
    ArpScan,
    ArpSplit,
    ArpOneBased,
    OnOff,
    ArpRate,
    ArpVoicing
};

struct ParamSpec {
    ParamId id;
    const char* apvtsId;
    const char* fullName;
    const char* shortLabel;
    uint16_t nrpn;          // 0x0000..0x0065 or 0x0100..0x0162
    uint8_t workRamOffset;  // $C000 + workRamOffset (0x00..0x73)
    int8_t bitIndex;        // -1 for scalar bytes, 0..7 for mod-matrix bit within workRamOffset
    int minVal;
    int maxVal;
    int defaultVal;
    bool bipolar;
    bool stockNrpnNoOp;     // True for 0x003C SplitPoint & 0x0056 ArpRate (OS r1.2 locret_21A6)
    ControlKind kind;
    ParamFormat fmt;
};

// LFO shape and arp mode, scan and split names match the OS r1.2 LCD tables at ROM $1A6A, $1DE9, $1E08 and $1E3C.
inline constexpr const char* kLfoShapes[5] = { "TRI", "SQR", "SAW", "RAMP", "RND" };
inline constexpr const char* kEnvLoops[7] = { "OFF", "0-3>", "1-3>", "2-3>", "0-3<>", "1-3<>", "2-3<>" };
inline constexpr const char* kEnvRepeats[8] = { "INF", "1", "2", "3", "4", "5", "6", "7" };
inline constexpr const char* kKbModes[3] = { "SNGL", "SPLT", "DBL" };
inline constexpr const char* kChorusModes[4] = { "OFF", "LEFT", "RGHT", "L+R" };
inline constexpr const char* kArpModes[3] = { "NORM", "LATCH", "EXTND" };
inline constexpr const char* kArpScans[6] = { "UP", "DOWN", "UP/DN", "ASGN", "REV", "RND" };
inline constexpr const char* kArpSplits[4] = { "OFF", "RGHT", "LEFT", "DUAL" };

inline const std::array<ParamSpec, kParamCount>& allParams() {
    static constexpr std::array<ParamSpec, kParamCount> kSpecs = {{
        // Oscillators A-D ($C000..$C00B)
        { ParamId::OscAWave,   "oscWaveA",   "Osc A Wave",        "WAV A", 0x0000, 0x00, -1, 0, 127, 33, false, false, ControlKind::Knob, ParamFormat::WaveNum },
        { ParamId::OscBWave,   "oscWaveB",   "Osc B Wave",        "WAV B", 0x0001, 0x01, -1, 0, 127, 48, false, false, ControlKind::Knob, ParamFormat::WaveNum },
        { ParamId::OscCWave,   "oscWaveC",   "Osc C Wave",        "WAV C", 0x0002, 0x02, -1, 0, 127, 64, false, false, ControlKind::Knob, ParamFormat::WaveNum },
        { ParamId::OscDWave,   "oscWaveD",   "Osc D Wave",        "WAV D", 0x0003, 0x03, -1, 0, 127, 82, false, false, ControlKind::Knob, ParamFormat::WaveNum },
        { ParamId::OscACoarse, "oscACoarse", "Osc A Coarse Freq", "CRS A", 0x0004, 0x04, -1, 0,  24,  0, false, false, ControlKind::Knob, ParamFormat::Semitone },
        { ParamId::OscBCoarse, "oscBCoarse", "Osc B Coarse Freq", "CRS B", 0x0005, 0x05, -1, 0,  24,  0, false, false, ControlKind::Knob, ParamFormat::Semitone },
        { ParamId::OscCCoarse, "oscCCoarse", "Osc C Coarse Freq", "CRS C", 0x0006, 0x06, -1, 0,  24,  0, false, false, ControlKind::Knob, ParamFormat::Semitone },
        { ParamId::OscDCoarse, "oscDCoarse", "Osc D Coarse Freq", "CRS D", 0x0007, 0x07, -1, 0,  24,  0, false, false, ControlKind::Knob, ParamFormat::Semitone },
        { ParamId::OscAFine,   "oscAFine",   "Osc A Fine Freq",   "FIN A", 0x0008, 0x08, -1, 0,  99,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::OscBFine,   "oscBFine",   "Osc B Fine Freq",   "FIN B", 0x0009, 0x09, -1, 0,  99,  6, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::OscCFine,   "oscCFine",   "Osc C Fine Freq",   "FIN C", 0x000A, 0x0A, -1, 0,  99,  3, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::OscDFine,   "oscDFine",   "Osc D Fine Freq",   "FIN D", 0x000B, 0x0B, -1, 0,  99, 10, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        // Filter ($C00C..$C00E)
        { ParamId::FilterCutoff, "filterCutoff", "Filter Cutoff",     "CUTOFF", 0x000C, 0x0C, -1, 0, 99, 68, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilterRes,    "filterRes",    "Filter Resonance",  "RESON",  0x000D, 0x0D, -1, 0, 99, 26, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilterEnvAmt, "filterEnvAmt", "Filter Env Amount", "ENV",    0x000E, 0x0E, -1, 0, 99, 42, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        // LFO 1 & 2 ($C00F..$C012)
        { ParamId::Lfo1Shape, "lfo1Shape", "LFO 1 Shape", "SHP 1", 0x000F, 0x0F, -1, 0,  4,  0, false, false, ControlKind::Menu, ParamFormat::LfoShape },
        { ParamId::Lfo2Shape, "lfo2Shape", "LFO 2 Shape", "SHP 2", 0x0010, 0x10, -1, 0,  4,  0, false, false, ControlKind::Menu, ParamFormat::LfoShape },
        { ParamId::Lfo1Rate,  "lfo1Rate",  "LFO 1 Rate",  "RT 1",  0x0011, 0x11, -1, 0, 99, 46, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::Lfo2Rate,  "lfo2Rate",  "LFO 2 Rate",  "RT 2",  0x0012, 0x12, -1, 0, 99, 32, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        // Amp Envelope ($C013..$C01D)
        { ParamId::AmpRate1,  "ampRate1",  "Amp Env Rate 1",  "R1",   0x0013, 0x13, -1, 0, 99,  8, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpRate2,  "ampRate2",  "Amp Env Rate 2",  "R2",   0x0014, 0x14, -1, 0, 99, 28, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpRate3,  "ampRate3",  "Amp Env Rate 3",  "R3",   0x0015, 0x15, -1, 0, 99, 42, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpRate4,  "ampRate4",  "Amp Env Rate 4",  "R4",   0x0016, 0x16, -1, 0, 99, 38, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpRate4A, "ampRate4A", "Amp Env Rate 4A", "R4A",  0x0017, 0x17, -1, 0, 99, 50, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpLevel0, "ampLevel0", "Amp Env Level 0", "L0",   0x0018, 0x18, -1, 0, 99,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpLevel1, "ampLevel1", "Amp Env Level 1", "L1",   0x0019, 0x19, -1, 0, 99, 99, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpLevel2, "ampLevel2", "Amp Env Level 2", "L2",   0x001A, 0x1A, -1, 0, 99, 86, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpLevel3, "ampLevel3", "Amp Env Level 3", "L3",   0x001B, 0x1B, -1, 0, 99, 78, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::AmpLoop,   "ampLoop",   "Amp Env Loop",    "LOOP", 0x001C, 0x1C, -1, 0,  6,  0, false, false, ControlKind::Menu, ParamFormat::EnvLoop },
        { ParamId::AmpRepeat, "ampRepeat", "Amp Env Repeat",  "REP",  0x001D, 0x1D, -1, 0,  7,  0, false, false, ControlKind::Menu, ParamFormat::EnvRepeat },
        // Filter Envelope ($C01E..$C029)
        { ParamId::FilRate1,  "filRate1",  "Filter Env Rate 1",  "R1",   0x001E, 0x1E, -1, 0, 99, 14, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilRate2,  "filRate2",  "Filter Env Rate 2",  "R2",   0x001F, 0x1F, -1, 0, 99, 36, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilRate3,  "filRate3",  "Filter Env Rate 3",  "R3",   0x0020, 0x20, -1, 0, 99, 48, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilRate4,  "filRate4",  "Filter Env Rate 4",  "R4",   0x0021, 0x21, -1, 0, 99, 44, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilRate4A, "filRate4A", "Filter Env Rate 4A", "R4A",  0x0022, 0x22, -1, 0, 99, 55, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilLevel0, "filLevel0", "Filter Env Level 0", "L0",   0x0023, 0x23, -1, 0, 99, 20, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilLevel1, "filLevel1", "Filter Env Level 1", "L1",   0x0024, 0x24, -1, 0, 99, 92, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilLevel2, "filLevel2", "Filter Env Level 2", "L2",   0x0025, 0x25, -1, 0, 99, 65, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilLevel3, "filLevel3", "Filter Env Level 3", "L3",   0x0026, 0x26, -1, 0, 99, 48, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilLevel4, "filLevel4", "Filter Env Level 4", "L4",   0x0027, 0x27, -1, 0, 99, 15, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::FilLoop,   "filLoop",   "Filter Env Loop",    "LOOP", 0x0028, 0x28, -1, 0,  6,  0, false, false, ControlKind::Menu, ParamFormat::EnvLoop },
        { ParamId::FilRepeat, "filRepeat", "Filter Env Repeat",  "REP",  0x0029, 0x29, -1, 0,  7,  0, false, false, ControlKind::Menu, ParamFormat::EnvRepeat },
        // Mix Envelope ($C02A..$C03A)
        { ParamId::MixRate1,  "mixRate1",  "Mix Env Rate 1",  "R1",   0x002A, 0x2A, -1,   0, 99,  35, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::MixRate2,  "mixRate2",  "Mix Env Rate 2",  "R2",   0x002B, 0x2B, -1,   0, 99,  48, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::MixRate3,  "mixRate3",  "Mix Env Rate 3",  "R3",   0x002C, 0x2C, -1,   0, 99,  54, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::MixRate4,  "mixRate4",  "Mix Env Rate 4",  "R4",   0x002D, 0x2D, -1,   0, 99,  45, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::MixRate4A, "mixRate4A", "Mix Env Rate 4A", "R4A",  0x002E, 0x2E, -1,   0, 99,  55, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::MixX0,     "mixX0",     "Mix Env Pt 0 X",  "X0",   0x002F, 0x2F, -1, -64, 63, -45, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixX1,     "mixX1",     "Mix Env Pt 1 X",  "X1",   0x0030, 0x30, -1, -64, 63,  48, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixX2,     "mixX2",     "Mix Env Pt 2 X",  "X2",   0x0031, 0x31, -1, -64, 63,  20, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixX3,     "mixX3",     "Mix Env Pt 3 X",  "X3",   0x0032, 0x32, -1, -64, 63, -30, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixX4,     "mixX4",     "Mix Env Pt 4 X",  "X4",   0x0033, 0x33, -1, -64, 63,   0, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixY0,     "mixY0",     "Mix Env Pt 0 Y",  "Y0",   0x0034, 0x34, -1, -64, 63,  40, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixY1,     "mixY1",     "Mix Env Pt 1 Y",  "Y1",   0x0035, 0x35, -1, -64, 63,  30, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixY2,     "mixY2",     "Mix Env Pt 2 Y",  "Y2",   0x0036, 0x36, -1, -64, 63, -45, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixY3,     "mixY3",     "Mix Env Pt 3 Y",  "Y3",   0x0037, 0x37, -1, -64, 63, -20, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixY4,     "mixY4",     "Mix Env Pt 4 Y",  "Y4",   0x0038, 0x38, -1, -64, 63,   0, true,  false, ControlKind::Knob, ParamFormat::MixAxis },
        { ParamId::MixLoop,   "mixLoop",   "Mix Env Loop",    "LOOP", 0x0039, 0x39, -1,   0,  6,   1, false, false, ControlKind::Menu, ParamFormat::EnvLoop },
        { ParamId::MixRepeat, "mixRepeat", "Mix Env Repeat",  "REP",  0x003A, 0x3A, -1,   0,  7,   0, false, false, ControlKind::Menu, ParamFormat::EnvRepeat },
        // Keyboard & Double Mode ($C03B..$C03F)
        { ParamId::KbMode,       "kbMode",       "Keyboard Mode",  "MODE",  0x003B, 0x3B, -1, 0,   2,  0, false, false, ControlKind::Menu, ParamFormat::KbMode },
        { ParamId::SplitPoint,   "splitPoint",   "Split Point",    "SPLIT", 0x003C, 0x3C, -1, 0, 127, 60, false, true,  ControlKind::Knob, ParamFormat::SplitNote },
        { ParamId::LinkProgram,  "linkProgram",  "Link Program",   "LINK",  0x003D, 0x3D, -1, 0,  99,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::DoubleDetune, "doubleDetune", "Double Detune",  "DDET",  0x003E, 0x3E, -1, 0,  31,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::DoubleDelay,  "doubleDelay",  "Double Delay",   "DDLY",  0x003F, 0x3F, -1, 0, 127,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        // Voice Control & Chorus ($C040..$C045)
        { ParamId::UnisonDetune, "unisonDetune", "Unison Detune",  "UNIS",  0x0040, 0x40, -1, 0,  7,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::Glide,        "glide",        "Glide",          "GLIDE", 0x0041, 0x41, -1, 0, 99,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::ChorusMode,   "chorusMode",   "Chorus L/R Mode","CHOR",  0x0042, 0x42, -1, 0,  3,  3, false, false, ControlKind::Menu, ParamFormat::ChorusMode },
        { ParamId::ChorusRate,   "chorusRate",   "Chorus Rate",    "CH RT", 0x0043, 0x43, -1, 0, 99, 26, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::ChorusDepth,  "chorusDepth",  "Chorus Depth",   "CH DP", 0x0044, 0x44, -1, 0, 99, 48, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::ProgramVol,   "programVol",   "Program Volume", "VOL",   0x0045, 0x45, -1, 0, 99, 82, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        // Voice Pan 1-8 ($C046..$C04D)
        { ParamId::VoicePan1, "voicePan1", "Voice 1 Pan", "PAN 1", 0x0046, 0x46, -1, -63, 63, -42, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan2, "voicePan2", "Voice 2 Pan", "PAN 2", 0x0047, 0x47, -1, -63, 63,  42, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan3, "voicePan3", "Voice 3 Pan", "PAN 3", 0x0048, 0x48, -1, -63, 63, -26, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan4, "voicePan4", "Voice 4 Pan", "PAN 4", 0x0049, 0x49, -1, -63, 63,  26, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan5, "voicePan5", "Voice 5 Pan", "PAN 5", 0x004A, 0x4A, -1, -63, 63, -52, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan6, "voicePan6", "Voice 6 Pan", "PAN 6", 0x004B, 0x4B, -1, -63, 63,  52, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan7, "voicePan7", "Voice 7 Pan", "PAN 7", 0x004C, 0x4C, -1, -63, 63, -14, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        { ParamId::VoicePan8, "voicePan8", "Voice 8 Pan", "PAN 8", 0x004D, 0x4D, -1, -63, 63,  14, true, false, ControlKind::Knob, ParamFormat::PanSigned },
        // Arpeggiator ($C056..$C05F; $C04E..$C055 = 8-char Program Name)
        { ParamId::ArpRate,     "arpRate",     "Arpeggiator Rate",     "RATE", 0x0056, 0x56, -1, 0, 99, 70, false, true,  ControlKind::Knob,   ParamFormat::ArpRate },
        { ParamId::ArpMode,     "arpMode",     "Arpeggiator Mode",     "MODE", 0x0057, 0x57, -1, 0,  2,  0, false, false, ControlKind::Menu,   ParamFormat::ArpMode },
        { ParamId::ArpScan,     "arpScan",     "Arpeggiator Scan",     "SCAN", 0x0058, 0x58, -1, 0,  5,  0, false, false, ControlKind::Menu,   ParamFormat::ArpScan },
        { ParamId::ArpOctaves,  "arpOctaves",  "Arpeggiator Octaves",  "OCT",  0x0059, 0x59, -1, 0,  3,  0, false, false, ControlKind::Knob,   ParamFormat::ArpOneBased },
        { ParamId::ArpRepeats,  "arpRepeats",  "Arpeggiator Repeats",  "REP",  0x005A, 0x5A, -1, 0,  3,  0, false, false, ControlKind::Knob,   ParamFormat::ArpOneBased },
        { ParamId::ArpSplit,    "arpSplit",    "Arpeggiator Split",    "SPLT", 0x005B, 0x5B, -1, 0,  3,  0, false, false, ControlKind::Menu,   ParamFormat::ArpSplit },
        { ParamId::ArpVoicing,  "arpVoicing",  "Arpeggiator Voicing",  "VOIC", 0x005C, 0x5C, -1, 0,  1,  1, false, false, ControlKind::Toggle, ParamFormat::ArpVoicing },
        { ParamId::ArpVelocity, "arpVelocity", "Arpeggiator Velocity", "VEL",  0x005D, 0x5D, -1, 0,  1,  1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ArpLayer,    "arpLayer",    "Arpeggiator Layer",    "LAYR", 0x005E, 0x5E, -1, 0,  1,  0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ArpRest,     "arpRest",     "Arpeggiator Rest",     "REST", 0x005F, 0x5F, -1, 0,  1,  0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Mod Matrix Amounts ($C060..$C065)
        { ParamId::ModAmtLfo1,     "modAmtLfo1",     "LFO 1 Mod Amount",      "LFO1", 0x0060, 0x60, -1,   0, 99,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::ModAmtLfo2,     "modAmtLfo2",     "LFO 2 Mod Amount",      "LFO2", 0x0061, 0x61, -1,   0, 99,  0, false, false, ControlKind::Knob, ParamFormat::Unsigned },
        { ParamId::ModAmtPressure, "modAmtPressure", "Pressure Mod Amount",   "PRES", 0x0062, 0x62, -1, -99, 99,  0, true,  false, ControlKind::Knob, ParamFormat::SignedInt },
        { ParamId::ModAmtVelocity, "modAmtVelocity", "Velocity Mod Amount",   "VEL",  0x0063, 0x63, -1, -99, 99, 42, true,  false, ControlKind::Knob, ParamFormat::SignedInt },
        { ParamId::ModAmtKeyboard, "modAmtKeyboard", "Keyboard Mod Amount",   "KBD",  0x0064, 0x64, -1, -99, 99, 36, true,  false, ControlKind::Knob, ParamFormat::SignedInt },
        { ParamId::ModAmtFilEnv,   "modAmtFilEnv",   "Filter Env Mod Amount", "FENV", 0x0065, 0x65, -1, -99, 99,  0, true,  false, ControlKind::Knob, ParamFormat::SignedInt },
        // Mod Matrix Routing Bits: Source 0 LFO 1 ($C066 hi bits 8..9, $C067 lo bits 0..7)
        { ParamId::ModLfo1FreqA,    "modLfo1FreqA",    "LFO 1 -> Freq A",     "FRQA", 0x0100, 0x67, 0, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1FreqB,    "modLfo1FreqB",    "LFO 1 -> Freq B",     "FRQB", 0x0101, 0x67, 1, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1FreqC,    "modLfo1FreqC",    "LFO 1 -> Freq C",     "FRQC", 0x0102, 0x67, 2, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1FreqD,    "modLfo1FreqD",    "LFO 1 -> Freq D",     "FRQD", 0x0103, 0x67, 3, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1Filter,   "modLfo1Filter",   "LFO 1 -> Filter",     "FILT", 0x0104, 0x67, 4, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1MixX,     "modLfo1MixX",     "LFO 1 -> Mix A-C",    "MIXX", 0x0105, 0x67, 5, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1MixY,     "modLfo1MixY",     "LFO 1 -> Mix B-D",    "MIXY", 0x0106, 0x67, 6, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1Lfo2Rate, "modLfo1Lfo2Rate", "LFO 1 -> LFO 2 Rate", "L2RT", 0x0107, 0x67, 7, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1Lfo2Amt,  "modLfo1Lfo2Amt",  "LFO 1 -> LFO 2 Amt",  "L2AM", 0x0108, 0x66, 0, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo1Pan,      "modLfo1Pan",      "LFO 1 -> Pan",        "PAN",  0x0109, 0x66, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Source 1 LFO 2 ($C068 hi bits 8..9, $C069 lo bits 0..7)
        { ParamId::ModLfo2FreqA,    "modLfo2FreqA",    "LFO 2 -> Freq A",     "FRQA", 0x0110, 0x69, 0, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2FreqB,    "modLfo2FreqB",    "LFO 2 -> Freq B",     "FRQB", 0x0111, 0x69, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2FreqC,    "modLfo2FreqC",    "LFO 2 -> Freq C",     "FRQC", 0x0112, 0x69, 2, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2FreqD,    "modLfo2FreqD",    "LFO 2 -> Freq D",     "FRQD", 0x0113, 0x69, 3, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2Filter,   "modLfo2Filter",   "LFO 2 -> Filter",     "FILT", 0x0114, 0x69, 4, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2MixX,     "modLfo2MixX",     "LFO 2 -> Mix A-C",    "MIXX", 0x0115, 0x69, 5, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2MixY,     "modLfo2MixY",     "LFO 2 -> Mix B-D",    "MIXY", 0x0116, 0x69, 6, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2Lfo1Rate, "modLfo2Lfo1Rate", "LFO 2 -> LFO 1 Rate", "L1RT", 0x0117, 0x69, 7, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2Lfo1Amt,  "modLfo2Lfo1Amt",  "LFO 2 -> LFO 1 Amt",  "L1AM", 0x0118, 0x68, 0, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModLfo2Pan,      "modLfo2Pan",      "LFO 2 -> Pan",        "PAN",  0x0119, 0x68, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Source 2 Pressure ($C06A hi bits 8..14, $C06B lo bits 0..7 = 15 bits)
        { ParamId::ModPresFreqA,       "modPresFreqA",       "Pressure -> Freq A",       "FRQA", 0x0120, 0x6B, 0, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresFreqB,       "modPresFreqB",       "Pressure -> Freq B",       "FRQB", 0x0121, 0x6B, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresFreqC,       "modPresFreqC",       "Pressure -> Freq C",       "FRQC", 0x0122, 0x6B, 2, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresFreqD,       "modPresFreqD",       "Pressure -> Freq D",       "FRQD", 0x0123, 0x6B, 3, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresFilter,      "modPresFilter",      "Pressure -> Filter",       "FILT", 0x0124, 0x6B, 4, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresMixX,        "modPresMixX",        "Pressure -> Mix A-C",      "MIXX", 0x0125, 0x6B, 5, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresMixY,        "modPresMixY",        "Pressure -> Mix B-D",      "MIXY", 0x0126, 0x6B, 6, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresLfo1Rate,    "modPresLfo1Rate",    "Pressure -> LFO 1 Rate",   "L1RT", 0x0127, 0x6B, 7, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresLfo1Amt,     "modPresLfo1Amt",     "Pressure -> LFO 1 Amt",    "L1AM", 0x0128, 0x6A, 0, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresLfo2Rate,    "modPresLfo2Rate",    "Pressure -> LFO 2 Rate",   "L2RT", 0x0129, 0x6A, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresLfo2Amt,     "modPresLfo2Amt",     "Pressure -> LFO 2 Amt",    "L2AM", 0x012A, 0x6A, 2, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresAmp,         "modPresAmp",         "Pressure -> Amp",          "AMP",  0x012B, 0x6A, 3, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresPan,         "modPresPan",         "Pressure -> Pan",          "PAN",  0x012C, 0x6A, 4, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresChorusRate,  "modPresChorusRate",  "Pressure -> Chorus Rate",  "CHRT", 0x012D, 0x6A, 5, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModPresChorusDepth, "modPresChorusDepth", "Pressure -> Chorus Depth", "CHDP", 0x012E, 0x6A, 6, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Source 3 Velocity ($C06D bits 0..4)
        { ParamId::ModVelFilter, "modVelFilter", "Velocity -> Filter Env", "FILT", 0x0130, 0x6D, 0, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModVelMixX,   "modVelMixX",   "Velocity -> Mix A-C",    "MIXX", 0x0131, 0x6D, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModVelMixY,   "modVelMixY",   "Velocity -> Mix B-D",    "MIXY", 0x0132, 0x6D, 2, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModVelAmp,    "modVelAmp",    "Velocity -> Amp Env",    "AMP",  0x0133, 0x6D, 3, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModVelPan,    "modVelPan",    "Velocity -> Pan",        "PAN",  0x0134, 0x6D, 4, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Source 4 Keyboard ($C06F bits 0..3)
        { ParamId::ModKbdFilter, "modKbdFilter", "Keyboard -> Filter",  "FILT", 0x0140, 0x6F, 0, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModKbdMixX,   "modKbdMixX",   "Keyboard -> Mix A-C", "MIXX", 0x0141, 0x6F, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModKbdMixY,   "modKbdMixY",   "Keyboard -> Mix B-D", "MIXY", 0x0142, 0x6F, 2, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModKbdPan,    "modKbdPan",    "Keyboard -> Pan",     "PAN",  0x0143, 0x6F, 3, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Source 5 Filter Env ($C071 bits 0..1)
        { ParamId::ModFEnvFreq, "modFEnvFreq", "Filter Env -> Freq", "FREQ", 0x0150, 0x71, 0, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModFEnvPan,  "modFEnvPan",  "Filter Env -> Pan",  "PAN",  0x0151, 0x71, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        // Source 6 Mod Wheel ($C073 bits 0..2)
        { ParamId::ModWhlLfo1Amt,     "modWhlLfo1Amt",     "Mod Wheel -> LFO 1 Amt",    "L1AM", 0x0160, 0x73, 0, 0, 1, 1, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModWhlLfo2Amt,     "modWhlLfo2Amt",     "Mod Wheel -> LFO 2 Amt",    "L2AM", 0x0161, 0x73, 1, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
        { ParamId::ModWhlChorusDepth, "modWhlChorusDepth", "Mod Wheel -> Chorus Depth", "CHDP", 0x0162, 0x73, 2, 0, 1, 0, false, false, ControlKind::Toggle, ParamFormat::OnOff },
    }};
    return kSpecs;
}

inline const ParamSpec& spec(ParamId id) noexcept {
    const size_t idx = std::min(static_cast<size_t>(id), kParamCount - 1u);
    return allParams()[idx];
}

inline int clampParam(const ParamSpec& s, int val) noexcept {
    return std::clamp(val, s.minVal, s.maxVal);
}

inline float paramToNorm(const ParamSpec& s, int val) noexcept {
    const int c = clampParam(s, val);
    const int span = s.maxVal - s.minVal;
    if (span <= 0)
        return 0.0f;
    return static_cast<float>(c - s.minVal) / static_cast<float>(span);
}

inline int normToParam(const ParamSpec& s, float norm01) noexcept {
    const float n = std::clamp(norm01, 0.0f, 1.0f);
    const int v = s.minVal + static_cast<int>(std::lround(n * static_cast<float>(s.maxVal - s.minVal)));
    return clampParam(s, v);
}

inline int indexForNrpn(uint16_t nrpn) noexcept {
    const auto& specs = allParams();
    for (size_t i = 0; i < specs.size(); ++i) {
        if (specs[i].nrpn == nrpn)
            return static_cast<int>(i);
    }
    return -1;
}

inline bool isSafeNrpnAddress(uint8_t msb, uint8_t lsb) noexcept {
    if (msb == 0x00u)
        return lsb <= kMaxValidNrpnLsbMsb0;
    if (msb == 0x01u)
        return indexForNrpn(static_cast<uint16_t>(0x0100u | lsb)) >= 0;
    return false;
}

inline uint8_t encodeNrpnDataByte(const ParamSpec& s, int rawVal) noexcept {
    const int val = clampParam(s, rawVal);
    if (s.nrpn >= 0x0100u)
        return (val != 0) ? 0xFEu : 0x00u;
    if (s.nrpn >= 0x002Fu && s.nrpn <= 0x0038u)
        return static_cast<uint8_t>(((val << 1) & 0xFF) ^ 0x80);
    const int n = s.maxVal - s.minVal + 1;
    const int u = (s.minVal < 0) ? (val + (n / 2)) : val;
    const int d2 = (256 * u + n - 1) / n;
    return static_cast<uint8_t>(std::clamp(d2, 0, 255));
}

inline int decodeNrpnDataByte(const ParamSpec& s, uint8_t d2) noexcept {
    if (s.nrpn >= 0x0100u)
        return (((d2 >> 1u) & 0x7Fu) >= 64u) ? 1 : 0;
    if (s.nrpn >= 0x002Fu && s.nrpn <= 0x0038u)
        return clampParam(s, static_cast<int>(static_cast<int8_t>(d2 ^ 0x80u) >> 1));
    const int n = s.maxVal - s.minVal + 1;
    const int u = (static_cast<int>(d2) * n) / 256;
    const int val = (s.minVal < 0) ? (u - (n / 2)) : u;
    return clampParam(s, val);
}

// Encodes stock OS r1.2 reversed-order scaled NRPN: CC 98 -> CC 99 -> CC 38 -> CC 6.
inline std::array<uint8_t, 12> encodeNrpnMessage(
    const ParamSpec& s, int rawVal, uint8_t midiChannel0to15 = 0u) noexcept {
    const uint8_t status = static_cast<uint8_t>(0xB0u | (midiChannel0to15 & 0x0Fu));
    const uint8_t msb = static_cast<uint8_t>((s.nrpn >> 8u) & 0x7Fu);
    uint8_t lsb = static_cast<uint8_t>(s.nrpn & 0x7Fu);
    if (msb == 0x00u && lsb > kMaxValidNrpnLsbMsb0)
        lsb = kMaxValidNrpnLsbMsb0;
    const uint8_t d2 = encodeNrpnDataByte(s, rawVal);
    const uint8_t dataLsb = static_cast<uint8_t>((d2 & 1u) << 6u);
    const uint8_t dataMsb = static_cast<uint8_t>((d2 >> 1u) & 0x7Fu);
    return {
        status, 98u, lsb,
        status, 99u, msb,
        status, 38u, dataLsb,
        status,  6u, dataMsb
    };
}

inline int readParamFromWorkRam(const ParamSpec& s, const uint8_t* workRam116) noexcept {
    if (workRam116 == nullptr || s.workRamOffset >= kEditBufferBytes)
        return s.defaultVal;
    const uint8_t b = workRam116[s.workRamOffset];
    if (s.bitIndex >= 0)
        return ((b >> static_cast<uint8_t>(s.bitIndex)) & 1u) != 0u ? 1 : 0;
    if (s.minVal < 0)
        return clampParam(s, static_cast<int>(static_cast<int8_t>(b)));
    return clampParam(s, static_cast<int>(b));
}

inline void writeParamToWorkRam(const ParamSpec& s, uint8_t* workRam116, int rawVal) noexcept {
    if (workRam116 == nullptr || s.workRamOffset >= kEditBufferBytes)
        return;
    const int c = clampParam(s, rawVal);
    if (s.bitIndex >= 0) {
        const uint8_t mask = static_cast<uint8_t>(1u << static_cast<uint8_t>(s.bitIndex));
        if (c != 0) {
            workRam116[s.workRamOffset] |= mask;
            return;
        }
        workRam116[s.workRamOffset] &= static_cast<uint8_t>(~mask);
        return;
    }
    workRam116[s.workRamOffset] = static_cast<uint8_t>(static_cast<int8_t>(c));
}

// A Single-mode Link Program NRPN restarts OS r1.2.
inline bool shouldSendNrpn(const ParamSpec& s, const uint8_t* workRam116) noexcept {
    if (s.stockNrpnNoOp)
        return false;
    return s.id != ParamId::LinkProgram || readParamFromWorkRam(spec(ParamId::KbMode), workRam116) != 0;
}

inline std::string formatValue(const ParamSpec& s, int rawVal) {
    const int v = clampParam(s, rawVal);
    switch (s.fmt) {
        case ParamFormat::WaveNum:
            if (v == 127) return "NOISE";
            if (v < 32) return "U" + std::to_string(v);
            return std::to_string(v);
        case ParamFormat::Semitone:
            return (v > 0 ? "+" : "") + std::to_string(v) + " ST";
        case ParamFormat::SignedInt:
            if (v > 0) return "+" + std::to_string(v);
            return std::to_string(v);
        case ParamFormat::PanSigned:
            if (v == 0) return "C";
            if (v < 0) return "L" + std::to_string(-v);
            return "R" + std::to_string(v);
        case ParamFormat::MixAxis:
            if (v == 0) return "0";
            if (v > 0) return "+" + std::to_string(v);
            return std::to_string(v);
        case ParamFormat::LfoShape:
            return kLfoShapes[std::clamp(v, 0, 4)];
        case ParamFormat::EnvLoop:
            return kEnvLoops[std::clamp(v, 0, 6)];
        case ParamFormat::EnvRepeat:
            return kEnvRepeats[std::clamp(v, 0, 7)];
        case ParamFormat::KbMode:
            return kKbModes[std::clamp(v, 0, 2)];
        case ParamFormat::SplitNote: {
            static constexpr const char* kNotes[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
            // OS r1.2 $2B68 subtracts 36 and clamps negative offsets to 0, displaying C1 for MIDI 0..36.
            const int rel = std::max(0, v - 36);
            return std::string(kNotes[rel % 12]) + std::to_string((rel / 12) + 1);
        }
        case ParamFormat::ChorusMode:
            return kChorusModes[std::clamp(v, 0, 3)];
        case ParamFormat::ArpMode:
            return v < 3 ? kArpModes[v] : std::to_string(v);
        case ParamFormat::ArpScan:
            return kArpScans[std::clamp(v, 0, 5)];
        case ParamFormat::ArpSplit:
            return kArpSplits[std::clamp(v, 0, 3)];
        case ParamFormat::ArpOneBased:
            return std::to_string(v + 1);
        case ParamFormat::OnOff:
            return (v != 0) ? "ON" : "OFF";
        case ParamFormat::ArpRate:
            return v == 0 ? "EXT" : std::to_string(v);
        case ParamFormat::ArpVoicing:
            return v != 0 ? "POLY" : "MONO";
        case ParamFormat::Unsigned:
        default:
            return std::to_string(v);
    }
}

// Helper for checking whether a faceplate 7x7 Routing Matrix cell (row 0..6, col 0..6) has any active bit.
inline bool isRoutingCellActive(const uint8_t* workRam116, int srcRow, int destCol) noexcept {
    if (workRam116 == nullptr || srcRow < 0 || srcRow > 6 || destCol < 0 || destCol > 6)
        return false;
    const uint16_t word = static_cast<uint16_t>(
        (uint16_t(workRam116[0x66 + srcRow * 2]) << 8u) | workRam116[0x67 + srcRow * 2]);
    if (srcRow == 0 || srcRow == 1) {
        static constexpr uint16_t kMasks[7] = { 0x000Fu, 0x0010u, 0x0060u, 0x0180u, 0x0000u, 0x0200u, 0x0000u };
        return (word & kMasks[destCol]) != 0u;
    }
    if (srcRow == 2) {
        static constexpr uint16_t kMasks[7] = { 0x000Fu, 0x0010u, 0x0060u, 0x0780u, 0x0800u, 0x1000u, 0x6000u };
        return (word & kMasks[destCol]) != 0u;
    }
    if (srcRow == 3) {
        static constexpr uint16_t kMasks[7] = { 0x0000u, 0x0001u, 0x0006u, 0x0000u, 0x0008u, 0x0010u, 0x0000u };
        return (word & kMasks[destCol]) != 0u;
    }
    if (srcRow == 4) {
        static constexpr uint16_t kMasks[7] = { 0x0000u, 0x0001u, 0x0006u, 0x0000u, 0x0000u, 0x0008u, 0x0000u };
        return (word & kMasks[destCol]) != 0u;
    }
    if (srcRow == 5) {
        static constexpr uint16_t kMasks[7] = { 0x0001u, 0x0000u, 0x0000u, 0x0000u, 0x0000u, 0x0002u, 0x0000u };
        return (word & kMasks[destCol]) != 0u;
    }
    static constexpr uint16_t kModWhlMasks[7] = { 0x0000u, 0x0000u, 0x0000u, 0x0003u, 0x0000u, 0x0000u, 0x0004u };
    return (word & kModWhlMasks[destCol]) != 0u;
}

} // namespace pvsparams
