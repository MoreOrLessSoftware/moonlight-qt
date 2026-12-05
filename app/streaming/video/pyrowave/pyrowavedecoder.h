#pragma once

#include "streaming/video/decoder.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
#include <libavutil/frame.h>
}

struct PyrowaveApi;
struct PyrowaveHandles;
class PyrowaveStageTimer;

// Decodes PyroWave frames on the GPU, into frames the renderer draws like hardware
// decoded ones.
//
// PyroWave decodes in Vulkan compute, on its own Vulkan device on the renderer's GPU.
// This class handles the library and the bitstream. Its subclasses decode into frames
// the renderer can draw: PyrowaveD3D11Decoder for the D3D11 renderer on Windows, and
// PyrowaveVkDecoder for the Vulkan renderer elsewhere.
//
// The library (libpyrowave-shared-1.dll, libpyrowave-shared.so.1) is loaded at runtime,
// so nothing links against it and the codec is simply unavailable without it.
class PyrowaveDecoder
{
public:
    virtual ~PyrowaveDecoder();

    // How much of a frame arrived (see CAPABILITY_PARTIAL_FRAMES): all of it, all but
    // packets that were lost, or the start of it, cut short at its deadline. Not "None",
    // which X11's headers define as a macro on Linux.
    enum class PartialFrame {
        Complete,
        Lost,
        Late,
    };

    // A stretch of a partial frame that didn't arrive
    struct Gap
    {
        size_t offset;
        size_t length;
    };

    // Decodes a frame. A partial frame comes with its gaps, in order, and in record
    // framing (DECODE_UNIT.partialRecords) with the offsets where the host flagged a record
    // as starting, in order, otherwise null. Its records needn't be in block order then, and
    // whatever arrived whole is decoded. Otherwise its blocks are in order, and only what
    // arrived up to its first gap is decoded, since the data after one starts partway into
    // a block. Returns a frame for the renderer, or nullptr if the frame couldn't be decoded.
    AVFrame* decode(const uint8_t* data, size_t length, PartialFrame partial,
                    const std::vector<Gap>& gaps, const std::vector<size_t>* recordStarts);

    // The host switched to HDR (PQ) or back to SDR
    void setHdrMode(bool enabled);

    // The PyroWave late frames setting (see DECODER_PARAMETERS), for the rest of the session.
    // Any thread.
    void setLateFrames(int lateFrames);

    // Submits work queued for the renderer's device, such as a fence signal after
    // decode()
    virtual void flush() {}

    // With ML_PYROWAVE_HANDOVER_LOG=1, logs where the time went from a frame being queued for
    // the decoder (queuedUs) to it being handed over (now), for frames that took over 1.5 ms,
    // and the average of each step at the end. pickedUpUs is when the decoder thread took it,
    // and recordedUs when it had counted it in the stats, before gathering it into one buffer
    // for decode(). Call it after decode() returned a frame.
    void noteHandedOver(int64_t queuedUs, int64_t pickedUpUs, int64_t recordedUs);

protected:
    PyrowaveDecoder();

    // Loads the library and takes the stream's format. Returns false if PyroWave can't
    // decode it.
    bool initializeStream(PDECODER_PARAMETERS params, int colorspace);

    // Creates the decoder once the subclass has created m_Handles->device
    bool createDecoder();

    // Destroys the decoder, which waits for the GPU to finish with everything it
    // decoded into, and the stage timer. Subclasses call this before destroying the
    // images and sync objects they used.
    void destroyDecoder();

    // Decodes the frame whose data decode() pushed, into a new frame for the renderer.
    // Returns nullptr on failure.
    virtual AVFrame* decodePushedFrame() = 0;

    void setFrameColorProperties(AVFrame* frame);

    // Points in decode() timed for noteHandedOver(), in order. Subclasses mark those in
    // decodePushedFrame().
    enum HandoverStep {
        HS_ENTERED,         // decode() called
        HS_LOCKED,          // m_SubmitLock taken
        HS_PUSHED,          // the frame's data pushed to PyroWave
        HS_RELEASED,        // the renderer had finished with the planes decoded into
        HS_SUBMITTED,       // PyroWave's decode submitted
        HS_CONTEXT_LOCKED,  // the renderer's device context taken, to have it wait
        HS_SYNCED,          // the wait queued and flushed, or waited for on the CPU
        HS_COUNT
    };
    void markHandoverStep(HandoverStep step)
    {
        if (m_HandoverLog) {
            m_HandoverSteps[step] = LiGetMicroseconds();
        }
    }

    const PyrowaveApi* m_Api;
    PyrowaveHandles* m_Handles;

    int m_Width;
    int m_Height;
    bool m_TenBit;
    bool m_Yuv444;
    int m_Colorspace;
    std::atomic<bool> m_HdrMode;

    // Null unless ML_PYROWAVE_STAGE_LOG=1. Subclasses create it, and tell it when they
    // submit the GPU work for each frame.
    PyrowaveStageTimer* m_StageTimer;

    bool m_LoggedDecodeFailure;

    // The share of a frame's blocks a frame that lost packets must still have to be shown,
    // from the PyroWave late frames setting. See initializeStream().
    std::atomic<float> m_LostFrameMinFraction;

private:
    // Keeping the GPU from powering down between frames. See keepWarmThread().
    void startKeepWarm();
    void stopKeepWarm();
    void keepWarmThread();

    // Held around everything that submits to PyroWave's device: decode() and the keep-warm
    // job, which mustn't overlap
    std::mutex m_SubmitLock;
    std::condition_variable m_KeepWarmWake;
    std::thread m_KeepWarmThread;
    bool m_KeepWarmEnabled;
    bool m_KeepWarmStarted;
    bool m_KeepWarmStop;
    std::chrono::microseconds m_KeepWarmInterval;
    size_t m_KeepWarmBytes;
    std::chrono::steady_clock::time_point m_LastSubmit;
    uint64_t m_KeepWarmJobs;
    uint64_t m_DecodesSubmitted;

    // For noteHandedOver()
    bool m_HandoverLog;
    int64_t m_HandoverSteps[HS_COUNT];
    int64_t m_HandoverTotals[HS_COUNT + 3];
    int64_t m_HandoverStallTotals[HS_COUNT + 3];
    uint64_t m_HandoverFrames;
    uint64_t m_HandoverStalls;
    void logHandoverTotals();
};
