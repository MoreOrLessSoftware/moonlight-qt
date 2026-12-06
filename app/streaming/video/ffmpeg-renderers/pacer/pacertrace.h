#pragma once

#include <QFile>
#include <QMutex>
#include <QString>
#include <QTextStream>
#include <QVector>
#include <QWaitCondition>

#include <SDL.h>

#include <cstdint>

// One presented frame, as the pacer saw it. Everything here is known the moment
// Present() returns, so recording a row never waits on anything.
typedef struct _PACER_TRACE_ROW {
    uint64_t frame;             // Sequence number, counting frames the pacer dropped
    int64_t hostUs;             // Host capture time (host clock)
    int64_t captureLocalUs;     // Host capture time on our clock, from clock sync, 0 if unknown
    int64_t arrivalUs;          // When the frame could be drawn: decoded, and done on the GPU where that is waited for
    int64_t firstPacketUs;      // When its first packet arrived, 0 if unknown
    int64_t lastPacketUs;       // When its last packet arrived and it went to the decoder, 0 if unknown
    int64_t decodedUs;          // When the decoder handed it over
    int64_t gpuDecodedUs;       // When the GPU finished decoding it, 0 if unknown
    int64_t queuedUs;           // How long it waited in the queue after it could have been drawn
    int64_t smoothedUs;         // Host capture time after smoothing (host clock)
    int64_t delayUs;            // Offset mapping smoothed host time onto our clock
    int64_t targetUs;           // When Present() was meant to return
    int64_t dequeueUs;          // When the pacing thread took the frame from the queue
    int64_t drawDueUs;          // When drawing was meant to start
    uint32_t presentId;         // Present count after this frame, 0 if unknown
    uint32_t displayedId;       // Present count of the latest frame the display had shown, 0 if unknown
    int64_t displayedUs;        // When the display showed it
    uint32_t displayedRefresh;  // The display's refresh count when it showed it
    uint32_t syncRefresh;       // The display's refresh count at displayedUs
    int8_t presentationMode;    // How it reached the screen (see PRESENT_FEEDBACK), -1 if unknown
    int64_t renderStartUs;      // When drawing started
    int64_t drawEndUs;          // When drawing finished
    int64_t presentStartUs;     // When Present() was called
    int64_t presentUs;          // When Present() returned
    int32_t intervalUs;         // Median of recent host frame intervals
    uint16_t queueDepth;        // Frames already waiting behind this one
    uint16_t droppedBefore;     // Frames never shown since the previous row
    uint8_t learning;           // Still learning the host's cadence
    uint8_t tear;               // Presented with tearing permission
    uint8_t hostStep;           // Part of a host timestamp step, held like the frame before it
    uint8_t drainedBefore;      // Frames skipped since the previous row to clear the display's queue
    uint8_t tearGuard;          // Held out of the previous frame's scanout to avoid tearing across it
    uint8_t partial;            // Decoded from part of its data: 0 no, 1 packets lost, 2 cut short at its deadline
    uint8_t partialPercent;     // About how much of its packets had arrived, where partial
    uint8_t drawnAhead;         // Drawn as the pacer took it, with the drawing waiting on the GPU for the decode
    int64_t cutTailUs;          // Cut short: when the whole frame would have been in, -1 never, 0 not reported
    uint32_t frameBytes;        // Its data size as it arrived, 0 if unknown
} PACER_TRACE_ROW, *PPACER_TRACE_ROW;

// Writes one CSV row per presented frame and a summary on close. Rows are handed
// to a writer thread, so a slow disk costs rows rather than frames.
class PacerTrace
{
public:
    // Returns a running trace when ML_PACING_TRACE asks for one, or the host is tracing the
    // session (see sessiontrace.h), otherwise nullptr. A traced session's trace goes to its
    // file under the host's ID, to be sent to the host. Otherwise 1 writes beside the log, a
    // folder gets a file named after the session start, and anything else is used as the
    // file path.
    static PacerTrace* startIfRequested(int displayHz, int streamFps, const QString& settings);

    ~PacerTrace();

    // Safe to call from the pacing thread. Never blocks on the file.
    void record(const PACER_TRACE_ROW& row);

    // When the frame with this host time, cut short at its deadline, would have been
    // complete, 0 if it never was. Arrives before the row of any frame after it. Never
    // blocks on the file.
    void recordCutFrameTail(int64_t hostUs, int64_t completeUs);

private:
    PacerTrace(int displayHz, int streamFps);

    static int writerThread(void* context);
    void drain();
    void writeRow(const PACER_TRACE_ROW& row, const PACER_TRACE_ROW* next);
    void writeFooter();

    // Magnitudes in 100 us buckets up to 50 ms, the last bucket collecting the rest.
    struct Histogram {
        static const int k_Buckets = 501;
        uint64_t counts[k_Buckets] = {};
        uint64_t samples = 0;
        int64_t totalUs = 0;
        int64_t maxUs = 0;

        void add(int64_t us);
        int64_t percentileUs(double percent) const;
        QString describe() const;
    };

    int64_t m_PeriodUs;
    int64_t m_StreamIntervalUs;

    QFile m_File;
    QTextStream m_Stream;
    SDL_Thread* m_Thread;
    bool m_Stopping;

    QMutex m_Lock;
    QWaitCondition m_RowsAvailable;
    QVector<PACER_TRACE_ROW> m_Pending;
    QVector<PACER_TRACE_ROW> m_Writing;

    // Reports of when frames cut short would have been complete, by host time: recorded,
    // being written, and waiting for their frame's row
    struct CutTail {
        int64_t hostUs;
        int64_t completeUs;
    };
    QVector<CutTail> m_PendingTails;
    QVector<CutTail> m_WritingTails;
    QVector<CutTail> m_WaitingTails;
    uint64_t m_DroppedRows;

    // Accumulated by the writer thread only. Each row is written once the one after
    // it is in, which tells a host timestamp step from a frame held up on the way.
    bool m_HaveHeld;
    PACER_TRACE_ROW m_Held;
    bool m_HavePrevious;
    PACER_TRACE_ROW m_Previous;
    int m_PreviousHostStep;
    int64_t m_FirstPresentUs;
    uint64_t m_Rows;
    uint64_t m_LearningRows;
    uint64_t m_DroppedFrames;
    uint64_t m_MissedTargets;
    uint64_t m_LongFrames;
    uint64_t m_ShortFrames;
    uint64_t m_SourceStalls;
    uint64_t m_TornFrames;
    uint64_t m_PossibleTears;
    uint64_t m_TearThirds[3];
    uint64_t m_TearSwitches;
    uint64_t m_HostStepFrames;
    uint64_t m_LateDeliveryFrames;
    uint64_t m_LostPartials;
    uint64_t m_LatePartials;
    uint64_t m_LatePartialsMissed;
    uint64_t m_LatePartialPercentTotal;
    int m_LatePartialPercentMin;
    uint64_t m_CutTailsComplete;
    uint64_t m_CutTailsNever;
    uint64_t m_CutTailsInTime;
    Histogram m_CutTailAfter;
    Histogram m_CutTailLate;
    uint64_t m_DrawnAheadFrames;

    // DXGI frame statistics, where the renderer reads them back. Recent presents by
    // id, to match the frame the display reports showing to when it was presented.
    static const int k_PresentHistory = 256;
    uint32_t m_PresentIds[k_PresentHistory];
    int64_t m_PresentTimesUs[k_PresentHistory];
    uint32_t m_LastDisplayedId;
    uint64_t m_StatsRows;
    uint64_t m_QueuedCounts[5];
    uint64_t m_ModeCounts[5];
    uint64_t m_QueueDrains;
    uint64_t m_TearGuards;
    uint32_t m_LastDisplayedRefresh;
    uint64_t m_RefreshSpans[4];
    uint64_t m_SkippedPresents;

    Histogram m_Spacing;
    Histogram m_Late;
    Histogram m_Hold;
    Histogram m_Draw;
    Histogram m_PresentCall;
    Histogram m_HostJitter;
    Histogram m_Display;
    Histogram m_Receive;
    Histogram m_Decode;
    Histogram m_DecodeWait;
    Histogram m_Queued;

    static const int k_WorstPairs = 10;
    int64_t m_WorstSpacingUs[k_WorstPairs];
    uint64_t m_WorstFrame[k_WorstPairs];
};
