#include "pyrowavedecoder.h"
#include "pyrowaveapi.h"
#include "pyrowavestagetimer.h"

#include <QtGlobal>
#include <QCoreApplication>
#include <QDir>

#include <cstdint>
#include <cstring>
#include <algorithm>
#include <mutex>
#include <type_traits>
#include <utility>
#include <vector>

#ifdef Q_OS_WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#else
#include <dlfcn.h>
#endif

#ifdef Q_OS_WIN32
static void* openPyrowaveLibrary()
{
    // Kept loaded for the life of the process
    HMODULE dll = LoadLibraryExW(L"libpyrowave-shared-1.dll", nullptr, LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
    if (dll == nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "PyroWave: libpyrowave-shared-1.dll not found, the codec is unavailable");
    }
    return (void*)dll;
}

static void* lookUpPyrowaveSymbol(void* library, const char* name)
{
    return (void*)GetProcAddress((HMODULE)library, name);
}
#else
static void* openPyrowaveLibrary()
{
    // ML_PYROWAVE_LIBRARY names the library to load, such as one built locally.
    // Otherwise the usual library paths are searched (the AppImage's usr/lib is in the
    // binary's RUNPATH), then Moonlight's own directory and the lib directory beside it.
    QByteArray override = qgetenv("ML_PYROWAVE_LIBRARY");
    if (!override.isEmpty()) {
        void* library = dlopen(override.constData(), RTLD_NOW | RTLD_LOCAL);
        if (library == nullptr) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "PyroWave: couldn't load %s: %s",
                        override.constData(),
                        dlerror());
        }
        return library;
    }

    QByteArray appDir = QDir(QCoreApplication::applicationDirPath()).absolutePath().toLocal8Bit();
    const QByteArray candidates[] = {
        "libpyrowave-shared.so.1",
        "libpyrowave-shared.so",
        appDir + "/libpyrowave-shared.so.1",
        appDir + "/libpyrowave-shared.so",
        appDir + "/../lib/libpyrowave-shared.so.1",
    };

    // Kept loaded for the life of the process
    for (const QByteArray& candidate : candidates) {
        void* library = dlopen(candidate.constData(), RTLD_NOW | RTLD_LOCAL);
        if (library != nullptr) {
            return library;
        }
    }

    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                "PyroWave: libpyrowave-shared.so.1 not found, the codec is unavailable");
    return nullptr;
}

static void* lookUpPyrowaveSymbol(void* library, const char* name)
{
    return dlsym(library, name);
}
#endif

const PyrowaveApi* loadPyrowaveApi()
{
    static std::once_flag once;
    static PyrowaveApi api = {};
    static bool loaded = false;

    std::call_once(once, []() {
        void* library = openPyrowaveLibrary();
        if (library == nullptr) {
            return;
        }

        bool resolved = true;
        auto resolve = [&](auto& fn, const char* name) {
            fn = reinterpret_cast<std::remove_reference_t<decltype(fn)>>(lookUpPyrowaveSymbol(library, name));
            if (fn == nullptr) {
                SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                             "PyroWave: missing entry point %s",
                             name);
                resolved = false;
            }
        };

        resolve(api.getApiVersion, "pyrowave_get_api_version");
        resolve(api.createDeviceByCompat, "pyrowave_create_device_by_compat");
        resolve(api.deviceDestroy, "pyrowave_device_destroy");
        resolve(api.syncObjectCreate, "pyrowave_sync_object_create");
        resolve(api.syncObjectGetSemaphore, "pyrowave_sync_object_get_semaphore");
        resolve(api.syncObjectExportHandle, "pyrowave_sync_object_export_handle");
        resolve(api.syncObjectCpuWait, "pyrowave_sync_object_cpu_wait");
        resolve(api.syncObjectCpuSignal, "pyrowave_sync_object_cpu_signal");
        resolve(api.syncObjectDestroy, "pyrowave_sync_object_destroy");
        resolve(api.imageCreate, "pyrowave_image_create");
        resolve(api.imageGetImageView, "pyrowave_image_get_image_view");
        resolve(api.imageDestroy, "pyrowave_image_destroy");
        resolve(api.decoderCreate, "pyrowave_decoder_create");
        resolve(api.decoderClear, "pyrowave_decoder_clear");
        resolve(api.decoderPushPacket, "pyrowave_decoder_push_packet");
        resolve(api.decoderDecodeIsReady, "pyrowave_decoder_decode_is_ready");
        resolve(api.decoderDecodeGpuBuffer, "pyrowave_decoder_decode_gpu_buffer");
        resolve(api.decoderDestroy, "pyrowave_decoder_destroy");
        if (!resolved) {
            return;
        }

        // Optional: without it, frames cut short at their deadline need as much of their
        // data as frames that lost packets
        api.decoderDecodeIsReadyWithSideband = reinterpret_cast<decltype(api.decoderDecodeIsReadyWithSideband)>(
                    lookUpPyrowaveSymbol(library, "pyrowave_decoder_decode_is_ready_with_sideband"));

        // Optional: only used to log what the driver supports when interop fails
        api.deviceGetVkDeviceHandles = reinterpret_cast<decltype(api.deviceGetVkDeviceHandles)>(
                    lookUpPyrowaveSymbol(library, "pyrowave_device_get_vk_device_handles"));

        // Optional: only in this fork's library. Without it, ML_PYROWAVE_KEEP_WARM_US does nothing.
        api.deviceKeepWarm = reinterpret_cast<decltype(api.deviceKeepWarm)>(
                    lookUpPyrowaveSymbol(library, "pyrowave_device_keep_warm"));

        // The API and ABI are stable within a major version, and minor versions only add to them
        uint32_t major, minor, patch;
        api.getApiVersion(&major, &minor, &patch);
        if (major != PYROWAVE_API_VERSION_MAJOR || minor < PYROWAVE_API_VERSION_MINOR) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "PyroWave: library version %u.%u.%u isn't compatible with the %u.%u API Moonlight was built with",
                         major, minor, patch,
                         PYROWAVE_API_VERSION_MAJOR, PYROWAVE_API_VERSION_MINOR);
            return;
        }

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "PyroWave: loaded library version %u.%u.%u",
                    major, minor, patch);
        loaded = true;
    });

    return loaded ? &api : nullptr;
}

PyrowaveDecoder::PyrowaveDecoder()
    : m_Api(nullptr),
      m_Handles(new PyrowaveHandles()),
      m_Width(0),
      m_Height(0),
      m_TenBit(false),
      m_Yuv444(false),
      m_Colorspace(COLORSPACE_REC_601),
      m_HdrMode(false),
      m_StageTimer(nullptr),
      m_LoggedDecodeFailure(false),
      m_LostFrameMinFraction(0.9f),
      m_KeepWarmEnabled(false),
      m_KeepWarmStarted(false),
      m_KeepWarmStop(false),
      m_KeepWarmInterval(0),
      m_KeepWarmBytes(0),
      m_KeepWarmJobs(0),
      m_DecodesSubmitted(0),
      m_HandoverLog(qEnvironmentVariableIntValue("ML_PYROWAVE_HANDOVER_LOG") != 0),
      m_HandoverSteps{},
      m_HandoverTotals{},
      m_HandoverStallTotals{},
      m_HandoverFrames(0),
      m_HandoverStalls(0)
{
}

PyrowaveDecoder::~PyrowaveDecoder()
{
    // Subclasses have destroyed the decoder and everything else on the device by now
    destroyDecoder();
    if (m_Api != nullptr && m_Handles->device != nullptr) {
        m_Api->deviceDestroy(m_Handles->device);
    }

    delete m_Handles;
}

// A frame that lost packets is shown, blurred where they were, if it kept this much of its
// blocks; with less it's dropped and the frame before stays on screen. 90% is PyroWave's own
// test. Smoother takes half, showing more blurred frames rather than holding one, as
// moonlight-android-x does.
void PyrowaveDecoder::setLateFrames(int lateFrames)
{
    m_LostFrameMinFraction = lateFrames == StreamingPreferences::PLF_SMOOTHER ? 0.5f : 0.9f;
}

bool PyrowaveDecoder::initializeStream(PDECODER_PARAMETERS params, int colorspace)
{
    m_Api = loadPyrowaveApi();
    if (m_Api == nullptr) {
        return false;
    }

    m_Width = params->width;
    m_Height = params->height;
    m_TenBit = (params->videoFormat & VIDEO_FORMAT_MASK_10BIT) != 0;
    m_Yuv444 = (params->videoFormat & VIDEO_FORMAT_MASK_YUV444) != 0;
    m_Colorspace = colorspace;

    setLateFrames(params->pyrowaveLateFrames);
    m_KeepWarmEnabled = params->pyrowaveKeepWarm;

    if (!m_Yuv444 && ((m_Width & 1) || (m_Height & 1))) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "PyroWave: 4:2:0 needs an even width and height, not %dx%d",
                     m_Width, m_Height);
        return false;
    }

    return true;
}

bool PyrowaveDecoder::createDecoder()
{
    pyrowave_decoder_create_info decoderInfo = {};
    decoderInfo.device = m_Handles->device;
    decoderInfo.width = m_Width;
    decoderInfo.height = m_Height;
    decoderInfo.chroma = m_Yuv444 ? PYROWAVE_CHROMA_SUBSAMPLING_444 : PYROWAVE_CHROMA_SUBSAMPLING_420;
    decoderInfo.fragment_path = false;
    pyrowave_result result = m_Api->decoderCreate(&decoderInfo, &m_Handles->decoder);
    if (result != PYROWAVE_SUCCESS) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "PyroWave: couldn't create the decoder (%d)",
                     result);
        return false;
    }

    return true;
}

void PyrowaveDecoder::destroyDecoder()
{
    // Submits to the device
    stopKeepWarm();

    logHandoverTotals();

    // Its thread waits on the subclass's sync objects
    delete m_StageTimer;
    m_StageTimer = nullptr;

    // Waits for the GPU to be done with it
    if (m_Api != nullptr && m_Handles->decoder != nullptr) {
        m_Api->decoderDestroy(m_Handles->decoder);
        m_Handles->decoder = nullptr;
    }
}

void PyrowaveDecoder::setFrameColorProperties(AVFrame* frame)
{
    // The host converts to YCbCr with its usual shaders, with left-sited chroma for
    // 4:2:0, in the range we ask for, which is always full range for PyroWave
    frame->color_range = AVCOL_RANGE_JPEG;
    frame->chroma_location = m_Yuv444 ? AVCHROMA_LOC_UNSPECIFIED : AVCHROMA_LOC_LEFT;

    if (m_TenBit && m_HdrMode) {
        // The host display is in HDR mode: Rec. 2020 with the PQ transfer
        frame->color_primaries = AVCOL_PRI_BT2020;
        frame->color_trc = AVCOL_TRC_SMPTE2084;
        frame->colorspace = AVCOL_SPC_BT2020_NCL;
        return;
    }

    // SDR, in 8 or 10 bits, in the colorspace we asked for
    switch (m_Colorspace) {
    case COLORSPACE_REC_709:
        frame->color_primaries = AVCOL_PRI_BT709;
        frame->color_trc = AVCOL_TRC_BT709;
        frame->colorspace = AVCOL_SPC_BT709;
        break;
    case COLORSPACE_REC_2020:
        frame->color_primaries = AVCOL_PRI_BT2020;
        frame->color_trc = m_TenBit ? AVCOL_TRC_BT2020_10 : AVCOL_TRC_BT709;
        frame->colorspace = AVCOL_SPC_BT2020_NCL;
        break;
    case COLORSPACE_REC_601:
    default:
        frame->color_primaries = AVCOL_PRI_SMPTE170M;
        frame->color_trc = AVCOL_TRC_SMPTE170M;
        frame->colorspace = AVCOL_SPC_SMPTE170M;
        break;
    }
}

void PyrowaveDecoder::setHdrMode(bool enabled)
{
    m_HdrMode = enabled;
}

// The number of blocks in PyroWave's coarsest wavelet level, which it indexes first. Each
// dimension is padded to 32 pixels (at least 128) and halved by five wavelet levels, and the
// level has four bands of three components.
static uint32_t coarseBlockCount(uint32_t width, uint32_t height)
{
    auto blocks = [](uint32_t extent) {
        uint32_t aligned = std::max<uint32_t>((extent + 31) / 32 * 32, 128);
        return ((aligned >> 5) + 31) / 32;
    };
    return blocks(width) * blocks(height) * 4 * 3;
}

// The records of what arrived of a frame. Every record starts with 8 bytes. The second 16-bit
// word holds its length in 32-bit words in its low 12 bits, and in its top bit whether it is the
// sequence header, which is 8 bytes long and holds the frame's size. A block's index is in the
// top 24 bits of its second 32-bit word. In record framing, which we ask hosts for, there may be
// padding records between them, 0xFFFFFFFF, a word count N, then N zero words, which PyroWave
// doesn't take.
struct FrameRecords
{
    // Runs of whole records to push, leaving out padding records
    std::vector<std::pair<size_t, size_t>> runs;

    // The length of data up to the end of its last whole record. A frame cut short ends
    // wherever its data stopped arriving, usually partway into a record.
    size_t length = 0;

    // The index of the last whole block, or -1 if there is none
    int64_t lastBlockIndex = -1;

    // Whether the blocks are in index order without padding between them, as hosts that don't
    // lay records out on packets send them
    bool inOrder = true;

    // Whether there is a block of a finer level than the coarsest
    bool finerBlock = false;
};

static FrameRecords parseRecords(const uint8_t* data, size_t length)
{
    FrameRecords records;
    uint32_t coarseBlocks = 0;
    size_t runStart = 0;
    size_t offset = 0;

    while (length - offset >= 8) {
        uint32_t first, second;
        memcpy(&first, data + offset, sizeof(first));
        memcpy(&second, data + offset + 4, sizeof(second));

        if (first == 0xFFFFFFFF) {
            if (second > (length - offset - 8) / 4) {
                break;
            }
            if (offset > runStart) {
                records.runs.emplace_back(runStart, offset - runStart);
            }
            offset += 8 + (size_t)second * 4;
            runStart = offset;
            records.length = offset;
            records.inOrder = false;
            continue;
        }

        size_t size;
        if (first & 0x80000000) {
            size = 8;
            coarseBlocks = coarseBlockCount((first & 0x3FFF) + 1, ((first >> 14) & 0x3FFF) + 1);
        }
        else {
            size = (size_t)((first >> 16) & 0xFFF) * 4;
            if (size < 8 || size > length - offset) {
                break;
            }
            int64_t blockIndex = second >> 8;
            if (blockIndex < records.lastBlockIndex) {
                records.inOrder = false;
            }
            if (blockIndex >= coarseBlocks) {
                records.finerBlock = true;
            }
            records.lastBlockIndex = blockIndex;
        }
        offset += size;
        records.length = offset;
    }
    if (offset > runStart) {
        records.runs.emplace_back(runStart, offset - runStart);
    }

    return records;
}

// The runs of records that arrived whole in a partial frame in record framing, leaving out
// padding records. A record that lost any of its data is left out. Its header gives its
// length, so the next record is still found; if the header itself was lost, parsing resumes
// at the next of recordStarts, where the host flagged a packet as starting with a record.
// Records aren't in block order, so there's no telling where one starts otherwise.
static std::vector<std::pair<size_t, size_t>> arrivedRecordRuns(const uint8_t* data, size_t length,
                                                                const std::vector<PyrowaveDecoder::Gap>& gaps,
                                                                const std::vector<size_t>& recordStarts)
{
    std::vector<std::pair<size_t, size_t>> runs;

    // Whether any of [begin, end) is in a gap
    auto missing = [&](size_t begin, size_t end) {
        for (const PyrowaveDecoder::Gap& gap : gaps) {
            if (gap.offset < end && begin < gap.offset + gap.length) {
                return true;
            }
        }
        return false;
    };

    // The first record start after from, or the end if there's none
    size_t nextStart = 0;
    auto resync = [&](size_t from) {
        while (nextStart < recordStarts.size() && recordStarts[nextStart] <= from) {
            nextStart++;
        }
        return nextStart < recordStarts.size() ? recordStarts[nextStart] : length;
    };

    size_t runStart = SIZE_MAX;
    size_t runEnd = 0;
    auto flush = [&]() {
        if (runStart != SIZE_MAX) {
            runs.emplace_back(runStart, runEnd - runStart);
            runStart = SIZE_MAX;
        }
    };

    size_t offset = 0;
    while (offset < length) {
        if (length - offset < 8 || missing(offset, offset + 8)) {
            flush();
            offset = resync(offset);
            continue;
        }

        uint32_t first, second;
        memcpy(&first, data + offset, sizeof(first));
        memcpy(&second, data + offset + 4, sizeof(second));

        bool padding = first == 0xFFFFFFFF;
        size_t size;
        if (padding) {
            size = second <= (length - offset - 8) / 4 ? 8 + (size_t)second * 4 : SIZE_MAX;
        }
        else if (first & 0x80000000) {
            size = 8;
        }
        else {
            size = (size_t)((first >> 16) & 0xFFF) * 4;
        }
        if (size < 8 || size > length - offset) {
            // Not a record, or it runs past what arrived of the frame
            flush();
            offset = resync(offset);
            continue;
        }

        if (padding || missing(offset, offset + size)) {
            flush();
        }
        else {
            if (runStart == SIZE_MAX) {
                runStart = offset;
            }
            runEnd = offset + size;
        }
        offset += size;
    }
    flush();

    return runs;
}

AVFrame* PyrowaveDecoder::decode(const uint8_t* data, size_t length, PartialFrame partial,
                                 const std::vector<Gap>& gaps, const std::vector<size_t>* recordStarts)
{
    pyrowave_result result = PYROWAVE_SUCCESS;

    if (m_HandoverLog) {
        std::fill(std::begin(m_HandoverSteps), std::end(m_HandoverSteps), 0);
    }
    markHandoverStep(HS_ENTERED);

    // The keep-warm job submits to the same device between frames. It starts with the first
    // frame, once the subclass has finished setting up.
    std::lock_guard<std::mutex> submitLock(m_SubmitLock);
    markHandoverStep(HS_LOCKED);
    if (!m_KeepWarmStarted) {
        startKeepWarm();
    }

    if (m_StageTimer != nullptr) {
        m_StageTimer->frameStarted();
    }

    // Each frame arrives on its own, so anything left from an earlier one is stale
    m_Api->decoderClear(m_Handles->decoder);

    // A whole frame must be whole records. A partial frame in record framing is pushed as
    // whatever records arrived whole. Any other partial frame is pushed up to its last whole
    // record before its first gap.
    bool partialRecords = partial != PartialFrame::Complete && recordStarts != nullptr;
    FrameRecords records;
    if (partialRecords) {
        records.runs = arrivedRecordRuns(data, length, gaps, *recordStarts);
    }
    else {
        if (partial != PartialFrame::Complete && !gaps.empty()) {
            length = gaps.front().offset;
        }
        records = parseRecords(data, length);
    }
    if (records.runs.empty() || (partial == PartialFrame::Complete && records.length != length)) {
        result = PYROWAVE_ERROR_INVALID_ARGUMENT;
    }
    for (size_t i = 0; i < records.runs.size() && result == PYROWAVE_SUCCESS; i++) {
        result = m_Api->decoderPushPacket(m_Handles->decoder, data + records.runs[i].first, records.runs[i].second);
    }
    if (result != PYROWAVE_SUCCESS) {
        if (!m_LoggedDecodeFailure && partial == PartialFrame::Complete) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "PyroWave: invalid frame (%d)",
                         result);
            m_LoggedDecodeFailure = true;
        }
        return nullptr;
    }

    if (!m_Api->decoderDecodeIsReady(m_Handles->decoder, false)) {
        // Missing blocks decode as zero (a little blur), which beats dropping the frame.
        // PyroWave's own test wants the two coarsest bands complete and 90% of the blocks.
        // A frame cut short at its deadline is missing the finest detail at the end of
        // the frame, which is most of the blocks, and was only cut with most of its data
        // here (see LiSetPartialFrameDeadline()). Dropping it would leave the frame before
        // on screen for another frame, worse than the late frame we cut it short to avoid,
        // so it only needs the coarse bands.
        //
        // PyroWave's test takes any block of those bands that it doesn't have as missing,
        // but the encoder leaves out blocks with nothing in them, which flat or dark parts
        // of a frame have even in its coarse bands. A partial frame is what arrived up to
        // its first gap, and blocks are sent in index order, coarsest first, so every block
        // up to the last one here that isn't here was left out on purpose. Only the blocks
        // after it are missing, which the mask says.
        //
        // In record framing, moonlight-common-c only delivers a partial frame whose coarsest
        // level arrived, so it's decoded with whatever else did. PyroWave's test can't tell
        // the blocks that were lost from those left out, as they needn't be in index order.
        //
        // A frame without that, whose blocks are out of order anyway, still has the coarsest
        // level before any other. A finer block means that all of it arrived.
        bool ready;
        if (partialRecords) {
            ready = m_Api->decoderDecodeIsReadyWithSideband != nullptr ?
                        m_Api->decoderDecodeIsReadyWithSideband(m_Handles->decoder, true, 0, 0.0f, nullptr, 0) :
                        m_Api->decoderDecodeIsReady(m_Handles->decoder, true);
        }
        else if (partial != PartialFrame::Complete && !records.inOrder) {
            ready = records.finerBlock && m_Api->decoderDecodeIsReadyWithSideband != nullptr &&
                    m_Api->decoderDecodeIsReadyWithSideband(m_Handles->decoder, true, 0, 0.0f, nullptr, 0);
        }
        else if (partial != PartialFrame::Complete && m_Api->decoderDecodeIsReadyWithSideband != nullptr) {
            size_t wordCount = (size_t)(records.lastBlockIndex + 1) / 32 + 1;
            std::vector<uint32_t> expectedBlocks(wordCount, 0);
            expectedBlocks[wordCount - 1] = ~0u << ((records.lastBlockIndex + 1) % 32);

            ready = m_Api->decoderDecodeIsReadyWithSideband(m_Handles->decoder, true, 2,
                                                            partial == PartialFrame::Late ? 0.0f : m_LostFrameMinFraction.load(),
                                                            expectedBlocks.data(), wordCount);
        }
        else {
            ready = m_Api->decoderDecodeIsReady(m_Handles->decoder, true);
        }
        if (!ready) {
            return nullptr;
        }

        if (partial != PartialFrame::Late && !m_LoggedDecodeFailure) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "PyroWave: decoding an incomplete frame");
            m_LoggedDecodeFailure = true;
        }
    }

    if (m_StageTimer != nullptr) {
        m_StageTimer->framePushed();
    }
    markHandoverStep(HS_PUSHED);

    AVFrame* frame = decodePushedFrame();
    if (frame != nullptr) {
        setFrameColorProperties(frame);
    }
    m_LastSubmit = std::chrono::steady_clock::now();
    m_DecodesSubmitted++;

    if (m_StageTimer != nullptr) {
        m_StageTimer->frameEnded();
    }
    return frame;
}

// A GPU that has had nothing to do for long enough powers down, and the next frame's decode
// then starts slowly. On a Radeon 760M (um760), GPU decode of a 4K frame took 2.6 ms after up
// to 8 ms with no decode, at any frame rate, but 3.5 ms after 8-10 ms and 4.2 ms after more.
// At 60 FPS nearly every frame follows a gap that long, so decodes there took 1.5 ms longer,
// and late frames were cut short more often. A steady load from another app didn't help.
//
// With the "Keep the GPU awake between PyroWave frames" setting, a small job (filling 4 MiB of
// a buffer) goes on the decode queue whenever nothing has been submitted for 5 ms, so the GPU
// never sits idle long enough to power down. ML_PYROWAVE_KEEP_WARM_US sets the time (0 turns it
// off, and any other value turns it on regardless of the setting), and
// ML_PYROWAVE_KEEP_WARM_BYTES the job's size. Off by default.
//
// On the 760M with a 60-117 FPS test pattern at 4K, it brought decodes at 75-99 FPS from 3.0 ms
// back to 2.6 ms, and at 60-74 FPS from 4.15 ms to 3.8 ms, for about 1 W. What remains at 60 FPS
// follows the GPU's average load: the memory and SoC clocks stay low while it's lightly loaded.
// A 32 MiB job raised them, but its memory traffic slowed every decode more than that gained
// (2.6 to 3.2 ms at 100+ FPS). It runs about once a frame even at 117 FPS, at no cost there.
void PyrowaveDecoder::startKeepWarm()
{
    m_KeepWarmStarted = true;

    int intervalUs = m_KeepWarmEnabled ? 5000 : 0;
    if (qEnvironmentVariableIsSet("ML_PYROWAVE_KEEP_WARM_US")) {
        intervalUs = qEnvironmentVariableIntValue("ML_PYROWAVE_KEEP_WARM_US");
    }
    if (intervalUs <= 0) {
        return;
    }
    if (m_Api->deviceKeepWarm == nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "PyroWave: keeping the GPU awake needs a library with pyrowave_device_keep_warm");
        return;
    }

    int bytes = qEnvironmentVariableIsSet("ML_PYROWAVE_KEEP_WARM_BYTES") ?
                    qEnvironmentVariableIntValue("ML_PYROWAVE_KEEP_WARM_BYTES") : 4 * 1024 * 1024;
    m_KeepWarmBytes = (size_t)qBound(4096, bytes, 256 * 1024 * 1024);
    m_KeepWarmInterval = std::chrono::microseconds(qBound(1000, intervalUs, 100000));
    m_LastSubmit = std::chrono::steady_clock::now();
    m_KeepWarmStop = false;
    m_KeepWarmThread = std::thread(&PyrowaveDecoder::keepWarmThread, this);

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "PyroWave: keeping the GPU warm with a %zu byte job after %d us without a submission",
                m_KeepWarmBytes, (int)m_KeepWarmInterval.count());
}

void PyrowaveDecoder::stopKeepWarm()
{
    if (!m_KeepWarmThread.joinable()) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(m_SubmitLock);
        m_KeepWarmStop = true;
    }
    m_KeepWarmWake.notify_all();
    m_KeepWarmThread.join();

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "PyroWave: submitted %llu keep-warm jobs alongside %llu decodes",
                (unsigned long long)m_KeepWarmJobs, (unsigned long long)m_DecodesSubmitted);
}

void PyrowaveDecoder::keepWarmThread()
{
    std::unique_lock<std::mutex> lock(m_SubmitLock);

    while (!m_KeepWarmStop) {
        auto due = m_LastSubmit + m_KeepWarmInterval;
        if (std::chrono::steady_clock::now() < due) {
            // Woken early only to stop. A decode in the meantime moves the time due.
            m_KeepWarmWake.wait_until(lock, due);
            continue;
        }

        if (m_Api->deviceKeepWarm(m_Handles->device, m_KeepWarmBytes) == PYROWAVE_SUCCESS) {
            m_KeepWarmJobs++;
        }
        m_LastSubmit = std::chrono::steady_clock::now();
    }
}

// The steps noteHandedOver() splits a frame's hand-over into: those before decode() (waiting
// to be taken, counted in the stats, gathered), one per HandoverStep after the first, and
// what followed the last until it was handed over
#define HANDOVER_STEPS 10
static const char* const k_HandoverStepNames[HANDOVER_STEPS] = {
    "queued", "stats", "gather", "lock", "push", "release", "submit", "context", "sync", "after",
};

void PyrowaveDecoder::noteHandedOver(int64_t queuedUs, int64_t pickedUpUs, int64_t recordedUs)
{
    if (!m_HandoverLog || queuedUs == 0) {
        return;
    }

    int64_t nowUs = LiGetMicroseconds();
    static_assert(HANDOVER_STEPS == HS_COUNT + 3, "a name for each step");

    // Times in order; a step a frame didn't pass through (such as the context, with CPU
    // sync) takes none
    int64_t points[HANDOVER_STEPS + 1];
    points[0] = queuedUs;
    points[1] = pickedUpUs;
    points[2] = recordedUs;
    for (int i = 0; i < HS_COUNT; i++) {
        points[i + 3] = m_HandoverSteps[i] != 0 ? m_HandoverSteps[i] : points[i + 2];
    }
    points[HANDOVER_STEPS] = nowUs;

    int64_t steps[HANDOVER_STEPS];
    for (int i = 0; i < HANDOVER_STEPS; i++) {
        steps[i] = qMax<int64_t>(0, points[i + 1] - points[i]);
        m_HandoverTotals[i] += steps[i];
    }
    m_HandoverFrames++;

    int64_t totalUs = nowUs - queuedUs;
    if (totalUs <= 1500) {
        return;
    }
    m_HandoverStalls++;

    char line[512];
    int len = snprintf(line, sizeof(line), "PyroWave: hand-over took %lld us:", (long long)totalUs);
    for (int i = 0; i < HANDOVER_STEPS && len > 0 && len < (int)sizeof(line); i++) {
        m_HandoverStallTotals[i] += steps[i];
        len += snprintf(line + len, sizeof(line) - len, " %s %lld", k_HandoverStepNames[i], (long long)steps[i]);
    }
    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", line);
}

void PyrowaveDecoder::logHandoverTotals()
{
    if (!m_HandoverLog || m_HandoverFrames == 0) {
        return;
    }

    for (int stalls = 0; stalls < 2; stalls++) {
        uint64_t frames = stalls ? m_HandoverStalls : m_HandoverFrames;
        const int64_t* totals = stalls ? m_HandoverStallTotals : m_HandoverTotals;
        if (frames == 0) {
            continue;
        }

        char line[512];
        int len = snprintf(line, sizeof(line), "PyroWave: hand-over average over %llu %s, us:",
                           (unsigned long long)frames, stalls ? "frames over 1.5 ms" : "frames");
        for (int i = 0; i < HANDOVER_STEPS && len > 0 && len < (int)sizeof(line); i++) {
            len += snprintf(line + len, sizeof(line) - len, " %s %lld", k_HandoverStepNames[i],
                            (long long)(totals[i] / (int64_t)frames));
        }
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "%s", line);
    }
}
