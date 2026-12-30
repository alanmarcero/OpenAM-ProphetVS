#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "PvsPresetData.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64) || defined(__i386__) || defined(_M_IX86)
#include <immintrin.h>
#define OPENAM_CPU_PAUSE() _mm_pause()
#endif
#if (defined(__aarch64__) || defined(_M_ARM64)) && !defined(OPENAM_CPU_PAUSE)
#define OPENAM_CPU_PAUSE() __asm__ __volatile__("yield")
#endif
#if !defined(OPENAM_CPU_PAUSE)
#define OPENAM_CPU_PAUSE() std::atomic_signal_fence(std::memory_order_seq_cst)
#endif

namespace {

// Refcounted worker pool for auxiliary hardware boards; threads join in ~OpenAmProphetVsProcessor
// rather than a static destructor so VST3 unload never blocks under the Windows loader lock.
struct BoardRenderJob {
    void (*fn)(void*) noexcept = nullptr;
    void* ctx = nullptr;
    std::atomic<int>* remaining = nullptr;
};

struct AuxBoardJobCtx {
    pvs::ProphetVsBoard* board = nullptr;
    pvs::ProphetVsEngine* engine = nullptr;
    float* dstL = nullptr;
    float* dstR = nullptr;
    int numSamples = 0;
    bool renderAudio = false;
    double cyclesToAdd = 0.0;
    double* cycleAccum = nullptr;
    int* syncCycles = nullptr;
};

void runAuxBoardJob(void* rawCtx) noexcept {
    auto* ctx = static_cast<AuxBoardJobCtx*>(rawCtx);
    if (ctx->renderAudio) {
        ctx->engine->renderBlock(*ctx->board, ctx->dstL, ctx->dstR, ctx->numSamples);
        return;
    }
    *ctx->cycleAccum += ctx->cyclesToAdd;
    const int toRun = static_cast<int>(*ctx->cycleAccum);
    if (toRun > 0) {
        const int ran = ctx->board->stepCycles(toRun);
        *ctx->cycleAccum -= static_cast<double>(ran);
        if (ctx->board->midiInIdle() && !ctx->board->hasPendingButton())
            *ctx->syncCycles = std::max(0, *ctx->syncCycles - ran);
    }
}

struct MultiBoardPool {
    static constexpr size_t kQueueCap = 64;
    std::atomic<uint32_t> queueLock{ 0 };
    std::array<BoardRenderJob*, kQueueCap> queue{};
    size_t head = 0;
    size_t tail = 0;
    std::atomic<int> queuedCount{ 0 };
    std::atomic<int> sleepingWorkers{ 0 };
    std::atomic<bool> stopping{ false };
    std::mutex wakeMutex;
    std::condition_variable wakeCv;
    std::array<std::thread, 2> workers{};
};

std::mutex gPoolLifecycleMutex;
int gPoolRefCount = 0;
MultiBoardPool* gMultiBoardPool = nullptr;

bool popAndRunBoardJob(MultiBoardPool& pool) noexcept {
    if (pool.queuedCount.load(std::memory_order_acquire) <= 0)
        return false;
    while (pool.queueLock.exchange(1u, std::memory_order_acquire) != 0u)
        OPENAM_CPU_PAUSE();
    BoardRenderJob* job = nullptr;
    if (pool.queuedCount.load(std::memory_order_relaxed) > 0) {
        job = pool.queue[pool.head];
        pool.head = (pool.head + 1u) % MultiBoardPool::kQueueCap;
        pool.queuedCount.fetch_sub(1, std::memory_order_release);
    }
    pool.queueLock.store(0u, std::memory_order_release);
    if (job == nullptr)
        return false;
    job->fn(job->ctx);
    job->remaining->fetch_sub(1, std::memory_order_acq_rel);
    return true;
}

suite::SafetyLimiter::Mode effectiveLimiterMode(const suite::RtSettings& rt) noexcept {
    return suite::SafetyLimiter::effectiveMode(rt.limiterMode, rt.zeroLatencyMode);
}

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
    const size_t n = std::min(src.size(), N - 1u);
    std::memcpy(dst, src.data(), n);
    dst[n] = '\0';
}

void setParamSilently(juce::AudioProcessorValueTreeState& apvts, const char* id, float plainVal) {
    auto* p = apvts.getParameter(id);
    if (p == nullptr)
        return;
    const float nextNorm = p->convertTo0to1(plainVal);
    if (std::abs(p->getValue() - nextNorm) > 1e-5f)
        p->setValueNotifyingHost(nextNorm);
}

void copyAsciiToLcd(std::array<uint8_t, 16>& line, const std::string& txt) noexcept {
    line.fill(static_cast<uint8_t>(' '));
    const size_t n = std::min(txt.size(), size_t(16));
    for (size_t i = 0; i < n; ++i)
        line[i] = static_cast<uint8_t>(txt[i]);
}

void sortFilesNaturally(juce::Array<juce::File>& files) {
    std::sort(files.begin(), files.end(), [](const juce::File& a, const juce::File& b) {
        return a.getFileName().compareNatural(b.getFileName()) < 0;
    });
}

void drainMidiRxAndStep(pvs::ProphetVsBoard& board, int settleCycles) {
    if (!board.romLoaded())
        return;
    int guard = 0;
    while (!board.midiInIdle() && guard < 120000) {
        board.stepCycles(4096);
        ++guard;
    }
    if (settleCycles > 0)
        board.stepCycles(settleCycles);
}

void selectProgramAndRestoreEditBuffer(pvs::ProphetVsBoard& board, int prog, const juce::var& editBufProp) {
    board.selectProgram(prog);
    // Drain the queued Program Change and let OS r1.2 $3CA8 finish unpacking NVRAM/Cart
    // into $C000..$C073 before overlaying the saved edit buffer.
    drainMidiRxAndStep(board, 800000);
    const auto* eb = editBufProp.getBinaryData();
    if (eb == nullptr || eb->getSize() != 116)
        return;
    std::array<uint8_t, 116> buf{};
    std::memcpy(buf.data(), eb->getData(), 116);
    // Older states can hold Arp Mode 3, which OS r1.2 does not have.
    const auto& arpMode = pvsparams::spec(pvsparams::ParamId::ArpMode);
    pvsparams::writeParamToWorkRam(arpMode, buf.data(), pvsparams::readParamFromWorkRam(arpMode, buf.data()));
    if (board.romLoaded()) {
        // Re-send NRPNs for fields differing from stored NVRAM so I-625 waves, relays,
        // and voice DACs match the restored edit buffer immediately.
        const auto loadedBuf = board.captureEditBuffer();
        const uint8_t ch = board.nvram()[0x3813] & 0x0Fu;
        bool sentAny = false;
        for (const auto& s : pvsparams::allParams()) {
            if (!pvsparams::shouldSendNrpn(s, buf.data()))
                continue;
            const int want = pvsparams::readParamFromWorkRam(s, buf.data());
            const int have = pvsparams::readParamFromWorkRam(s, loadedBuf.data());
            if (want == have)
                continue;
            const auto nrpn = pvsparams::encodeNrpnMessage(s, want, ch);
            board.sendMidiIn(nrpn.data(), nrpn.size());
            sentAny = true;
        }
        if (sentAny)
            drainMidiRxAndStep(board, 400000);
    }
    board.restoreEditBuffer(buf);
}

} // namespace

const std::vector<OpenAmProphetVsProcessor::BundledBankDescriptor>& OpenAmProphetVsProcessor::bundledBanks() {
    static const std::vector<BundledBankDescriptor> kBanks = {
        {
            "alan_m_bank_a", "Alan M Bank A",
            pvspresets::Alan_M_ProphetVS_Bank_A_syx, size_t(pvspresets::Alan_M_ProphetVS_Bank_A_syxSize),
            pvspresets::Alan_M_ProphetVS_Waves_A_syx, size_t(pvspresets::Alan_M_ProphetVS_Waves_A_syxSize),
            false, false
        },
        {
            "sci_factory_set1", "VS Factory Set 1 (Internal)",
            pvspresets::sci_factory_set1_patches_syx, size_t(pvspresets::sci_factory_set1_patches_syxSize),
            pvspresets::sci_factory_set1_waves_syx, size_t(pvspresets::sci_factory_set1_waves_syxSize),
            false, false
        },
        {
            "sci_factory_rom_cart", "VS Factory ROM Cart (Set 2)",
            pvspresets::sci_factory_rom_cart_patches_syx, size_t(pvspresets::sci_factory_rom_cart_patches_syxSize),
            pvspresets::sci_factory_rom_cart_waves_syx, size_t(pvspresets::sci_factory_rom_cart_waves_syxSize),
            false, false
        },
        {
            "sci_factory_cart1", "VS Factory Cart #1",
            pvspresets::sci_factory_cart1_patches_syx, size_t(pvspresets::sci_factory_cart1_patches_syxSize),
            nullptr, 0u,
            false, false
        },
        {
            "sci_midi_set5", "VS MIDI Set #5",
            pvspresets::sci_midi_set5_patches_syx, size_t(pvspresets::sci_midi_set5_patches_syxSize),
            pvspresets::sci_midi_set3_5_waves_syx, size_t(pvspresets::sci_midi_set3_5_waves_syxSize),
            false, false
        },
        {
            "sci_midi_set3", "VS MIDI Set #3",
            pvspresets::sci_midi_set3_patches_syx, size_t(pvspresets::sci_midi_set3_patches_syxSize),
            pvspresets::sci_midi_set3_5_waves_syx, size_t(pvspresets::sci_midi_set3_5_waves_syxSize),
            false, false
        },
        {
            "cary_collection", "Cary Collection",
            pvspresets::cary_collection_patches_syx, size_t(pvspresets::cary_collection_patches_syxSize),
            pvspresets::cary_collection_waves_syx, size_t(pvspresets::cary_collection_waves_syxSize),
            false, false
        },
        {
            "vs_keyboard_library", "VS Keyboard Library",
            pvspresets::vs_keyboard_library_patches_syx, size_t(pvspresets::vs_keyboard_library_patches_syxSize),
            pvspresets::vs_keyboard_library_waves_syx, size_t(pvspresets::vs_keyboard_library_waves_syxSize),
            false, false
        },
        {
            "christian_internal", "Christian Internal",
            pvspresets::christian_internal_patches_syx, size_t(pvspresets::christian_internal_patches_syxSize),
            pvspresets::christian_internal_waves_syx, size_t(pvspresets::christian_internal_waves_syxSize),
            false, false
        },
        {
            "john_moser", "John Moser Collection",
            pvspresets::john_moser_patches_syx, size_t(pvspresets::john_moser_patches_syxSize),
            pvspresets::john_moser_waves_syx, size_t(pvspresets::john_moser_waves_syxSize),
            false, false
        },
        {
            "openam_curated", "OpenAM Curated",
            nullptr, 0u,
            nullptr, 0u,
            true, false
        },
        {
            "akwf_cc0_waves", "AKWF CC0 Waves (32 Waves)",
            nullptr, 0u,
            pvspresets::akwf_cc0_waves_syx, size_t(pvspresets::akwf_cc0_waves_syxSize),
            false, true
        }
    };
    return kBanks;
}

OpenAmProphetVsProcessor::OpenAmProphetVsProcessor()
    : AudioProcessor(BusesProperties().withOutput("Output", juce::AudioChannelSet::stereo(), true)),
      boards_{ std::make_unique<pvs::ProphetVsBoard>(),
               std::make_unique<pvs::ProphetVsBoard>(),
               std::make_unique<pvs::ProphetVsBoard>() },
      engines_{ std::make_unique<pvs::ProphetVsEngine>(),
                std::make_unique<pvs::ProphetVsEngine>(),
                std::make_unique<pvs::ProphetVsEngine>() },
      board_(*boards_[0]),
      engine_(*engines_[0]),
      apvts_(*this, nullptr, "PARAMS", createParameterLayout()) {
    resetBoardRoutingStateLocked();
    std::for_each(auxBufL_.begin(), auxBufL_.end(), [](auto& buf) { buf.assign(4096, 0.0f); });
    std::for_each(auxBufR_.begin(), auxBufR_.end(), [](auto& buf) { buf.assign(4096, 0.0f); });
    {
        std::lock_guard<std::mutex> poolLock(gPoolLifecycleMutex);
        if (gPoolRefCount == 0) {
            gMultiBoardPool = new MultiBoardPool();
            MultiBoardPool* pool = gMultiBoardPool;
            size_t wIdx = 0;
            while (wIdx < pool->workers.size()) {
                pool->workers[wIdx] = std::thread([pool] {
                    juce::ScopedNoDenormals workerNoDenormals;
                    while (!pool->stopping.load(std::memory_order_acquire)) {
                        if (popAndRunBoardJob(*pool))
                            continue;
                        int spin = 0;
                        bool ranSpinJob = false;
                        while (spin < 512 && !pool->stopping.load(std::memory_order_relaxed)) {
                            if (popAndRunBoardJob(*pool)) {
                                ranSpinJob = true;
                                break;
                            }
                            OPENAM_CPU_PAUSE();
                            ++spin;
                        }
                        if (ranSpinJob || pool->stopping.load(std::memory_order_acquire))
                            continue;
                        std::unique_lock<std::mutex> lk(pool->wakeMutex);
                        pool->sleepingWorkers.fetch_add(1, std::memory_order_seq_cst);
                        pool->wakeCv.wait(lk, [pool] {
                            return pool->stopping.load(std::memory_order_acquire)
                                || pool->queuedCount.load(std::memory_order_acquire) > 0;
                        });
                        pool->sleepingWorkers.fetch_sub(1, std::memory_order_seq_cst);
                        lk.unlock();
                        while (popAndRunBoardJob(*pool)) {}
                    }
                });
                ++wIdx;
            }
        }
        ++gPoolRefCount;
    }
    (void)suite::StandaloneAudioBridge::instance();
    const auto& specs = pvsparams::allParams();
    for (size_t i = 0; i < specs.size(); ++i) {
        synthRawPtrs_[i] = apvts_.getRawParameterValue(specs[i].apvtsId);
        synthCcEntries_[i] = midiCc_.findEntry(synthRawPtrs_[i]);
        lastApvtsSynthVal_[i] = specs[i].defaultVal;
    }
    ccJoyX_ = midiCc_.findEntry("joyX");
    ccJoyY_ = midiCc_.findEntry("joyY");
    ccModWheel_ = midiCc_.findEntry("modWheel");
    ccDataSlider_ = midiCc_.findEntry("dataSlider");
    ccMasterVol_ = midiCc_.findEntry("masterVol");
    ccStereoBal_ = midiCc_.findEntry("stereoBal");
    ccAuthenticDac_ = midiCc_.findEntry("authenticDac");
    unisonRefs_.bind(apvts_);
    ccUniOn_ = midiCc_.findEntry(suite::kParamUnisonOn);
    ccUniModel_ = midiCc_.findEntry(suite::kParamUnisonModel);
    ccUniVoices_ = midiCc_.findEntry(suite::kParamUnisonVoices);
    ccUniDetune_ = midiCc_.findEntry(suite::kParamUnisonDetune);
    ccUniSpread_ = midiCc_.findEntry(suite::kParamUnisonSpread);
    ccUniBody_ = midiCc_.findEntry(suite::kParamUnisonBody);
    ccUniVintage_ = midiCc_.findEntry(suite::kParamUnisonVintage);

    userBanksRoot_ = juce::File::getSpecialLocation(juce::File::userDocumentsDirectory)
                         .getChildFile("Alan Marcero")
                         .getChildFile("OpenAM-ProphetVS")
                         .getChildFile("UserBanks");
    if (wrapperType != wrapperType_Undefined) {
        extSettings_.loadDefaults("OpenAM-ProphetVS");
        patchManager_.loadDatabase();
    }
    rtSettings_.publish(extSettings_.rt);

    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        seedDefaultPreBundledBanksLocked();
    }
    autoDiscoverAndLoadRom();
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setTurboMidi(extSettings_.rt.turboMidi);
        });
        syncBoardEditBufferToApvtsLocked();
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
    MultiBoardPool* retiring = nullptr;
    {
        std::lock_guard<std::mutex> poolLock(gPoolLifecycleMutex);
        --gPoolRefCount;
        if (gPoolRefCount == 0 && gMultiBoardPool != nullptr) {
            retiring = gMultiBoardPool;
            gMultiBoardPool = nullptr;
            retiring->stopping.store(true, std::memory_order_release);
        }
    }
    if (retiring != nullptr) {
        {
            std::lock_guard<std::mutex> lk(retiring->wakeMutex);
        }
        retiring->wakeCv.notify_all();
        std::for_each(retiring->workers.begin(), retiring->workers.end(), [](std::thread& t) {
            if (t.joinable())
                t.join();
        });
        delete retiring;
    }
}

void OpenAmProphetVsProcessor::setStorageRootForTesting(const juce::File& tempDir) {
    userBanksRoot_ = tempDir.getChildFile("UserBanks");
    rebuildPatchManagerBanks();
}

bool OpenAmProphetVsProcessor::isButtonHeldForTesting(pvs::ButtonId btn) const {
    std::lock_guard<std::mutex> lock(hwMutex_);
    return board_.isButtonHeld(btn);
}

int OpenAmProphetVsProcessor::boardForMidiNoteForTesting(int ch0to15, int midiNote) const {
    if (ch0to15 < 0 || ch0to15 >= 16 || midiNote < 0 || midiNote >= 128)
        return -1;
    std::lock_guard<std::mutex> lock(hwMutex_);
    return midiNoteBoard_[static_cast<size_t>(ch0to15)][static_cast<size_t>(midiNote)];
}

bool OpenAmProphetVsProcessor::isAuxBoardAudioActiveForTesting(int boardIdx) const {
    if (boardIdx < 0 || boardIdx >= kBoardCount)
        return false;
    std::lock_guard<std::mutex> lock(hwMutex_);
    return auxAudioActive_[static_cast<size_t>(boardIdx)];
}

void OpenAmProphetVsProcessor::resetBoardRoutingStateLocked() {
    std::for_each(midiNoteBoard_.begin(), midiNoteBoard_.end(), [](auto& row) { row.fill(-1); });
    std::for_each(midiSustainedBoard_.begin(), midiSustainedBoard_.end(), [](auto& row) { row.fill(-1); });
    midiSustainDown_.fill(false);
    uiKeyBoard_.fill(-1);
    uiSustainedBoard_.fill(-1);
    uiSustainDown_ = false;
    rrCursor_.fill(0);
    lastMidiPitch_.fill(8192);
    lastMidiMod_.fill(0);
    lastMidiSustain_.fill(0);
    lastMidiPressure_.fill(0);
    std::for_each(auxSentPitch_.begin(), auxSentPitch_.end(), [](auto& row) { row.fill(8192); });
    std::for_each(auxSentMod_.begin(), auxSentMod_.end(), [](auto& row) { row.fill(0); });
    std::for_each(auxSentSustain_.begin(), auxSentSustain_.end(), [](auto& row) { row.fill(0); });
    std::for_each(auxSentPressure_.begin(), auxSentPressure_.end(), [](auto& row) { row.fill(0); });
    auxAudioActive_.fill(false);
    auxMinActiveSamples_.fill(0);
    auxSilentSamples_.fill(0);
    auxSyncCycles_.fill(0);
    auxCpuCycleAccum_.fill(0.0);
    activeMidiChLo_.fill(0);
    activeMidiChHi_.fill(0);
    std::for_each(sentNotePlus1_.begin(), sentNotePlus1_.end(), [](auto& row) { row.fill(0); });
    heldNotes_.fill(false);
    combinedPeakL_ = 0.0f;
    combinedPeakR_ = 0.0f;
    combinedScope_.fill(0.0f);
    combinedScopePos_ = 0;
}

void OpenAmProphetVsProcessor::markAuxSyncLocked(int cycles) noexcept {
    if (!board_.romLoaded())
        return;
    size_t boardIdx = 1;
    while (boardIdx < boards_.size()) {
        auxSyncCycles_[boardIdx] = std::max(auxSyncCycles_[boardIdx], cycles);
        ++boardIdx;
    }
}

void OpenAmProphetVsProcessor::wakeAuxBoardForNoteLocked(int boardIdx, int ch0to15) {
    if (boardIdx <= 0 || boardIdx >= kBoardCount)
        return;
    const size_t bIdx = static_cast<size_t>(boardIdx);
    const size_t ch = static_cast<size_t>(ch0to15 & 0x0F);
    auto& target = *boards_[bIdx];
    const uint8_t chNib = static_cast<uint8_t>(ch);

    if (auxSentPitch_[bIdx][ch] != lastMidiPitch_[ch]) {
        const int pw = std::clamp(lastMidiPitch_[ch], 0, 16383);
        const uint8_t pbMsg[3] = {
            static_cast<uint8_t>(0xE0u | chNib),
            static_cast<uint8_t>(pw & 0x7F),
            static_cast<uint8_t>((pw >> 7) & 0x7F)
        };
        target.sendMidiIn(pbMsg, 3);
        auxSentPitch_[bIdx][ch] = pw;
    }
    if (auxSentMod_[bIdx][ch] != lastMidiMod_[ch]) {
        const uint8_t modVal = lastMidiMod_[ch];
        const uint8_t modMsg[3] = { static_cast<uint8_t>(0xB0u | chNib), 1u, modVal };
        target.sendMidiIn(modMsg, 3);
        auxSentMod_[bIdx][ch] = modVal;
    }
    if (auxSentSustain_[bIdx][ch] != lastMidiSustain_[ch]) {
        const uint8_t susVal = lastMidiSustain_[ch];
        const uint8_t susMsg[3] = { static_cast<uint8_t>(0xB0u | chNib), 64u, susVal };
        target.sendMidiIn(susMsg, 3);
        auxSentSustain_[bIdx][ch] = susVal;
    }
    if (auxSentPressure_[bIdx][ch] != lastMidiPressure_[ch]) {
        const uint8_t presVal = lastMidiPressure_[ch];
        const uint8_t presMsg[2] = { static_cast<uint8_t>(0xD0u | chNib), presVal };
        target.sendMidiIn(presMsg, 2);
        auxSentPressure_[bIdx][ch] = presVal;
    }

    auxAudioActive_[bIdx] = true;
    const int minHold = static_cast<int>(sampleRate_ * 0.25);
    auxMinActiveSamples_[bIdx] = std::max(auxMinActiveSamples_[bIdx], minHold);
    auxSilentSamples_[bIdx] = 0;
}

int OpenAmProphetVsProcessor::countBoardTrackedNotesLocked(int boardIdx, bool filterZone, bool rightZone, int splitPoint) const noexcept {
    int total = 0;
    const int8_t want = static_cast<int8_t>(boardIdx);
    const int noteStart = (filterZone && rightZone) ? splitPoint : 0;
    const int noteEnd = (filterZone && !rightZone) ? splitPoint : 128;
    int note = noteStart;
    while (note < noteEnd) {
        const size_t nIdx = static_cast<size_t>(note);
        if (uiKeyBoard_[nIdx] == want || uiSustainedBoard_[nIdx] == want)
            ++total;
        size_t ch = 0;
        while (ch < 16u) {
            if (midiNoteBoard_[ch][nIdx] == want || midiSustainedBoard_[ch][nIdx] == want)
                ++total;
            ++ch;
        }
        ++note;
    }
    return total;
}

int OpenAmProphetVsProcessor::countBoardActiveVcaLocked(int boardIdx, int vStart, int vEnd) const noexcept {
    const size_t bIdx = static_cast<size_t>(boardIdx);
    const auto& dac = boards_[bIdx]->dac();
    const auto& levels = engines_[bIdx]->voiceLevels();
    int active = 0;
    int v = vStart;
    while (v < vEnd) {
        const size_t vIdx = static_cast<size_t>(v);
        if (dac.vcaCv[vIdx] > 16u || levels[vIdx] > 1e-4f)
            ++active;
        ++v;
    }
    return active;
}

int OpenAmProphetVsProcessor::pickBoardForNoteLocked(int ch0to15, int note) {
    const auto editBuf = board_.captureEditBuffer();
    // Arpeggiator, hardware Unison, and Mono MIDI modes require a single coherent voice pool on Board 0.
    const bool forcePrimary = board_.ledArpOn()
                           || (editBuf[0x40] & 0x07u) != 0u
                           || (board_.nvram()[0x381F] & 0x03u) >= 2u;
    if (forcePrimary)
        return 0;

    const int kbMode = editBuf[0x3B] & 0x03;
    const int splitPoint = editBuf[0x3C] & 0x7F;
    const bool isSplit = (kbMode == 1);
    const bool isDouble = (kbMode == 2);
    const bool rightZone = isSplit && (note >= splitPoint);
    const int cap = (isSplit || isDouble) ? 4 : 8;
    const int vStart = (isSplit && rightZone) ? 4 : 0;
    const int vEnd = (isSplit && !rightZone) ? 4 : 8;

    std::array<int, kBoardCount> loads{};
    int boardIdx = 0;
    while (boardIdx < kBoardCount) {
        const int tracked = countBoardTrackedNotesLocked(boardIdx, isSplit, rightZone, splitPoint);
        const int hwVoices = countBoardActiveVcaLocked(boardIdx, vStart, vEnd);
        const int hwNotes = isDouble ? ((hwVoices + 1) / 2) : hwVoices;
        loads[static_cast<size_t>(boardIdx)] = std::max(tracked, hwNotes);
        ++boardIdx;
    }

    // Fill Board 0 before waking aux boards 1..2 to preserve authentic L/R voice pan spread and idle CPU.
    boardIdx = 0;
    while (boardIdx < kBoardCount) {
        if (loads[static_cast<size_t>(boardIdx)] < cap)
            return boardIdx;
        ++boardIdx;
    }

    // All 24 voices are busy: pick least-busy board with per-channel round-robin tie-breaking.
    const size_t ch = static_cast<size_t>(ch0to15 & 0x0F);
    int bestBoard = rrCursor_[ch] % kBoardCount;
    int bestLoad = loads[static_cast<size_t>(bestBoard)];
    int step = 1;
    while (step < kBoardCount) {
        const int cand = (rrCursor_[ch] + step) % kBoardCount;
        if (loads[static_cast<size_t>(cand)] < bestLoad) {
            bestLoad = loads[static_cast<size_t>(cand)];
            bestBoard = cand;
        }
        ++step;
    }
    rrCursor_[ch] = (bestBoard + 1) % kBoardCount;
    return bestBoard;
}

void OpenAmProphetVsProcessor::recomputeHeldNoteLocked(int note7) noexcept {
    const size_t nIdx = static_cast<size_t>(note7 & 0x7F);
    const bool held = uiKeyBoard_[nIdx] >= 0
        || std::any_of(midiNoteBoard_.begin(), midiNoteBoard_.end(), [nIdx](const auto& row) {
               return row[nIdx] >= 0;
           });
    heldNotes_[nIdx] = held;
}

void OpenAmProphetVsProcessor::finishRomLoadLocked() {
    size_t boardIdx = 0;
    while (boardIdx < boards_.size()) {
        auto& target = *boards_[boardIdx];
        target.reset(false);
        target.bootToReady();
        target.setJoystick(joyX_, joyY_);
        target.setModWheel(modWheel_);
        target.setDataSlider(dataSlider_);
        target.setMasterVolume(masterVol_);
        target.setStereoBalance(stereoBal_);
        target.setPressure(pressure_);
        ++boardIdx;
    }
    sendBootEnableMidiParamsLocked();
    boardIdx = 0;
    while (boardIdx < engines_.size()) {
        engines_[boardIdx]->resetAudio();
        engines_[boardIdx]->primeFromBoard(*boards_[boardIdx]);
        ++boardIdx;
    }
    resetBoardRoutingStateLocked();
    loadedRomSha256_ = suite::sha256Hex(board_.rom().data(), board_.rom().size());
    loadedRomCrc32_ = suite::crc32(board_.rom().data(), board_.rom().size());
}

void OpenAmProphetVsProcessor::seedDefaultPreBundledBanksLocked() {
    // Seed Internal NVRAM with default Bank A + User Waves.
    const auto& banks = bundledBanks();
    std::array<uint8_t, pvs::kProgramBankBytes> intBank{};
    std::array<uint8_t, pvs::kWaveBankBytes> intWaves{};
    const bool hasIntBank = pvs::decodeProgramBankSysex(static_cast<const uint8_t*>(banks[0].patchSyx), banks[0].patchSyxSize, intBank);
    const bool hasIntWaves = pvs::decodeWaveBankSysex(static_cast<const uint8_t*>(banks[0].waveSyx), banks[0].waveSyxSize, intWaves);

    // Seed Virtual RAM Cartridge with VS Factory Set 1 + Factory Waves (00 ZENNY 1).
    std::array<uint8_t, pvs::kProgramBankBytes> cartBank{};
    std::array<uint8_t, pvs::kWaveBankBytes> cartWaves{};
    const bool hasCartBank = pvs::decodeProgramBankSysex(static_cast<const uint8_t*>(banks[1].patchSyx), banks[1].patchSyxSize, cartBank);
    const bool hasCartWaves = pvs::decodeWaveBankSysex(static_cast<const uint8_t*>(banks[1].waveSyx), banks[1].waveSyxSize, cartWaves);

    std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
        if (hasIntBank) target->loadProgramBank(intBank.data(), false);
        if (hasIntWaves) target->loadWaveBank(intWaves.data(), false);
        if (hasCartBank) target->loadProgramBank(cartBank.data(), true);
        if (hasCartWaves) target->loadWaveBank(cartWaves.data(), true);
        target->selectProgramNoRom(0, false);
    });

    activeBankIdx_ = 0;
    activeCartBankIdx_ = 1;
}

void OpenAmProphetVsProcessor::sendBootEnableMidiParamsLocked() {
    if (!board_.romLoaded())
        return;
    // F0 01 7E F7 sets $B817/$B819/$B81B/$B81D and volatile $FFCCC3 = 3 for live NRPN RX.
    const auto enableMsg = pvs::makeEnableAllMidiParamsSysex();
    std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
        if (!target->romLoaded())
            return;
        target->sendMidiIn(enableMsg.data(), enableMsg.size());
        target->stepCycles(240000);
    });
}

void OpenAmProphetVsProcessor::timerCallback() {
    if (pendingMidiPcApvtsSync_.exchange(false, std::memory_order_acq_rel)) {
        std::lock_guard<std::mutex> lock(hwMutex_);
        syncBoardEditBufferToApvtsLocked();
    }
    const auto snap = getUiSnapshot();
    uint64_t h = 14695981039346656037ULL;
    auto mix = [&](uint32_t v) {
        h ^= static_cast<uint64_t>(v);
        h *= 1099511628211ULL;
    };
    auto mixF = [&](float f) {
        uint32_t bits = 0;
        std::memcpy(&bits, &f, sizeof(bits));
        mix(bits);
    };
    mix(static_cast<uint32_t>(snap.currentProgram));
    mix(snap.ledCart ? 1u : 0u);
    mix(snap.authenticDac ? 1u : 0u);
    mixF(snap.joyX);
    mixF(snap.joyY);
    mixF(snap.modWheel);
    mixF(snap.dataSlider);
    mixF(snap.masterVol);
    mixF(snap.stereoBal);
    for (uint8_t b : snap.editRam) mix(b);
    if (h == lastUndoHash_)
        return;
    lastUndoHash_ = h;

    // Build undo snapshot lock-free from the audio snapshot (zero hwMutex_ contention!)
    juce::ValueTree root("OpenAMProphetVSPatch");
    root.setProperty("program", snap.currentProgram, nullptr);
    root.setProperty("inCartridgeMode", snap.ledCart, nullptr);
    root.setProperty("joyX", snap.joyX, nullptr);
    root.setProperty("joyY", snap.joyY, nullptr);
    root.setProperty("modWheel", snap.modWheel, nullptr);
    root.setProperty("dataSlider", snap.dataSlider, nullptr);
    root.setProperty("masterVol", snap.masterVol, nullptr);
    root.setProperty("stereoBal", snap.stereoBal, nullptr);
    root.setProperty("authenticDac", snap.authenticDac, nullptr);
    root.setProperty("editBuf", juce::MemoryBlock(snap.editRam.data(), snap.editRam.size()), nullptr);
    root.addChild(apvts_.copyState(), -1, nullptr);
    juce::MemoryBlock mb;
    if (auto xml = root.createXml())
        copyXmlToBinary(*xml, mb);
    undo_.pushSnapshot(mb, "panel");
}

juce::AudioProcessorValueTreeState::ParameterLayout OpenAmProphetVsProcessor::createParameterLayout() {
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto pctFmt = [](float v, int) { return juce::String(juce::roundToInt(v * 100.0f)) + "%"; };
    auto pctParse = [](const juce::String& s) {
        return s.trim().trimCharactersAtEnd("%").trim().getFloatValue() * 0.01f;
    };
    auto biPctFmt = [](float v, int) {
        const int p = juce::roundToInt(v * 100.0f);
        return (p > 0 ? "+" : "") + juce::String(p) + "%";
    };
    auto biPctParse = [](const juce::String& s) {
        return s.trim().trimCharactersAtEnd("%").trim().getFloatValue() * 0.01f;
    };

    // Performance & Output group preserves all 7 original v1 parameter IDs.
    auto perfGroup = std::make_unique<juce::AudioProcessorParameterGroup>("perf", "Performance & Output", "|");
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("joyX", 1), "Vector Joystick X (A-C)",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(biPctFmt).withValueFromStringFunction(biPctParse)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("joyY", 1), "Vector Joystick Y (B-D)",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(biPctFmt).withValueFromStringFunction(biPctParse)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("modWheel", 1), "Mod Wheel",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("dataSlider", 1), "Data Entry Slider",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.5f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("masterVol", 1), "Master Volume",
        juce::NormalisableRange<float>(0.0f, 1.0f, 0.001f), 0.92f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(pctFmt).withValueFromStringFunction(pctParse)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterFloat>(
        juce::ParameterID("stereoBal", 1), "Stereo Balance",
        juce::NormalisableRange<float>(-1.0f, 1.0f, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction(biPctFmt).withValueFromStringFunction(biPctParse)));
    perfGroup->addChild(std::make_unique<juce::AudioParameterBool>(
        juce::ParameterID("authenticDac", 1), "Authentic 12-bit 31.25kHz DAC", true));
    layout.add(std::move(perfGroup));

    // All 143 synthesis & modulation parameters covering every editable field of $C000..$C073.
    auto synthGroup = std::make_unique<juce::AudioProcessorParameterGroup>("synth", "Prophet VS Synthesis", "|");
    for (const auto& s : pvsparams::allParams()) {
        const auto pid = s.id;
        synthGroup->addChild(std::make_unique<juce::AudioParameterInt>(
            juce::ParameterID(s.apvtsId, 1), s.fullName, s.minVal, s.maxVal, s.defaultVal,
            juce::AudioParameterIntAttributes()
                .withStringFromValueFunction([pid](int v, int) {
                    return juce::String(pvsparams::formatValue(pvsparams::spec(pid), v));
                })
                .withValueFromStringFunction([pid](const juce::String& txt) {
                    const auto& sp = pvsparams::spec(pid);
                    const auto t = txt.trim();
                    for (int v = sp.minVal; v <= sp.maxVal; ++v) {
                        if (juce::String(pvsparams::formatValue(sp, v)).equalsIgnoreCase(t))
                            return v;
                    }
                    if (sp.fmt == pvsparams::ParamFormat::ArpOneBased)
                        return pvsparams::clampParam(sp, t.getIntValue() - 1);
                    return pvsparams::clampParam(sp, t.getIntValue());
                })));
    }
    layout.add(std::move(synthGroup));
    layout.add(suite::createAnalogUnisonParamGroup());

    return layout;
}

bool OpenAmProphetVsProcessor::tryLoadRomFromDirectory(const juce::File& dir) {
    if (!dir.isDirectory())
        return false;

    juce::Array<juce::File> bins;
    dir.findChildFiles(bins, juce::File::findFiles, false, "*.bin;*.BIN;*.rom;*.ROM");

    juce::File msbFile, lsbFile, full64k;
    for (const auto& f : bins) {
        const auto sz = f.getSize();
        const auto lower = f.getFileName().toLowerCase();
        if (sz == 65536 && (lower.contains("vs") || lower.contains("prophet"))) {
            full64k = f;
            continue;
        }
        if (sz == 32768) {
            if (isHighRomName(lower)) msbFile = f;
            if (isLowRomName(lower)) lsbFile = f;
        }
    }

    if (msbFile.existsAsFile() && lsbFile.existsAsFile()) {
        juce::MemoryBlock mbH, mbL;
        if (msbFile.loadFileAsData(mbH) && lsbFile.loadFileAsData(mbL)) {
            const bool loadedAll = std::all_of(boards_.begin(), boards_.end(), [&](const auto& target) {
                return target->loadRomSplit(static_cast<const uint8_t*>(mbH.getData()), mbH.getSize(),
                                            static_cast<const uint8_t*>(mbL.getData()), mbL.getSize());
            });
            if (loadedAll) {
                finishRomLoadLocked();
                loadedRomPath_ = msbFile.getFullPathName();
                romStatus_ = "Prophet VS OS r1.2 (" + dir.getFileName().toStdString() + ")";
                return true;
            }
        }
    }

    if (full64k.existsAsFile()) {
        juce::MemoryBlock mb;
        if (full64k.loadFileAsData(mb)) {
            const bool loadedAll = std::all_of(boards_.begin(), boards_.end(), [&](const auto& target) {
                return target->loadRomInterleaved(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
            });
            if (loadedAll) {
                finishRomLoadLocked();
                loadedRomPath_ = full64k.getFullPathName();
                romStatus_ = full64k.getFileName().toStdString();
                return true;
            }
        }
    }

    juce::Array<juce::File> zips;
    dir.findChildFiles(zips, juce::File::findFiles, false, "*Prophet*VS*.zip;*prophet*vs*.zip");
    for (const auto& zf : zips) {
        juce::String dummy;
        if (loadRomFile(zf, dummy))
            return true;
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
        if (tryLoadRomFromDirectory(dir))
            return true;
    }
    romStatus_ = "BYOR Standby (Load OS r1.2 ROM)";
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
            if (!e || e->filename.endsWithChar('/'))
                continue;
            const auto lower = e->filename.toLowerCase();
            if (e->uncompressedSize == 32768) {
                std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
                if (!is)
                    continue;
                if (isLowRomName(lower) && mbL.getSize() == 0) {
                    is->readIntoMemoryBlock(mbL);
                    continue;
                }
                if (isHighRomName(lower) || mbH.getSize() == 0) {
                    is->readIntoMemoryBlock(mbH);
                    continue;
                }
                if (mbL.getSize() == 0)
                    is->readIntoMemoryBlock(mbL);
                continue;
            }
            if (e->uncompressedSize == 65536) {
                std::unique_ptr<juce::InputStream> is(zip.createStreamForEntry(i));
                if (is)
                    is->readIntoMemoryBlock(mb64);
            }
        }
        std::lock_guard<std::mutex> lock(hwMutex_);
        if (mbH.getSize() == 32768 && mbL.getSize() == 32768
            && std::all_of(boards_.begin(), boards_.end(), [&](const auto& target) {
                   return target->loadRomSplit(static_cast<const uint8_t*>(mbH.getData()), mbH.getSize(),
                                               static_cast<const uint8_t*>(mbL.getData()), mbL.getSize());
               })) {
            finishRomLoadLocked();
            loadedRomPath_ = file.getFullPathName();
            romStatus_ = "Prophet VS OS r1.2 (" + file.getFileName().toStdString() + ")";
            syncBoardEditBufferToApvtsLocked();
            updateSnapshotLocked();
            lastSession_.markDirty();
            statusOut = "Loaded High+Low EPROMs from ZIP.";
            return true;
        }
        if (mb64.getSize() == 65536
            && std::all_of(boards_.begin(), boards_.end(), [&](const auto& target) {
                   return target->loadRomInterleaved(static_cast<const uint8_t*>(mb64.getData()), mb64.getSize());
               })) {
            finishRomLoadLocked();
            loadedRomPath_ = file.getFullPathName();
            romStatus_ = file.getFileName().toStdString();
            syncBoardEditBufferToApvtsLocked();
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
            if (std::all_of(boards_.begin(), boards_.end(), [&](const auto& target) {
                    return target->loadRomInterleaved(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
                })) {
                finishRomLoadLocked();
                loadedRomPath_ = file.getFullPathName();
                romStatus_ = file.getFileName().toStdString();
                syncBoardEditBufferToApvtsLocked();
                updateSnapshotLocked();
                lastSession_.markDirty();
                statusOut = "Loaded 64KB Prophet VS ROM.";
                return true;
            }
        }
    }
    if (file.getSize() == 32768) {
        std::lock_guard<std::mutex> lock(hwMutex_);
        if (tryLoadRomFromDirectory(file.getParentDirectory())) {
            syncBoardEditBufferToApvtsLocked();
            updateSnapshotLocked();
            lastSession_.markDirty();
            statusOut = "Loaded High & Low EPROM pair.";
            return true;
        }
    }

    statusOut = "Unsupported ROM file (select v1.2 ZIP, 64KB BIN, or High/Low 32KB BIN pair).";
    return false;
}

bool OpenAmProphetVsProcessor::loadBundledBank(int bankIndex, bool toCartridge) {
    const auto& banks = bundledBanks();
    if (bankIndex < 0 || static_cast<size_t>(bankIndex) >= banks.size())
        return false;
    const auto& desc = banks[static_cast<size_t>(bankIndex)];
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        drainUiCommandsLocked();
        const auto locked = captureLockedSynthParamsLocked();

        if (desc.isCuratedBuiltIn) {
            if (!toCartridge) {
                std::for_each(boards_.begin(), boards_.end(), [](const auto& target) {
                    target->populateCuratedVectorBank();
                });
            }
            if (toCartridge) {
                auto tmp = std::make_unique<pvs::ProphetVsBoard>();
                tmp->populateCuratedVectorBank();
                std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
                    target->loadProgramBank(tmp->nvram().data(), true);
                    target->loadWaveBank(tmp->nvram().data() + 0x2008u, true);
                });
            }
        }
        if (!desc.isCuratedBuiltIn) {
            if (desc.patchSyx != nullptr && desc.patchSyxSize > 0u) {
                std::array<uint8_t, pvs::kProgramBankBytes> bank{};
                if (!pvs::decodeProgramBankSysex(static_cast<const uint8_t*>(desc.patchSyx), desc.patchSyxSize, bank))
                    return false;
                std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
                    target->loadProgramBank(bank.data(), toCartridge);
                });
            }
            if (desc.waveSyx != nullptr && desc.waveSyxSize > 0u) {
                std::array<uint8_t, pvs::kWaveBankBytes> waves{};
                if (!pvs::decodeWaveBankSysex(static_cast<const uint8_t*>(desc.waveSyx), desc.waveSyxSize, waves))
                    return false;
                std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
                    target->loadWaveBank(waves.data(), toCartridge);
                });
            }
        }

        if (!desc.waveBankOnly) {
            if (toCartridge) activeCartBankIdx_ = bankIndex;
            if (!toCartridge) activeBankIdx_ = bankIndex;
        }
        if (board_.ledCart() == toCartridge) {
            const int curProg = board_.currentProgram();
            std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
                target->selectProgram(curProg);
                if (target->romLoaded())
                    target->stepCycles(800000);
            });
        }
        restoreLockedSynthParamsLocked(locked);
        syncBoardEditBufferToApvtsLocked();
        updateSnapshotLocked();
    }
    rebuildPatchManagerBanks();
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::loadSysexFile(const juce::File& file, juce::String& statusOut) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() < 4) {
        statusOut = "Failed to read SysEx/MIDI file.";
        return false;
    }

    const auto msgs = pvs::extractSysexMessagesFromBytes(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    if (msgs.empty()) {
        statusOut = "No valid MIDI SysEx messages found in file.";
        return false;
    }

    pvs::DecodedSysexSummary summary;
    const bool decodedKnown = pvs::decodeSysexCollection(msgs, summary);
    bool toCart = false;
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        drainUiCommandsLocked();
        toCart = board_.ledCart();
        const auto locked = captureLockedSynthParamsLocked();

        if (decodedKnown) {
            int lastProg = board_.currentProgram();
            std::for_each(summary.singlePrograms.begin(), summary.singlePrograms.end(), [&](const auto& sp) {
                lastProg = sp.first;
            });
            std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
                if (summary.hasProgramBank)
                    target->loadProgramBank(summary.programBank.data(), toCart);
                if (summary.hasWaveBank)
                    target->loadWaveBank(summary.waveBank.data(), toCart);
                std::for_each(summary.singlePrograms.begin(), summary.singlePrograms.end(), [&](const auto& sp) {
                    target->loadSingleProgram(sp.first, sp.second.data(), toCart);
                });
                target->selectProgram(lastProg);
                if (target->romLoaded())
                    target->stepCycles(800000);
            });
            restoreLockedSynthParamsLocked(locked);
            syncBoardEditBufferToApvtsLocked();
            updateSnapshotLocked();
        }
        if (!decodedKnown) {
            if (!board_.romLoaded()) {
                statusOut = "Non-bank SysEx requires a loaded OS r1.2 ROM.";
                return false;
            }
            std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
                std::for_each(summary.rawOtherMessages.begin(), summary.rawOtherMessages.end(), [&](const auto& raw) {
                    target->sendMidiIn(raw.data(), raw.size());
                    // Step until ACIA RX drains completely (no arbitrary 60M truncation cap).
                    int guard = 0;
                    while (target->pendingMidiRxCount() > 0 && guard < 40000) {
                        target->stepCycles(4096);
                        ++guard;
                    }
                    target->stepCycles(400000);
                });
            });
            restoreLockedSynthParamsLocked(locked);
            syncBoardEditBufferToApvtsLocked();
            updateSnapshotLocked();
        }
    }

    lastSession_.markDirty();
    if (decodedKnown) {
        rebuildPatchManagerBanks();
        statusOut = "Loaded Prophet VS SysEx into " + juce::String(toCart ? "Cartridge" : "Internal") + " memory.";
        return true;
    }
    statusOut = "Streamed SysEx packet(s) to Prophet VS MIDI ACIA.";
    return true;
}

bool OpenAmProphetVsProcessor::exportCurrentProgramSysex(const juce::File& file, juce::String& statusOut) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    drainUiCommandsLocked();
    const int prog = std::clamp(board_.currentProgram(), 0, 99);
    const bool fromCart = board_.ledCart();
    if (patchDirty_.load(std::memory_order_relaxed)) {
        const auto editBuf = latestEditBufferLocked();
        std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
            target->packProgramToBank(prog, fromCart, editBuf);
        });
        updateSnapshotLocked();
    }
    const auto packed = board_.exportPackedProgram(prog, fromCart);
    const auto syx = pvs::encodeSingleProgramSysex(prog, packed.data());
    if (file.replaceWithData(syx.data(), syx.size())) {
        statusOut = "Exported 169-byte Program " + juce::String::formatted("%02d", prog) + " SysEx.";
        return true;
    }
    statusOut = "Failed to write SysEx file.";
    return false;
}

bool OpenAmProphetVsProcessor::exportProgramBankSysex(const juce::File& file, juce::String& statusOut) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    const bool fromCart = board_.ledCart();
    const uint8_t* ptr = fromCart ? board_.cartRam().data() : board_.nvram().data();
    const auto syx = pvs::encodeProgramBankSysex(ptr);
    if (file.replaceWithData(syx.data(), syx.size())) {
        statusOut = "Exported 16,405-byte All-100 Program Bank SysEx.";
        return true;
    }
    statusOut = "Failed to write Program Bank SysEx.";
    return false;
}

bool OpenAmProphetVsProcessor::exportWaveBankSysex(const juce::File& file, juce::String& statusOut) {
    std::lock_guard<std::mutex> lock(hwMutex_);
    const bool fromCart = board_.ledCart();
    const uint8_t* ptr = (fromCart ? board_.cartRam().data() : board_.nvram().data()) + 0x2008u;
    const auto syx = pvs::encodeWaveBankSysex(ptr);
    if (file.replaceWithData(syx.data(), syx.size())) {
        statusOut = "Exported 12,293-byte All-32 User Waves SysEx.";
        return true;
    }
    statusOut = "Failed to write User Waves SysEx.";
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
    const int curProg = board_.currentProgram();
    const bool curCart = board_.ledCart();
    std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
        target->loadNvram(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
    });
    if (board_.romLoaded()) {
        finishRomLoadLocked();
    }
    if (!board_.romLoaded()) {
        std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
            target->selectProgramNoRom(curProg, curCart);
        });
    }
    syncBoardEditBufferToApvtsLocked();
    updateSnapshotLocked();
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::loadCartridgeFile(const juce::File& file) {
    juce::MemoryBlock mb;
    if (!file.loadFileAsData(mb) || mb.getSize() < 128)
        return false;
    std::lock_guard<std::mutex> lock(hwMutex_);
    const int curProg = board_.currentProgram();
    const bool curCart = board_.ledCart();
    std::for_each(boards_.begin(), boards_.end(), [&](const auto& target) {
        target->loadCartRam(static_cast<const uint8_t*>(mb.getData()), mb.getSize());
        if (!target->romLoaded() && curCart)
            target->selectProgramNoRom(curProg, true);
    });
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
    info.dspTelemetry = juce::String::formatted("3x MC68000 @ 8.0 MHz (24 Voices) | Load %.1f%%", lastCpuPct_);
    return info;
}

void OpenAmProphetVsProcessor::prepareToPlay(double sampleRate, int samplesPerBlock) {
    int latency = 0;
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        sampleRate_ = std::max(8000.0, sampleRate);
        const size_t scratchLen = static_cast<size_t>(std::max(4096, samplesPerBlock));
        std::for_each(auxBufL_.begin(), auxBufL_.end(), [scratchLen](auto& buf) { buf.assign(scratchLen, 0.0f); });
        std::for_each(auxBufR_.begin(), auxBufR_.end(), [scratchLen](auto& buf) { buf.assign(scratchLen, 0.0f); });
        size_t boardIdx = 0;
        while (boardIdx < engines_.size()) {
            engines_[boardIdx]->prepare(sampleRate_);
            engines_[boardIdx]->primeFromBoard(*boards_[boardIdx]);
            if (boardIdx > 0)
                auxAudioActive_[boardIdx] = countBoardTrackedNotesLocked(static_cast<int>(boardIdx), false, false, 0) > 0;
            ++boardIdx;
        }
        combinedPeakL_ = 0.0f;
        combinedPeakR_ = 0.0f;
        combinedScope_.fill(0.0f);
        combinedScopePos_ = 0;
        analogUnison_.prepare(sampleRate_);
        safetyLimiter_.prepare(sampleRate_);
        safetyLimiter_.setMode(effectiveLimiterMode(extSettings_.rt));
        latency = safetyLimiter_.latencySamples();
        midiOutFramer_.reset();
        midiClockPhase_ = 0.0;
        hostWasPlaying_ = false;
    }
    setLatencySamples(latency);
}

void OpenAmProphetVsProcessor::releaseResources() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    analogUnison_.reset();
}

void OpenAmProphetVsProcessor::releaseTrackedMidiNotesLocked(int channelFilter) {
    const int chStart = (channelFilter >= 0 && channelFilter < 16) ? channelFilter : 0;
    const int chEnd   = (channelFilter >= 0 && channelFilter < 16) ? channelFilter : 15;
    int ch = chStart;
    while (ch <= chEnd) {
        const auto idx = static_cast<size_t>(ch);
        const uint64_t lo = activeMidiChLo_[idx];
        const uint64_t hi = activeMidiChHi_[idx];
        activeMidiChLo_[idx] = 0;
        activeMidiChHi_[idx] = 0;
        sentNotePlus1_[idx].fill(0);
        const bool hadSustain = midiSustainDown_[idx];
        midiSustainDown_[idx] = false;
        lastMidiSustain_[idx] = 0;
        std::array<bool, kBoardCount> touchedBoards{};
        touchedBoards[0] = (channelFilter >= 0) || lo != 0 || hi != 0 || ch == 0 || hadSustain;

        int note = 0;
        while (note < 128) {
            const size_t nIdx = static_cast<size_t>(note);
            const int8_t susBoard = midiSustainedBoard_[idx][nIdx];
            if (susBoard >= 0 && susBoard < kBoardCount)
                touchedBoards[static_cast<size_t>(susBoard)] = true;
            midiSustainedBoard_[idx][nIdx] = -1;

            const bool bitSet = (note < 64) ? (((lo >> note) & 1ULL) != 0ULL) : (((hi >> (note - 64)) & 1ULL) != 0ULL);
            const int8_t owner = midiNoteBoard_[idx][nIdx];
            midiNoteBoard_[idx][nIdx] = -1;
            if (bitSet || owner >= 0) {
                const size_t bIdx = (owner >= 0 && owner < kBoardCount) ? static_cast<size_t>(owner) : size_t(0);
                touchedBoards[bIdx] = true;
                const uint8_t off[3] = { static_cast<uint8_t>(0x80u | ch), static_cast<uint8_t>(note), 0u };
                boards_[bIdx]->sendMidiIn(off, 3);
            }
            ++note;
        }

        const uint8_t susOff[3] = { static_cast<uint8_t>(0xB0u | ch), 64u, 0u };
        size_t bIdx = 0;
        while (bIdx < boards_.size()) {
            const bool sendSus = touchedBoards[bIdx]
                              || (bIdx > 0 && (auxAudioActive_[bIdx] || auxSentSustain_[bIdx][idx] != 0));
            if (sendSus) {
                boards_[bIdx]->sendMidiIn(susOff, 3);
                auxSentSustain_[bIdx][idx] = 0;
            }
            ++bIdx;
        }
        ++ch;
    }
    int note = 0;
    while (note < 128) {
        recomputeHeldNoteLocked(note);
        ++note;
    }
}

void OpenAmProphetVsProcessor::reset() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    int note = 0;
    while (note < 128) {
        const size_t nIdx = static_cast<size_t>(note);
        const int8_t owner = uiKeyBoard_[nIdx];
        uiKeyBoard_[nIdx] = -1;
        uiSustainedBoard_[nIdx] = -1;
        if (owner >= 0 && owner < kBoardCount)
            boards_[static_cast<size_t>(owner)]->keyboardNoteOff(note);
        ++note;
    }
    uiSustainDown_ = false;
    releaseTrackedMidiNotesLocked(-1);
    std::for_each(boards_.begin(), boards_.end(), [](const auto& target) {
        target->setSustainPedal(false);
    });
    const uint8_t cc120[3] = { 0xB0u, 120u, 0u };
    const uint8_t cc123[3] = { 0xB0u, 123u, 0u };
    size_t bIdx = 0;
    while (bIdx < boards_.size()) {
        if (bIdx == 0 || auxAudioActive_[bIdx]) {
            boards_[bIdx]->sendMidiIn(cc120, 3);
            boards_[bIdx]->sendMidiIn(cc123, 3);
        }
        ++bIdx;
    }
    midiOutFramer_.reset();
    analogUnison_.reset();
    safetyLimiter_.reset();
}

bool OpenAmProphetVsProcessor::isBusesLayoutSupported(const BusesLayout& layouts) const {
    if (layouts.getMainInputChannelSet() != juce::AudioChannelSet::disabled())
        return false;
    return layouts.getMainOutputChannelSet() == juce::AudioChannelSet::stereo();
}

void OpenAmProphetVsProcessor::enqueueCmd(const UiCmd& cmd) noexcept {
    uiCmdFifo_.push(cmd);
}

void OpenAmProphetVsProcessor::applySynthParamLocked(pvsparams::ParamId id, int rawVal) {
    const auto& s = pvsparams::spec(id);
    const int clamped = pvsparams::clampParam(s, rawVal);
    lastApvtsSynthVal_[static_cast<size_t>(id)] = clamped;

    bool sentAuxNrpn = false;
    size_t boardIdx = 0;
    while (boardIdx < boards_.size()) {
        auto& target = *boards_[boardIdx];
        // Mirror straight into edit buffer so UI/snapshot stays instant even before 68000 ACIA drains.
        auto buf = target.captureEditBuffer();
        pvsparams::writeParamToWorkRam(s, buf.data(), clamped);
        const bool sendNrpn = pvsparams::shouldSendNrpn(s, buf.data());
        if (!target.romLoaded()) {
            target.restoreEditBuffer(buf);
            if (id == pvsparams::ParamId::ChorusMode || id == pvsparams::ParamId::KbMode)
                target.syncNoRomLeds();
            ++boardIdx;
            continue;
        }
        if (!sendNrpn) {
            target.restoreEditBuffer(buf);
            ++boardIdx;
            continue;
        }
        target.deferEditBuffer(buf);
        const uint8_t ch = target.nvram()[0x3813] & 0x0Fu;
        const auto nrpn = pvsparams::encodeNrpnMessage(s, clamped, ch);
        target.sendMidiIn(nrpn.data(), nrpn.size());
        if (boardIdx > 0)
            sentAuxNrpn = true;
        ++boardIdx;
    }
    if (sentAuxNrpn)
        markAuxSyncLocked(kAuxNrpnSyncCycles);
    patchDirty_.store(true, std::memory_order_relaxed);
}

int OpenAmProphetVsProcessor::apvtsSynthValue(size_t index) const {
    const auto& s = pvsparams::allParams()[index];
    return pvsparams::clampParam(s, static_cast<int>(std::lround(MidiCcMapping::valueForEntry(synthCcEntries_[index]))));
}

std::array<uint8_t, 116> OpenAmProphetVsProcessor::latestEditBufferLocked() const {
    auto buf = board_.captureEditBuffer();
    const auto& specs = pvsparams::allParams();
    for (size_t i = 0; i < specs.size(); ++i) {
        const int v = apvtsSynthValue(i);
        if (v != lastApvtsSynthVal_[i])
            pvsparams::writeParamToWorkRam(specs[i], buf.data(), v);
    }
    return buf;
}

std::vector<std::pair<pvsparams::ParamId, int>> OpenAmProphetVsProcessor::captureLockedSynthParamsLocked() const {
    std::vector<std::pair<pvsparams::ParamId, int>> out;
    const auto buf = latestEditBufferLocked();
    for (const auto& s : pvsparams::allParams()) {
        if (!midiCc_.isLocked(s.apvtsId))
            continue;
        out.emplace_back(s.id, pvsparams::readParamFromWorkRam(s, buf.data()));
    }
    return out;
}

void OpenAmProphetVsProcessor::restoreLockedSynthParamsLocked(const std::vector<std::pair<pvsparams::ParamId, int>>& saved) {
    for (const auto& kv : saved)
        applySynthParamLocked(kv.first, kv.second);
}

void OpenAmProphetVsProcessor::handleNoRomButtonTapLocked(pvs::ButtonId btn) {
    if (board_.romLoaded())
        return;
    if (btn == pvs::ButtonId::CartInt) {
        const auto locked = captureLockedSynthParamsLocked();
        const bool nextCart = !board_.ledCart();
        std::for_each(boards_.begin(), boards_.end(), [nextCart](const auto& target) {
            target->setCartModeNoRom(nextCart);
        });
        restoreLockedSynthParamsLocked(locked);
        syncBoardEditBufferToApvtsLocked();
        return;
    }
    if (btn == pvs::ButtonId::ChorusLeft || btn == pvs::ButtonId::ChorusRight) {
        const int cur = board_.workRamByte(0xC042) & 3;
        const int bit = (btn == pvs::ButtonId::ChorusLeft) ? 1 : 2;
        applySynthParamLocked(pvsparams::ParamId::ChorusMode, cur ^ bit);
        syncBoardEditBufferToApvtsLocked();
        return;
    }
    if (btn == pvs::ButtonId::Split || btn == pvs::ButtonId::Double) {
        const int cur = board_.workRamByte(0xC03B) & 3;
        const int target = (btn == pvs::ButtonId::Split) ? 1 : 2;
        applySynthParamLocked(pvsparams::ParamId::KbMode, (cur == target) ? 0 : target);
        syncBoardEditBufferToApvtsLocked();
        return;
    }
    // 2-digit Program Select keypad 0..9 in no-ROM standby mode.
    int digit = -1;
    if (btn == pvs::ButtonId::Key0) digit = 0;
    if (btn == pvs::ButtonId::Key1) digit = 1;
    if (btn == pvs::ButtonId::Key2) digit = 2;
    if (btn == pvs::ButtonId::Key3) digit = 3;
    if (btn == pvs::ButtonId::Key4) digit = 4;
    if (btn == pvs::ButtonId::Key5) digit = 5;
    if (btn == pvs::ButtonId::Key6) digit = 6;
    if (btn == pvs::ButtonId::Key7) digit = 7;
    if (btn == pvs::ButtonId::Key8) digit = 8;
    if (btn == pvs::ButtonId::Key9) digit = 9;
    if (digit < 0)
        return;
    if (noRomDigitPrefix_ < 0) {
        noRomDigitPrefix_ = digit;
        return;
    }
    const int nextProg = noRomDigitPrefix_ * 10 + digit;
    noRomDigitPrefix_ = -1;
    const auto locked = captureLockedSynthParamsLocked();
    const bool curCart = board_.ledCart();
    std::for_each(boards_.begin(), boards_.end(), [nextProg, curCart](const auto& target) {
        target->selectProgramNoRom(nextProg, curCart);
    });
    currentProgramAtomic_.store(nextProg, std::memory_order_relaxed);
    restoreLockedSynthParamsLocked(locked);
    syncBoardEditBufferToApvtsLocked();
}

void OpenAmProphetVsProcessor::handleNoRomComboLocked(pvs::ButtonId mod, pvs::ButtonId key) {
    if (board_.romLoaded() || mod != pvs::ButtonId::Enter)
        return;
    const auto locked = captureLockedSynthParamsLocked();
    if (key == pvs::ButtonId::Key0) {
        // Enter+0: OS r1.2 Basic Patch.
        for (const auto& s : pvsparams::allParams())
            applySynthParamLocked(s.id, s.defaultVal);
        restoreLockedSynthParamsLocked(locked);
        syncBoardEditBufferToApvtsLocked();
        return;
    }
    if (key == pvs::ButtonId::Key1) {
        // Enter+1: OS r1.2 Basic Mixer Envelope (neutral center).
        for (int i = 0; i < 5; ++i) {
            applySynthParamLocked(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + i), 0);
            applySynthParamLocked(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixY0) + i), 0);
        }
        restoreLockedSynthParamsLocked(locked);
        syncBoardEditBufferToApvtsLocked();
        return;
    }
    if (key == pvs::ButtonId::Key2) {
        // Enter+2: OS r1.2 Random Patch (preserves locked parameters).
        juce::Random rng(juce::Time::getHighResolutionTicks());
        for (const auto& s : pvsparams::allParams()) {
            if (midiCc_.isLocked(s.apvtsId))
                continue;
            const int v = s.minVal + rng.nextInt(s.maxVal - s.minVal + 1);
            applySynthParamLocked(s.id, v);
        }
        restoreLockedSynthParamsLocked(locked);
        syncBoardEditBufferToApvtsLocked();
    }
}

void OpenAmProphetVsProcessor::drainUiCommandsLocked() {
    UiCmd cmd;
    while (uiCmdFifo_.pop(cmd)) {
        if (extSettings_.rt.elBacklightKeepAwake)
            board_.keepLcdBacklightAwake();
        switch (cmd.type) {
            case UiCmd::Type::TapButton:
                std::for_each(boards_.begin(), boards_.end(), [&cmd](const auto& target) {
                    target->tapButton(static_cast<pvs::ButtonId>(cmd.i1), cmd.i2);
                });
                markAuxSyncLocked(kAuxProgramSyncCycles);
                handleNoRomButtonTapLocked(static_cast<pvs::ButtonId>(cmd.i1));
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            case UiCmd::Type::SetButtonHeld:
                std::for_each(boards_.begin(), boards_.end(), [&cmd](const auto& target) {
                    target->setButtonHeld(static_cast<pvs::ButtonId>(cmd.i1), cmd.i2 != 0);
                });
                markAuxSyncLocked(kAuxNrpnSyncCycles);
                break;
            case UiCmd::Type::PressCombo:
                std::for_each(boards_.begin(), boards_.end(), [&cmd](const auto& target) {
                    target->pressButtonCombo(static_cast<pvs::ButtonId>(cmd.i1),
                                             static_cast<pvs::ButtonId>(cmd.i2), 45);
                });
                markAuxSyncLocked(kAuxProgramSyncCycles);
                handleNoRomComboLocked(static_cast<pvs::ButtonId>(cmd.i1),
                                       static_cast<pvs::ButtonId>(cmd.i2));
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            case UiCmd::Type::Joystick:
                joyX_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                joyY_ = std::clamp(cmd.f2, -1.0f, 1.0f);
                lastApvtsJoyX_ = joyX_;
                lastApvtsJoyY_ = joyY_;
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setJoystick(joyX_, joyY_);
                });
                markAuxSyncLocked(kAuxAdcSyncCycles);
                break;
            case UiCmd::Type::PitchWheel:
                pitchWheel_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setPitchWheel(pitchWheel_);
                });
                markAuxSyncLocked(kAuxAdcSyncCycles);
                adcPitchWriteCount_.fetch_add(1, std::memory_order_relaxed);
                break;
            case UiCmd::Type::ModWheel:
                modWheel_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                lastApvtsMod_ = modWheel_;
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setModWheel(modWheel_);
                });
                markAuxSyncLocked(kAuxAdcSyncCycles);
                adcModWriteCount_.fetch_add(1, std::memory_order_relaxed);
                break;
            case UiCmd::Type::DataSlider:
                dataSlider_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                lastApvtsData_ = dataSlider_;
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setDataSlider(dataSlider_);
                });
                markAuxSyncLocked(kAuxNrpnSyncCycles);
                break;
            case UiCmd::Type::MasterVol:
                masterVol_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                lastApvtsVol_ = masterVol_;
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setMasterVolume(masterVol_);
                });
                markAuxSyncLocked(kAuxAdcSyncCycles);
                break;
            case UiCmd::Type::StereoBal:
                stereoBal_ = std::clamp(cmd.f1, -1.0f, 1.0f);
                lastApvtsBal_ = stereoBal_;
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setStereoBalance(stereoBal_);
                });
                markAuxSyncLocked(kAuxAdcSyncCycles);
                break;
            case UiCmd::Type::Pressure:
                pressure_ = std::clamp(cmd.f1, 0.0f, 1.0f);
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setPressure(pressure_);
                });
                markAuxSyncLocked(kAuxAdcSyncCycles);
                break;
            case UiCmd::Type::Sustain: {
                const bool down = (cmd.i1 != 0);
                uiSustainDown_ = down;
                if (!down)
                    uiSustainedBoard_.fill(-1);
                std::for_each(boards_.begin(), boards_.end(), [down](const auto& target) {
                    target->setSustainPedal(down);
                });
                break;
            }
            case UiCmd::Type::AuthenticDac:
                authenticDac_ = (cmd.i1 != 0);
                lastApvtsDac_ = authenticDac_;
                std::for_each(engines_.begin(), engines_.end(), [this](const auto& eng) {
                    eng->setAuthenticDacMode(authenticDac_);
                });
                break;
            case UiCmd::Type::NoteOn: {
                const int n7 = cmd.i1 & 127;
                const int vel = std::clamp(cmd.i2, 1, 127);
                const size_t nIdx = static_cast<size_t>(n7);
                int targetBoard = uiKeyBoard_[nIdx];
                if (targetBoard < 0 && uiSustainedBoard_[nIdx] >= 0) {
                    targetBoard = uiSustainedBoard_[nIdx];
                    uiSustainedBoard_[nIdx] = -1;
                }
                if (targetBoard < 0)
                    targetBoard = pickBoardForNoteLocked(0, n7);
                uiKeyBoard_[nIdx] = static_cast<int8_t>(targetBoard);
                heldNotes_[nIdx] = true;
                wakeAuxBoardForNoteLocked(targetBoard, 0);
                boards_[static_cast<size_t>(targetBoard)]->keyboardNoteOn(n7, vel);
                break;
            }
            case UiCmd::Type::NoteOff: {
                const int n7 = cmd.i1 & 127;
                const size_t nIdx = static_cast<size_t>(n7);
                const int owner = uiKeyBoard_[nIdx];
                uiKeyBoard_[nIdx] = -1;
                if (owner >= 0 && owner < kBoardCount) {
                    if (uiSustainDown_)
                        uiSustainedBoard_[nIdx] = static_cast<int8_t>(owner);
                    boards_[static_cast<size_t>(owner)]->keyboardNoteOff(n7);
                }
                if (owner < 0)
                    board_.keyboardNoteOff(n7);
                recomputeHeldNoteLocked(n7);
                break;
            }
            case UiCmd::Type::SelectProgram: {
                const auto locked = captureLockedSynthParamsLocked();
                const int p = std::clamp(cmd.i1, 0, 99);
                std::for_each(boards_.begin(), boards_.end(), [p](const auto& target) {
                    target->selectProgram(p);
                    if (target->romLoaded())
                        target->stepCycles(400000);
                });
                currentProgramAtomic_.store(board_.currentProgram(), std::memory_order_relaxed);
                restoreLockedSynthParamsLocked(locked);
                syncBoardEditBufferToApvtsLocked();
                patchDirty_.store(false, std::memory_order_relaxed);
                midiCc_.clearPerformance();
                break;
            }
            case UiCmd::Type::SetCartMode: {
                const bool wantCart = (cmd.i1 != 0);
                if (wantCart != board_.ledCart()) {
                    const auto locked = captureLockedSynthParamsLocked();
                    std::for_each(boards_.begin(), boards_.end(), [wantCart](const auto& target) {
                        if (target->ledCart() == wantCart)
                            return;
                        if (target->romLoaded()) {
                            target->tapButton(pvs::ButtonId::CartInt, 35);
                            target->stepCycles(400000);
                            return;
                        }
                        target->setCartModeNoRom(wantCart);
                    });
                    restoreLockedSynthParamsLocked(locked);
                    syncBoardEditBufferToApvtsLocked();
                }
                break;
            }
            case UiCmd::Type::Panic: {
                int note = 0;
                while (note < 128) {
                    const size_t nIdx = static_cast<size_t>(note);
                    const int owner = uiKeyBoard_[nIdx];
                    uiKeyBoard_[nIdx] = -1;
                    uiSustainedBoard_[nIdx] = -1;
                    if (owner >= 0 && owner < kBoardCount)
                        boards_[static_cast<size_t>(owner)]->keyboardNoteOff(note);
                    ++note;
                }
                uiSustainDown_ = false;
                releaseTrackedMidiNotesLocked(-1);
                pitchWheel_ = 0.0f;
                std::for_each(boards_.begin(), boards_.end(), [](const auto& target) {
                    target->setPitchWheel(0.0f);
                    target->setSustainPedal(false);
                });
                const uint8_t cc120[3] = { 0xB0u, 120u, 0u };
                const uint8_t cc123[3] = { 0xB0u, 123u, 0u };
                size_t bIdx = 0;
                while (bIdx < boards_.size()) {
                    if (bIdx == 0 || auxAudioActive_[bIdx]) {
                        boards_[bIdx]->sendMidiIn(cc120, 3);
                        boards_[bIdx]->sendMidiIn(cc123, 3);
                    }
                    ++bIdx;
                }
                analogUnison_.reset();
                midiCc_.clearPerformance();
                break;
            }
            case UiCmd::Type::SetMixEnvPoint: {
                const int pt = std::clamp(cmd.i1, 0, 4);
                const int mx = std::clamp(static_cast<int>(std::lround(cmd.f1 * 63.0f)), -64, 63);
                const int my = std::clamp(static_cast<int>(std::lround(cmd.f2 * 63.0f)), -64, 63);
                applySynthParamLocked(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + pt), mx);
                applySynthParamLocked(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixY0) + pt), my);
                break;
            }
            case UiCmd::Type::SetOscWave: {
                const int o = std::clamp(cmd.i1, 0, 3);
                const int w = std::clamp(cmd.i2, 0, 127);
                applySynthParamLocked(static_cast<pvsparams::ParamId>(o), w);
                break;
            }
            case UiCmd::Type::SetSynthParam: {
                // syncApvtsToBoardLocked sends an APVTS-held value when MIDI In is idle.
                const bool anyMidiBusy = std::any_of(boards_.begin(), boards_.end(), [](const auto& target) {
                    return !target->midiInIdle();
                });
                const bool waitForSync = cmd.f1 != 0.0f && board_.romLoaded() && anyMidiBusy;
                if (cmd.i1 >= 0 && static_cast<size_t>(cmd.i1) < pvsparams::kParamCount && !waitForSync)
                    applySynthParamLocked(static_cast<pvsparams::ParamId>(cmd.i1), cmd.i2);
                break;
            }
            case UiCmd::Type::SetProgramNameChar: {
                const int charIdx = std::clamp(cmd.i1, 0, 7);
                const uint8_t enc = static_cast<uint8_t>(std::clamp(cmd.i2, 0, 31));
                std::for_each(boards_.begin(), boards_.end(), [charIdx, enc](const auto& target) {
                    auto buf = target->captureEditBuffer();
                    buf[static_cast<size_t>(0x4E + charIdx)] = enc;
                    target->restoreEditBuffer(buf);
                });
                patchDirty_.store(true, std::memory_order_relaxed);
                break;
            }
        }
    }
}

void OpenAmProphetVsProcessor::syncApvtsToBoardLocked() {
    const float jx = MidiCcMapping::valueForEntry(ccJoyX_);
    const float jy = MidiCcMapping::valueForEntry(ccJoyY_);
    const float mw = MidiCcMapping::valueForEntry(ccModWheel_);
    const float ds = MidiCcMapping::valueForEntry(ccDataSlider_);
    const float mv = MidiCcMapping::valueForEntry(ccMasterVol_);
    const float sb = MidiCcMapping::valueForEntry(ccStereoBal_);
    const bool auth = MidiCcMapping::valueForEntry(ccAuthenticDac_) >= 0.5f;

    if (std::abs(jx - lastApvtsJoyX_) > 1e-4f || std::abs(jy - lastApvtsJoyY_) > 1e-4f) {
        joyX_ = jx;
        joyY_ = jy;
        lastApvtsJoyX_ = jx;
        lastApvtsJoyY_ = jy;
        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setJoystick(joyX_, joyY_);
        });
        markAuxSyncLocked(kAuxAdcSyncCycles);
    }
    if (std::abs(mw - lastApvtsMod_) > 1e-4f) {
        modWheel_ = mw;
        lastApvtsMod_ = mw;
        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setModWheel(modWheel_);
        });
        markAuxSyncLocked(kAuxAdcSyncCycles);
        adcModWriteCount_.fetch_add(1, std::memory_order_relaxed);
    }
    if (std::abs(ds - lastApvtsData_) > 1e-4f) {
        dataSlider_ = ds;
        lastApvtsData_ = ds;
        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setDataSlider(dataSlider_);
        });
        markAuxSyncLocked(kAuxNrpnSyncCycles);
    }
    if (std::abs(mv - lastApvtsVol_) > 1e-4f) {
        masterVol_ = mv;
        lastApvtsVol_ = mv;
        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setMasterVolume(masterVol_);
        });
        markAuxSyncLocked(kAuxAdcSyncCycles);
    }
    if (std::abs(sb - lastApvtsBal_) > 1e-4f) {
        stereoBal_ = sb;
        lastApvtsBal_ = sb;
        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setStereoBalance(stereoBal_);
        });
        markAuxSyncLocked(kAuxAdcSyncCycles);
    }
    if (auth != lastApvtsDac_) {
        authenticDac_ = auth;
        lastApvtsDac_ = auth;
        std::for_each(engines_.begin(), engines_.end(), [this](const auto& eng) {
            eng->setAuthenticDacMode(authenticDac_);
        });
    }

    // Bridge all 143 synthesis & routing APVTS parameters via OS r1.2 scaled NRPN (or workRam).
    // Notes wait behind NRPNs that OS r1.2 has not read.
    const bool anyMidiBusy = std::any_of(boards_.begin(), boards_.end(), [](const auto& target) {
        return !target->midiInIdle();
    });
    if (board_.romLoaded() && anyMidiBusy)
        return;
    const auto& specs = pvsparams::allParams();
    for (size_t i = 0; i < specs.size(); ++i) {
        const int v = apvtsSynthValue(i);
        if (v != lastApvtsSynthVal_[i])
            applySynthParamLocked(specs[i].id, v);
    }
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

    const auto buf = board_.captureEditBuffer();
    const auto& specs = pvsparams::allParams();
    for (size_t i = 0; i < specs.size(); ++i) {
        const auto& s = specs[i];
        const int v = pvsparams::readParamFromWorkRam(s, buf.data());
        lastApvtsSynthVal_[i] = v;
        setParamSilently(apvts_, s.apvtsId, static_cast<float>(v));
    }
}

void OpenAmProphetVsProcessor::emitMidiClockIfNeededLocked(int numSamples, double bpm, bool playing) {
    if (playing && !hostWasPlaying_) {
        const uint8_t startByte = 0xFAu;
        board_.sendMidiIn(&startByte, 1);
        midiClockPhase_ = 0.0;
    }
    if (!playing && hostWasPlaying_) {
        const uint8_t stopByte = 0xFCu;
        board_.sendMidiIn(&stopByte, 1);
    }
    hostWasPlaying_ = playing;
    if (!playing)
        return;

    const double safeBpm = std::clamp(std::isfinite(bpm) ? bpm : 120.0, 20.0, 300.0);
    const double clocksPerSample = (safeBpm * 24.0) / (60.0 * sampleRate_);
    midiClockPhase_ += clocksPerSample * static_cast<double>(numSamples);
    while (midiClockPhase_ >= 1.0) {
        const uint8_t clk = 0xF8u;
        board_.sendMidiIn(&clk, 1);
        midiClockPhase_ -= 1.0;
    }
}

void OpenAmProphetVsProcessor::processBlock(juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midiMessages) {
    bypassReleased_ = false;
    juce::ScopedNoDenormals noDenormals;
    const auto t0 = std::chrono::steady_clock::now();
    const int numSamples = buffer.getNumSamples();
    if (buffer.getNumChannels() < 2 || numSamples <= 0) {
        // A VST3 host can send MIDI in a zero-sample call. Keep it for the next block.
        for (const auto metadata : midiMessages)
            lockMissedMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        buffer.clear();
        return;
    }

    std::unique_lock<std::mutex> lock(hwMutex_, std::try_to_lock);
    int spinTry = 0;
    while (!lock.owns_lock() && spinTry < 8) {
        int pauseStep = 0;
        while (pauseStep < 64) {
            OPENAM_CPU_PAUSE();
            ++pauseStep;
        }
        (void)lock.try_lock();
        ++spinTry;
    }
    if (!lock.owns_lock()) {
        // Keep this block's MIDI for the next block. A lost note-off leaves the note on.
        for (const auto metadata : midiMessages)
            lockMissedMidi_.addEvent(metadata.data, metadata.numBytes, 0);
        buffer.clear();
        return;
    }
    if (!lockMissedMidi_.isEmpty()) {
        lockMissedMidi_.addEvents(midiMessages, 0, -1, 0);
        midiMessages.swapWith(lockMissedMidi_);
        lockMissedMidi_.clear();
    }

    const auto rt = rtSettings_.read();
    std::for_each(boards_.begin(), boards_.end(), [&rt](const auto& target) {
        target->setTurboMidi(rt.turboMidi);
    });
    drainUiCommandsLocked();
    syncApvtsToBoardLocked();

    if (auto* ph = getPlayHead()) {
        if (auto pos = ph->getPosition()) {
            const double bpm = pos->getBpm().hasValue() ? *pos->getBpm() : 120.0;
            emitMidiClockIfNeededLocked(numSamples, bpm, pos->getIsPlaying());
        }
    }

    float* outL = buffer.getWritePointer(0);
    float* outR = buffer.getWritePointer(1);
    const double cyclesPerSample = pvs::ProphetVsBoard::kCpuClockHz / sampleRate_;
    const int silenceHoldSamples = std::max(1, static_cast<int>(sampleRate_ * 0.10));

    const int scratchCap = std::max(kAuxScratchSamples, static_cast<int>(auxBufL_[1].size()));

    auto renderSlice = [&](int start, int count) {
        int slicePos = 0;
        while (slicePos < count) {
            const int chunk = std::min(scratchCap, count - slicePos);
            const int dstOff = start + slicePos;
            std::array<bool, kBoardCount> needsAudio{};
            std::array<bool, kBoardCount> needsSync{};
            int auxJobCount = 0;
            size_t checkIdx = 1;
            while (checkIdx < boards_.size()) {
                const int bInt = static_cast<int>(checkIdx);
                needsAudio[checkIdx] = auxAudioActive_[checkIdx]
                                    || countBoardTrackedNotesLocked(bInt, false, false, 0) > 0
                                    || countBoardActiveVcaLocked(bInt, 0, 8) > 0;
                if (needsAudio[checkIdx])
                    auxAudioActive_[checkIdx] = true;
                if (!needsAudio[checkIdx]) {
                    needsSync[checkIdx] = boards_[checkIdx]->romLoaded()
                                       && (!boards_[checkIdx]->midiInIdle()
                                           || boards_[checkIdx]->hasPendingButton()
                                           || auxSyncCycles_[checkIdx] > 0);
                }
                if (needsAudio[checkIdx] || needsSync[checkIdx])
                    ++auxJobCount;
                ++checkIdx;
            }

            if (auxJobCount > 0 && gMultiBoardPool != nullptr) {
                MultiBoardPool& pool = *gMultiBoardPool;
                std::atomic<int> pendingJobs{ auxJobCount };
                std::array<AuxBoardJobCtx, kBoardCount> jobCtxs{};
                std::array<BoardRenderJob, kBoardCount> jobs{};
                int pushed = 0;
                while (pool.queueLock.exchange(1u, std::memory_order_acquire) != 0u)
                    OPENAM_CPU_PAUSE();
                size_t qIdx = 1;
                while (qIdx < boards_.size()) {
                    if (needsAudio[qIdx] || needsSync[qIdx]) {
                        jobCtxs[qIdx] = {
                            boards_[qIdx].get(),
                            engines_[qIdx].get(),
                            auxBufL_[qIdx].data(),
                            auxBufR_[qIdx].data(),
                            chunk,
                            needsAudio[qIdx],
                            cyclesPerSample * static_cast<double>(chunk),
                            &auxCpuCycleAccum_[qIdx],
                            &auxSyncCycles_[qIdx]
                        };
                        jobs[qIdx] = { &runAuxBoardJob, &jobCtxs[qIdx], &pendingJobs };
                        if (static_cast<size_t>(pool.queuedCount.load(std::memory_order_relaxed)) < MultiBoardPool::kQueueCap) {
                            pool.queue[pool.tail] = &jobs[qIdx];
                            pool.tail = (pool.tail + 1u) % MultiBoardPool::kQueueCap;
                            ++pushed;
                        }
                    }
                    ++qIdx;
                }
                if (pushed > 0)
                    pool.queuedCount.fetch_add(pushed, std::memory_order_seq_cst);
                pool.queueLock.store(0u, std::memory_order_release);
                if (pushed < auxJobCount)
                    pendingJobs.fetch_sub(auxJobCount - pushed, std::memory_order_acq_rel);
                if (pushed > 0 && pool.sleepingWorkers.load(std::memory_order_seq_cst) > 0) {
                    {
                        std::lock_guard<std::mutex> lk(pool.wakeMutex);
                    }
                    pool.wakeCv.notify_all();
                }

                engines_[0]->renderBlock(*boards_[0], outL + dstOff, outR + dstOff, chunk);

                while (pendingJobs.load(std::memory_order_acquire) > 0) {
                    if (!popAndRunBoardJob(pool))
                        OPENAM_CPU_PAUSE();
                }
                if (pushed < auxJobCount) {
                    size_t fbIdx = 1;
                    int skipped = 0;
                    while (fbIdx < boards_.size()) {
                        if (needsAudio[fbIdx] || needsSync[fbIdx]) {
                            ++skipped;
                            if (skipped > pushed)
                                runAuxBoardJob(&jobCtxs[fbIdx]);
                        }
                        ++fbIdx;
                    }
                }
            }

            if (auxJobCount == 0 || gMultiBoardPool == nullptr) {
                engines_[0]->renderBlock(*boards_[0], outL + dstOff, outR + dstOff, chunk);
                size_t serIdx = 1;
                while (auxJobCount > 0 && serIdx < boards_.size()) {
                    if (needsAudio[serIdx] || needsSync[serIdx]) {
                        AuxBoardJobCtx serCtx{
                            boards_[serIdx].get(),
                            engines_[serIdx].get(),
                            auxBufL_[serIdx].data(),
                            auxBufR_[serIdx].data(),
                            chunk,
                            needsAudio[serIdx],
                            cyclesPerSample * static_cast<double>(chunk),
                            &auxCpuCycleAccum_[serIdx],
                            &auxSyncCycles_[serIdx]
                        };
                        runAuxBoardJob(&serCtx);
                    }
                    ++serIdx;
                }
            }

            size_t bIdx = 1;
            while (bIdx < boards_.size()) {
                if (!needsAudio[bIdx]) {
                    ++bIdx;
                    continue;
                }
                const int bInt = static_cast<int>(bIdx);
                float slicePeak = 0.0f;
                const float* srcL = auxBufL_[bIdx].data();
                const float* srcR = auxBufR_[bIdx].data();
                int k = 0;
                while (k < chunk) {
                    const float sL = srcL[k];
                    const float sR = srcR[k];
                    outL[dstOff + k] += sL;
                    outR[dstOff + k] += sR;
                    slicePeak = std::max(slicePeak, std::max(std::abs(sL), std::abs(sR)));
                    ++k;
                }
                auxMinActiveSamples_[bIdx] = std::max(0, auxMinActiveSamples_[bIdx] - chunk);
                if (boards_[bIdx]->midiInIdle() && !boards_[bIdx]->hasPendingButton()) {
                    const int sliceCycles = static_cast<int>(cyclesPerSample * static_cast<double>(chunk));
                    auxSyncCycles_[bIdx] = std::max(0, auxSyncCycles_[bIdx] - sliceCycles);
                }
                const bool stillBusy = countBoardTrackedNotesLocked(bInt, false, false, 0) > 0
                                    || auxMinActiveSamples_[bIdx] > 0
                                    || countBoardActiveVcaLocked(bInt, 0, 8) > 0
                                    || slicePeak > 1e-6f;
                if (stillBusy) {
                    auxSilentSamples_[bIdx] = 0;
                    ++bIdx;
                    continue;
                }
                auxSilentSamples_[bIdx] += chunk;
                if (auxSilentSamples_[bIdx] >= silenceHoldSamples) {
                    auxAudioActive_[bIdx] = false;
                    auxSilentSamples_[bIdx] = 0;
                }
                ++bIdx;
            }
            slicePos += chunk;
        }
    };

    int rendered = 0;
    for (const auto metadata : midiMessages) {
        const int eventPos = std::clamp(metadata.samplePosition, rendered, numSamples);
        if (eventPos > rendered) {
            renderSlice(rendered, eventPos - rendered);
            rendered = eventPos;
        }
        if (rt.elBacklightKeepAwake)
            board_.keepLcdBacklightAwake();

        const auto msg = metadata.getMessage();
        const int ch = msg.getChannel();
        const uint8_t chNib = static_cast<uint8_t>((ch - 1) & 0x0F);
        const bool chMatches = (rt.midiChannelFilter == 0) || (ch == rt.midiChannelFilter);

        if (msg.isController()) {
            const int cc = msg.getControllerNumber();
            const int val = msg.getControllerValue();
            if (cc == 120 || cc == 123) {
                releaseTrackedMidiNotesLocked(static_cast<int>(chNib));
                if (cc == 120) {
                    std::for_each(boards_.begin(), boards_.end(), [](const auto& target) {
                        target->setSustainPedal(false);
                    });
                    analogUnison_.reset();
                    safetyLimiter_.reset();
                }
                const uint8_t rawCc[3] = { static_cast<uint8_t>(0xB0u | chNib), static_cast<uint8_t>(cc), 0u };
                size_t bIdx = 0;
                while (bIdx < boards_.size()) {
                    if (bIdx == 0 || auxAudioActive_[bIdx] || auxSyncCycles_[bIdx] > 0)
                        boards_[bIdx]->sendMidiIn(rawCc, 3);
                    ++bIdx;
                }
                continue;
            }
            if (!chMatches)
                continue;
            if (cc == 121) {
                // Reset All Controllers: zero UI mirrors & forward cleanly via MIDI In (zero ADC clobber).
                midiCc_.clearPerformance();
                pitchWheel_ = 0.0f;
                modWheel_ = 0.0f;
                pressure_ = 0.0f;
                lastMidiPitch_[chNib] = 8192;
                lastMidiMod_[chNib] = 0;
                lastMidiSustain_[chNib] = 0;
                lastMidiPressure_[chNib] = 0;
                midiSustainDown_[chNib] = false;
                midiSustainedBoard_[chNib].fill(-1);
                const uint8_t resetSeq[12] = {
                    static_cast<uint8_t>(0xB0u | chNib), 121u, 0u,
                    static_cast<uint8_t>(0xB0u | chNib),   1u, 0u,
                    static_cast<uint8_t>(0xB0u | chNib),  64u, 0u,
                    static_cast<uint8_t>(0xE0u | chNib),   0u, 64u
                };
                size_t bIdx = 0;
                while (bIdx < boards_.size()) {
                    if (bIdx == 0 || auxAudioActive_[bIdx]) {
                        boards_[bIdx]->sendMidiIn(resetSeq, sizeof(resetSeq));
                        auxSentPitch_[bIdx][chNib] = 8192;
                        auxSentMod_[bIdx][chNib] = 0;
                        auxSentSustain_[bIdx][chNib] = 0;
                        auxSentPressure_[bIdx][chNib] = 0;
                    }
                    ++bIdx;
                }
                continue;
            }
            if (midiCc_.applyCc(cc, val)) {
                syncApvtsToBoardLocked();
                continue;
            }
            if (cc == 1) {
                // Mirror CC 1 to UI display only; never double-drive ADC alongside sendMidiIn().
                modWheel_ = static_cast<float>(val) / 127.0f;
                const uint8_t val7 = static_cast<uint8_t>(val & 0x7F);
                lastMidiMod_[chNib] = val7;
                const uint8_t rawMod[3] = { static_cast<uint8_t>(0xB0u | chNib), 1u, val7 };
                board_.sendMidiIn(rawMod, 3);
                size_t bIdx = 1;
                while (bIdx < boards_.size()) {
                    if (auxAudioActive_[bIdx]) {
                        boards_[bIdx]->sendMidiIn(rawMod, 3);
                        auxSentMod_[bIdx][chNib] = val7;
                    }
                    ++bIdx;
                }
                continue;
            }
            if (cc == 64) {
                // OS r1.2 $503E treats any CC 64 in 1..127 as sustain ON; send 0 for 0..63 (MIDI up). Never double-drive pedal bit.
                const bool down = (val >= 64) != rt.sustainInverted;
                const uint8_t val7 = static_cast<uint8_t>(down ? 127u : 0u);
                if (!down && midiSustainDown_[chNib])
                    midiSustainedBoard_[chNib].fill(-1);
                midiSustainDown_[chNib] = down;
                lastMidiSustain_[chNib] = val7;
                const uint8_t rawSus[3] = { static_cast<uint8_t>(0xB0u | chNib), 64u, val7 };
                board_.sendMidiIn(rawSus, 3);
                size_t bIdx = 1;
                while (bIdx < boards_.size()) {
                    if (auxAudioActive_[bIdx] || (!down && auxSentSustain_[bIdx][chNib] != 0)) {
                        boards_[bIdx]->sendMidiIn(rawSus, 3);
                        auxSentSustain_[bIdx][chNib] = val7;
                    }
                    ++bIdx;
                }
                continue;
            }
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0) {
                const size_t rawLen = static_cast<size_t>(msg.getRawDataSize());
                std::for_each(boards_.begin(), boards_.end(), [raw, rawLen](const auto& target) {
                    target->sendMidiIn(raw, rawLen);
                });
                markAuxSyncLocked(kAuxNrpnSyncCycles);
            }
            continue;
        }

        if (msg.isSysEx()) {
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0) {
                const size_t rawLen = static_cast<size_t>(msg.getRawDataSize());
                std::for_each(boards_.begin(), boards_.end(), [raw, rawLen](const auto& target) {
                    target->sendMidiIn(raw, rawLen);
                });
                markAuxSyncLocked(kAuxProgramSyncCycles);
            }
            continue;
        }

        const bool heldNoteOff = msg.isNoteOff() && sentNotePlus1_[chNib][static_cast<size_t>(msg.getNoteNumber())] != 0;
        if (!chMatches && !heldNoteOff)
            continue;

        if (msg.isNoteOn()) {
            const size_t inKey = static_cast<size_t>(msg.getNoteNumber() & 0x7F);
            const int note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                                   static_cast<suite::ScaleLockType>(rt.scaleLockType));
            const int vel = suite::shapeVelocity127(msg.getVelocity(), rt.velocityCurve);
            const int n7 = note & 0x7F;
            const size_t nIdx = static_cast<size_t>(n7);

            // If scale lock remapped a still-held key to a different note, release the old note cleanly.
            const uint8_t prevSent = sentNotePlus1_[chNib][inKey];
            if (prevSent != 0 && static_cast<int>(prevSent - 1) != n7) {
                const int oldNote = static_cast<int>(prevSent - 1);
                const size_t oldIdx = static_cast<size_t>(oldNote);
                const int8_t oldOwner = midiNoteBoard_[chNib][oldIdx];
                midiNoteBoard_[chNib][oldIdx] = -1;
                if (oldNote < 64) activeMidiChLo_[chNib] &= ~(1ULL << oldNote);
                if (oldNote >= 64) activeMidiChHi_[chNib] &= ~(1ULL << (oldNote - 64));
                const size_t oldB = (oldOwner >= 0 && oldOwner < kBoardCount) ? static_cast<size_t>(oldOwner) : size_t(0);
                const uint8_t oldOff[3] = { static_cast<uint8_t>(0x80u | chNib), static_cast<uint8_t>(oldNote), 0u };
                boards_[oldB]->sendMidiIn(oldOff, 3);
                recomputeHeldNoteLocked(oldNote);
            }

            if (vel == 0) {
                if (n7 < 64) activeMidiChLo_[chNib] &= ~(1ULL << n7);
                if (n7 >= 64) activeMidiChHi_[chNib] &= ~(1ULL << (n7 - 64));
                sentNotePlus1_[chNib][inKey] = 0;
                const int8_t owner = midiNoteBoard_[chNib][nIdx];
                midiNoteBoard_[chNib][nIdx] = -1;
                const size_t bIdx = (owner >= 0 && owner < kBoardCount) ? static_cast<size_t>(owner) : size_t(0);
                if (owner >= 0 && midiSustainDown_[chNib])
                    midiSustainedBoard_[chNib][nIdx] = owner;
                const uint8_t rawOff[3] = { static_cast<uint8_t>(0x80u | chNib), static_cast<uint8_t>(n7), 0u };
                boards_[bIdx]->sendMidiIn(rawOff, 3);
                recomputeHeldNoteLocked(n7);
                continue;
            }

            int targetBoard = midiNoteBoard_[chNib][nIdx];
            if (targetBoard < 0 && midiSustainedBoard_[chNib][nIdx] >= 0) {
                targetBoard = midiSustainedBoard_[chNib][nIdx];
                midiSustainedBoard_[chNib][nIdx] = -1;
            }
            if (targetBoard < 0)
                targetBoard = pickBoardForNoteLocked(static_cast<int>(chNib), n7);
            midiNoteBoard_[chNib][nIdx] = static_cast<int8_t>(targetBoard);
            heldNotes_[nIdx] = true;
            if (n7 < 64) activeMidiChLo_[chNib] |= (1ULL << n7);
            if (n7 >= 64) activeMidiChHi_[chNib] |= (1ULL << (n7 - 64));
            sentNotePlus1_[chNib][inKey] = static_cast<uint8_t>(n7 + 1);
            wakeAuxBoardForNoteLocked(targetBoard, static_cast<int>(chNib));
            const uint8_t raw[3] = { static_cast<uint8_t>(0x90u | chNib),
                                     static_cast<uint8_t>(n7),
                                     static_cast<uint8_t>(vel & 0x7F) };
            boards_[static_cast<size_t>(targetBoard)]->sendMidiIn(raw, 3);
            continue;
        }
        if (msg.isNoteOff()) {
            auto& sent = sentNotePlus1_[chNib][static_cast<size_t>(msg.getNoteNumber() & 0x7F)];
            int note = static_cast<int>(sent) - 1;
            if (sent == 0)
                note = suite::applyScaleLock(msg.getNoteNumber(), rt.scaleLockRoot,
                                             static_cast<suite::ScaleLockType>(rt.scaleLockType));
            sent = 0;
            const int n7 = note & 0x7F;
            const size_t nIdx = static_cast<size_t>(n7);
            if (n7 < 64) activeMidiChLo_[chNib] &= ~(1ULL << n7);
            if (n7 >= 64) activeMidiChHi_[chNib] &= ~(1ULL << (n7 - 64));
            const int8_t owner = midiNoteBoard_[chNib][nIdx];
            midiNoteBoard_[chNib][nIdx] = -1;
            const size_t bIdx = (owner >= 0 && owner < kBoardCount) ? static_cast<size_t>(owner) : size_t(0);
            if (owner >= 0 && midiSustainDown_[chNib])
                midiSustainedBoard_[chNib][nIdx] = owner;
            recomputeHeldNoteLocked(n7);
            const uint8_t raw[3] = { static_cast<uint8_t>(0x80u | chNib),
                                     static_cast<uint8_t>(n7), 0u };
            boards_[bIdx]->sendMidiIn(raw, 3);
            continue;
        }
        if (msg.isPitchWheel()) {
            // Forward 14-bit Pitch Bend solely through MIDI In + UI mirror (no 8-bit ADC clobber).
            const int pw14 = std::clamp(msg.getPitchWheelValue(), 0, 16383);
            pitchWheel_ = (static_cast<float>(pw14) - 8192.0f) / 8192.0f;
            lastMidiPitch_[chNib] = pw14;
            const uint8_t* raw = msg.getRawData();
            if (msg.getRawDataSize() > 0) {
                const size_t rawLen = static_cast<size_t>(msg.getRawDataSize());
                board_.sendMidiIn(raw, rawLen);
                size_t bIdx = 1;
                while (bIdx < boards_.size()) {
                    if (auxAudioActive_[bIdx]) {
                        boards_[bIdx]->sendMidiIn(raw, rawLen);
                        auxSentPitch_[bIdx][chNib] = pw14;
                    }
                    ++bIdx;
                }
            }
            continue;
        }
        if (msg.isChannelPressure()) {
            pressure_ = suite::shapeCurve01(static_cast<float>(msg.getChannelPressureValue()) / 127.0f,
                                            rt.aftertouchCurve);
            const uint8_t p7 = static_cast<uint8_t>(std::clamp(static_cast<int>(std::lround(pressure_ * 127.0f)), 0, 127));
            lastMidiPressure_[chNib] = p7;
            const uint8_t raw[2] = { static_cast<uint8_t>(0xD0u | chNib), p7 };
            board_.sendMidiIn(raw, 2);
            size_t bIdx = 1;
            while (bIdx < boards_.size()) {
                if (auxAudioActive_[bIdx]) {
                    boards_[bIdx]->sendMidiIn(raw, 2);
                    auxSentPressure_[bIdx][chNib] = p7;
                }
                ++bIdx;
            }
            continue;
        }
        if (msg.isProgramChange()) {
            if (!rt.ignoreProgramChange) {
                const auto locked = captureLockedSynthParamsLocked();
                midiCc_.clearPerformance();
                const int prog = std::clamp(msg.getProgramChangeNumber(), 0, 99);
                if (board_.romLoaded()) {
                    const uint8_t* raw = msg.getRawData();
                    if (msg.getRawDataSize() > 0) {
                        const size_t rawLen = static_cast<size_t>(msg.getRawDataSize());
                        std::for_each(boards_.begin(), boards_.end(), [raw, rawLen](const auto& target) {
                            target->sendMidiIn(raw, rawLen);
                        });
                        markAuxSyncLocked(kAuxProgramSyncCycles);
                    }
                }
                if (!board_.romLoaded()) {
                    const bool curCart = board_.ledCart();
                    std::for_each(boards_.begin(), boards_.end(), [prog, curCart](const auto& target) {
                        target->selectProgramNoRom(prog, curCart);
                    });
                }
                currentProgramAtomic_.store(board_.romLoaded() ? prog : board_.currentProgram(), std::memory_order_relaxed);
                restoreLockedSynthParamsLocked(locked);
                patchDirty_.store(false, std::memory_order_relaxed);
                pendingMidiPcApvtsSync_.store(true, std::memory_order_release);
            }
            continue;
        }
        const uint8_t* raw = msg.getRawData();
        if (msg.getRawDataSize() > 0) {
            const size_t rawLen = static_cast<size_t>(msg.getRawDataSize());
            size_t bIdx = 0;
            while (bIdx < boards_.size()) {
                if (bIdx == 0 || auxAudioActive_[bIdx])
                    boards_[bIdx]->sendMidiIn(raw, rawLen);
                ++bIdx;
            }
        }
    }

    if (rendered < numSamples)
        renderSlice(rendered, numSamples - rendered);

    float blkPeakL = 0.0f;
    float blkPeakR = 0.0f;
    int sIdx = 0;
    while (sIdx < numSamples) {
        const float sampleL = outL[sIdx];
        const float sampleR = outR[sIdx];
        blkPeakL = std::max(blkPeakL, std::abs(sampleL));
        blkPeakR = std::max(blkPeakR, std::abs(sampleR));
        if ((sIdx & 1) == 0) {
            combinedScope_[static_cast<size_t>(combinedScopePos_)] = 0.5f * (sampleL + sampleR);
            combinedScopePos_ = (combinedScopePos_ + 1) & 255;
        }
        ++sIdx;
    }
    combinedPeakL_ = std::max(blkPeakL, combinedPeakL_ * 0.88f);
    combinedPeakR_ = std::max(blkPeakR, combinedPeakR_ * 0.88f);

    suite::AnalogUnisonEnsemble::Params uniP = unisonRefs_.read();
    if (ccUniOn_ != nullptr) uniP.enabled = MidiCcMapping::valueForEntry(ccUniOn_) >= 0.5f;
    if (ccUniModel_ != nullptr) uniP.model = std::clamp(static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccUniModel_))), 0, 2);
    if (ccUniVoices_ != nullptr) uniP.voices = std::clamp(static_cast<int>(std::lround(MidiCcMapping::valueForEntry(ccUniVoices_))), 2, 12);
    if (ccUniDetune_ != nullptr) uniP.detuneCents = std::clamp(MidiCcMapping::valueForEntry(ccUniDetune_), 0.0f, 50.0f);
    if (ccUniSpread_ != nullptr) uniP.spread = std::clamp(MidiCcMapping::valueForEntry(ccUniSpread_) * 0.01f, 0.0f, 1.0f);
    if (ccUniBody_ != nullptr) uniP.body = std::clamp(MidiCcMapping::valueForEntry(ccUniBody_) * 0.01f, 0.0f, 1.0f);
    if (ccUniVintage_ != nullptr) uniP.vintage = std::clamp(MidiCcMapping::valueForEntry(ccUniVintage_) * 0.01f, 0.0f, 1.0f);
    analogUnison_.process(outL, outR, numSamples, uniP);

    safetyLimiter_.setMasterVolumeDb(rt.masterVolumeDb);
    safetyLimiter_.setMode(effectiveLimiterMode(rt));
    safetyLimiter_.setCeilingDb(rt.limiterCeilingDb);
    safetyLimiter_.process(outL, outR, numSamples);

    midiMessages.clear();
    uint8_t txByte = 0;
    while (board_.popMidiOutByte(txByte))
        midiOutFramer_.pushByteToMidiBuffer(txByte, 0, midiMessages);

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

void OpenAmProphetVsProcessor::processBlockBypassed(juce::AudioBuffer<float>& buffer, juce::MidiBuffer&) {
    buffer.clear();
    if (bypassReleased_)
        return;
    std::unique_lock<std::mutex> lock(hwMutex_, std::try_to_lock);
    if (!lock.owns_lock())
        return;
    // Hosts drop MIDI while bypassed, so a note-off sent then is lost.
    lockMissedMidi_.clear();
    releaseTrackedMidiNotesLocked(-1);
    bypassReleased_ = true;
}

void OpenAmProphetVsProcessor::updateSnapshotLocked() {
    UiSnapshot s;
    s.romLoaded = board_.romLoaded();
    copyStr(s.romStatus, romStatus_);
    s.audioUnmuted = board_.audioUnmuted();
    s.currentProgram = board_.currentProgram();
    const std::string progName = board_.getCurrentProgramName();
    copyStr(s.programName, progName);
    s.segLeft = board_.sevenSegLeftDigit();
    s.segRight = board_.sevenSegRightDigit();
    s.activeBankIdx = activeBankIdx_;
    s.activeCartBankIdx = activeCartBankIdx_;

    if (board_.romLoaded()) {
        board_.lcd().getRawLines(s.lcdLine0, s.lcdLine1);
        s.lcdCgram = board_.lcd().cgram();
        copyStr(s.lcdAscii0, board_.lcd().getLineAscii(0));
        copyStr(s.lcdAscii1, board_.lcd().getLineAscii(1));
        s.lcdCursorOn = board_.lcd().cursorOn();
        s.lcdCursorRow = board_.lcd().cursorRow();
        s.lcdCursorCol = board_.lcd().cursorCol();
    }
    if (!board_.romLoaded()) {
        char l0[32]{};
        char l1[32]{};
        std::snprintf(l0, sizeof(l0), "%s%02d  %-8.8s", board_.ledCart() ? "C" : " ", s.currentProgram, progName.c_str());
        std::snprintf(l1, sizeof(l1), "CUT %02d  RES %02d  ",
                      static_cast<int>(board_.workRamByte(0xC00C)),
                      static_cast<int>(board_.workRamByte(0xC00D)));
        copyAsciiToLcd(s.lcdLine0, l0);
        copyAsciiToLcd(s.lcdLine1, l1);
        copyStr(s.lcdAscii0, l0);
        copyStr(s.lcdAscii1, l1);
    }
    s.lcdBacklightOn = board_.lcdBacklightOn();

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

    s.joyX = joyX_;
    s.joyY = joyY_;
    s.pitchWheel = pitchWheel_;
    s.modWheel = modWheel_;
    s.dataSlider = dataSlider_;
    s.masterVol = masterVol_;
    s.stereoBal = stereoBal_;
    s.pressure = pressure_;
    s.authenticDac = authenticDac_;

    s.editRam = latestEditBufferLocked();
    const auto& specs = pvsparams::allParams();
    for (size_t i = 0; i < specs.size(); ++i)
        s.paramValues[i] = pvsparams::readParamFromWorkRam(specs[i], s.editRam.data());

    for (int o = 0; o < 4; ++o) {
        s.oscWave[static_cast<size_t>(o)]   = s.paramValues[static_cast<size_t>(o)];
        s.oscCoarse[static_cast<size_t>(o)] = s.paramValues[static_cast<size_t>(4 + o)];
        s.oscFine[static_cast<size_t>(o)]   = s.paramValues[static_cast<size_t>(8 + o)];
        std::array<int16_t, 128> w12{};
        board_.getWaveformSamples(s.oscWave[static_cast<size_t>(o)], w12);
        for (int k = 0; k < 128; ++k)
            s.cornerWaves[static_cast<size_t>(o)][static_cast<size_t>(k)] = static_cast<float>(w12[static_cast<size_t>(k)]) * (1.0f / 2048.0f);
    }
    s.cutoff       = s.getParamValue(pvsparams::ParamId::FilterCutoff);
    s.resonance    = s.getParamValue(pvsparams::ParamId::FilterRes);
    s.filterEnvAmt = s.getParamValue(pvsparams::ParamId::FilterEnvAmt);
    s.lfo1Rate     = s.getParamValue(pvsparams::ParamId::Lfo1Rate);
    s.lfo2Rate     = s.getParamValue(pvsparams::ParamId::Lfo2Rate);
    s.kbMode       = s.getParamValue(pvsparams::ParamId::KbMode);
    s.unisonDetune = s.getParamValue(pvsparams::ParamId::UnisonDetune);
    s.glideAmount  = s.getParamValue(pvsparams::ParamId::Glide);
    s.chorusRate   = s.getParamValue(pvsparams::ParamId::ChorusRate);
    s.chorusDepth  = s.getParamValue(pvsparams::ParamId::ChorusDepth);

    for (int pt = 0; pt < 5; ++pt) {
        const int mx = s.getParamValue(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + pt));
        const int my = s.getParamValue(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixY0) + pt));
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

    size_t auxIdx = 1;
    while (auxIdx < boards_.size()) {
        if (auxAudioActive_[auxIdx]) {
            const auto& auxDac = boards_[auxIdx]->dac();
            const auto& auxLevels = engines_[auxIdx]->voiceLevels();
            int v = 0;
            while (v < 8) {
                if (auxDac.vcaCv[static_cast<size_t>(v)] > 512 || auxLevels[static_cast<size_t>(v)] > 0.008f)
                    ++s.activeVoiceCount;
                ++v;
            }
        }
        ++auxIdx;
    }

    s.heldNotes = heldNotes_;
    s.peakL = combinedPeakL_;
    s.peakR = combinedPeakR_;
    s.limiterGrDb = safetyLimiter_.gainReductionDb();
    s.clipped = (s.peakL >= 0.99f || s.peakR >= 0.99f);
    s.cpuLoadPct = lastCpuPct_;
    s.scope = combinedScope_;
    s.scopePos = combinedScopePos_;

    const uint8_t* activeBankBytes = board_.nvram().data();
    if (s.ledCart)
        activeBankBytes = board_.cartRam().data();
    const uint64_t namesHash = suite::fnv1a64(activeBankBytes, 0x2008u) ^ (s.ledCart ? 1ULL : 2ULL);
    if (namesHash != lastProgramNamesHash_) {
        lastProgramNamesHash_ = namesHash;
        ProgramNameCache cache;
        int progIdx = 0;
        while (progIdx < 100) {
            copyStr(cache.names[progIdx], board_.getProgramNameInBank(progIdx, s.ledCart));
            ++progIdx;
        }
        programNamesBuf_.publish(cache);
    }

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
        setParamSilently(apvts_, "joyX", cx);
        setParamSilently(apvts_, "joyY", cy);
    }
    auto snap = snapshotBuf_.read();
    snap.joyX = cx;
    snap.joyY = cy;
    snapshotBuf_.publish(snap);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetPitchWheel(float bipolar) {
    const float v = std::clamp(bipolar, -1.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::PitchWheel, 0, 0, v, 0.0f });
    auto snap = snapshotBuf_.read();
    snap.pitchWheel = v;
    snapshotBuf_.publish(snap);
}

void OpenAmProphetVsProcessor::uiSetModWheel(float unipolar, bool notifyHost) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::ModWheel, 0, 0, v, 0.0f });
    if (notifyHost)
        setParamSilently(apvts_, "modWheel", v);
    auto snap = snapshotBuf_.read();
    snap.modWheel = v;
    snapshotBuf_.publish(snap);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetDataSlider(float unipolar, bool notifyHost) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::DataSlider, 0, 0, v, 0.0f });
    if (notifyHost)
        setParamSilently(apvts_, "dataSlider", v);
    auto snap = snapshotBuf_.read();
    snap.dataSlider = v;
    snapshotBuf_.publish(snap);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetMasterVolume(float unipolar, bool notifyHost) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::MasterVol, 0, 0, v, 0.0f });
    if (notifyHost)
        setParamSilently(apvts_, "masterVol", v);
    auto snap = snapshotBuf_.read();
    snap.masterVol = v;
    snapshotBuf_.publish(snap);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetStereoBalance(float bipolar, bool notifyHost) {
    const float v = std::clamp(bipolar, -1.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::StereoBal, 0, 0, v, 0.0f });
    if (notifyHost)
        setParamSilently(apvts_, "stereoBal", v);
    auto snap = snapshotBuf_.read();
    snap.stereoBal = v;
    snapshotBuf_.publish(snap);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetPressure(float unipolar) {
    const float v = std::clamp(unipolar, 0.0f, 1.0f);
    enqueueCmd({ UiCmd::Type::Pressure, 0, 0, v, 0.0f });
    auto snap = snapshotBuf_.read();
    snap.pressure = v;
    snapshotBuf_.publish(snap);
}

void OpenAmProphetVsProcessor::uiSetSustain(bool down) {
    enqueueCmd({ UiCmd::Type::Sustain, down ? 1 : 0, 0, 0.0f, 0.0f });
}

void OpenAmProphetVsProcessor::uiSetAuthenticDac(bool authentic, bool notifyHost) {
    enqueueCmd({ UiCmd::Type::AuthenticDac, authentic ? 1 : 0, 0, 0.0f, 0.0f });
    if (notifyHost)
        setParamSilently(apvts_, "authenticDac", authentic ? 1.0f : 0.0f);
    auto snap = snapshotBuf_.read();
    snap.authenticDac = authentic;
    snapshotBuf_.publish(snap);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiNoteOn(int midiNote, int velocity) {
    const int n = std::clamp(midiNote, 0, 127);
    const int v = std::clamp(velocity, 1, 127);
    lastUiNoteVel_.store(v, std::memory_order_relaxed);
    enqueueCmd({ UiCmd::Type::NoteOn, n, v, 0.0f, 0.0f });
    auto snap = snapshotBuf_.read();
    snap.heldNotes[static_cast<size_t>(n)] = true;
    snapshotBuf_.publish(snap);
}

void OpenAmProphetVsProcessor::uiNoteOff(int midiNote) {
    const int n = std::clamp(midiNote, 0, 127);
    enqueueCmd({ UiCmd::Type::NoteOff, n, 0, 0.0f, 0.0f });
    auto snap = snapshotBuf_.read();
    snap.heldNotes[static_cast<size_t>(n)] = false;
    snapshotBuf_.publish(snap);
}

void OpenAmProphetVsProcessor::uiSelectProgram(int prog0to99) {
    const int p = std::clamp(prog0to99, 0, 99);
    currentProgramAtomic_.store(p, std::memory_order_relaxed);
    enqueueCmd({ UiCmd::Type::SelectProgram, p, 0, 0.0f, 0.0f });
    patchDirty_.store(false, std::memory_order_relaxed);
    updateHostDisplay(ChangeDetails().withProgramChanged(true));
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetCartridgeActive(bool cart) {
    enqueueCmd({ UiCmd::Type::SetCartMode, cart ? 1 : 0, 0, 0.0f, 0.0f });
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiPanicAllNotesOff() {
    enqueueCmd({ UiCmd::Type::Panic, 0, 0, 0.0f, 0.0f });
    auto snap = snapshotBuf_.read();
    snap.heldNotes.fill(false);
    snap.pitchWheel = 0.0f;
    snapshotBuf_.publish(snap);
}

void OpenAmProphetVsProcessor::uiSetMixEnvPoint(int ptIdx, float nx, float ny) {
    const int pt = std::clamp(ptIdx, 0, 4);
    const float cx = std::clamp(nx, -1.0f, 1.0f);
    const float cy = std::clamp(ny, -1.0f, 1.0f);
    const int mx = std::clamp(static_cast<int>(std::lround(cx * 63.0f)), -64, 63);
    const int my = std::clamp(static_cast<int>(std::lround(cy * 63.0f)), -64, 63);
    uiSetSynthParam(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixX0) + pt), mx, true);
    uiSetSynthParam(static_cast<pvsparams::ParamId>(static_cast<int>(pvsparams::ParamId::MixY0) + pt), my, true);
}

void OpenAmProphetVsProcessor::uiSetOscWave(int oscIdx, int waveNum) {
    const int o = std::clamp(oscIdx, 0, 3);
    uiSetSynthParam(static_cast<pvsparams::ParamId>(o), std::clamp(waveNum, 0, 127), true);
}

void OpenAmProphetVsProcessor::uiSetSynthParam(pvsparams::ParamId id, int rawVal, bool notifyHost) {
    const auto& s = pvsparams::spec(id);
    const int clamped = pvsparams::clampParam(s, rawVal);
    enqueueCmd({ UiCmd::Type::SetSynthParam, static_cast<int>(id), clamped, notifyHost ? 1.0f : 0.0f, 0.0f });
    if (notifyHost)
        setParamSilently(apvts_, s.apvtsId, static_cast<float>(clamped));

    // Mirror immediately into snapshot so timerCallback never snaps back when audio is paused.
    auto snap = snapshotBuf_.read();
    snap.paramValues[static_cast<size_t>(id)] = clamped;
    pvsparams::writeParamToWorkRam(s, snap.editRam.data(), clamped);
    if (static_cast<int>(id) >= 0 && static_cast<int>(id) <= 3) {
        const size_t o = static_cast<size_t>(id);
        snap.oscWave[o] = clamped;
        std::array<int16_t, 128> w12{};
        {
            std::unique_lock<std::mutex> lock(hwMutex_, std::try_to_lock);
            if (lock.owns_lock())
                board_.getWaveformSamples(clamped, w12);
        }
        for (int k = 0; k < 128; ++k)
            snap.cornerWaves[o][static_cast<size_t>(k)] = static_cast<float>(w12[static_cast<size_t>(k)]) * (1.0f / 2048.0f);
    }
    if (id == pvsparams::ParamId::FilterCutoff) snap.cutoff = clamped;
    if (id == pvsparams::ParamId::FilterRes) snap.resonance = clamped;
    if (id == pvsparams::ParamId::FilterEnvAmt) snap.filterEnvAmt = clamped;
    if (id == pvsparams::ParamId::Lfo1Rate) snap.lfo1Rate = clamped;
    if (id == pvsparams::ParamId::Lfo2Rate) snap.lfo2Rate = clamped;
    if (id == pvsparams::ParamId::ChorusRate) snap.chorusRate = clamped;
    if (id == pvsparams::ParamId::ChorusDepth) snap.chorusDepth = clamped;
    if (id == pvsparams::ParamId::Glide) snap.glideAmount = clamped;
    if (id == pvsparams::ParamId::UnisonDetune) snap.unisonDetune = clamped;
    if (id == pvsparams::ParamId::KbMode) snap.kbMode = clamped;
    if (id >= pvsparams::ParamId::MixX0 && id <= pvsparams::ParamId::MixX4)
        snap.mixEnvX[static_cast<size_t>(static_cast<int>(id) - static_cast<int>(pvsparams::ParamId::MixX0))] = std::clamp(float(clamped) / 63.0f, -1.0f, 1.0f);
    if (id >= pvsparams::ParamId::MixY0 && id <= pvsparams::ParamId::MixY4)
        snap.mixEnvY[static_cast<size_t>(static_cast<int>(id) - static_cast<int>(pvsparams::ParamId::MixY0))] = std::clamp(float(clamped) / 63.0f, -1.0f, 1.0f);
    snapshotBuf_.publish(snap);

    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::uiSetProgramNameChar(int charIdx0to7, int alphaIdx0to31) {
    static constexpr const char* kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ12345 ";
    const int cIdx = std::clamp(charIdx0to7, 0, 7);
    const int aIdx = std::clamp(alphaIdx0to31, 0, 31);
    enqueueCmd({ UiCmd::Type::SetProgramNameChar, cIdx, aIdx, 0.0f, 0.0f });
    auto snap = snapshotBuf_.read();
    snap.editRam[static_cast<size_t>(0x4E + cIdx)] = static_cast<uint8_t>(aIdx);
    int k = 0;
    while (k < 8) {
        snap.programName[k] = kAlphabet[snap.editRam[static_cast<size_t>(0x4E + k)] & 31u];
        ++k;
    }
    snap.programName[8] = '\0';
    snapshotBuf_.publish(snap);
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
    const int idx = std::clamp(index, 0, 99);
    const auto cache = programNamesBuf_.read();
    return juce::String::formatted("%02d ", idx) + juce::String(cache.names[idx]);
}

void OpenAmProphetVsProcessor::changeProgramName(int, const juce::String&) {}

void OpenAmProphetVsProcessor::applyExtendedSettings(const suite::ExtendedSettings& next) {
    extSettings_ = next;
    rtSettings_.publish(extSettings_.rt);
    safetyLimiter_.setMode(effectiveLimiterMode(extSettings_.rt));
    setLatencySamples(safetyLimiter_.latencySamples());
    updateHostDisplay(ChangeDetails().withNonParameterStateChanged(true));
    lastSession_.markDirty();
}

juce::ValueTree OpenAmProphetVsProcessor::capturePatchStateTree() {
    std::lock_guard<std::mutex> lock(hwMutex_);
    drainUiCommandsLocked();
    juce::ValueTree root("OpenAMProphetVSPatch");
    root.setProperty("program", board_.currentProgram(), nullptr);
    root.setProperty("inCartridgeMode", board_.ledCart(), nullptr);
    root.setProperty("joyX", joyX_, nullptr);
    root.setProperty("joyY", joyY_, nullptr);
    root.setProperty("modWheel", modWheel_, nullptr);
    root.setProperty("dataSlider", dataSlider_, nullptr);
    root.setProperty("masterVol", masterVol_, nullptr);
    root.setProperty("stereoBal", stereoBal_, nullptr);
    root.setProperty("authenticDac", authenticDac_, nullptr);
    const auto editBuf = latestEditBufferLocked();
    root.setProperty("editBuf", juce::MemoryBlock(editBuf.data(), editBuf.size()), nullptr);
    root.addChild(apvts_.copyState(), -1, nullptr);
    return root;
}

void OpenAmProphetVsProcessor::applyPatchStateTree(const juce::ValueTree& tree) {
    if (!tree.isValid())
        return;
    std::lock_guard<std::mutex> lock(hwMutex_);
    drainUiCommandsLocked();
    const auto locked = captureLockedSynthParamsLocked();
    const bool keepMaster = extSettings_.rt.lockMasterSection || midiCc_.isLocked("masterVol");
    const auto* masterRaw = apvts_.getRawParameterValue("masterVol");
    const float prevMasterVol = masterRaw != nullptr ? masterRaw->load() : masterVol_;
    if (auto apvtsTree = tree.getChildWithName(apvts_.state.getType()); apvtsTree.isValid()) {
        const auto apvtsXml = apvtsTree.createXml();
        apvts_.replaceState(apvtsTree.createCopy());
        suite::resetMissingUnisonParams(apvts_, apvtsXml.get());
    } else {
        suite::resetMissingUnisonParams(apvts_, nullptr);
    }
    joyX_ = static_cast<float>(tree.getProperty("joyX", 0.0));
    joyY_ = static_cast<float>(tree.getProperty("joyY", 0.0));
    modWheel_ = static_cast<float>(tree.getProperty("modWheel", 0.0));
    dataSlider_ = static_cast<float>(tree.getProperty("dataSlider", 0.5));
    masterVol_ = keepMaster ? prevMasterVol : static_cast<float>(tree.getProperty("masterVol", 0.92));
    stereoBal_ = static_cast<float>(tree.getProperty("stereoBal", 0.0));
    authenticDac_ = static_cast<bool>(tree.getProperty("authenticDac", true));
    std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
        target->setJoystick(joyX_, joyY_);
        target->setModWheel(modWheel_);
        target->setDataSlider(dataSlider_);
        target->setMasterVolume(masterVol_);
        target->setStereoBalance(stereoBal_);
    });
    std::for_each(engines_.begin(), engines_.end(), [this](const auto& eng) {
        eng->setAuthenticDacMode(authenticDac_);
    });
    const bool cart = static_cast<bool>(tree.getProperty("inCartridgeMode", false));
    if (board_.romLoaded()) {
        sendBootEnableMidiParamsLocked();
        std::for_each(boards_.begin(), boards_.end(), [cart](const auto& target) {
            if (cart != target->ledCart()) {
                target->tapButton(pvs::ButtonId::CartInt, 35);
                drainMidiRxAndStep(*target, 400000);
            }
        });
    }
    if (!board_.romLoaded()) {
        std::for_each(boards_.begin(), boards_.end(), [cart](const auto& target) {
            target->setCartModeNoRom(cart);
        });
    }
    const int prog = std::clamp(static_cast<int>(tree.getProperty("program", 0)), 0, 99);
    const auto editBufProp = tree.getProperty("editBuf");
    size_t boardIdx = 0;
    while (boardIdx < boards_.size()) {
        selectProgramAndRestoreEditBuffer(*boards_[boardIdx], prog, editBufProp);
        if (boardIdx > 0)
            engines_[boardIdx]->primeFromBoard(*boards_[boardIdx]);
        ++boardIdx;
    }
    currentProgramAtomic_.store(prog, std::memory_order_relaxed);
    restoreLockedSynthParamsLocked(locked);
    syncBoardEditBufferToApvtsLocked();
    updateSnapshotLocked();
}

void OpenAmProphetVsProcessor::getStateInformation(juce::MemoryBlock& destData) {
    juce::MemoryBlock nvramBlock(pvs::ProphetVsBoard::kNvramSize, true);
    juce::MemoryBlock cartBlock(pvs::ProphetVsBoard::kCartRamSize, true);
    std::array<uint8_t, 116> editBuf{};
    int programCopy = 0;
    bool inCartCopy = false;
    int activeBankCopy = 0;
    int activeCartBankCopy = 1;
    juce::String romPathCopy;
    float joyXCopy = 0.0f;
    float joyYCopy = 0.0f;
    float modWheelCopy = 0.0f;
    float dataSliderCopy = 0.5f;
    float masterVolCopy = 0.92f;
    float stereoBalCopy = 0.0f;
    bool authenticDacCopy = true;
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        drainUiCommandsLocked();
        programCopy = board_.currentProgram();
        inCartCopy = board_.ledCart();
        activeBankCopy = activeBankIdx_;
        activeCartBankCopy = activeCartBankIdx_;
        romPathCopy = loadedRomPath_;
        joyXCopy = joyX_;
        joyYCopy = joyY_;
        modWheelCopy = modWheel_;
        dataSliderCopy = dataSlider_;
        masterVolCopy = masterVol_;
        stereoBalCopy = stereoBal_;
        authenticDacCopy = authenticDac_;
        std::memcpy(nvramBlock.getData(), board_.nvram().data(), pvs::ProphetVsBoard::kNvramSize);
        std::memcpy(cartBlock.getData(), board_.cartRam().data(), pvs::ProphetVsBoard::kCartRamSize);
        editBuf = latestEditBufferLocked();
    }

    juce::ValueTree root("OpenAMProphetVSState");
    root.setProperty("version", 3, nullptr);
    root.setProperty("program", programCopy, nullptr);
    root.setProperty("inCartridgeMode", inCartCopy, nullptr);
    root.setProperty("activeBankIdx", activeBankCopy, nullptr);
    root.setProperty("activeCartBankIdx", activeCartBankCopy, nullptr);
    root.setProperty("editorExpanded", editorExpanded_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("romPath", romPathCopy, nullptr);
    root.setProperty("joyX", joyXCopy, nullptr);
    root.setProperty("joyY", joyYCopy, nullptr);
    root.setProperty("modWheel", modWheelCopy, nullptr);
    root.setProperty("dataSlider", dataSliderCopy, nullptr);
    root.setProperty("masterVol", masterVolCopy, nullptr);
    root.setProperty("stereoBal", stereoBalCopy, nullptr);
    root.setProperty("authenticDac", authenticDacCopy, nullptr);
    root.setProperty("editorWidth", savedEditorW_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("editorHeight", savedEditorH_.load(std::memory_order_relaxed), nullptr);
    root.setProperty("nvram", std::move(nvramBlock), nullptr);
    root.setProperty("cartRam", std::move(cartBlock), nullptr);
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
    if (!xml)
        return;
    juce::ValueTree root = juce::ValueTree::fromXml(*xml);
    if (!root.isValid())
        return;

    int restoredLat = -1;
    {
        auto suppressDirty = lastSession_.suppressMarkingDirty();

        const juce::String savedRom = root.getProperty("romPath").toString();
        if (savedRom.isNotEmpty() && savedRom != loadedRomPath_) {
            const juce::File romFile(savedRom);
            if (romFile.existsAsFile()) {
                juce::String dummy;
                loadRomFile(romFile, dummy);
            }
        }

        auto hasNonZeroBank = [](const uint8_t* ptr) noexcept {
            for (size_t i = 0; i < pvs::kProgramBankBytes; ++i) {
                if (ptr[i] != 0u)
                    return true;
            }
            return false;
        };

        std::lock_guard<std::mutex> lock(hwMutex_);
        const bool prevLock = extSettings_.rt.lockMasterSection;
        const float prevMasterDb = extSettings_.rt.masterVolumeDb;
        const int prevLimiterMode = extSettings_.rt.limiterMode;
        const float prevCeilingDb = extSettings_.rt.limiterCeilingDb;
        const auto* masterRaw = apvts_.getRawParameterValue("masterVol");
        const float prevMasterVol = masterRaw != nullptr ? masterRaw->load() : masterVol_;

        if (const auto* mb = root.getProperty("nvram").getBinaryData()) {
            const auto* bytes = static_cast<const uint8_t*>(mb->getData());
            if (mb->getSize() == pvs::ProphetVsBoard::kNvramSize && hasNonZeroBank(bytes)) {
                std::for_each(boards_.begin(), boards_.end(), [bytes, mb](const auto& target) {
                    target->loadNvram(bytes, mb->getSize());
                });
                if (board_.romLoaded())
                    finishRomLoadLocked();
            }
        }
        if (const auto* cb = root.getProperty("cartRam").getBinaryData()) {
            const auto* bytes = static_cast<const uint8_t*>(cb->getData());
            if (cb->getSize() == pvs::ProphetVsBoard::kCartRamSize && hasNonZeroBank(bytes)) {
                std::for_each(boards_.begin(), boards_.end(), [bytes, cb](const auto& target) {
                    target->loadCartRam(bytes, cb->getSize());
                });
            }
        }

        if (auto apvtsTree = root.getChildWithName(apvts_.state.getType()); apvtsTree.isValid()) {
            const auto apvtsXml = apvtsTree.createXml();
            apvts_.replaceState(apvtsTree.createCopy());
            suite::resetMissingUnisonParams(apvts_, apvtsXml.get());
        } else {
            suite::resetMissingUnisonParams(apvts_, nullptr);
        }
        // replaceState skips a bool whose snapped value matches, so a raw value such as 0.6 stays.
        for (auto* param : getParameters())
            if (auto* boolParam = dynamic_cast<juce::AudioParameterBool*>(param))
                param->setValue(boolParam->get() ? 1.0f : 0.0f);

        joyX_ = static_cast<float>(root.getProperty("joyX", 0.0));
        joyY_ = static_cast<float>(root.getProperty("joyY", 0.0));
        modWheel_ = static_cast<float>(root.getProperty("modWheel", 0.0));
        dataSlider_ = static_cast<float>(root.getProperty("dataSlider", 0.5));
        masterVol_ = prevLock ? prevMasterVol : static_cast<float>(root.getProperty("masterVol", 0.92));
        stereoBal_ = static_cast<float>(root.getProperty("stereoBal", 0.0));
        authenticDac_ = static_cast<bool>(root.getProperty("authenticDac", true));
        activeBankIdx_ = std::clamp(static_cast<int>(root.getProperty("activeBankIdx", 0)), 0, static_cast<int>(bundledBanks().size()) - 1);
        activeCartBankIdx_ = std::clamp(static_cast<int>(root.getProperty("activeCartBankIdx", 1)), 0, static_cast<int>(bundledBanks().size()) - 1);
        if (root.hasProperty("editorExpanded"))
            editorExpanded_.store(static_cast<bool>(root.getProperty("editorExpanded")), std::memory_order_relaxed);

        std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
            target->setJoystick(joyX_, joyY_);
            target->setModWheel(modWheel_);
            target->setDataSlider(dataSlider_);
            target->setMasterVolume(masterVol_);
            target->setStereoBalance(stereoBal_);
        });
        std::for_each(engines_.begin(), engines_.end(), [this](const auto& eng) {
            eng->setAuthenticDacMode(authenticDac_);
        });

        const bool cartMode = static_cast<bool>(root.getProperty("inCartridgeMode", false));
        if (board_.romLoaded()) {
            sendBootEnableMidiParamsLocked();
            std::for_each(boards_.begin(), boards_.end(), [cartMode](const auto& target) {
                if (cartMode != target->ledCart()) {
                    target->tapButton(pvs::ButtonId::CartInt, 35);
                    drainMidiRxAndStep(*target, 400000);
                }
            });
        }
        if (!board_.romLoaded()) {
            std::for_each(boards_.begin(), boards_.end(), [cartMode](const auto& target) {
                target->setCartModeNoRom(cartMode);
            });
        }
        const int prog = std::clamp(static_cast<int>(root.getProperty("program", 0)), 0, 99);
        const auto editBufProp = root.getProperty("editBuf");
        size_t boardIdx = 0;
        while (boardIdx < boards_.size()) {
            selectProgramAndRestoreEditBuffer(*boards_[boardIdx], prog, editBufProp);
            if (boardIdx > 0)
                engines_[boardIdx]->primeFromBoard(*boards_[boardIdx]);
            ++boardIdx;
        }
        currentProgramAtomic_.store(prog, std::memory_order_relaxed);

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
                if (prevLock) {
                    restored.rt.lockMasterSection = true;
                    restored.rt.masterVolumeDb = prevMasterDb;
                    restored.rt.limiterMode = prevLimiterMode;
                    restored.rt.limiterCeilingDb = prevCeilingDb;
                }
                extSettings_ = restored;
                rtSettings_.publish(extSettings_.rt);
                const auto mode = effectiveLimiterMode(extSettings_.rt);
                safetyLimiter_.setMode(mode);
                std::for_each(boards_.begin(), boards_.end(), [this](const auto& target) {
                    target->setTurboMidi(extSettings_.rt.turboMidi);
                });
                restoredLat = suite::SafetyLimiter::latencyForMode(mode);
            }
        }
        if (root.hasProperty("editorWidth"))
            savedEditorW_.store(static_cast<int>(root.getProperty("editorWidth")), std::memory_order_relaxed);
        if (root.hasProperty("editorHeight"))
            savedEditorH_.store(static_cast<int>(root.getProperty("editorHeight")), std::memory_order_relaxed);

        updateSnapshotLocked();
    }
    if (restoredLat >= 0)
        setLatencySamples(restoredLat);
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
            rec.name = juce::String::formatted("%02d ", i) + juce::String(board_.getProgramNameInBank(i, false)).trim();
            rec.nativeCategory = "Internal";
            rec.stdCategory = "Vector";
            rec.readOnly = true;
            const size_t off = static_cast<size_t>(i) * 0x52u;
            if (off + 0x52u <= nv.size())
                rec.contentHash = suite::fnv1a64(nv.data() + off, 0x52u);
            nvBank.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(nvBank));

        suite::BankRecord cartBank;
        cartBank.id = "cartridge";
        cartBank.name = "Virtual RAM Cartridge (00-99)";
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
            rec.name = juce::String::formatted("C%02d ", i) + juce::String(board_.getProgramNameInBank(i, true)).trim();
            rec.nativeCategory = "Cartridge";
            rec.stdCategory = "Vector";
            rec.readOnly = false;
            const size_t off = static_cast<size_t>(i) * 0x52u;
            if (off + 0x52u <= cr.size())
                rec.contentHash = suite::fnv1a64(cr.data() + off, 0x52u);
            cartBank.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(cartBank));
    }

    const auto& bundled = bundledBanks();
    for (size_t bi = 0; bi < bundled.size(); ++bi) {
        const auto& desc = bundled[bi];
        if (desc.waveBankOnly)
            continue;
        pvs::ProphetVsBoard decBoard;
        if (desc.isCuratedBuiltIn)
            decBoard.populateCuratedVectorBank();
        if (!desc.isCuratedBuiltIn && desc.patchSyx != nullptr && desc.patchSyxSize > 0u) {
            std::array<uint8_t, pvs::kProgramBankBytes> rawBank{};
            if (!pvs::decodeProgramBankSysex(static_cast<const uint8_t*>(desc.patchSyx), desc.patchSyxSize, rawBank))
                continue;
            decBoard.loadProgramBank(rawBank.data(), false);
        }
        const int bIdx = static_cast<int>(banks.size());
        suite::BankRecord fb;
        fb.id = "bundled_" + juce::String(desc.id);
        fb.name = desc.displayName;
        fb.kind = suite::BankKind::Factory;
        fb.readOnly = true;
        fb.originalIndex = bIdx;
        const auto& decNv = decBoard.nvram();
        for (int i = 0; i < 100; ++i) {
            suite::PatchRecord rec;
            rec.uri = fb.id + "::" + juce::String::formatted("%02d", i);
            rec.bankId = fb.id;
            rec.bankIndex = bIdx;
            rec.slotIndex = i;
            rec.name = juce::String::formatted("%02d ", i) + juce::String(decBoard.getProgramNameInBank(i, false)).trim();
            rec.nativeCategory = desc.displayName;
            rec.stdCategory = "Vector";
            rec.readOnly = true;
            const size_t off = static_cast<size_t>(i) * 0x52u;
            if (off + 0x52u <= decNv.size())
                rec.contentHash = suite::fnv1a64(decNv.data() + off, 0x52u);
            fb.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(fb));
    }

    auto scanFolder = [&](const juce::String& bankId, const juce::String& bankName, const juce::File& folder,
                          bool recursive = true, bool readOnly = false, bool skipIfEmpty = false) {
        const auto files = suite::PatchBankManager::collectPatchFiles(
            folder, ".xml;.syx;.mid;.fxp", patchManager_.zipCacheDirectory(), recursive);
        if (skipIfEmpty && files.empty())
            return;
        const int idx = static_cast<int>(banks.size());
        suite::BankRecord b;
        b.id = bankId;
        b.name = bankName;
        b.kind = suite::BankKind::User;
        b.readOnly = readOnly;
        b.originalIndex = idx;
        b.folderPath = folder;
        int slot = 0;
        for (const auto& f : files) {
            suite::PatchRecord rec;
            rec.uri = bankId + "::" + juce::String(slot) + "::" + f.getFileNameWithoutExtension();
            rec.bankId = bankId;
            rec.bankIndex = idx;
            rec.slotIndex = slot++;
            rec.name = f.getFileNameWithoutExtension();
            rec.nativeCategory = bankName;
            rec.stdCategory = "Vector";
            rec.readOnly = readOnly;
            rec.sourceFile = f;
            juce::MemoryBlock bytes;
            if (f.loadFileAsData(bytes) && bytes.getSize() > 0)
                rec.contentHash = suite::fnv1a64(bytes.getData(), bytes.getSize());
            b.patches.push_back(std::move(rec));
        }
        banks.push_back(std::move(b));
    };

    const auto defaultUserDir = userBanksRoot_.getChildFile("User");
    scanFolder("user_default", "User Patches", defaultUserDir);
    if (userBanksRoot_.isDirectory()) {
        // Non-recursive root scan picks up loose files/.zips without double-counting subfolders.
        scanFolder("user_root", "UserBanks Root", userBanksRoot_, false, false, true);
        auto subdirs = userBanksRoot_.findChildFiles(juce::File::findDirectories, false);
        sortFilesNaturally(subdirs);
        for (const auto& sub : subdirs) {
            if (sub.getFileName() == "User")
                continue;
            scanFolder("user_" + sub.getFileName(), sub.getFileName(), sub);
        }
    }
    for (const auto& src : patchManager_.externalSources()) {
        if (!src.enabled)
            continue;
        const juce::File target(src.path);
        if (!target.exists())
            continue;
        scanFolder("ext_" + src.id, target.getFileNameWithoutExtension(), target, true, true);
    }
    patchManager_.setBanks(std::move(banks));
}

bool OpenAmProphetVsProcessor::loadPatchRecord(const suite::PatchRecord& rec) {
    if (rec.bankId.startsWith("bundled_")) {
        const auto wantId = rec.bankId.substring(8);
        const auto& bundled = bundledBanks();
        for (size_t bi = 0; bi < bundled.size(); ++bi) {
            if (wantId != bundled[bi].id)
                continue;
            if (activeBankIdx_ != static_cast<int>(bi))
                loadBundledBank(static_cast<int>(bi), false);
            uiSetCartridgeActive(false);
            uiSelectProgram(rec.slotIndex);
            patchManager_.recordRecent(rec.uri);
            return true;
        }
        return false;
    }
    if (rec.bankId == "nvram") {
        uiSetCartridgeActive(false);
        uiSelectProgram(rec.slotIndex);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (rec.bankId == "cartridge") {
        uiSetCartridgeActive(true);
        uiSelectProgram(rec.slotIndex);
        patchManager_.recordRecent(rec.uri);
        return true;
    }
    if (!rec.sourceFile.existsAsFile())
        return false;
    const bool ok = importPatchFile(rec.sourceFile);
    if (ok)
        patchManager_.recordRecent(rec.uri);
    return ok;
}

bool OpenAmProphetVsProcessor::saveCurrentPatchToUserBank(const juce::String& name, const juce::String& bankId) {
    const auto clean = name.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty())
        return false;
    juce::File folder = userBanksRoot_.getChildFile("User");
    for (const auto& b : patchManager_.banks()) {
        if (!b.readOnly && b.id == bankId && b.folderPath != juce::File()) {
            folder = b.folderPath;
            break;
        }
    }
    if (!folder.createDirectory())
        return false;
    auto xml = capturePatchStateTree().createXml();
    if (!xml || !xml->writeTo(folder.getChildFile(clean + ".xml")))
        return false;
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
    // OS r1.2 loc_31C0: Enter + Key0 = Basic Patch (not Key1 which is Basic Mixer Env).
    if (!board_.romLoaded()) {
        std::lock_guard<std::mutex> lock(hwMutex_);
        drainUiCommandsLocked();
        handleNoRomComboLocked(pvs::ButtonId::Enter, pvs::ButtonId::Key0);
        updateSnapshotLocked();
        patchDirty_.store(true, std::memory_order_relaxed);
        lastSession_.markDirty();
        return;
    }
    uiPressCombo(pvs::ButtonId::Enter, pvs::ButtonId::Key0);
}

void OpenAmProphetVsProcessor::mutateCurrentPatch(float amount) {
    suite::PatchBankManager::mutateApvtsParameters(
        apvts_, amount,
        [this](const juce::String& id) { return midiCc_.isLocked(id); },
        [](const juce::String& id) { return id == "masterVol" || id == "authenticDac" || id.startsWith("openam_unison_"); },
        static_cast<uint32_t>(juce::Time::getHighResolutionTicks()));
    {
        std::lock_guard<std::mutex> lock(hwMutex_);
        drainUiCommandsLocked();
        syncApvtsToBoardLocked();
        updateSnapshotLocked();
    }
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
}

void OpenAmProphetVsProcessor::copyPatchToClipboard() {
    clipboardTree_ = capturePatchStateTree();
}

bool OpenAmProphetVsProcessor::pastePatchFromClipboard() {
    if (!clipboardTree_.isValid())
        return false;
    applyPatchStateTree(clipboardTree_);
    patchDirty_.store(true, std::memory_order_relaxed);
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::importPatchFile(const juce::File& file) {
    if (!file.existsAsFile())
        return false;
    const auto ext = file.getFileExtension().toLowerCase();
    if (ext == ".syx" || ext == ".mid") {
        juce::String msg;
        return loadSysexFile(file, msg);
    }
    if (ext == ".zip") {
        juce::String msg;
        if (loadSysexFile(file, msg))
            return true;
        const auto dest = userBanksRoot_.getChildFile(file.getFileNameWithoutExtension());
        std::vector<juce::File> extracted;
        if (!suite::PatchBankManager::extractZipToFolder(file, dest, extracted))
            return false;
        rebuildPatchManagerBanks();
        return true;
    }
    if (ext == ".fxp") {
        juce::MemoryBlock chunk;
        juce::String nm;
        if (!suite::PatchBankManager::readFxpChunk(file, nm, chunk))
            return false;
        auto xml = getXmlFromBinary(chunk.getData(), static_cast<int>(chunk.getSize()));
        if (!xml)
            xml = juce::XmlDocument::parse(chunk.toString());
        if (!xml)
            return false;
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
        if (b.readOnly)
            continue;
        for (const auto& p : b.patches) {
            if (p.sourceFile.existsAsFile())
                files.push_back(p.sourceFile);
        }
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
    if (clean.isEmpty() || !userBanksRoot_.createDirectory())
        return false;
    if (!userBanksRoot_.getChildFile(clean).createDirectory())
        return false;
    rebuildPatchManagerBanks();
    return true;
}

bool OpenAmProphetVsProcessor::renameUserPatchBank(const juce::String& bankId, const juce::String& newName) {
    const auto clean = newName.trim().retainCharacters("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 _-");
    if (clean.isEmpty() || bankId == "nvram" || bankId == "cartridge" || bankId == "user_default")
        return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || b.readOnly || !b.folderPath.isDirectory())
            continue;
        const auto target = b.folderPath.getSiblingFile(clean);
        if (target.exists() || !b.folderPath.moveFileTo(target))
            return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

bool OpenAmProphetVsProcessor::duplicateUserPatchBank(const juce::String& bankId) {
    if (bankId == "nvram" || bankId == "cartridge")
        return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || !b.folderPath.isDirectory())
            continue;
        if (!userBanksRoot_.createDirectory())
            return false;
        const auto target = userBanksRoot_.getNonexistentChildFile(b.name + " Copy", "");
        if (!b.folderPath.copyDirectoryTo(target))
            return false;
        rebuildPatchManagerBanks();
        return true;
    }
    return false;
}

bool OpenAmProphetVsProcessor::deleteUserPatchBank(const juce::String& bankId) {
    if (bankId == "nvram" || bankId == "cartridge" || bankId == "user_default")
        return false;
    for (const auto& b : patchManager_.banks()) {
        if (b.id != bankId || b.readOnly || !b.folderPath.isDirectory())
            continue;
        if (!b.folderPath.deleteRecursively())
            return false;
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
    if (mb.getSize() == 0)
        return;
    if (auto xml = getXmlFromBinary(mb.getData(), static_cast<int>(mb.getSize()))) {
        const auto tree = juce::ValueTree::fromXml(*xml);
        if (tree.isValid())
            applyPatchStateTree(tree);
    }
}

bool OpenAmProphetVsProcessor::performUndo() {
    juce::MemoryBlock state;
    if (!undo_.undo(state))
        return false;
    applyPatchStateBlock(state);
    lastSession_.markDirty();
    return true;
}

bool OpenAmProphetVsProcessor::performRedo() {
    juce::MemoryBlock state;
    if (!undo_.redo(state))
        return false;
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
            const uint8_t on[3] = { 0x90u, 60u, 100u };
            const uint8_t off[3] = { 0x80u, 60u, 0u };
            board_.sendMidiIn(on, 3);
            engine_.renderBlock(board_, buf.getWritePointer(0), buf.getWritePointer(1), kRate);
            board_.sendMidiIn(off, 3);
            engine_.renderBlock(board_, buf.getWritePointer(0) + kRate, buf.getWritePointer(1) + kRate, kRate);
        }
    }
    auto dir = juce::File::getSpecialLocation(juce::File::tempDirectory).getChildFile("OpenAM-ProphetVS");
    dir.createDirectory();
    auto file = dir.getNonexistentChildFile("OpenAM-ProphetVS-preview", ".wav", false);
    if (file.existsAsFile())
        file.deleteFile();
    juce::WavAudioFormat wav;
    std::unique_ptr<juce::OutputStream> os(file.createOutputStream());
    if (!os)
        return {};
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
