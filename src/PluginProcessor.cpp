#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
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

template <size_t N>
void copyStr(char (&dst)[N], const std::string& src) noexcept {
    const size_t n = std::min(src.size(), N - 1);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

void setParamSilently(juce::AudioProcessorValueTreeState& apvts, const char* id, float plainVal) {
    if (auto* p = apvts.getParameter(id))
        p->setValueNotifyingHost(p->convertTo0to1(plainVal));
}

} // namespace

OpenAmProphetVsProcessor::OpenAmProphetVsProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      apvts_(*this, nullptr, "PARAMS", createParameterLayout()) {
    (void)suite::StandaloneAudioBridge::instance();
    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-ProphetVS")
                         .getChildFile("UserBanks");
    if (wrapperType != wrapperType_Undefined) {
        extSettings_.loadDefaults("OpenAM-ProphetVS");
        patchManager_.loadDatabase();
    }
    rtSettings_.publish(extSettings_.rt);

    autoDiscoverAndLoadRom();
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        board_.setTurboMidi(extSettings_.rt.turboMidi);
        updateSnapshotLocked();
    }

    lastSavedTree_ = capturePatchStateTree();
    const auto initBlock = capturePatchStateBlock();
    abSlots_.captureCurrentIntoActive(initBlock);
    undo_.reset(initBlock);

    rebuildPatchManagerBanks();
    lastSession_.initialize();
    if (juce::MessageManager::getInstanceWithoutCreating() != nullptr)
        startTimerHz(5);
}

OpenAmProphetVsProcessor::~OpenAmProphetVsProcessor() {
    stopTimer();
    lastSession_.shutdown();
}

void OpenAmProphetVsProcessor::timerCallback() {
    undo_.pushSnapshot(capturePatchStateBlock(), "panel");
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAmProphetVsProcessor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto pctFmt = [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto biPctFmt = [](float v, int) {
        const int p = juce::roundToInt(v * 100.0f);
        return (p > 0 ? "+" : "") + juce::String(p) + "%";
    };
    auto intFmt = [](int v, int) { return juce::String(v); };

    // Performance & Output group — preserves all 7 original v1 parameter IDs!
    auto perfGroup = std::make_unique<juce::AudioProcessorParameterGroup>("perf", "Performance & Output", "|");
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("joyX", 1), "Vector Joystick X (A-C)",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(biPctFmt)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("joyY", 1), "Vector Joystick Y (B-D)",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(biPctFmt)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("modWheel", 1), "Mod Wheel",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("dataSlider", 1), "Data Entry Slider",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("masterVol", 1), "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.92f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("stereoBal", 1), "Stereo Balance",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(biPctFmt)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("authenticDac", 1), "Authentic 12-bit 31.25kHz DAC", true));
    layout.add(std::move(perfGroup));

    // Vector Oscillators group (bridged to 68000 Edit Buffer $C000..$C003)
    auto oscGroup = std::make_unique<juce::AudioProcessorParameterGroup>("osc", "Vector Oscillators", "|");
    oscGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("oscWaveA", 1), "Osc A Wave", 0, 127, 33,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    oscGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("oscWaveB", 1), "Osc B Wave", 0, 127, 48,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    oscGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("oscWaveC", 1), "Osc C Wave", 0, 127, 64,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    oscGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("oscWaveD", 1), "Osc D Wave", 0, 127, 82,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    layout.add(std::move(oscGroup));

    // CEM3379 Filter & Modulation group (bridged to Edit Buffer $C00C..$C044)
    auto fltGroup = std::make_unique<juce::AudioProcessorParameterGroup>("flt", "Filter & Modulation", "|");
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("filterCutoff", 1), "Filter Cutoff", 0, 99, 68,
        juce::AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) {
            const float hz = 25.0f * std::pow(640.0f, static_cast<float>(v) / 99.0f);
            return hz >= 1000.0f ? juce::String(hz / 1000.0f, 2) + " kHz" : juce::String(juce::roundToInt(hz)) + " Hz";
        })));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("filterRes", 1), "Filter Resonance", 0, 99, 26,
        juce::AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) { return juce::String(v) + "%"; })));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("filterEnvAmt", 1), "Filter Env Amount", 0, 99, 42,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("lfo1Rate", 1), "LFO 1 Rate", 0, 99, 46,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("lfo2Rate", 1), "LFO 2 Rate", 0, 99, 32,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("chorusRate", 1), "Chorus Rate", 0, 99, 26,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("chorusDepth", 1), "Chorus Depth", 0, 99, 48,
        juce::AudioParameterIntAttributes().withStringFromValueFunction([](int v, int) { return juce::String(v) + "%"; })));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("glide", 1), "Glide Amount", 0, 99, 0,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    fltGroup->addChild(std::make_unique<juce::AudioParameterInt>(
        juce::ParameterID("unisonDetune", 1), "Unison Detune", 0, 7, 0,
        juce::AudioParameterIntAttributes().withStringFromValueFunction(intFmt)));
    layout.add(std::move(fltGroup));

    return layout;
}

bool OpenAmProphetVsProcessor::tryLoadRomFromDirectory(const juce::File& dir) {
    if (!dir.isDirectory()) return false;

    juce::Array<juce::File> bins;
    dir.findChildFiles(bins, juce::File::findFiles, false, "*.bin;*.BIN;*.rom;*.ROM");

    juce::File msbFile, lsbFile, full64k;
    for (const auto& f : bins) {
        const auto sz = f.getSize();
        const auto lower = f.getFileName().toLowerCase();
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
                loadedRomPath_ = msbFile.getFullPathName();
                loadedRomSha256_ = suite::sha256Hex(board_.rom().data(), board_.rom().size());
                loadedRomCrc32_ = suite::crc32(board_.rom().data(), board_.rom().size());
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
                loadedRomPath_ = full64k.getFullPathName();
                loadedRomSha256_ = suite::sha256Hex(board_.rom().data(), board_.rom().size());
                loadedRomCrc32_ = suite::crc32(board_.rom().data(), board_.rom().size());
                romStatus_ = full64k.getFileName().toStdString();
                return true;
            }
        }
    }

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

    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".zip") {
        juce::ZipFile zip(file);
        juce::MemoryBlock mbH, mbL, mb64;
        for (int i = 0; i < zip.getNumEntries(); ++i) {
            const auto* e = zip.getEntry(i);
            if (!e || e->filename.endsWithChar('/')) continue;
            const auto lower = e->filename.toLowerCase();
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
            loadedRomPath_ = file.getFullPathName();
            loadedRomSha256_ = suite::sha256Hex(board_.rom().data(), board_.rom().size());
            loadedRomCrc32_ = suite::crc32(board_.rom().data(), board_.rom().size());
            romStatus_ = "Prophet VS OS r1.2 (" + file.getFileName().toStdString() + ")";
            updateSnapshotLocked();
            lastSession_.markDirty();
            statusOut = "Loaded High+Low EPROMs from ZIP.";
            return true;
        }
        if (mb64.getSize() == 65536 &&
            board_.loadRomInterleaved(static_cast<const uint8_t*>(mb64.getData()), mb64.getSize())) {
            board_.reset(true);
            board_.bootToReady();
            engine_.resetAudio();
            loadedRomPath_ = file.getFullPathName();
            loadedRomSha256_ = suite::sha256Hex(board_.rom().data(), board_.rom().size());
            loadedRomCrc32_ = suite::crc32(board_.rom().data(), board_.rom().size());
            romStatus_ = file.getFileName().toStdString();
            updateSnapshotLocked();
            lastSession_.markDirty();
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
                loadedRomPath_ = file.getFullPathName();
                loadedRomSha256_ = suite::sha256Hex(board_.rom().data(), board_.rom().size());
                loadedRomCrc32_ = suite::crc32(board_.rom().data(), board_.rom().size());
                romStatus_ = file.getFileName().toStdString();
                updateSnapshotLocked();
                lastSession_.markDirty();
                statusOut = "Loaded 64KB Prophet VS ROM.";
                return true;
            }
        }
    } else if (file.getSize() == 32768) {
        std::lock_guard<std::mutex> lock(hwMutex_);
        if (tryLoadRomFromDirectory(file.getParentDirectory())) {
            engine_.resetAudio();
            updateSnapshotLocked();
            lastSession_.markDirty();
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
    board_.sendMidiIn(bytes, mb.getSize());
    const int cyclesToProcess = static_cast<int>(mb.getSize()) * 3200 + 800000;
    board_.stepCycles(std::min(cyclesToProcess, 60000000));
    updateSnapshotLocked();
    lastSession_.markDirty();
    statusOut = "Sent " + juce::String(mb.getSize()) + " bytes to Prophet VS MIDI ACIA.";
    return true;
}

bool OpenAmProphetVsProcessor::exportCurrentProgramSysex(const juce::File& file, juce::String& statusOut) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    const int prog = std::clamp(board_.currentProgram(), 0, 99);
    const auto& nv = board_.nvram();
    const size_t off = static_cast<size_t>(prog) * 0x52u;
    std::vector<uint8_t> syx;
    syx.reserve(170);
    syx.push_back(0xF0);
    syx.push_back(0x01); // Sequential Circuits
    syx.push_back(0x0A); // Prophet VS
    syx.push_back(0x02); // Program data
    syx.push_back(static_cast<uint8_t>(prog & 0x7F));
    for (size_t i = 0; i < 0x52u && (off + i) < nv.size(); ++i) {
        const uint8_t b = nv[off + i];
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

bool OpenAmProphetVsProcessor::exportNvramBackup(const juce::File& file) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    return file.replaceWithData(board_.nvram().data(), board_.nvram().size());
}

bool OpenAmProphetVsProcessor::importNvramBackup(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() != pvs::ProphetVsBoard::kNvramSize)
        return false;
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.loadNvram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (board_.romLoaded()) {
        board_.reset(false);
        board_.bootToReady();
    }
    updateSnapshotLocked();
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::loadCartridgeFile(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() < 128)
        return false;
    std::lock_guard<std::mutex> lock(hwMutex_);
    board_.loadCartRam(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    updateSnapshotLocked();
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::exportCartridgeFile(const juce::File& file) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    return file.replaceWithData(board_.cartRam().data(), board_.cartRam().size());
}

suite::HardwareRomInfo OpenAmProphetVsProcessor::buildHardwareRomInfo() const {
    std::lock_guard<std::mutex> lock(hwMutex_);
    suite::HardwareRomInfo info;
    info.isHardwareEmulator = true;
    info.expectedFiles = "Prophet VS OS v1.2 High/Low 32KB EPROM pair (U23/U24) or 64KB interleaved .bin / .zip";
    info.loadedPath = loadedRomPath_;
    info.sha256 = juce::String(loadedRomSha256_);
    info.crc32Hex = board_.romLoaded() ? juce::String::formatted("0x%08X", loadedRomCrc32_) : "";
    info.firmwareRevision = juce::String(romStatus_);
    info.dspTelemetry = juce::String::formatted("MC68000 @ 8.0 MHz | 4x I-625 31.25 kHz | Load %.1f%%", lastCpuPct_);
    return info;
}

void OpenAmProphetVsProcessor::prepareToPlay(double sampleRate, int /*samplesPerBlock*/) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    sampleRate_ = std::max(8000.0, sampleRate);
    engine_.prepare(sampleRate_);
    safetyLimiter_.prepare(sampleRate_);
    midiOutFramer_.reset();
    midiClockPhase_ = 0.0;
    hostWasPlaying_ = false;
}

void OpenAmProphetVsProcessor::releaseResources() {}

bool OpenAmProphetVsProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::disabled())
        return false;
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenAmProphetVsProcessor::enqueueCmd(const UiCmd& cmd) noexcept {
    uiCmdFifo_.push(cmd);
}

void OpenAmProphetVsProcessor::drainUiCommandsLocked() {
    UiCmd cmd;
    while (uiCmdFifo_.pop(cmd)) {
        switch (cmd.type) {
            case UiCmd::Type::TapButton:
                board_.tapButton(static_cast<pvs::ButtonId>(cmd.i1), cmd.i2);
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            case UiCmd::Type::SetButtonHeld:
                board_.setButtonHeld(static_cast<pvs::ButtonId>(cmd.i1), cmd.i2 != 0);
                break;
            case UiCmd::Type::PressCombo:
                board_.pressButtonCombo(static_cast<pvs::ButtonId>(cmd.i1),
                                        static_cast<pvs::ButtonId>(cmd.i2), 45);
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            case UiCmd::Type::Joystick:
                joyX_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                joyY_ = std::clamp(cmd.f2, -1.0f, 1.0f);
                lastApvtsJoyX_ = joyX_;
                lastApvtsJoyY_ = joyY_;
                board_.setJoystick(joyX_, joyY_);
                break;
            case UiCmd::Type::PitchWheel:
                pitchWheel_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                board_.setPitchWheel(pitchWheel_);
                break;
            case UiCmd::Type::ModWheel:
                modWheel_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                lastApvtsMod_ = modWheel_;
                board_.setModWheel(modWheel_);
                break;
            case UiCmd::Type::DataSlider:
                dataSlider_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                lastApvtsData_ = dataSlider_;
                board_.setDataSlider(dataSlider_);
                break;
            case UiCmd::Type::MasterVol:
                masterVol_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                lastApvtsVol_ = masterVol_;
                board_.setMasterVolume(masterVol_);
                break;
            case UiCmd::Type::StereoBal:
                stereoBal_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                lastApvtsBal_ = stereoBal_;
                board_.setStereoBalance(stereoBal_);
                break;
            case UiCmd::Type::Pressure:
                pressure_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                board_.setPressure(pressure_);
                break;
            case UiCmd::Type::Sustain:
                board_.setSustainPedal(cmd.i1 != 0);
                break;
            case UiCmd::Type::AuthenticDac:
                authenticDac_ = (cmd.i1 != 0);
                lastApvtsDac_ = authenticDac_;
                engine_.setAuthenticDacMode(authenticDac_);
                break;
            case UiCmd::Type::NoteOn:
                heldNotes_[static_cast<size_t>(cmd.i1 & 127)] = true;
                board_.keyboardNoteOn(cmd.i1 & 127, std::clamp(cmd.i2, 1, 127));
                break;
            case UiCmd::Type::NoteOff:
                heldNotes_[static_cast<size_t>(cmd.i1 & 127)] = false;
                board_.keyboardNoteOff(cmd.i1 & 127);
                break;
            case UiCmd::Type::SelectProgram:
                board_.selectProgram(std::clamp(cmd.i1, 0, 99));
                currentProgramAtomic_.store(board_.currentProgram(), std::memory_order_relaxed);
                patchDirty_.store(false, std::memory_order_relaxed);
                midiCc_.clearPerformance();
                break;
            case UiCmd::Type::Panic: {
                for (int n = 0; n < 128; ++n) {
                    if (heldNotes_[static_cast<size_t>(n)]) {
                        board_.keyboardNoteOff(n);
                        heldNotes_[static_cast<size_t>(n)] = false;
                    }
                }
                board_.setSustainPedal(false);
                const uint8_t cc120[3] = { 0xB0, 120, 0 };
                const uint8_t cc123[3] = { 0xB0, 123, 0 };
                board_.sendMidiIn(cc120, 3);
                board_.sendMidiIn(cc123, 3);
                midiCc_.clearPerformance();
                break;
            }
            case UiCmd::Type::SetMixEnvPoint: {
                const int pt = std::clamp(cmd.i1, 0, 4);
                const int8_t mx = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(cmd.f1 * 63.0f)), -63, 63));
                const int8_t my = static_cast<int8_t>(std::clamp(static_cast<int>(std::lround(cmd.f2 * 63.0f)), -63, 63));
                board_.setWorkRamByte(static_cast<uint16_t>(0xC02F + pt), static_cast<uint8_t>(mx));
                board_.setWorkRamByte(static_cast<uint16_t>(0xC034 + pt), static_cast<uint8_t>(my));
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            }
            case UiCmd::Type::SetOscWave: {
                const int o = std::clamp(cmd.i1, 0, 3);
                const uint8_t w = static_cast<uint8_t>(std::clamp(cmd.i2, 0, 127));
                board_.setWorkRamByte(static_cast<uint16_t>(0xC000 + o), w);
                lastApvtsOscWave_[static_cast<size_t>(o)] = w;
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            }
        }
    }
}

void OpenAmProphetVsProcessor::syncApvtsToBoardLocked() {
    const float jx = midiCc_.valueFor("joyX");
    const float jy = midiCc_.valueFor("joyY");
    const float mw = midiCc_.valueFor("modWheel");
    const float ds = midiCc_.valueFor("dataSlider");
    const float mv = midiCc_.valueFor("masterVol");
    const float sb = midiCc_.valueFor("stereoBal");
    const bool auth = midiCc_.valueFor("authenticDac") >= 0.5f;

    if (std::abs(jx - lastApvtsJoyX_) > 1e-4f || std::abs(jy - lastApvtsJoyY_) > 1e-4f) {
        joyX_ = jx;
        joyY_ = jy;
        lastApvtsJoyX_ = jx;
        lastApvtsJoyY_ = jy;
        board_.setJoystick(joyX_, joyY_);
    }
    if (std::abs(mw - lastApvtsMod_) > 1e-4f) {
        modWheel_ = mw;
        lastApvtsMod_ = mw;
        board_.setModWheel(modWheel_);
    }
    if (std::abs(ds - lastApvtsData_) > 1e-4f) {
        dataSlider_ = ds;
        lastApvtsData_ = ds;
        board_.setDataSlider(dataSlider_);
    }
    if (std::abs(mv - lastApvtsVol_) > 1e-4f) {
        masterVol_ = mv;
        lastApvtsVol_ = mv;
        board_.setMasterVolume(masterVol_);
    }
    if (std::abs(sb - lastApvtsBal_) > 1e-4f) {
        stereoBal_ = sb;
        lastApvtsBal_ = sb;
        board_.setStereoBalance(stereoBal_);
    }
    if (auth != lastApvtsDac_) {
        authenticDac_ = auth;
        lastApvtsDac_ = auth;
        engine_.setAuthenticDacMode(authenticDac_);
    }

    // Bridge APVTS edit-buffer parameters straight into 68000 Work RAM when automated
    static constexpr const char* kOscIds[4] = { "oscWaveA", "oscWaveB", "oscWaveC", "oscWaveD" };
    for (int o = 0; o < 4; ++o) {
        const int w = std::clamp(static_cast<int>(std::lround(midiCc_.valueFor(kOscIds[o]))), 0, 127);
        if (w != lastApvtsOscWave_[static_cast<size_t>(o)]) {
            lastApvtsOscWave_[static_cast<size_t>(o)] = w;
            board_.setWorkRamByte(static_cast<uint16_t>(0xC000 + o), static_cast<uint8_t>(w));
            patchDirty_.store(true, std::memory_order_relaxed);
        }
    }
    auto syncInt = [&](const char* id, int& lastVal, uint16_t addr, int lo, int hi) {
        const int v = std::clamp(static_cast<int>(std::lround(midiCc_.valueFor(id))), lo, hi);
        if (v != lastVal) {
            lastVal = v;
            board_.setWorkRamByte(addr, static_cast<uint8_t>(v));
            patchDirty_.store(true, std::memory_order_relaxed);
        }
    };
    syncInt("filterCutoff", lastApvtsCutoff_, 0xC00C, 0, 99);
    syncInt("filterRes", lastApvtsRes_, 0xC00D, 0, 99);
    syncInt("filterEnvAmt", lastApvtsFEnv_, 0xC00E, 0, 99);
    syncInt("lfo1Rate", lastApvtsLfo1_, 0xC011, 0, 99);
    syncInt("lfo2Rate", lastApvtsLfo2_, 0xC012, 0, 99);
    syncInt("chorusRate", lastApvtsChorusRate_, 0xC043, 0, 99);
    syncInt("chorusDepth", lastApvtsChorusDepth_, 0xC044, 0, 99);
    syncInt("glide", lastApvtsGlide_, 0xC041, 0, 99);
    syncInt("unisonDetune", lastApvtsUnison_, 0xC040, 0, 7);
}

void OpenAmProphetVsProcessor::syncBoardEditBufferToApvtsLocked() {
    setParamSilently(apvts_, "joyX", joyX_);
    setParamSilently(apvts_, "joyY", joyY_);
    setParamSilently(apvts_, "modWheel", modWheel_);
    setParamSilently(apvts_, "dataSlider", dataSlider_);
    setParamSilently(apvts_, "masterVol", masterVol_);
    setParamSilently(apvts_, "stereoBal", stereoBal_);
    setParamSilently(apvts_, "authenticDac", authenticDac_ ? 1.0f : 0.0f);

    lastApvtsJoyX_ = joyX_;
    lastApvtsJoyY_ = joyY_;
    lastApvtsMod_ = modWheel_;
    lastApvtsData_ = dataSlider_;
    lastApvtsVol_ = masterVol_;
    lastApvtsBal_ = stereoBal_;
    lastApvtsDac_ = authenticDac_;

    static constexpr const char* kOscIds[4] = { "oscWaveA", "oscWaveB", "oscWaveC", "oscWaveD" };
    for (int o = 0; o < 4; ++o) {
        const int w = board_.workRamByte(static_cast<uint16_t>(0xC000 + o)) & 0x7F;
        lastApvtsOscWave_[static_cast<size_t>(o)] = w;
        setParamSilently(apvts_, kOscIds[o], static_cast<float>(w));
    }
    auto pullInt = [&](const char* id, int& lastVal, uint16_t addr, int hi) {
        const int v = std::clamp(static_cast<int>(board_.workRamByte(addr)), 0, hi);
        lastVal = v;
        setParamSilently(apvts_, id, static_cast<float>(v));
    };
    pullInt("filterCutoff", lastApvtsCutoff_, 0xC00C, 99);
    pullInt("filterRes", lastApvtsRes_, 0xC00D, 99);
    pullInt("filterEnvAmt", lastApvtsFEnv_, 0xC00E, 99);
    pullInt("lfo1Rate", lastApvtsLfo1_, 0xC011, 99);
    pullInt("lfo2Rate", lastApvtsLfo2_, 0xC012, 99);
    pullInt("chorusRate", lastApvtsChorusRate_, 0xC043, 99);
    pullInt("chorusDepth", lastApvtsChorusDepth_, 0xC044, 99);
    pullInt("glide", lastApvtsGlide_, 0xC041, 99);
    pullInt("unisonDetune", lastApvtsUnison_, 0xC040, 7);
}

void OpenAmProphetVsProcessor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing) {
    if (playing && !hostWasPlaying_) {
        const uint8_t startByte = 0xFA;
        board_.sendMidiIn(&startByte, 1);
        midiClockPhase_ = 0.0;
    } else if (!playing && hostWasPlaying_) {
        const uint8_t stopByte = 0xFC;
        board_.sendMidiIn(&stopByte, 1);
    }
    hostWasPlaying_ = playing;
    if (!playing)
        return;

    const double safeBpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 20.0, 300.0);
    const double clocksPerSample = (safeBpm * 24.0) / (60.0 * sampleRate_);
    midiClockPhase_ += clocksPerSample * static_cast<double>(numSamples);
    while (midiClockPhase_ >= 1.0) {
        const uint8_t clk = 0xF8;
        board_.sendMidiIn(&clk, 1);
        midiClockPhase_ -= 1.0;
    }
}

void OpenAmProphetVsProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();
    const int numSamples = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2 || numSamples <= 0) {
        buffer.clear();
        return;
    }

    // Lock-free audio path: try_to_lock avoids blocking if an offline ROM/state load is in progress
    std::unique_lock<std::mutex> lock(hwMutex_, std::try_to_lock);
    if (!lock.owns_lock()) {
        buffer.clear();
        return;
    }

    const auto rt = rtSettings_.read();
    board_.setTurboMidi(rt.turboMidi);
    drainUiCommandsLocked();
    syncApvtsToBoardLocked();

    // Bridge DAW tempo & transport into MC6850 MIDI Clock (0xF8/0xFA/0xFC)
    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            const double bpm = pos->getBpm().hasValue() ? *pos->getBpm() : 120.0;
            emitMidiClockIfNeededLocked(numSamples, bpm, pos->getIsPlaying());
        }
    }

    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getWritePointer(1);

    // Sample-accurate MIDI sub-block rendering across event sample positions!
    int rendered = 0;
    for (const auto metadata : midiMessages) {
        const int eventPos = std::clamp(metadata.samplePosition, rendered, numSamples);
        if (eventPos > rendered) {
            engine_.renderBlock(board_, outL + rendered, outR + rendered, eventPos - rendered);
            rendered = eventPos;
        }

        const auto msg = metadata.getMessage();
        const int ch = msg.getChannel();
        const bool chMatches = (rt.midiChannelFilter == 0) || (ch == rt.midiChannelFilter);

        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 120 || cc == 123) {
                heldNotes_.fill(false);
                board_.setSustainPedal(false);
                const uint8_t rawCc[3] = { static_cast<uint8_t>(0xB0 | ((ch - 1) & 0x0F)),
                                           static_cast<uint8_t>(cc), 0 };
                board_.sendMidiIn(rawCc, 3);
                continue;
            }
            if (!chMatches) continue;
            if (cc == 121) {
                midiCc_.clearPerformance();
                pitchWheel_ = 0.0f;
                modWheel_ = 0.0f;
                board_.setPitchWheel(0.0f);
                board_.setModWheel(0.0f);
                board_.setSustainPedal(false);
                continue;
            }
            if (midiCc_.applyCc(cc, val)) {
                syncApvtsToBoardLocked();
                continue;
            }
            if (cc == 1) {
                modWheel_ = static_cast<float>(val) / 127.0f;
                board_.setModWheel(modWheel_);
            } else if (cc == 64) {
                const bool down = (val >= 64) != rt.sustainInverted;
                board_.setSustainPedal(down);
            }
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0)
                board_.sendMidiIn(raw, static_cast<size_t>(msg.getRawDataSize()));
            continue;
        }

        if (msg.isSysEx()) {
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0)
                board_.sendMidiIn(raw, static_cast<size_t>(msg.getRawDataSize()));
            continue;
        }

        if (!chMatches) continue;

        if (msg.isNoteOn()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const int vel = suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve);
            heldNotes_[static_cast<size_t>(note & 127)] = true;
            const uint8_t raw[3] = { static_cast<uint8_t>(0x90 | ((ch - 1) & 0x0F)),
                                     static_cast<uint8_t>(note & 0x7F),
                                     static_cast<uint8_t>(vel & 0x7F) };
            board_.sendMidiIn(raw, 3);
        } else if (msg.isNoteOff()) {
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            heldNotes_[static_cast<size_t>(note & 127)] = false;
            const uint8_t raw[3] = { static_cast<uint8_t>(0x80 | ((ch - 1) & 0x0F)),
                                     static_cast<uint8_t>(note & 0x7F), 0 };
            board_.sendMidiIn(raw, 3);
        } else if (msg.isPitchWheel()) {
            pitchWheel_ = (static_cast<float>(msg.getPitchWheelValue()) - 8192.0f) / 8192.0f;
            board_.setPitchWheel(pitchWheel_);
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0)
                board_.sendMidiIn(raw, static_cast<size_t>(msg.getRawDataSize()));
        } else if (msg.isChannelPressure()) {
            pressure_ = suite::shapeCurve01(static_cast<float>(msg.getChannelPressureValue()) / 127.0f,
                                            rt.aftertouchCurve);
            board_.setPressure(pressure_);
            const uint8_t raw[2] = { static_cast<uint8_t>(0xD0 | ((ch - 1) & 0x0F)),
                                     static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pressure_ * 127.0f)), 0, 127)) };
            board_.sendMidiIn(raw, 2);
        } else if (msg.isProgramChange()) {
            if (!rt.ignoreProgramChange) {
                midiCc_.clearPerformance();
                const uint8_t* raw = msg.getRawData();
                if (msg.getRawDataSize() > 0)
                    board_.sendMidiIn(raw, static_cast<size_t>(msg.getRawDataSize()));
                patchDirty_.store(false, std::memory_order_relaxed);
            }
        } else {
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0)
                board_.sendMidiIn(raw, static_cast<size_t>(msg.getRawDataSize()));
        }
    }

    if (rendered < numSamples)
        engine_.renderBlock(board_, outL + rendered, outR + rendered, numSamples - rendered);

    // Master output gain + selectable safety limiter
    safetyLimiter_.setMasterVolumeDb(rt.masterVolumeDb);
    safetyLimiter_.setMode(static_cast<suite::SafetyLimiter::Mode>(rt.limiterMode));
    safetyLimiter_.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter_.process(outL, outR, numSamples);

    // Zero-allocation streaming MIDI Out framing (preserves SysEx, clock, and channel messages!)
    midiMessages.clear();
    uint8_t txByte = 0;
    while (board_.popMidiOutByte(txByte))
        midiOutFramer_.pushByteToMidiBuffer(txByte, 0, midiMessages);

    // Standalone metronome & WAV quick-recorder tap
    auto& bridge = suite::StandaloneAudioBridge::instance();
    bridge.mixMetronomeIfEnabled(outL, outR, numSamples, sampleRate_);
    const float* tapPtrs[2] = { outL, outR };
    bridge.tapAudioBlock(tapPtrs, 2, numSamples);

    const auto t1 = std::chrono::steady_clock::now();
    const double blockUs = (static_cast<double>(numSamples) / sampleRate_) * 1e6;
    const double elapsedUs = std::chrono::duration<double, std::micro>(t1 - t0).count();
    lastCpuPct_ = static_cast<float>(std::clamp((elapsedUs / std::max(1.0, blockUs)) * 100.0, 0.0, 100.0));

    currentProgramAtomic_.store(board_.currentProgram(), std::memory_order_relaxed);
    updateSnapshotLocked();
}

void OpenAmProphetVsProcessor::updateSnapshotLocked() {
    UiSnapshot s;
    s.romLoaded = board_.romLoaded();
    copyStr(s.romStatus, romStatus_);
    s.audioUnmuted = board_.audioUnmuted();
    s.currentProgram = board_.currentProgram();
    copyStr(s.programName, board_.getCurrentProgramName());
    s.segLeft = board_.sevenSegLeftDigit();
    s.segRight = board_.sevenSegRightDigit();

    board_.lcd().getRawLines(s.lcdLine0, s.lcdLine1);
    s.lcdCgram = board_.lcd().cgram();
    copyStr(s.lcdAscii0, board_.lcd().getLineAscii(0));
    copyStr(s.lcdAscii1, board_.lcd().getLineAscii(1));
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

    for (int o = 0; o < 4; ++o) {
        s.oscWave[static_cast<size_t>(o)]   = board_.workRamByte(static_cast<uint16_t>(0xC000 + o)) & 0x7F;
        s.oscCoarse[static_cast<size_t>(o)] = board_.workRamByte(static_cast<uint16_t>(0xC004 + o));
        s.oscFine[static_cast<size_t>(o)]   = board_.workRamByte(static_cast<uint16_t>(0xC008 + o));
        std::array<int16_t, 128> w12{};
        board_.getWaveformSamples(s.oscWave[static_cast<size_t>(o)], w12);
        for (int k = 0; k < 128; ++k)
            s.cornerWaves[static_cast<size_t>(o)][static_cast<size_t>(k)] = static_cast<float>(w12[static_cast<size_t>(k)]) * (1.0f / 2048.0f);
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
        const int8_t mx = static_cast<int8_t>(board_.workRamByte(static_cast<uint16_t>(0xC02F + pt)));
        const int8_t my = static_cast<int8_t>(board_.workRamByte(static_cast<uint16_t>(0xC034 + pt)));
        s.mixEnvX[static_cast<size_t>(pt)] = std::clamp(static_cast<float>(mx) / 63.0f, -1.0f, 1.0f);
        s.mixEnvY[static_cast<size_t>(pt)] = std::clamp(static_cast<float>(my) / 63.0f, -1.0f, 1.0f);
    }

    const auto& dac = board_.dac();
    s.voiceLevel = engine_.voiceLevels();
    s.activeVoiceMask = 0;
    s.activeVoiceCount = 0;
    for (int v = 0; v < 8; ++v) {
        s.voiceCutoff[static_cast<size_t>(v)] = static_cast<float>(dac.vcfCv[static_cast<size_t>(v)]) * (1.0f / 65535.0f);
        s.voicePan[static_cast<size_t>(v)]    = static_cast<float>(dac.panCv[static_cast<size_t>(v)]) * (1.0f / 65535.0f);
        for (int o = 0; o < 4; ++o)
            s.voiceMix[static_cast<size_t>(v)][static_cast<size_t>(o)] = static_cast<float>(dac.mixGain[static_cast<size_t>(v)][static_cast<size_t>(o)]) * (1.0f / 65535.0f);
        s.voiceNotes[static_cast<size_t>(v)] = board_.workRamByte(static_cast<uint16_t>(0xC8A6 + v));
        if (dac.vcaCv[static_cast<size_t>(v)] > 512 || s.voiceLevel[static_cast<size_t>(v)] > 0.008f) {
            s.activeVoiceMask |= static_cast<uint8_t>(1u << v);
            ++s.activeVoiceCount;
        }
    }

    s.heldNotes = heldNotes_;
    s.peakL = engine_.outputPeakL();
    s.peakR = engine_.outputPeakR();
    s.limiterGrDb = safetyLimiter_.gainReductionDb();
    s.clipped = (s.peakL >= 0.99f || s.peakR >= 0.99f);
    s.cpuLoadPct = lastCpuPct_;
    s.scope = engine_.scopeBuffer();
    s.scopePos = engine_.scopeWritePos();

    snapshotBuf_.publish(s);
}

OpenAmProphetVsProcessor::UiSnapshot OpenAmProphetVsProcessor::getUiSnapshot() {
    return snapshotBuf_.read();
}

void OpenAmProphetVsProcessor::uiBeginParamGesture(const juce::String& id) {
    if (auto* p = apvts_.getParameter(id))
        p->beginChangeGesture();
}

void OpenAmProphetVsProcessor::uiEndParamGesture(const juce::String& id) {
    if (auto* p = apvts_.getParameter(id))
        p->endChangeGesture();
}

void OpenAmProphetVsProcessor::uiTapButton(pvs::ButtonId btn, int holdMs) {
    enqueueCmd({ UiCmd::Type::TapButton, static_cast<int>(btn), holdMs, 0.0f, 0.0f });
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetButtonHeld(pvs::ButtonId btn, bool held) {
    enqueueCmd({ UiCmd::Type::SetButtonHeld, static_cast<int>(btn), held ? 1 : 0, 0.0f, 0.0f });
}

void OpenAmProphetVsProcessor::uiPressCombo(pvs::ButtonId mod, pvs::ButtonId key) {
    enqueueCmd({ UiCmd::Type::PressCombo, static_cast<int>(mod), static_cast<int>(key), 0.0f, 0.0f });
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetJoystick(float x, float y, bool notifyHost) {
    const float cx = std::clamp(x, -1.0f, 1.0f);
    const float cy = std::clamp(y, -1.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::Joystick, 0, 0, cx, cy });
    if (notifyHost) {
        if (auto* p = apvts_.getParameter("joyX")) p->setValueNotifyingHost(p->convertTo0to1(cx));
        if (auto* p = apvts_.getParameter("joyY")) p->setValueNotifyingHost(p->convertTo0to1(cy));
    }
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetPitchWheel(float bipolar) {
    enqueueCmd({ UiCmd::Type::PitchWheel, 0, 0, std::clamp(bipolar, -1.0f, 1.0f), 0.0f });
}

void OpenAmProphetVsProcessor::uiSetModWheel(float unipolar, bool notifyHost) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::ModWheel, 0, 0, v, 0.0f });
    if (notifyHost) {
        if (auto* p = apvts_.getParameter("modWheel")) p->setValueNotifyingHost(v);
    }
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetDataSlider(float unipolar, bool notifyHost) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::DataSlider, 0, 0, v, 0.0f });
    if (notifyHost) {
        if (auto* p = apvts_.getParameter("dataSlider")) p->setValueNotifyingHost(v);
    }
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetMasterVolume(float unipolar, bool notifyHost) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::MasterVol, 0, 0, v, 0.0f });
    if (notifyHost) {
        if (auto* p = apvts_.getParameter("masterVol")) p->setValueNotifyingHost(v);
    }
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetStereoBalance(float bipolar, bool notifyHost) {
    const float v = std::clamp(bipolar, -1.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::StereoBal, 0, 0, v, 0.0f });
    if (notifyHost) {
        if (auto* p = apvts_.getParameter("stereoBal")) p->setValueNotifyingHost(p->convertTo0to1(v));
    }
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetPressure(float unipolar) {
    enqueueCmd({ UiCmd::Type::Pressure, 0, 0, std::clamp(unipolar, 0.0f, 1.0f), 0.0f });
}

void OpenAmProphetVsProcessor::uiSetSustain(bool down) {
    enqueueCmd({ UiCmd::Type::Sustain, down ? 1 : 0, 0, 0.0f, 0.0f });
}

void OpenAmProphetVsProcessor::uiSetAuthenticDac(bool authentic, bool notifyHost) {
    enqueueCmd({ UiCmd::Type::AuthenticDac, authentic ? 1 : 0, 0, 0.0f, 0.0f });
    if (notifyHost) {
        if (auto* p = apvts_.getParameter("authenticDac")) p->setValueNotifyingHost(authentic ? 1.0f : 0.0f);
    }
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiNoteOn(int midiNote, int velocity) {
    enqueueCmd({ UiCmd::Type::NoteOn, midiNote & 127, std::clamp(velocity, 1, 127), 0.0f, 0.0f });
}

void OpenAmProphetVsProcessor::uiNoteOff(int midiNote) {
    enqueueCmd({ UiCmd::Type::NoteOff, midiNote & 127, 0, 0.0f, 0.0f });
}

void OpenAmProphetVsProcessor::uiSelectProgram(int prog0to99) {
    const int p = std::clamp(prog0to99, 0, 99);
    currentProgramAtomic_.store(p, std::memory_order_relaxed);
    enqueueCmd({ UiCmd::Type::SelectProgram, p, 0, 0.0f, 0.0f });
    patchDirty_.store(false, std::memory_order_relaxed);
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiPanicAllNotesOff() {
    enqueueCmd({ UiCmd::Type::Panic, 0, 0, 0.0f, 0.0f });
}

void OpenAmProphetVsProcessor::uiSetMixEnvPoint(int ptIdx, float nx, float ny) {
    enqueueCmd({ UiCmd::Type::SetMixEnvPoint, std::clamp(ptIdx, 0, 4), 0,
                 std::clamp(nx, -1.0f, 1.0f), std::clamp(ny, -1.0f, 1.0f) });
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetOscWave(int oscIdx, int waveNum) {
    const int o = std::clamp(oscIdx, 0, 3);
    const int w = std::clamp(waveNum, 0, 127);
    enqueueCmd({ UiCmd::Type::SetOscWave, o, w, 0.0f, 0.0f });
    static constexpr const char* kOscIds[4] = { "oscWaveA", "oscWaveB", "oscWaveC", "oscWaveD" };
    if (auto* p = apvts_.getParameter(kOscIds[o]))
        p->setValueNotifyingHost(p->convertTo0to1(static_cast<float>(w)));
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

std::vector<std::string> OpenAmProphetVsProcessor::getProgramNames() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    std::vector<std::string> names;
    names.reserve(100);
    for (int i = 0; i < 100; ++i)
        names.push_back(board_.getProgramName(i));
    return names;
}

int OpenAmProphetVsProcessor::getCurrentProgram() {
    return currentProgramAtomic_.load(std::memory_order_relaxed);
}

void OpenAmProphetVsProcessor::setCurrentProgram(int index) {
    uiSelectProgram(index);
}

const juce::String OpenAmProphetVsProcessor::getProgramName(int index) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    return juce::String::formatted("%02d ", std::clamp(index, 0, 99)) + juce::String(board_.getProgramName(index));
}

void OpenAmProphetVsProcessor::changeProgramName(int, const juce::String&) {}

void OpenAmProphetVsProcessor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    rtSettings_.publish(extSettings_.rt);
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession_.markDirty();
}

juce::ValueTree OpenAmProphetVsProcessor::capturePatchStateTree() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    drainUiCommandsLocked();
    juce::ValueTree root("OpenAMProphetVSPatch");
    root.setProperty("program", board_.currentProgram(), nullptr);
    root.setProperty("joyX", joyX_, nullptr);
    root.setProperty("joyY", joyY_, nullptr);
    root.setProperty("modWheel", modWheel_, nullptr);
    root.setProperty("dataSlider", dataSlider_, nullptr);
    root.setProperty("masterVol", masterVol_, nullptr);
    root.setProperty("stereoBal", stereoBal_, nullptr);
    root.setProperty("authenticDac", authenticDac_, nullptr);
    const auto editBuf = board_.captureEditBuffer();
    root.setProperty("editBuf", juce::MemoryBlock(editBuf.data(), editBuf.size()), nullptr);
    root.addChild(apvts_.copyState(), -1, nullptr);
    return root;
}

void OpenAmProphetVsProcessor::applyPatchStateTree(const juce::ValueTree& tree) {
    if (!tree.isValid()) return;
    std::lock_guard<std::mutex> lock(hwMutex_);
    if (auto apvtsTree = tree.getChildWithName(apvts_.state.getType()); apvtsTree.isValid()) {
        apvts_.replaceState(apvtsTree.createCopy());
    }
    joyX_ = static_cast<float>(tree.getProperty("joyX", 0.0));
    joyY_ = static_cast<float>(tree.getProperty("joyY", 0.0));
    modWheel_ = static_cast<float>(tree.getProperty("modWheel", 0.0));
    dataSlider_ = static_cast<float>(tree.getProperty("dataSlider", 0.5));
    masterVol_ = static_cast<float>(tree.getProperty("masterVol", 0.92));
    stereoBal_ = static_cast<float>(tree.getProperty("stereoBal", 0.0));
    authenticDac_ = static_cast<bool>(tree.getProperty("authenticDac", true));
    board_.setJoystick(joyX_, joyY_);
    board_.setModWheel(modWheel_);
    board_.setDataSlider(dataSlider_);
    board_.setMasterVolume(masterVol_);
    board_.setStereoBalance(stereoBal_);
    engine_.setAuthenticDacMode(authenticDac_);
    const int prog = std::clamp(static_cast<int>(tree.getProperty("program", 0)), 0, 99);
    board_.selectProgram(prog);
    currentProgramAtomic_.store(prog, std::memory_order_relaxed);
    if (const auto* eb = tree.getProperty("editBuf").getBinaryData(); eb != nullptr && eb->getSize() == 116) {
        std::array<uint8_t, 116> buf{};
        std::memcpy(buf.data(), eb->getData(), 116);
        board_.restoreEditBuffer(buf);
    }
    syncBoardEditBufferToApvtsLocked();
    updateSnapshotLocked();
}

void OpenAmProphetVsProcessor::getStateInformation(juce::MemoryBlock& destData) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    drainUiCommandsLocked();

    juce::ValueTree root("OpenAMProphetVSState");
    root.setProperty("version", 2, nullptr);
    root.setProperty("program", board_.currentProgram(), nullptr);
    root.setProperty("romPath", loadedRomPath_, nullptr);
    root.setProperty("joyX", joyX_, nullptr);
    root.setProperty("joyY", joyY_, nullptr);
    root.setProperty("modWheel", modWheel_, nullptr);
    root.setProperty("dataSlider", dataSlider_, nullptr);
    root.setProperty("masterVol", masterVol_, nullptr);
    root.setProperty("stereoBal", stereoBal_, nullptr);
    root.setProperty("authenticDac", authenticDac_, nullptr);
    root.setProperty("editorWidth", savedEditorW_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorHeight", savedEditorH_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("nvram", juce::MemoryBlock(board_.nvram().data(), board_.nvram().size()), nullptr);
    root.setProperty("cartRam", juce::MemoryBlock(board_.cartRam().data(), board_.cartRam().size()), nullptr);
    const auto editBuf = board_.captureEditBuffer();
    root.setProperty("editBuf", juce::MemoryBlock(editBuf.data(), editBuf.size()), nullptr);

    root.addChild(apvts_.copyState(), -1, nullptr);
    midiCc_.writeState(root);
    if (auto abXml = abSlots_.toXml())
        root.addChild(juce::ValueTree::fromXml(*abXml), -1, nullptr);
    if (auto extXml = extSettings_.toXml())
        root.addChild(juce::ValueTree::fromXml(*extXml), -1, nullptr);

    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, destData);
}

void OpenAmProphetVsProcessor::setStateInformation(const void* data, int sizeInBytes) {
    if (lastSession_.shouldIgnoreIncomingState())
        return;
    std::unique_ptr<juce::XmlElement> xml(getXmlFromBinary(data, sizeInBytes));
    if (!xml) return;
    juce::ValueTree root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid()) return;

    {
        auto suppressDirty = lastSession_.suppressMarkingDirty();

        // Reload saved ROM path first if it differs from currently loaded ROM
        const juce::String savedRom = root.getProperty("romPath").toString();
        if (savedRom.isNotEmpty() && savedRom != loadedRomPath_) {
            const juce::File romFile(savedRom);
            if (romFile.existsAsFile()) {
                juce::String dummy;
                loadRomFile(romFile, dummy);
            }
        }

        std::lock_guard<std::mutex> lock(hwMutex_);
        if (const auto* mb = root.getProperty("nvram").getBinaryData()) {
            if (mb->getSize() == pvs::ProphetVsBoard::kNvramSize) {
                board_.loadNvram(static_cast<const uint8_t*>(mb->getData()), mb->getSize());
                if (board_.romLoaded()) {
                    board_.reset(false);
                    board_.bootToReady();
                }
            }
        }
        if (const auto* cb = root.getProperty("cartRam").getBinaryData()) {
            if (cb->getSize() == pvs::ProphetVsBoard::kCartRamSize)
                board_.loadCartRam(static_cast<const uint8_t*>(cb->getData()), cb->getSize());
        }

        // Restore full APVTS if present (v2), else upgrade cleanly from v1 properties
        if (auto apvtsTree = root.getChildWithName(apvts_.state.getType()); apvtsTree.isValid())
            apvts_.replaceState(apvtsTree.createCopy());

        joyX_ = static_cast<float>(root.getProperty("joyX", 0.0));
        joyY_ = static_cast<float>(root.getProperty("joyY", 0.0));
        modWheel_ = static_cast<float>(root.getProperty("modWheel", 0.0));
        dataSlider_ = static_cast<float>(root.getProperty("dataSlider", 0.5));
        masterVol_ = static_cast<float>(root.getProperty("masterVol", 0.92));
        stereoBal_ = static_cast<float>(root.getProperty("stereoBal", 0.0));
        authenticDac_ = static_cast<bool>(root.getProperty("authenticDac", true));

        board_.setJoystick(joyX_, joyY_);
        board_.setModWheel(modWheel_);
        board_.setDataSlider(dataSlider_);
        board_.setMasterVolume(masterVol_);
        board_.setStereoBalance(stereoBal_);
        engine_.setAuthenticDacMode(authenticDac_);

        const int prog = std::clamp(static_cast<int>(root.getProperty("program", 0)), 0, 99);
        board_.selectProgram(prog);
        currentProgramAtomic_.store(prog, std::memory_order_relaxed);

        // Restore live unsaved edit buffer AFTER selectProgram so DAW reload keeps exact edits!
        if (const auto* eb = root.getProperty("editBuf").getBinaryData(); eb != nullptr && eb->getSize() == 116) {
            std::array<uint8_t, 116> buf{};
            std::memcpy(buf.data(), eb->getData(), 116);
            board_.restoreEditBuffer(buf);
        }

        // Synchronize APVTS values & all lastApvts* trackers so first processBlock never clobbers!
        syncBoardEditBufferToApvtsLocked();

        midiCc_.restoreState(root);
        if (auto abTree = root.getChildWithName("OpenAMAbCompare"); abTree.isValid()) {
            if (auto abXml = abTree.createXml())
                abSlots_.fromXml(abXml.get());
        }
        if (auto extTree = root.getChildWithName("OpenAMExtendedSettings"); extTree.isValid()) {
            if (auto extXml = extTree.createXml()) {
                suite::ExtendedSettings restored;
                restored.fromXml(extXml.get());
                extSettings_ = restored;
                rtSettings_.publish(extSettings_.rt);
                board_.setTurboMidi(extSettings_.rt.turboMidi);
            }
        }
        if (root.hasProperty("editorWidth"))
            savedEditorW_.store(static_cast<int>(root.getProperty("editorWidth")), std::memory_order_relaxed);
        if (root.hasProperty("editorHeight"))
            savedEditorH_.store(static_cast<int>(root.getProperty("editorHeight")), std::memory_order_relaxed);

        updateSnapshotLocked();
    }
    lastSavedTree_ = capturePatchStateTree();
    lastSession_.onExternalStateRestored();
}

void OpenAmProphetVsProcessor::rebuildPatchManagerBanks() {
    std::vector<suite::BankRecord> banks;
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        suite::BankRecord nvBank;
        nvBank.id = "nvram";
        nvBank.name = "Internal NVRAM (00-99)";
        nvBank.kind = suite::BankKind::HardwareRom;
        nvBank.readOnly = true;
        nvBank.originalIndex = 0;
        const auto& nv = board_.nvram();
        for (int i = 0; i < 100; ++i) {
            suite::PatchRecord rec;
            rec.uri = "nvram::" + juce::String::formatted("%02d", i);
            rec.bankId = nvBank.id;
            rec.bankIndex = 0;
            rec.slotIndex = i;
            rec.name = juce::String::formatted("%02d ", i) + juce::String(board_.getProgramName(i)).trim();
            rec.nativeCategory = "Vector";
            rec.stdCategory = "Pad";
            rec.readOnly = true;
            const size_t off = static_cast<size_t>(i) * 0x52u;
            if (off + 0x52u <= nv.size())
                rec.contentHash = suite::fnv1a64(nv.data() + off, 0x52u);
            nvBank.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(nvBank));

        suite::BankRecord cartBank;
        cartBank.id = "cartridge";
        cartBank.name = "Virtual RAM Cartridge";
        cartBank.kind = suite::BankKind::Cartridge;
        cartBank.readOnly = false;
        cartBank.originalIndex = 1;
        const auto& cr = board_.cartRam();
        for (int i = 0; i < 100; ++i) {
            suite::PatchRecord rec;
            rec.uri = "cart::" + juce::String::formatted("%02d", i);
            rec.bankId = cartBank.id;
            rec.bankIndex = 1;
            rec.slotIndex = i;
            rec.name = juce::String::formatted("C%02d Cart Patch", i);
            rec.nativeCategory = "Cartridge";
            rec.stdCategory = "Pad";
            rec.readOnly = false;
            const size_t off = static_cast<size_t>(i) * 0x52u;
            if (off + 0x52u <= cr.size())
                rec.contentHash = suite::fnv1a64(cr.data() + off, 0x52u);
            cartBank.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(cartBank));
    }

    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder, int idx) {
        suite::BankRecord b;
        b.id = bankId;
        b.name = bankName;
        b.kind = suite::BankKind::User;
        b.readOnly = false;
        b.originalIndex = idx;
        b.folderPath = folder;
        if (folder.isDirectory()) {
            auto files = folder.findChildFiles(juce::File::findFiles, false, "*.xml;*.syx;*.fxp");
            files.sort();
            int slot = 0;
            for (const auto& f : files) {
                suite::PatchRecord rec;
                rec.uri = bankId + "::" + f.getFileNameWithoutExtension();
                rec.bankId = bankId;
                rec.bankIndex = idx;
                rec.slotIndex = slot++;
                rec.name = f.getFileNameWithoutExtension();
                rec.nativeCategory = bankName;
                rec.stdCategory = "Pad";
                rec.readOnly = false;
                rec.sourceFile = f;
                juce::MemoryBlock bytes;
                if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                    rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
                b.patches.push_back(std::move(rec));
            }
        }
        banks.push_back(std::move(b));
    };

    const auto defaultUserDir = userBanksRoot_.getChildFile("User");
    scanFolder("user_default", "User Patches", defaultUserDir, 2);
    if (userBanksRoot_.isDirectory()) {
        int idx = 3;
        for (const auto& sub : userBanksRoot_.findChildFiles(juce::File::findDirectories, false)) {
            if (sub.getFileName() == "User") continue;
            scanFolder("user_" + sub.getFileName(), sub.getFileName(), sub, idx++);
        }
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAmProphetVsProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.bankId == "nvram") {
        uiSelectProgram(rec.slotIndex);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.bankId == "cartridge") {
        uiTapButton(pvs::ButtonId::CartInt, 35);
        uiSelectProgram(rec.slotIndex);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (!rec.sourceFile.existsAsFile()) return false;
    const bool ok = importPatchFile(rec.sourceFile);
    if (ok) patchManager_.recordRecent(rec.uri);
    return ok;
}

bool OpenAmProphetVsProcessor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId) {
    const auto clean = name.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty()) return false;
    juce::File folder = userBanksRoot_.getChildFile("User");
    for (const auto& b : patchManager_.banks()) {
        if (!b.readOnly && b.id == bankId && b.folderPath != juce::File()) {
            folder = b.folderPath;
            break;
        }
    }
    if (!folder.createDirectory()) return false;
    auto xml = capturePatchStateTree().createXml();
    if (!xml || !xml->writeTo(folder.getChildFile(clean + ".xml"))) return false;
    lastSavedTree_ = capturePatchStateTree();
    patchDirty_.store(false, std::memory_order_relaxed);
    rebuildPatchManagerBanks();
    return true;
}

void OpenAmProphetVsProcessor::revertToSavedPatch() {
    if (lastSavedTree_.isValid()) {
        applyPatchStateTree(lastSavedTree_);
        patchDirty_.store(false, std::memory_order_relaxed);
        return;
    }
    uiSelectProgram(getCurrentProgram());
}

void OpenAmProphetVsProcessor::initPatch() {
    uiPressCombo(pvs::ButtonId::Enter, pvs::ButtonId::Key1);
}

void OpenAmProphetVsProcessor::mutateCurrentPatch(float amount) {
    suite::PatchBankManager::mutateApvtsParameters(
        apvts_, amount,
        [this](const juce::String& id) { return midiCc_.isLocked(id); },
        [](const juce::String& id) { return id == "masterVol" || id == "authenticDac"; },
        static_cast<uint32_t>(juce::Time::getHighResolutionTicks()));
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::copyPatchToClipboard() {
    clipboardTree_ = capturePatchStateTree();
}

bool OpenAmProphetVsProcessor::pastePatchFromClipboard() {
    if (!clipboardTree_.isValid()) return false;
    applyPatchStateTree(clipboardTree_);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::importPatchFile(const juce::File& file) {
    if (!file.existsAsFile()) return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx") {
        juce::String msg;
        return loadSysexFile(file, msg);
    }
    if (ext == ".zip") {
        const auto dest = userBanksRoot_.getChildFile(file.getFileNameWithoutExtension());
        std::vector<juce::File> extracted;
        if (!suite::PatchBankManager::extractZipToFolder(file, dest, extracted)) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    if (ext == ".fxp") {
        juce::MemoryBlock chunk;
        juce::String nm;
        if (!suite::PatchBankManager::readFxpChunk(file, nm, chunk)) return false;
        auto xml = getXmlFromBinary(chunk.getData(), static_cast<int>(chunk.getSize()));
        if (!xml) xml = juce::XmlDocument::parse(chunk.toString());
        if (!xml) return false;
        applyPatchStateTree(juce::ValueTree::fromXml(*xml));
        lastSavedTree_ = capturePatchStateTree();
        patchDirty_.store(false, std::memory_order_relaxed);
        return true;
    }
    if (auto xml = juce::XmlDocument::parse(file)) {
        applyPatchStateTree(juce::ValueTree::fromXml(*xml));
        lastSavedTree_ = capturePatchStateTree();
        patchDirty_.store(false, std::memory_order_relaxed);
        return true;
    }
    return false;
}

bool OpenAmProphetVsProcessor::exportPatchPackZip(const juce::File& destZip) {
    std::vector<juce::File> files;
    for (const auto& b : patchManager_.banks()) {
        if (b.readOnly) continue;
        for (const auto& p : b.patches)
            if (p.sourceFile.existsAsFile()) files.push_back(p.sourceFile);
    }
    if (patchManager_.databaseFile().existsAsFile())
        files.push_back(patchManager_.databaseFile());
    if (files.empty()) {
        const auto tmp = juce::File::getSpecialLocation(juce::File::tempDirectory)
                             .getChildFile("OpenAM-ProphetVS-" + juce::String(juce::Time::currentTimeMillis()) + ".syx");
        juce::String dummy;
        if (exportCurrentProgramSysex(tmp, dummy)) {
            files.push_back(tmp);
            const bool ok = suite::PatchBankManager::exportFilesToZip(destZip, files);
            tmp.deleteFile();
            return ok;
        }
        return false;
    }
    return suite::PatchBankManager::exportFilesToZip(destZip, files);
}

bool OpenAmProphetVsProcessor::createUserPatchBank(const juce::String& name) {
    const auto clean = name.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty() || !userBanksRoot_.createDirectory()) return false;
    if (!userBanksRoot_.getChildFile(clean).createDirectory()) return false;
    rebuildPatchManagerBanks();
    return true;
}

bool OpenAmProphetVsProcessor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto clean = newName.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty() || bankId == "nvram" || bankId == "cartridge" || bankId == "user_default") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || b.readOnly || !b.folderPath.isDirectory()) continue;
        const auto target = b.folderPath.getSiblingFile(clean);
        if (target.exists() || !b.folderPath.moveFileTo(target)) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

bool OpenAmProphetVsProcessor::duplicateUserPatchBank(const juce::String& bankId) {
    if (bankId == "nvram" || bankId == "cartridge") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || !b.folderPath.isDirectory()) continue;
        if (!userBanksRoot_.createDirectory()) return false;
        const auto target = userBanksRoot_.getNonexistentChildFile(b.name + " Copy", "");
        if (!b.folderPath.copyDirectoryTo(target)) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

bool OpenAmProphetVsProcessor::deleteUserPatchBank(const juce::String& bankId) {
    if (bankId == "nvram" || bankId == "cartridge" || bankId == "user_default") return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || b.readOnly || !b.folderPath.isDirectory()) continue;
        if (!b.folderPath.deleteRecursively()) return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

juce::MemoryBlock OpenAmProphetVsProcessor::capturePatchStateBlock() {
    juce::MemoryBlock mb;
    const auto tree = capturePatchStateTree();
    if (auto xml = tree.createXml())
        copyXmlToBinary(*xml, mb);
    return mb;
}

void OpenAmProphetVsProcessor::applyPatchStateBlock(const juce::MemoryBlock& mb) {
    if (mb.getSize() == 0) return;
    if (auto xml = getXmlFromBinary(mb.getData(), static_cast<int>(mb.getSize()))) {
        const auto tree = juce::ValueTree::fromXml(*xml);
        if (tree.isValid())
            applyPatchStateTree(tree);
    }
}

bool OpenAmProphetVsProcessor::performUndo() {
    juce::MemoryBlock state;
    if (!undo_.undo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::performRedo() {
    juce::MemoryBlock state;
    if (!undo_.redo(state)) return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::canUndo() const { return undo_.canUndo(); }
bool OpenAmProphetVsProcessor::canRedo() const { return undo_.canRedo(); }

void OpenAmProphetVsProcessor::selectAbSlot(int slot) {
    abSlots_.selectSlot(
        slot,
        [this]() { return capturePatchStateBlock(); },
        [this](const juce::MemoryBlock& mb) { applyPatchStateBlock(mb); });
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::copyActiveAbSlot() {
    abSlots_.copyActiveToOther([this]() { return capturePatchStateBlock(); });
    lastSession_.markDirty();
}

juce::File OpenAmProphetVsProcessor::renderPreviewWav() {
    constexpr int kRate = 48000;
    constexpr int kFrames = kRate * 2;
    juce::AudioBuffer<float> buf(2, kFrames);
    buf.clear();
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        if (board_.romLoaded()) {
            const uint8_t on[3] = { 0x90, 60, 100 };
            const uint8_t off[3] = { 0x80, 60, 0 };
            board_.sendMidiIn(on, 3);
            engine_.renderBlock(board_, buf.getWritePointer(0), buf.getWritePointer(1), kRate);
            board_.sendMidiIn(off, 3);
            engine_.renderBlock(board_, buf.getWritePointer(0) + kRate, buf.getWritePointer(1) + kRate, kRate);
        }
    }
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("OpenAM-ProphetVS");
    dir.createDirectory();
    auto file = dir.getNonexistentChildFile("OpenAM-ProphetVS-preview", ".wav", false);
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(file.createOutputStream());
    if (!os) return {};
    if (auto writer = wav.createWriterFor(
            os, juce::AudioFormatWriterOptions().withSampleRate(kRate).withNumChannels(2).withBitsPerSample(24))) {
        writer->writeFromAudioSampleBuffer(buf, 0, kFrames);
        return file;
    }
    return {};
}

juce::AudioProcessorEditor* OpenAmProphetVsProcessor::createEditor() {
    return new OpenAmProphetVsEditor(*this);
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() {
    return new OpenAmProphetVsProcessor();
}
