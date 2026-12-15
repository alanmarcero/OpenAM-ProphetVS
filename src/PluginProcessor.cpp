#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

bool isHighRomName(const juce::String& nameLower) {
    return nameLower.contains("most") || nameLower.contains("high") || nameLower.contains("msb")
        || nameLower.contains("even") || nameLower.contains("u23") || nameLower.contains("_h");
}

bool isLowRomName(const juce::String& nameLower) {
    return nameLower.contains("least") || nameLower.contains("low") || nameLower.contains("lsb")
        || nameLower.contains("odd") || nameLower.contains("u24") || nameLower.contains("_l");
}

} // namespace

OpenAmProphetVsProcessor::OpenAmProphetVsProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "PARAMS", createParameterLayout()) {
    autoDiscoverAndLoadRom();
    std::lock_guard<std::mutex> lock(hwMutex_);
    updateSnapshotLocked();
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAmProphetVsProcessor::createParameterLayout() {
    std::vector<std::unique_ptr<juce::RangedAudioParameter>> params;
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("joyX", 1), "Vector Joystick X (A-C)",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("joyY", 1), "Vector Joystick Y (B-D)",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("modWheel", 1), "Mod Wheel",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("dataSlider", 1), "Data Entry Slider",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("masterVol", 1), "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.92f));
    params.push_back(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("stereoBal", 1), "Stereo Balance",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f));
    params.push_back(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("authenticDac", 1), "Authentic 12-bit 31.25kHz DAC", true));
    return { params.begin(), params.end() };
}

bool OpenAmProphetVsProcessor::tryLoadRomFromDirectory(const juce::File& dir) {
    if (!dir.isDirectory()) return false;

    juce::Array<juce::File> bins;
    dir.findChildFiles(bins, juce::File::findFiles, false, "*.bin;*.BIN;*.rom;*.ROM");

    juce::File msbFile, lsbFile, full64k;
    for (const auto& f : bins) {
        auto sz = f.getSize();
        auto lower = f.getFileName().toLowerCase();
        if (sz == 65536 && (lower.contains("vs") || lower.contains("prophet"))) {
            full64k = f;
        } else if (sz == 32768) {
            if (isHighRomName(lower)) msbFile = f;
            else if (isLowRomName(lower)) lsbFile = f;
        }
    }

    if (msbFile.existsAsFile() && lsbFile.existsAsFile()) {
        juce::MemoryBlock mbH, mbL;
        if (msbFile.loadFileAsData(mbH) && lsbFile.loadFileAsData(mbL)) {
            if (board_.loadRomSplit(static_cast<const uint8_t*>(mbH.getData()), mbH.getSize(),
                                    static_cast<const uint8_t*>(mbL.getData()), mbL.getSize())) {
                board_.reset(true);
                board_.bootToReady();
                romStatus_ = "Prophet VS OS r1.2 (" + dir.getFileName().toStdString() + ")";
                return true;
            }
        }
    }

    if (full64k.existsAsFile()) {
        juce::MemoryBlock mb;
        if (full64k.loadFileAsData(mb)) {
            if (board_.loadRomInterleaved(static_cast<const uint8_t*>(mb.getData()), mb.getSize())) {
                board_.reset(true);
                board_.bootToReady();
                romStatus_ = full64k.getFileName().toStdString();
                return true;
            }
        }
    }

    // Also check for Prophet VS ROM .zip in this directory
    juce::Array<juce::File> zips;
    dir.findChildFiles(zips, juce::File::findFiles, false, "*Prophet*VS*.zip;*prophet*vs*.zip");
    for (const auto& zf : zips) {
        juce::String dummy;
        if (loadRomFile(zf, dummy)) return true;
    }
    return false;
}

bool OpenAmProphetVsProcessor::autoDiscoverAndLoadRom() {
    std::vector<juce::File> candidates;
    candidates.push_back(juce::File::getCurrentWorkingDirectory().getChildFile("roms"));
    candidates.push_back(juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                             .getParentDirectory().getChildFile("roms"));
    candidates.push_back(juce::File::getSpecialLocation(juce::File::currentExecutableFile)
                             .getParentDirectory().getParentDirectory().getChildFile("roms"));
    candidates.push_back(juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                             .getChildFile("OpenAM-ProphetVS").getChildFile("roms"));
    candidates.push_back(juce::File::getSpecialLocation(juce::File::userApplicationDataDirectory)
                             .getChildFile("OpenAM-ProphetVS").getChildFile("roms"));
    candidates.push_back(juce::File("C:/Users/Alan/Development/OpenAM-ProphetVS/roms"));
    candidates.push_back(juce::File::getSpecialLocation(juce::File::userHomeDirectory).getChildFile("Downloads"));

    for (const auto& dir : candidates) {
        if (tryLoadRomFromDirectory(dir)) return true;
    }
    romStatus_ = "Place v1.2 High/Low EPROMs in roms/ or click LOAD ROM";
    return false;
}

bool OpenAmProphetVsProcessor::loadRomFile(const juce::File& file, juce::String& statusOut) {
    if (!file.existsAsFile()) {
        statusOut = "File not found.";
        return false;
    }

    auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".zip") {
        juce::ZipFile zip(file);
        juce::MemoryBlock mbH, mbL, mb64;
        for (int i = 0; i < zip.getNumEntries(); ++i) {
            const auto* e = zip.getEntry(i);
            if (!e || e->filename.endsWithChar('/')) continue;
            auto lower = e->filename.toLowerCase();
            if (e->uncompressedSize == 32768) {
                std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
                if (!is) continue;
                if (isHighRomName(lower) || mbH.getSize() == 0) {
                    if (isLowRomName(lower) && mbL.getSize() == 0) is->readIntoMemoryBlock(mbL);
                    else is->readIntoMemoryBlock(mbH);
                } else if (mbL.getSize() == 0) {
                    is->readIntoMemoryBlock(mbL);
                }
            } else if (e->uncompressedSize == 65536) {
                std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
                if (is) is->readIntoMemoryBlock(mb64);
            }
        }
        std::lock_guard<std::mutex> lock(hwMutex_);
        if (mbH.getSize() == 32768 && mbL.getSize() == 32768 &&
            board_.loadRomSplit(static_cast<const uint8_t*>(mbH.getData()), mbH.getSize(),
                                static_cast<const uint8_t*>(mbL.getData()), mbL.getSize())) {
            board_.reset(true);
            board_.bootToReady();
            engine_.resetAudio();
            romStatus_ = "Prophet VS OS r1.2 (" + file.getFileName().toStdString() + ")";
            updateSnapshotLocked();
            statusOut = "Loaded High+Low EPROMs from ZIP.";
            return true;
        }
        if (mb64.getSize() == 65536 &&
            board_.loadRomInterleaved(static_cast<const uint8_t*>(mb64.getData()), mb64.getSize())) {
            board_.reset(true);
            board_.bootToReady();
            engine_.resetAudio();
            romStatus_ = file.getFileName().toStdString();
            updateSnapshotLocked();
            statusOut = "Loaded 64KB ROM from ZIP.";
            return true;
        }
        statusOut = "ZIP does not contain valid Prophet VS EPROMs.";
        return false;
    }

    if (file.getSize() == 65536) {
        juce::MemoryBlock mb;
        if (file.loadFileAsData(mb)) {
            std::lock_guard<std::mutex> lock(hwMutex_);
            if (board_.loadRomInterleaved(static_cast<const uint8_t*>(mb.getData()), mb.getSize())) {
                board_.reset(true);
                board_.bootToReady();
                engine_.resetAudio();
                romStatus_ = file.getFileName().toStdString();
                updateSnapshotLocked();
                statusOut = "Loaded 64KB Prophet VS ROM.";
                return true;
            }
        }
    } else if (file.getSize() == 32768) {
        // Look for sibling High/Low companion EPROM in the same directory
        std::lock_guard<std::mutex> lock(hwMutex_);
        if (tryLoadRomFromDirectory(file.getParentDirectory())) {
            engine_.resetAudio();
            updateSnapshotLocked();
            statusOut = "Loaded High & Low EPROM pair.";
            return true;
        }
    }

    statusOut = "Unsupported ROM file (select v1.2 ZIP, 64KB interleaved BIN, or High/Low 32KB BIN pair).";
    return false;
}

bool OpenAmProphetVsProcessor::loadSysexFile(const juce::File& file, juce::String& statusOut) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() < 8) {
        statusOut = "Failed to read SysEx file.";
        return false;
    }
    const auto* bytes = static_cast<const uint8_t*>(mb.getData());
    if (bytes[0] != 0xF0) {
        statusOut = "Not a valid MIDI SysEx (.syx) file.";
        return false;
    }
    std::lock_guard<std::mutex> lock(hwMutex_);
    if (!board_.romLoaded()) {
        statusOut = "Load Prophet VS ROM first.";
        return false;
    }
    // Feed raw SysEx stream directly into the 6850 MIDI ACIA and clock the 68000 to ingest it!
    board_.sendMidiIn(bytes, mb.getSize());
    int cyclesToProcess = static_cast<int>(mb.getSize()) * 3200 + 800000;
    board_.stepCycles(std::min(cyclesToProcess, 60000000));
    updateSnapshotLocked();
    statusOut = "Sent " + juce::String(mb.getSize()) + " bytes to Prophet VS MIDI ACIA.";
    return true;
}

bool OpenAmProphetVsProcessor::exportCurrentProgramSysex(const juce::File& file, juce::String& statusOut) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    if (!board_.romLoaded()) {
        statusOut = "No ROM loaded.";
        return false;
    }
    // Pack current program into authentic Sequential Circuits Prophet VS single-program SysEx
    // Format: F0 01 0A 02 <progNum> <nibblized 82 bytes = 164 bytes> F7
    int prog = board_.currentProgram();
    const auto& nv = board_.nvram();
    size_t off = static_cast<size_t>(prog) * 0x52u;
    std::vector<uint8_t> syx;
    syx.reserve(170);
    syx.push_back(0xF0);
    syx.push_back(0x01); // Sequential Circuits
    syx.push_back(0x0A); // Prophet VS
    syx.push_back(0x02); // Program data
    syx.push_back(static_cast<uint8_t>(prog & 0x7F));
    for (size_t i = 0; i < 0x52u; ++i) {
        uint8_t b = nv[off + i];
        syx.push_back(static_cast<uint8_t>(b & 0x0Fu));
        syx.push_back(static_cast<uint8_t>((b >> 4) & 0x0Fu));
    }
    syx.push_back(0xF7);

    if (file.replaceWithData(syx.data(), syx.size())) {
        statusOut = "Exported Program " + juce::String(prog) + " SysEx.";
        return true;
    }
    statusOut = "Failed to write SysEx file.";
    return false;
}

void OpenAmProphetVsProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    engine_.prepare(sampleRate);
}

void OpenAmProphetVsProcessor::releaseResources() {}

bool OpenAmProphetVsProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenAmProphetVsProcessor::syncApvtsToBoardLocked() {
    auto readParam = [&](const char* id) {
        auto* p = apvts_.getRawParameterValue(id);
        return p ? p->load() : 0.0f;
    };
    float jx = readParam("joyX");
    float jy = readParam("joyY");
    float mw = readParam("modWheel");
    float ds = readParam("dataSlider");
    float mv = readParam("masterVol");
    float sb = readParam("stereoBal");
    bool auth = readParam("authenticDac") >= 0.5f;

    if (std::abs(jx - lastApvtsJoyX_) > 1e-4f || std::abs(jy - lastApvtsJoyY_) > 1e-4f) {
        joyX_ = jx; joyY_ = jy;
        lastApvtsJoyX_ = jx; lastApvtsJoyY_ = jy;
        board_.setJoystick(joyX_, joyY_);
    }
    if (std::abs(mw - lastApvtsMod_) > 1e-4f) {
        modWheel_ = mw; lastApvtsMod_ = mw;
        board_.setModWheel(modWheel_);
    }
    if (std::abs(ds - lastApvtsData_) > 1e-4f) {
        dataSlider_ = ds; lastApvtsData_ = ds;
        board_.setDataSlider(dataSlider_);
    }
    if (std::abs(mv - lastApvtsVol_) > 1e-4f) {
        masterVol_ = mv; lastApvtsVol_ = mv;
        board_.setMasterVolume(masterVol_);
    }
    if (std::abs(sb - lastApvtsBal_) > 1e-4f) {
        stereoBal_ = sb; lastApvtsBal_ = sb;
        board_.setStereoBalance(stereoBal_);
    }
    authenticDac_ = auth;
    engine_.setAuthenticDacMode(authenticDac_);
}

void OpenAmProphetVsProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const int numSamples = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2) {
        buffer.clear();
        return;
    }

    std::lock_guard<std::mutex> lock(hwMutex_);
    syncApvtsToBoardLocked();

    // Route incoming DAW MIDI through the Prophet VS MC6850 ACIA & track keyboard state
    for (const auto metadata : midiMessages) {
        const auto msg = metadata.getMessage();
        const uint8_t* raw = msg.getRawData();
        const int sz = msg.getRawDataSize();
        if (sz > 0) {
            board_.sendMidiIn(raw, static_cast<size_t>(sz));
        }
        if (msg.isNoteOn()) {
            heldNotes_[msg.getNoteNumber() & 127] = true;
        } else if (msg.isNoteOff()) {
            heldNotes_[msg.getNoteNumber() & 127] = false;
        } else if (msg.isAllNotesOff() || msg.isAllSoundOff()) {
            heldNotes_.fill(false);
        } else if (msg.isPitchWheel()) {
            pitchWheel_ = (static_cast<float>(msg.getPitchWheelValue()) - 8192.0f) / 8192.0f;
            board_.setPitchWheel(pitchWheel_);
        } else if (msg.isControllerOfType(1)) {
            modWheel_ = msg.getControllerValue() / 127.0f;
            board_.setModWheel(modWheel_);
        } else if (msg.isControllerOfType(64)) {
            board_.setSustainPedal(msg.getControllerValue() >= 64);
        } else if (msg.isChannelPressure()) {
            pressure_ = msg.getChannelPressureValue() / 127.0f;
            board_.setPressure(pressure_);
        }
    }

    engine_.renderBlock(board_, buffer.getWritePointer(0), buffer.getWritePointer(1), numSamples);

    // Emit any MIDI Out bytes generated by the 68000 (e.g. Arpeggiator / SysEx dumps!)
    midiMessages.clear();
    auto txBytes = board_.drainMidiOut();
    if (!txBytes.empty()) {
        // Basic framing for single-byte clock/realtime or 3-byte channel messages
        size_t i = 0;
        while (i < txBytes.size()) {
            uint8_t st = txBytes[i];
            if (st >= 0xF8) {
                midiMessages.addEvent(juce::MidiMessage(st), 0);
                ++i;
            } else if ((st & 0xF0) == 0xC0 || (st & 0xF0) == 0xD0) {
                if (i + 1 < txBytes.size()) midiMessages.addEvent(juce::MidiMessage(st, txBytes[i + 1]), 0);
                i += 2;
            } else if ((st & 0x80) != 0 && st < 0xF0) {
                if (i + 2 < txBytes.size()) midiMessages.addEvent(juce::MidiMessage(st, txBytes[i + 1], txBytes[i + 2]), 0);
                i += 3;
            } else {
                ++i;
            }
        }
    }

    updateSnapshotLocked();
}

void OpenAmProphetVsProcessor::updateSnapshotLocked() {
    UiSnapshot s;
    s.romLoaded = board_.romLoaded();
    s.romStatus = romStatus_;
    s.audioUnmuted = board_.audioUnmuted();
    s.currentProgram = board_.currentProgram();
    s.programName = board_.getCurrentProgramName();
    s.segLeft = board_.sevenSegLeftDigit();
    s.segRight = board_.sevenSegRightDigit();

    board_.lcd().getRawLines(s.lcdLine0, s.lcdLine1);
    s.lcdCgram = board_.lcd().cgram();
    s.lcdAscii0 = board_.lcd().getLineAscii(0);
    s.lcdAscii1 = board_.lcd().getLineAscii(1);
    s.lcdCursorOn = board_.lcd().cursorOn();
    s.lcdCursorRow = board_.lcd().cursorRow();
    s.lcdCursorCol = board_.lcd().cursorCol();

    s.ledSplit    = board_.ledSplit();
    s.ledDouble   = board_.ledDouble();
    s.ledWrite    = board_.ledWrite();
    s.ledChorusL  = board_.ledChorusL();
    s.ledChorusR  = board_.ledChorusR();
    s.ledCart     = board_.ledCart();
    s.ledArpHold  = board_.ledArpHold();
    s.ledArpOn    = board_.ledArpOn();
    s.ledCompare  = board_.ledCompare();
    s.ledWaveform = board_.ledWaveform();
    s.ledMidi     = board_.midiLedOn();

    s.joyX = joyX_;
    s.joyY = joyY_;
    s.pitchWheel = pitchWheel_;
    s.modWheel = modWheel_;
    s.dataSlider = dataSlider_;
    s.masterVol = masterVol_;
    s.stereoBal = stereoBal_;
    s.pressure = pressure_;
    s.authenticDac = authenticDac_;

    // Read live edit buffer straight from 68000 Work RAM ($C000..$C073)
    for (int o = 0; o < 4; ++o) {
        s.oscWave[o]   = board_.workRamByte(static_cast<uint16_t>(0xC000 + o)) & 0x7F;
        s.oscCoarse[o] = board_.workRamByte(static_cast<uint16_t>(0xC004 + o));
        s.oscFine[o]   = board_.workRamByte(static_cast<uint16_t>(0xC008 + o));
        std::array<int16_t, 128> w12{};
        board_.getWaveformSamples(s.oscWave[o], w12);
        for (int k = 0; k < 128; ++k) s.cornerWaves[o][k] = static_cast<float>(w12[k]) * (1.0f / 2048.0f);
    }
    s.cutoff       = board_.workRamByte(0xC00C);
    s.resonance    = board_.workRamByte(0xC00D);
    s.filterEnvAmt = board_.workRamByte(0xC00E);
    s.lfo1Rate     = board_.workRamByte(0xC011);
    s.lfo2Rate     = board_.workRamByte(0xC012);
    s.kbMode       = board_.workRamByte(0xC03B);
    s.unisonDetune = board_.workRamByte(0xC040);
    s.glideAmount  = board_.workRamByte(0xC041);
    s.chorusRate   = board_.workRamByte(0xC043);
    s.chorusDepth  = board_.workRamByte(0xC044);

    for (int pt = 0; pt < 5; ++pt) {
        int8_t mx = static_cast<int8_t>(board_.workRamByte(static_cast<uint16_t>(0xC02F + pt)));
        int8_t my = static_cast<int8_t>(board_.workRamByte(static_cast<uint16_t>(0xC034 + pt)));
        s.mixEnvX[pt] = std::clamp(static_cast<float>(mx) / 63.0f, -1.0f, 1.0f);
        s.mixEnvY[pt] = std::clamp(static_cast<float>(my) / 63.0f, -1.0f, 1.0f);
    }

    const auto& dac = board_.dac();
    s.voiceLevel = engine_.voiceLevels();
    s.activeVoiceMask = 0;
    for (int v = 0; v < 8; ++v) {
        s.voiceCutoff[v] = static_cast<float>(dac.vcfCv[v]) * (1.0f / 65535.0f);
        s.voicePan[v]    = static_cast<float>(dac.panCv[v]) * (1.0f / 65535.0f);
        for (int o = 0; o < 4; ++o) {
            s.voiceMix[v][o] = static_cast<float>(dac.mixGain[v][o]) * (1.0f / 65535.0f);
        }
        s.voiceNotes[v] = board_.workRamByte(static_cast<uint16_t>(0xC8A6 + v));
        if (dac.vcaCv[v] > 512 || s.voiceLevel[v] > 0.008f) {
            s.activeVoiceMask |= static_cast<uint8_t>(1u << v);
        }
    }

    s.heldNotes = heldNotes_;
    s.peakL = engine_.outputPeakL();
    s.peakR = engine_.outputPeakR();
    s.scope = engine_.scopeBuffer();
    s.scopePos = engine_.scopeWritePos();

    std::lock_guard<std::mutex> sl(snapMutex_);
    snapshot_ = s;
}

OpenAmProphetVsProcessor::UiSnapshot OpenAmProphetVsProcessor::getUiSnapshot() {
    std::lock_guard<std::mutex> sl(snapMutex_);
    return snapshot_;
}

void OpenAmProphetVsProcessor::uiTapButton(pvs::ButtonId btn, int holdMs) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.tapButton(btn, holdMs);
}

void OpenAmProphetVsProcessor::uiSetButtonHeld(pvs::ButtonId btn, bool held) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.setButtonHeld(btn, held);
}

void OpenAmProphetVsProcessor::uiPressCombo(pvs::ButtonId mod, pvs::ButtonId key) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.pressButtonCombo(mod, key, 45);
}

void OpenAmProphetVsProcessor::uiSetJoystick(float x, float y) {
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        joyX_ = std::clamp(x, -1.0f, 1.0f);
        joyY_ = std::clamp(y, -1.0f, 1.0f);
        lastApvtsJoyX_ = joyX_;
        lastApvtsJoyY_ = joyY_;
        board_.setJoystick(joyX_, joyY_);
    }
    if (auto* p = apvts_.getParameter("joyX")) p->setValueNotifyingHost(p->convertTo0to1(joyX_));
    if (auto* p = apvts_.getParameter("joyY")) p->setValueNotifyingHost(p->convertTo0to1(joyY_));
}

void OpenAmProphetVsProcessor::uiSetPitchWheel(float bipolar) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    pitchWheel_ = std::clamp(bipolar, -1.0f, 1.0f);
    board_.setPitchWheel(pitchWheel_);
}

void OpenAmProphetVsProcessor::uiSetModWheel(float unipolar) {
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        modWheel_ = std::clamp(unipolar, 0.0f, 1.0f);
        lastApvtsMod_ = modWheel_;
        board_.setModWheel(modWheel_);
    }
    if (auto* p = apvts_.getParameter("modWheel")) p->setValueNotifyingHost(modWheel_);
}

void OpenAmProphetVsProcessor::uiSetDataSlider(float unipolar) {
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        dataSlider_ = std::clamp(unipolar, 0.0f, 1.0f);
        lastApvtsData_ = dataSlider_;
        board_.setDataSlider(dataSlider_);
    }
    if (auto* p = apvts_.getParameter("dataSlider")) p->setValueNotifyingHost(dataSlider_);
}

void OpenAmProphetVsProcessor::uiSetMasterVolume(float unipolar) {
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        masterVol_ = std::clamp(unipolar, 0.0f, 1.0f);
        lastApvtsVol_ = masterVol_;
        board_.setMasterVolume(masterVol_);
    }
    if (auto* p = apvts_.getParameter("masterVol")) p->setValueNotifyingHost(masterVol_);
}

void OpenAmProphetVsProcessor::uiSetStereoBalance(float bipolar) {
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        stereoBal_ = std::clamp(bipolar, -1.0f, 1.0f);
        lastApvtsBal_ = stereoBal_;
        board_.setStereoBalance(stereoBal_);
    }
    if (auto* p = apvts_.getParameter("stereoBal")) p->setValueNotifyingHost(p->convertTo0to1(stereoBal_));
}

void OpenAmProphetVsProcessor::uiSetPressure(float unipolar) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    pressure_ = std::clamp(unipolar, 0.0f, 1.0f);
    board_.setPressure(pressure_);
}

void OpenAmProphetVsProcessor::uiSetSustain(bool down) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.setSustainPedal(down);
}

void OpenAmProphetVsProcessor::uiSetAuthenticDac(bool authentic) {
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        authenticDac_ = authentic;
        engine_.setAuthenticDacMode(authentic);
    }
    if (auto* p = apvts_.getParameter("authenticDac")) p->setValueNotifyingHost(authentic ? 1.0f : 0.0f);
}

void OpenAmProphetVsProcessor::uiNoteOn(int midiNote, int velocity) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    heldNotes_[midiNote & 127] = true;
    board_.keyboardNoteOn(midiNote, velocity);
}

void OpenAmProphetVsProcessor::uiNoteOff(int midiNote) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    heldNotes_[midiNote & 127] = false;
    board_.keyboardNoteOff(midiNote);
}

void OpenAmProphetVsProcessor::uiSelectProgram(int prog0to99) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.selectProgram(prog0to99);
}

void OpenAmProphetVsProcessor::uiPanicAllNotesOff() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    for (int n = 0; n < 128; ++n) {
        if (heldNotes_[n]) {
            board_.keyboardNoteOff(n);
            heldNotes_[n] = false;
        }
    }
    uint8_t cc[3] = { 0xB0, 123, 0 };
    board_.sendMidiIn(cc, 3);
}

std::vector<std::string> OpenAmProphetVsProcessor::getProgramNames() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    std::vector<std::string> names;
    names.reserve(100);
    for (int i = 0; i < 100; ++i) names.push_back(board_.getProgramName(i));
    return names;
}

int OpenAmProphetVsProcessor::getCurrentProgram() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    return board_.currentProgram();
}

void OpenAmProphetVsProcessor::setCurrentProgram(int index) {
    uiSelectProgram(index);
}

const juce::String OpenAmProphetVsProcessor::getProgramName(int index) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    return juce::String::formatted("%02d ", std::clamp(index, 0, 99)) + juce::String(board_.getProgramName(index));
}

void OpenAmProphetVsProcessor::changeProgramName(int, const juce::String&) {}

void OpenAmProphetVsProcessor::getStateInformation(juce::MemoryBlock& destData) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    juce::ValueTree root("OpenAMProphetVSState");
    root.setProperty("version", 1, nullptr);
    root.setProperty("program", board_.currentProgram(), nullptr);
    root.setProperty("joyX", joyX_, nullptr);
    root.setProperty("joyY", joyY_, nullptr);
    root.setProperty("masterVol", masterVol_, nullptr);
    root.setProperty("stereoBal", stereoBal_, nullptr);
    root.setProperty("authenticDac", authenticDac_, nullptr);
    root.setProperty("nvram", juce::MemoryBlock(board_.nvram().data(), board_.nvram().size()), nullptr);
    if (auto xml = root.createXml()) copyXmlToBinary(*xml, destData);
}

void OpenAmProphetVsProcessor::setStateInformation(const void* data, int sizeInBytes) {
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (!xml) return;
    juce::ValueTree root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid()) return;

    std::lock_guard<std::mutex> lock(hwMutex_);
    if (auto* mb = root.getProperty("nvram").getBinaryData()) {
        if (mb->getSize() == pvs::ProphetVsBoard::kNvramSize) {
            board_.loadNvram(static_cast<const uint8_t*>(mb->getData()), mb->getSize());
            if (board_.romLoaded()) {
                board_.reset(false);
                board_.bootToReady();
            }
        }
    }
    joyX_ = static_cast<float>(root.getProperty("joyX", 0.0));
    joyY_ = static_cast<float>(root.getProperty("joyY", 0.0));
    masterVol_ = static_cast<float>(root.getProperty("masterVol", 0.92));
    stereoBal_ = static_cast<float>(root.getProperty("stereoBal", 0.0));
    authenticDac_ = static_cast<bool>(root.getProperty("authenticDac", true));
    board_.setJoystick(joyX_, joyY_);
    board_.setMasterVolume(masterVol_);
    board_.setStereoBalance(stereoBal_);
    engine_.setAuthenticDacMode(authenticDac_);
    int prog = static_cast<int>(root.getProperty("program", 0));
    board_.selectProgram(prog);
    updateSnapshotLocked();
}

juce::AudioProcessorEditor* OpenAmProphetVsProcessor::createEditor() {
    return new OpenAmProphetVsEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAmProphetVsProcessor();
}
