#pragma once
#include "../dsp/ProphetVsEngine.h"
#include "../emu/ProphetVsBoard.h"
#include "suite/AbSlots.h"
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
    struct UiSnapshot {
        bool romLoaded = false;
        char romStatus[96]{};
        bool audioUnmuted = false;
        int currentProgram = 0;
        char programName[24]{};
        int segLeft = 0;
        int segRight = 0;

        // Raw 16x2 HD44780 LCD DDRAM + CGRAM + cursor
        std::array<uint8_t, 16> lcdLine0{};
        std::array<uint8_t, 16> lcdLine1{};
        std::array<uint8_t, 64> lcdCgram{};
        char lcdAscii0[20]{};
        char lcdAscii1[20]{};
        bool lcdCursorOn = false;
        int lcdCursorRow = 0;
        int lcdCursorCol = -1;

        // All 10 front-panel switch LEDs + MIDI LED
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
        bool ledMidi = false;

        // Live hardware controls
        float joyX = 0.0f;
        float joyY = 0.0f;
        float pitchWheel = 0.0f;
        float modWheel = 0.0f;
        float dataSlider = 0.5f;
        float masterVol = 0.92f;
        float stereoBal = 0.0f;
        float pressure = 0.0f;
        bool authenticDac = true;

        // Live Edit Buffer synthesis parameters ($C000..$C073) for vector & waveform telemetry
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
        int kbMode = 0; // 0=Single, 1=Split, 2=Double
        // Mix envelope 5 points (normalized -1..+1)
        std::array<float, 5> mixEnvX{};
        std::array<float, 5> mixEnvY{};
        // 4 corner 128-sample waveforms (-1..+1)
        std::array<std::array<float, 128>, 4> cornerWaves{};

        // Live 8-voice DAC + audio telemetry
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
    };

    OpenAmProphetVsProcessor();
    ~OpenAmProphetVsProcessor() override;

    void prepareToPlay(double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported(const BusesLayout& layouts) const override;
    void processBlock(juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return "OpenAM-ProphetVS"; }
    bool acceptsMidi() const override { return true; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 4.0; }

    int getNumPrograms() override { return 100; }
    int getCurrentProgram() override;
    void setCurrentProgram(int index) override;
    const juce::String getProgramName(int index) override;
    void changeProgramName(int index, const juce::String& newName) override;

    void getStateInformation(juce::MemoryBlock& destData) override;
    void setStateInformation(const void* data, int sizeInBytes) override;

    // Lock-free UI Actions (safe from message thread without blocking audio)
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
    void uiPanicAllNotesOff();
    void uiSetMixEnvPoint(int ptIdx, float nx, float ny);
    void uiSetOscWave(int oscIdx, int waveNum);
    void uiBeginParamGesture(const juce::String& id);
    void uiEndParamGesture(const juce::String& id);

    // ROM / SysEx / Cartridge / NVRAM file I/O
    bool autoDiscoverAndLoadRom();
    bool loadRomFile(const juce::File& file, juce::String& statusOut);
    bool loadSysexFile(const juce::File& file, juce::String& statusOut);
    bool exportCurrentProgramSysex(const juce::File& file, juce::String& statusOut);
    bool exportNvramBackup(const juce::File& file);
    bool importNvramBackup(const juce::File& file);
    bool loadCartridgeFile(const juce::File& file);
    bool exportCartridgeFile(const juce::File& file);
    std::vector<std::string> getProgramNames();
    suite::HardwareRomInfo buildHardwareRomInfo() const;

    // Shared Suite API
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

    juce::File renderPreviewWav();
    int savedEditorWidth() const noexcept { return savedEditorW_.load(std::memory_order_relaxed); }
    int savedEditorHeight() const noexcept { return savedEditorH_.load(std::memory_order_relaxed); }
    void setSavedEditorSize(int w, int h) noexcept {
        savedEditorW_.store(w, std::memory_order_relaxed);
        savedEditorH_.store(h, std::memory_order_relaxed);
    }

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
            Panic,
            SetMixEnvPoint,
            SetOscWave
        };
        Type type = Type::Panic;
        int i1 = 0;
        int i2 = 0;
        float f1 = 0.0f;
        float f2 = 0.0f;
    };

    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    bool tryLoadRomFromDirectory(const juce::File& dir);
    void timerCallback() override;
    void enqueueCmd(const UiCmd& cmd) noexcept;
    void drainUiCommandsLocked();
    void syncApvtsToBoardLocked();
    void syncBoardEditBufferToApvtsLocked();
    void updateSnapshotLocked();
    void emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing);
    juce::ValueTree capturePatchStateTree();
    void applyPatchStateTree(const juce::ValueTree& tree);
    juce::MemoryBlock capturePatchStateBlock();
    void applyPatchStateBlock(const juce::MemoryBlock& mb);

    pvs::ProphetVsBoard board_;
    pvs::ProphetVsEngine engine_;
    mutable std::mutex hwMutex_;

    juce::AudioProcessorValueTreeState apvts_;
    MidiCcMapping midiCc_{ apvts_ };
    suite::StateUndoManager undo_;
    suite::AbCompareSlots abSlots_;
    suite::ExtendedSettings extSettings_;
    mutable suite::TripleBuffer<suite::RtSettings> rtSettings_;
    suite::MtsEspClient mtsEsp_;
    suite::SafetyLimiter safetyLimiter_;
    suite::MidiOutFramer<> midiOutFramer_;
    suite::PatchBankManager patchManager_{ "OpenAM-ProphetVS" };
    juce::File userBanksRoot_;
    juce::ValueTree lastSavedTree_;
    juce::ValueTree clipboardTree_;

    std::string romStatus_ = "No ROM Loaded";
    juce::String loadedRomPath_;
    std::string loadedRomSha256_;
    uint32_t loadedRomCrc32_ = 0;

    // Cached control values for UI & DAW sync
    float joyX_ = 0.0f;
    float joyY_ = 0.0f;
    float pitchWheel_ = 0.0f;
    float modWheel_ = 0.0f;
    float dataSlider_ = 0.5f;
    float masterVol_ = 0.92f;
    float stereoBal_ = 0.0f;
    float pressure_ = 0.0f;
    bool authenticDac_ = true;

    // Last APVTS values to detect DAW automation changes
    float lastApvtsJoyX_ = 0.0f;
    float lastApvtsJoyY_ = 0.0f;
    float lastApvtsMod_ = 0.0f;
    float lastApvtsData_ = 0.5f;
    float lastApvtsVol_ = 0.92f;
    float lastApvtsBal_ = 0.0f;
    bool lastApvtsDac_ = true;
    std::array<int, 4> lastApvtsOscWave_{ 33, 48, 64, 82 };
    int lastApvtsCutoff_ = 68;
    int lastApvtsRes_ = 26;
    int lastApvtsFEnv_ = 42;
    int lastApvtsLfo1_ = 46;
    int lastApvtsLfo2_ = 32;
    int lastApvtsChorusRate_ = 26;
    int lastApvtsChorusDepth_ = 48;
    int lastApvtsGlide_ = 0;
    int lastApvtsUnison_ = 0;

    double sampleRate_ = 48000.0;
    bool hostWasPlaying_ = false;
    double midiClockPhase_ = 0.0;
    float lastCpuPct_ = 0.0f;
    std::atomic<int> currentProgramAtomic_{ 0 };
    std::atomic<bool> patchDirty_{ false };
    std::atomic<int> savedEditorW_{ 0 };
    std::atomic<int> savedEditorH_{ 0 };
    std::array<bool, 128> heldNotes_{};

    suite::SpscRing<UiCmd, 256> uiCmdFifo_;
    mutable suite::TripleBuffer<UiSnapshot> snapshotBuf_;
    suite::LastSessionState lastSession_{ *this, "OpenAM-ProphetVS" };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(OpenAmProphetVsProcessor)
};
