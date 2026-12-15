#pragma once
#include "../dsp/ProphetVsEngine.h"
#include "../emu/ProphetVsBoard.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <array>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

class OpenAmProphetVsProcessor : public juce::AudioProcessor {
public:
    struct UiSnapshot {
        bool romLoaded = false;
        std::string romStatus;
        bool audioUnmuted = false;
        int currentProgram = 0;
        std::string programName;
        int segLeft = 0;
        int segRight = 0;

        // Raw 16x2 HD44780 LCD DDRAM + CGRAM + cursor
        std::array<uint8_t, 16> lcdLine0{};
        std::array<uint8_t, 16> lcdLine1{};
        std::array<uint8_t, 64> lcdCgram{};
        std::string lcdAscii0;
        std::string lcdAscii1;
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
        std::array<std::array<float, 4>, 8> voiceMix{}; // live CEM5510 A,B,C,D gains!
        std::array<int, 8> voiceNotes{};
        uint8_t activeVoiceMask = 0;
        std::array<bool, 128> heldNotes{};

        float peakL = 0.0f;
        float peakR = 0.0f;
        std::array<float, 256> scope{};
        int scopePos = 0;
    };

    OpenAmProphetVsProcessor();
    ~OpenAmProphetVsProcessor() override = default;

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

    // UI Actions (thread-safe)
    void uiTapButton(pvs::ButtonId btn, int holdMs = 35);
    void uiSetButtonHeld(pvs::ButtonId btn, bool held);
    void uiPressCombo(pvs::ButtonId mod, pvs::ButtonId key);
    void uiSetJoystick(float x, float y);
    void uiSetPitchWheel(float bipolar);
    void uiSetModWheel(float unipolar);
    void uiSetDataSlider(float unipolar);
    void uiSetMasterVolume(float unipolar);
    void uiSetStereoBalance(float bipolar);
    void uiSetPressure(float unipolar);
    void uiSetSustain(bool down);
    void uiSetAuthenticDac(bool authentic);
    void uiNoteOn(int midiNote, int velocity = 100);
    void uiNoteOff(int midiNote);
    void uiSelectProgram(int prog0to99);
    void uiPanicAllNotesOff();

    // ROM / SysEx file I/O
    bool autoDiscoverAndLoadRom();
    bool loadRomFile(const juce::File& file, juce::String& statusOut);
    bool loadSysexFile(const juce::File& file, juce::String& statusOut);
    bool exportCurrentProgramSysex(const juce::File& file, juce::String& statusOut);
    std::vector<std::string> getProgramNames();

    UiSnapshot getUiSnapshot();
    juce::AudioProcessorValueTreeState& apvts() { return apvts_; }

private:
    static juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();
    bool tryLoadRomFromDirectory(const juce::File& dir);
    void syncApvtsToBoardLocked();
    void updateSnapshotLocked();

    pvs::ProphetVsBoard board_;
    pvs::ProphetVsEngine engine_;
    std::mutex hwMutex_;

    juce::AudioProcessorValueTreeState apvts_;
    std::string romStatus_ = "No ROM Loaded";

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

    std::array<bool, 128> heldNotes_{};
    UiSnapshot snapshot_;
    std::mutex snapMutex_;
};
