#pragma once

#include "../dsp/ProphetVsEngine.h"
#include "../emu/ProphetVsBoard.h"
#include "../sysex/ProphetVsSysex.h"
#include "ProphetVsParams.h"
#include "suite/AbSlots.h"
#include "suite/AnalogUnisonEnsemble.h"
#include "suite/AnalogUnisonStrip.h"
#include "suite/ExtendedSettings.h"
#include "suite/ExtendedSettingsDialog.h"
#include "suite/LastSessionState.h"
#include "suite/LockFreeQueue.h"
#include "suite/MidiCcMapping.h"
#include "suite/MidiOutFramer.h"
#include "suite/ParameterUndo.h"
#include "suite/PatchBankManager.h"
#include "suite/SafetyLimiter.h"
#include "suite/StandaloneAudioBridge.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

class OpenAmProphetVsProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    struct BundledBankDescriptor {
        const char* id;
        const char* displayName;
        const void* patchSyx;
        size_t patchSyxSize;
        const void* waveSyx;
        size_t waveSyxSize;
        bool isCuratedBuiltIn;
        bool waveBankOnly;
    };

    struct UiSnapshot {
        bool romLoaded = false;
        char romStatus[96]{};
        bool audioUnmuted = false;
        int currentProgram = 0;
        char programName[24]{};
        int segLeft = 0;
        int segRight = 0;
        int activeBankIdx = 0;
        int activeCartBankIdx = 1;

        // Raw 16x2 HD44780 LCD DDRAM + CGRAM + cursor + EL backlight ($E400 bit 11).
        std::array<uint8_t, 16> lcdLine0{};
        std::array<uint8_t, 16> lcdLine1{};
        std::array<uint8_t, 64> lcdCgram{};
        char lcdAscii0[20]{};
        char lcdAscii1[20]{};
        bool lcdCursorOn = false;
        int lcdCursorRow = 0;
        int lcdCursorCol = -1;
        bool lcdBacklightOn = true;

        // All 10 round 3mm ruby-red front-panel switch LEDs ($E500 bits 0..9).
        bool ledSplit = false;
        bool ledDouble = false;
        bool ledWrite = false;
        bool ledChorusL = false;
        bool ledChorusR = false;
        bool ledCart = false;
        bool ledArpHold = false;
        bool ledArpOn = false;
        bool ledCompare = false;
        bool ledWaveform = false;

        // Live performance & faceplate analog controls.
        float joyX = 0.0f;
        float joyY = 0.0f;
        float pitchWheel = 0.0f;
        float modWheel = 0.0f;
        float dataSlider = 0.5f;
        float masterVol = 0.92f;
        float stereoBal = 0.0f;
        float pressure = 0.0f;
        bool authenticDac = true;

        // Complete 116-byte edit buffer ($C000..$C073) & decoded 143 parameter values.
        std::array<uint8_t, pvsparams::kEditBufferBytes> editRam{};
        std::array<int, pvsparams::kParamCount> paramValues{};

        // Convenience telemetry readouts & 4 corner 128-sample waveforms (-1..+1).
        std::array<int, 4> oscWave{ 33, 48, 64, 82 };
        std::array<int, 4> oscCoarse{};
        std::array<int, 4> oscFine{};
        int cutoff = 68;
        int resonance = 26;
        int filterEnvAmt = 42;
        int lfo1Rate = 46;
        int lfo2Rate = 32;
        int chorusRate = 26;
        int chorusDepth = 48;
        int unisonDetune = 0;
        int glideAmount = 0;
        int kbMode = 0;
        std::array<float, 5> mixEnvX{};
        std::array<float, 5> mixEnvY{};
        std::array<std::array<float, 128>, 4> cornerWaves{};

        // Live 8-voice DAC + audio telemetry.
        std::array<float, 8> voiceLevel{};
        std::array<float, 8> voiceCutoff{};
        std::array<float, 8> voicePan{};
        std::array<std::array<float, 4>, 8> voiceMix{};
        std::array<int, 8> voiceNotes{};
        uint8_t activeVoiceMask = 0;
        int activeVoiceCount = 0;
        std::array<bool, 128> heldNotes{};

        float peakL = 0.0f;
        float peakR = 0.0f;
        float limiterGrDb = 0.0f;
        bool clipped = false;
        float cpuLoadPct = 0.0f;
        std::array<float, 256> scope{};
        int scopePos = 0;

        int getParamValue(pvsparams::ParamId id) const noexcept {
            const size_t idx = std::min(static_cast<size_t>(id), pvsparams::kParamCount - 1u);
            return paramValues[idx];
        }
    };

    static constexpr int kBoardCount = 3; // 3 x 8-voice hardware boards = 24 voices
    static constexpr int kTotalVoices = kBoardCount * 8;

    static const std::vector<BundledBankDescriptor>& bundledBanks();

    OpenAmProphetVsProcessor();
    ~OpenAmProphetVsProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    void reset() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-ProphetVS"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    // With Rate 4 or 4A at 99, the amp release falls 60 dB in 714.9 s. Double mode delays a layer by up to 0.5 s.
    double getTailLengthSeconds() const override { return 716.0; }

    int getNumPrograms() override { return 100; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Lock-free UI actions (safe from message thread without blocking audio).
    void uiTapButton(pvs::ButtonId btn, int holdMs = 35);
    void uiSetButtonHeld(pvs::ButtonId btn, bool held);
    void uiPressCombo(pvs::ButtonId mod, pvs::ButtonId key);
    void uiSetJoystick(float x, float y, bool notifyHost = true);
    void uiSetPitchWheel(float bipolar);
    void uiSetModWheel(float unipolar, bool notifyHost = true);
    void uiSetDataSlider(float unipolar, bool notifyHost = true);
    void uiSetMasterVolume(float unipolar, bool notifyHost = true);
    void uiSetStereoBalance(float bipolar, bool notifyHost = true);
    void uiSetPressure(float unipolar);
    void uiSetSustain(bool down);
    void uiSetAuthenticDac(bool authentic, bool notifyHost = true);
    void uiNoteOn(int midiNote, int velocity = 100);
    void uiNoteOff(int midiNote);
    void uiSelectProgram(int prog0to99);
    void uiSetCartridgeActive(bool cart);
    void uiPanicAllNotesOff();
    void uiSetMixEnvPoint(int ptIdx, float nx, float ny);
    void uiSetOscWave(int oscIdx, int waveNum);
    void uiSetSynthParam(pvsparams::ParamId id, int rawVal, bool notifyHost = true);
    void uiSetProgramNameChar(int charIdx0to7, int alphaIdx0to31);
    void uiBeginParamGesture(const juce::String& id);
    void uiEndParamGesture(const juce::String& id);

    // Pre-bundled banks, ROM, SysEx (.syx / .mid / .zip), Cartridge & NVRAM file I/O.
    bool loadBundledBank(int bankIndex, bool toCartridge);
    bool autoDiscoverAndLoadRom();
    bool loadRomFile(const juce::File& file, juce::String& statusOut);
    bool loadSysexFile(const juce::File& file, juce::String& statusOut);
    bool exportCurrentProgramSysex(const juce::File& file, juce::String& statusOut);
    bool exportProgramBankSysex(const juce::File& file, juce::String& statusOut);
    bool exportWaveBankSysex(const juce::File& file, juce::String& statusOut);
    bool exportNvramBackup(const juce::File& file);
    bool importNvramBackup(const juce::File& file);
    bool loadCartridgeFile(const juce::File& file);
    bool exportCartridgeFile(const juce::File& file);
    std::vector<std::string> getProgramNames();
    suite::HardwareRomInfo buildHardwareRomInfo() const;

    // Shared Suite API & editor persistence.
    UiSnapshot getUiSnapshot();
    juce::AudioProcessorValueTreeState& apvts() { return apvts_; }
    MidiCcMapping& midiCc() { return midiCc_; }
    const suite::ExtendedSettings& getExtendedSettings() const noexcept { return extSettings_; }
    void applyExtendedSettings(const suite::ExtendedSettings& next);
    suite::MtsEspClient& mtsClient() noexcept { return mtsEsp_; }
    suite::PatchBankManager& patchManager() noexcept { return patchManager_; }
    void rebuildPatchManagerBanks();
    bool loadPatchRecord(const suite::PatchRecord& rec);
    bool saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId);
    void revertToSavedPatch();
    void initPatch();
    void mutateCurrentPatch(float amount);
    void copyPatchToClipboard();
    bool pastePatchFromClipboard();
    bool importPatchFile(const juce::File& file);
    bool exportPatchPackZip(const juce::File& destZip);
    bool createUserPatchBank(const juce::String& name);
    bool renameUserPatchBank(const juce::String& bankId, const juce::String& newName);
    bool duplicateUserPatchBank(const juce::String& bankId);
    bool deleteUserPatchBank(const juce::String& bankId);

    bool performUndo();
    bool performRedo();
    bool canUndo() const;
    bool canRedo() const;
    void selectAbSlot(int slot);
    void copyActiveAbSlot();
    int abActiveSlot() const noexcept { return abSlots_.activeSlot(); }
    bool isPatchDirty() const noexcept { return patchDirty_.load(std::memory_order_relaxed); }

    bool isEditorExpanded() const noexcept { return editorExpanded_.load(std::memory_order_relaxed); }
    void setEditorExpanded(bool expanded) noexcept { editorExpanded_.store(expanded, std::memory_order_relaxed); }
    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    void setSavedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }

    // Test seams (read-only telemetry & temp storage isolation for headless tests).
    void setStorageRootForTesting(const juce::File& tempDir);
    int lastNoteVelocityForTesting() const noexcept { return lastUiNoteVel_.load(std::memory_order_relaxed); }
    bool isButtonHeldForTesting(pvs::ButtonId btn) const;
    int adcPitchCallsForTesting() const noexcept { return adcPitchWriteCount_.load(std::memory_order_relaxed); }
    int adcModCallsForTesting() const noexcept { return adcModWriteCount_.load(std::memory_order_relaxed); }
    int boardForMidiNoteForTesting(int ch0to15, int midiNote) const;
    bool isAuxBoardAudioActiveForTesting(int boardIdx) const;
    std::unique_lock<std::mutex> lockHardwareForTesting() { return std::unique_lock<std::mutex>(hwMutex_); }

    juce::File renderPreviewWav();

private:
    struct UiCmd {
        enum class Type : uint8_t {
            TapButton,
            SetButtonHeld,
            PressCombo,
            Joystick,
            PitchWheel,
            ModWheel,
            DataSlider,
            MasterVol,
            StereoBal,
            Pressure,
            Sustain,
            AuthenticDac,
            NoteOn,
            NoteOff,
            SelectProgram,
            SetCartMode,
            Panic,
            SetMixEnvPoint,
            SetOscWave,
            SetSynthParam,
            SetProgramNameChar
        };
        Type type = Type::Panic;
        int i1 = 0;
        int i2 = 0;
        float f1 = 0.0f;
        float f2 = 0.0f;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    void seedDefaultPreBundledBanksLocked();
    void sendBootEnableMidiParamsLocked();
    void finishRomLoadLocked();
    void resetBoardRoutingStateLocked();
    void markAuxSyncLocked(int cycles) noexcept;
    void wakeAuxBoardForNoteLocked(int boardIdx, int ch0to15);
    int countBoardTrackedNotesLocked(int boardIdx, bool filterZone, bool rightZone, int splitPoint) const noexcept;
    int countBoardActiveVcaLocked(int boardIdx, int vStart, int vEnd) const noexcept;
    int pickBoardForNoteLocked(int ch0to15, int note);
    void recomputeHeldNoteLocked(int note7) noexcept;
    bool tryLoadRomFromDirectory(const juce::File& dir);
    void timerCallback() override;
    void enqueueCmd(const UiCmd& cmd) noexcept;
    void drainUiCommandsLocked();
    void applySynthParamLocked(pvsparams::ParamId id, int rawVal);
    void syncApvtsToBoardLocked();
    void syncBoardEditBufferToApvtsLocked();
    int apvtsSynthValue(size_t index) const;
    // Includes the APVTS values not yet sent to the board.
    std::array<uint8_t, 116> latestEditBufferLocked() const;
    std::vector<std::pair<pvsparams::ParamId, int>> captureLockedSynthParamsLocked() const;
    void restoreLockedSynthParamsLocked(const std::vector<std::pair<pvsparams::ParamId, int>>& saved);
    void handleNoRomButtonTapLocked(pvs::ButtonId btn);
    void handleNoRomComboLocked(pvs::ButtonId mod, pvs::ButtonId key);
    void updateSnapshotLocked();
    void emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing);
    juce::ValueTree capturePatchStateTree();
    void applyPatchStateTree(const juce::ValueTree& tree);
    juce::MemoryBlock capturePatchStateBlock();
    void applyPatchStateBlock(const juce::MemoryBlock& mb);

    // Heap-allocated so 3 stacked hardware boards (~500 KB) stay off the host stack.
    std::array<std::unique_ptr<pvs::ProphetVsBoard>, kBoardCount> boards_;
    std::array<std::unique_ptr<pvs::ProphetVsEngine>, kBoardCount> engines_;
    pvs::ProphetVsBoard& board_;
    pvs::ProphetVsEngine& engine_;
    mutable std::mutex hwMutex_;

    static constexpr int kAuxScratchSamples = 512;
    static constexpr int kAuxAdcSyncCycles = 48000;      // 6 ms @ 8 MHz (~6 IRQ1 ticks to latch ADC)
    static constexpr int kAuxNrpnSyncCycles = 160000;
    static constexpr int kAuxProgramSyncCycles = 480000;
    std::array<std::vector<float>, kBoardCount> auxBufL_{};
    std::array<std::vector<float>, kBoardCount> auxBufR_{};
    std::array<bool, kBoardCount> auxAudioActive_{};
    std::array<int, kBoardCount> auxMinActiveSamples_{};
    std::array<int, kBoardCount> auxSilentSamples_{};
    std::array<int, kBoardCount> auxSyncCycles_{};
    std::array<double, kBoardCount> auxCpuCycleAccum_{};
    std::array<std::array<int8_t, 128>, 16> midiNoteBoard_{};
    std::array<std::array<int8_t, 128>, 16> midiSustainedBoard_{};
    std::array<bool, 16> midiSustainDown_{};
    std::array<int8_t, 128> uiKeyBoard_{};
    std::array<int8_t, 128> uiSustainedBoard_{};
    bool uiSustainDown_ = false;
    std::array<int, 16> rrCursor_{};
    std::array<int, 16> lastMidiPitch_{};
    std::array<uint8_t, 16> lastMidiMod_{};
    std::array<uint8_t, 16> lastMidiSustain_{};
    std::array<uint8_t, 16> lastMidiPressure_{};
    std::array<std::array<int, 16>, kBoardCount> auxSentPitch_{};
    std::array<std::array<uint8_t, 16>, kBoardCount> auxSentMod_{};
    std::array<std::array<uint8_t, 16>, kBoardCount> auxSentSustain_{};
    std::array<std::array<uint8_t, 16>, kBoardCount> auxSentPressure_{};
    float combinedPeakL_ = 0.0f;
    float combinedPeakR_ = 0.0f;
    std::array<float, 256> combinedScope_{};
    int combinedScopePos_ = 0;

    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_{ apvts_ };
    suite::StateUndoManager undo_;
    suite::AbCompareSlots abSlots_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsEsp_;
    suite::AnalogUnisonEnsemble analogUnison_;
    suite::AnalogUnisonParamRefs unisonRefs_;
    suite::SafetyLimiter safetyLimiter_;
    // Prophet VS bank (16,405 B) and wave (12,293 B) dumps require > 8192 B capacity.
    suite::MidiOutFramer<32768> midiOutFramer_;
    suite::PatchBankManager patchManager_{ "OpenAM-ProphetVS" };
    juce::File userBanksRoot_;
    juce::ValueTree lastSavedTree_;
    juce::ValueTree clipboardTree_;

    std::string romStatus_ = "No ROM Loaded";
    juce::String loadedRomPath_;
    std::string loadedRomSha256_;
    uint32_t loadedRomCrc32_ = 0;

    // Active pre-bundled bank indices (0 = Alan M Bank A, 1 = VS Factory Set 1).
    int activeBankIdx_ = 0;
    int activeCartBankIdx_ = 1;

    // Cached control values for UI & DAW sync.
    float joyX_ = 0.0f;
    float joyY_ = 0.0f;
    float pitchWheel_ = 0.0f;
    float modWheel_ = 0.0f;
    float dataSlider_ = 0.5f;
    float masterVol_ = 0.92f;
    float stereoBal_ = 0.0f;
    float pressure_ = 0.0f;
    bool authenticDac_ = true;

    // Track last APVTS values to detect DAW automation deltas without clobbering.
    float lastApvtsJoyX_ = 0.0f;
    float lastApvtsJoyY_ = 0.0f;
    float lastApvtsMod_ = 0.0f;
    float lastApvtsData_ = 0.5f;
    float lastApvtsVol_ = 0.92f;
    float lastApvtsBal_ = 0.0f;
    bool lastApvtsDac_ = true;
    std::array<int, pvsparams::kParamCount> lastApvtsSynthVal_{};
    std::array<const std::atomic<float>*, pvsparams::kParamCount> synthRawPtrs_{};
    std::array<const MidiCcMapping::Entry*, pvsparams::kParamCount> synthCcEntries_{};
    const MidiCcMapping::Entry* ccJoyX_ = nullptr;
    const MidiCcMapping::Entry* ccJoyY_ = nullptr;
    const MidiCcMapping::Entry* ccModWheel_ = nullptr;
    const MidiCcMapping::Entry* ccDataSlider_ = nullptr;
    const MidiCcMapping::Entry* ccMasterVol_ = nullptr;
    const MidiCcMapping::Entry* ccStereoBal_ = nullptr;
    const MidiCcMapping::Entry* ccAuthenticDac_ = nullptr;
    const MidiCcMapping::Entry* ccUniOn_ = nullptr;
    const MidiCcMapping::Entry* ccUniModel_ = nullptr;
    const MidiCcMapping::Entry* ccUniVoices_ = nullptr;
    const MidiCcMapping::Entry* ccUniDetune_ = nullptr;
    const MidiCcMapping::Entry* ccUniSpread_ = nullptr;
    const MidiCcMapping::Entry* ccUniBody_ = nullptr;
    const MidiCcMapping::Entry* ccUniVintage_ = nullptr;
    uint64_t lastUndoHash_ = 0;

    double sampleRate_ = 48000.0;
    bool hostWasPlaying_ = false;
    bool bypassReleased_ = false;
    juce::MidiBuffer lockMissedMidi_;
    double midiClockPhase_ = 0.0;
    float lastCpuPct_ = 0.0f;
    int noRomDigitPrefix_ = -1;
    std::atomic<int> currentProgramAtomic_{ 0 };
    std::atomic<bool> patchDirty_{ false };
    std::atomic<bool> pendingMidiPcApvtsSync_{ false };
    std::atomic<bool> editorExpanded_{ false };
    std::atomic<int> savedEditorW_{ 0 };
    std::atomic<int> savedEditorH_{ 0 };
    std::atomic<int> lastUiNoteVel_{ 0 };
    std::atomic<int> adcPitchWriteCount_{ 0 };
    std::atomic<int> adcModWriteCount_{ 0 };
    std::array<bool, 128> heldNotes_{};
    std::array<uint64_t, 16> activeMidiChLo_{};
    std::array<uint64_t, 16> activeMidiChHi_{};
    // Sent note + 1 for each channel and input key (0 = none). A note-off uses it after a scale lock or channel filter change.
    std::array<std::array<uint8_t, 128>, 16> sentNotePlus1_{};
    void releaseTrackedMidiNotesLocked(int channelFilter);

    struct ProgramNameCache {
        char names[100][12]{};
    };

    suite::SpscRing<UiCmd, 512> uiCmdFifo_;
    mutable suite::TripleBuffer<UiSnapshot> snapshotBuf_;
    mutable suite::TripleBuffer<ProgramNameCache> programNamesBuf_;
    uint64_t lastProgramNamesHash_ = 0;
    suite::LastSessionState lastSession_{ *this, "OpenAM-ProphetVS" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmProphetVsProcessor)
};
