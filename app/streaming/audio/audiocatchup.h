#pragma once

#include <algorithm>
#include <cfloat>
#include <cstdint>

// Brings the audio delay back down after it has grown.
//
// Audio plays as fast as it arrives, so whatever a stall leaves in the queue stays there. The
// least that was queued over a few seconds was never needed: when that is more than the reserve
// for the next stall, playback runs 0.4% faster (one frame less in every 240) until it's gone.
//
// Used from the audio decoder thread only. moonlight-android-x has the same logic in
// AudioCatchUp.java.
class AudioCatchUp
{
public:
    // After this long without a packet, the host wasn't playing anything (it sends no audio then),
    // or the connection was gone for longer than any reserve could cover. Not a dropout.
    static constexpr int PAUSE_MS = 100;

    AudioCatchUp(int sampleRate, int samplesPerFrame, bool enabled)
        : m_Enabled(enabled),
          m_FramesPerMs(sampleRate / 1000),
          m_SamplesPerFrame(samplesPerFrame),
          m_PacketMs((double)samplesPerFrame / m_FramesPerMs)
    {
    }

    // Call for each packet, before it's queued. queuedMs is the audio still waiting to be played,
    // and dropout tells whether playback ran out of audio since the last packet.
    // Returns how many frames to leave out of this packet.
    int onPacket(double queuedMs, bool dropout)
    {
        m_ElapsedMs += m_PacketMs;
        if (m_ElapsedMs <= STARTUP_MS) {
            return 0;
        }

        m_Packets++;
        m_QueuedHistogram[(int)std::clamp(queuedMs, 0.0, (double)(HISTOGRAM_SIZE - 1))]++;

        m_SinceDropoutMs += m_PacketMs;
        m_SinceReserveChangeMs += m_PacketMs;
        if (dropout && m_SinceDropoutMs < SAME_DROPOUT_MS) {
            // The queue is still filling up again after the last one
            startWindow();
        }
        else if (dropout) {
            m_Dropouts++;
            if (m_SinceDropoutMs < REPEATED_DROPOUT_MS) {
                m_ReserveMs = std::min(m_ReserveMs + RESERVE_STEP_MS, MAX_RESERVE_MS);
            }
            m_SinceDropoutMs = 0;
            m_SinceReserveChangeMs = 0;
            m_FramesToRemove = 0;
            startWindow();
        }
        else if (m_SinceReserveChangeMs >= RESERVE_DECAY_MS) {
            m_SinceReserveChangeMs = 0;
            m_ReserveMs = std::max(m_ReserveMs - RESERVE_STEP_MS, MIN_RESERVE_MS);
        }

        if (m_FramesToRemove > 0) {
            int frames = std::min(std::max(m_SamplesPerFrame / FRAMES_PER_REMOVED_FRAME, 1), m_FramesToRemove);
            m_FramesToRemove -= frames;
            m_RemovedFrames += frames;
            m_SinceCatchUpMs = 0;
            return frames;
        }

        if (m_SinceCatchUpMs >= 0) {
            m_SinceCatchUpMs += m_PacketMs;
        }

        m_WindowLowMs = std::min(m_WindowLowMs, queuedMs);
        m_WindowMs += m_PacketMs;
        if (m_WindowMs >= WINDOW_MS) {
            if (m_FirstLowMs < 0) {
                m_FirstLowMs = m_WindowLowMs;
            }
            m_LastLowMs = m_WindowLowMs;
            m_HighestLowMs = std::max(m_HighestLowMs, m_WindowLowMs);

            double excessMs = m_WindowLowMs - m_ReserveMs;
            if (m_Enabled && excessMs >= MIN_EXCESS_MS) {
                m_FramesToRemove = (int)(excessMs * m_FramesPerMs);
            }
            startWindow();
        }
        return 0;
    }

    void onPacketDiscarded()
    {
        m_DiscardedPackets++;
    }

    // Squeezes a packet into fewer frames. It starts exactly on the first frame and ends one step
    // before the next packet's, so there's no seam between packets.
    // Returns the number of frames written to output.
    static int shorten(const float* input, int frames, int channels, int framesToRemove, float* output)
    {
        int outputFrames = frames - framesToRemove;
        double step = (double)frames / outputFrames;

        for (int i = 0; i < outputFrames; i++) {
            double position = i * step;
            int frame = (int)position;
            float t = (float)(position - frame);

            const float* before = &input[std::max(frame - 1, 0) * channels];
            const float* from = &input[frame * channels];
            const float* to = &input[std::min(frame + 1, frames - 1) * channels];
            const float* after = &input[std::min(frame + 2, frames - 1) * channels];

            for (int c = 0; c < channels; c++) {
                // Catmull-Rom: straight lines between samples would audibly dull the treble
                float p0 = before[c], p1 = from[c], p2 = to[c], p3 = after[c];
                output[i * channels + c] =
                    p1 + 0.5f * t * (p2 - p0 + t * (2 * p0 - 5 * p1 + 4 * p2 - p3 + t * (3 * (p1 - p2) + p3 - p0)));
            }
        }
        return outputFrames;
    }

    // How much is still to be removed
    double remainingMs() const { return (double)m_FramesToRemove / m_FramesPerMs; }

    // How long ago the last catch-up was, or negative if there hasn't been one
    double sinceCatchUpMs() const { return m_SinceCatchUpMs; }

    // For the summary in the log
    bool hasStats() const { return m_Packets > 0; }
    bool isEnabled() const { return m_Enabled; }
    double firstLowMs() const { return std::max(m_FirstLowMs, 0.0); }
    double highestLowMs() const { return m_HighestLowMs; }
    double lastLowMs() const { return m_LastLowMs; }
    int dropouts() const { return m_Dropouts; }
    int discardedPackets() const { return m_DiscardedPackets; }
    int reserveMs() const { return m_ReserveMs; }
    int removedMs() const { return (int)(m_RemovedFrames / m_FramesPerMs); }
    int elapsedSeconds() const { return (int)(m_ElapsedMs / 1000); }

    int percentileMs(int percent) const
    {
        int64_t target = ((int64_t)m_Packets * percent + 99) / 100;
        int64_t seen = 0;
        for (int i = 0; i < HISTOGRAM_SIZE; i++) {
            seen += m_QueuedHistogram[i];
            if (seen >= target) {
                return i;
            }
        }
        return HISTOGRAM_SIZE - 1;
    }

private:
    void startWindow()
    {
        m_WindowMs = 0;
        m_WindowLowMs = DBL_MAX;
    }

    static constexpr int WINDOW_MS = 5000;
    static constexpr int STARTUP_MS = 2000;
    static constexpr int FRAMES_PER_REMOVED_FRAME = 240;

    // The reserve grows when dropouts repeat, and shrinks again when there are none. A single one
    // isn't worth a longer delay for the rest of the stream.
    static constexpr int MIN_RESERVE_MS = 10;
    static constexpr int MAX_RESERVE_MS = 30;
    static constexpr int RESERVE_STEP_MS = 10;
    static constexpr int SAME_DROPOUT_MS = 1000;
    static constexpr int REPEATED_DROPOUT_MS = 60 * 1000;
    static constexpr int RESERVE_DECAY_MS = 3 * 60 * 1000;

    // Don't bother with less than this
    static constexpr int MIN_EXCESS_MS = 5;

    // 1 ms each, the last one also takes everything longer
    static constexpr int HISTOGRAM_SIZE = 250;

    const bool m_Enabled;
    const int m_FramesPerMs;
    const int m_SamplesPerFrame;
    const double m_PacketMs;

    double m_ElapsedMs = 0;
    double m_WindowMs = 0;
    double m_WindowLowMs = DBL_MAX;
    double m_SinceDropoutMs = REPEATED_DROPOUT_MS;
    double m_SinceReserveChangeMs = 0;
    int m_ReserveMs = MIN_RESERVE_MS;
    int m_FramesToRemove = 0;
    double m_SinceCatchUpMs = -1;

    int m_QueuedHistogram[HISTOGRAM_SIZE] = {};
    int m_Packets = 0;
    int m_Dropouts = 0;
    int m_DiscardedPackets = 0;
    int64_t m_RemovedFrames = 0;
    double m_FirstLowMs = -1;
    double m_LastLowMs = 0;
    double m_HighestLowMs = 0;
};
