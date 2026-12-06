#include "pacer.h"
#include "streaming/streamutils.h"

#ifdef Q_OS_WIN32
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include "dxvsyncsource.h"
#endif

#ifdef HAS_WAYLAND
#include "waylandvsyncsource.h"
#endif

#ifdef Q_OS_LINUX
#include <sys/prctl.h>
#endif

#ifndef Q_OS_WIN32
#include <time.h>
#endif

#include <SDL_syswm.h>

#include <algorithm>
#include <cmath>

#ifdef Q_OS_WIN32
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 0x00000002
#endif
#endif

// Limit the number of queued frames to prevent excessive memory consumption
// if the V-Sync source or renderer is blocked for a while. It's important
// that the sum of all queued frames between both pacing and rendering queues
// must not exceed the number buffer pool size to avoid running the decoder
// out of available decoding surfaces.
#define MAX_QUEUED_FRAMES 3
static_assert(PACER_MAX_OUTSTANDING_FRAMES == MAX_QUEUED_FRAMES + 2,
              "PACER_MAX_OUTSTANDING_FRAMES and MAX_QUEUED_FRAMES must agree");

// We may be woken up slightly late so don't go all the way
// up to the next V-sync since we may accidentally step into
// the next V-sync period. It also takes some amount of time
// to do the render itself, so we can't render right before
// V-sync happens.
#define TIMER_SLACK_MS 3

// Pacing to the host's cadence. See scheduleFrame() for how these fit together.

// Frames shown as they arrive while the host's cadence is learned, at least. A
// second's worth at the stream's rate is used when that is more.
#define CADENCE_MIN_LEARN_FRAMES 30

// How much of the gap between the predicted and the actual host capture time each
// frame corrects. Lower irons out more of the host's jitter; 1 follows the host's
// timestamps exactly. ML_PACING_SMOOTH sets it as a percentage.
#define CADENCE_SMOOTH_GAIN 0.25

// A host time further from its prediction than this many intervals, or than
// CADENCE_SMOOTH_MAX_US, is a change of pace or a stall rather than jitter, and is
// followed straight away.
#define CADENCE_RESYNC_INTERVALS 0.5

// Largest prediction error smoothing irons out. The host's own jitter at a steady
// rate is a few hundred microseconds; anything bigger is the game's frame timing
// or the host's stamps and is shown as it is. Half an interval alone let smoothing
// move frames by several milliseconds at 30 FPS, which caused 375 of 449 spacing
// errors over 5 ms in one session. ML_PACING_SMOOTH_MAX_US sets it, and 0 leaves
// only the half interval.
#define CADENCE_SMOOTH_MAX_US 2000

// How quickly the tracked host interval follows a change of pace, as the share of
// each new interval taken in
#define CADENCE_INTERVAL_EMA_DIVISOR 8

// The tracker, which replaces the smoothing above unless smoothing is set to Off (a gain
// of 100%, following the host exactly). ML_PACING_TRACKER=0 goes back to the smoothing
// above at the chosen gain, and ML_PACING_TRACKER=1 uses the tracker whatever the gain.
//
// Some hosts stamp a frame when their capture loop wakes rather than when the game
// presented it. One captured with WGC put 88% of its stamps on a 2.5 ms grid, so each
// carried up to 2.5 ms of error, and a 60 FPS game read as alternating 15 and 17.5 ms
// intervals. The interval average above takes that noise in, and lower gains only made
// it lag the game's changes of pace: the best replay left 450 us of interval-to-interval
// change against the host's 1620.
//
// The tracker predicts each host time from the last smoothed time and its interval, and
// corrects both from the prediction's error, the time by ALPHA and the interval by BETA
// (an alpha-beta filter). On the same traces it left 200-460 us at the same delay, and on
// hosts that stamp at the game's present it matched or beat the smoothing above.
// ML_PACING_TRACKER_ALPHA and ML_PACING_TRACKER_BETA set them as percentages.
#define CADENCE_TRACKER_ALPHA 0.2
#define CADENCE_TRACKER_BETA 0.1

// An error larger than this, or than half an interval, on two frames in a row restarts
// the tracker from the host's time. It replaces CADENCE_SMOOTH_MAX_US for the
// tracker, whose 2000 us default restarted it on 30% of grid-stamped frames.
// ML_PACING_TRACKER_RESYNC_US sets it.
#define CADENCE_TRACKER_RESYNC_US 5000

// How many of the latest host intervals the tracker's interval restarts from, by median
#define CADENCE_TRACKER_RESTART_INTERVALS 8

// Which point in the recent spread of arrivals frames wait for, and the margin on
// top. Frames arriving later than that go out when they arrive.
// ML_PACING_PERCENTILE sets the percentile.
#define CADENCE_ARRIVAL_PERCENTILE 97
#define CADENCE_DELAY_GUARD_US 500

// Arrivals at the start of a host timeline left out of the delay. The first frame or
// two of a stream arrive late while it starts up, by 20 ms to a quarter of a second
// in five sessions measured, where every later arrival was within a couple of
// milliseconds. Counted in, they set the delay for the first paced frames, which were
// then held up to 27 ms for about a second.
#define CADENCE_STARTUP_ARRIVALS 10

// How fast the delay may move per frame. Up by at most a fixed step so late
// arrivals are covered without jumps. Down by a share of the distance still to go,
// at least a fixed step, so a delay built up in a slow scene is gone in about a
// second rather than the 10-25 s a fixed 25 us per frame took.
#define CADENCE_DELAY_RISE_US 250
#define CADENCE_DELAY_FALL_US 25
#define CADENCE_DELAY_FALL_DIVISOR 16

// Longest a frame is held beyond the fastest recent arrival, in source intervals.
// It caps the delay itself as well as its target, so when the source speeds up the
// hold shrinks with it at once. Held longer, two frames are already waiting when a
// frame comes up and it is dropped: after slow scenes a 100 FPS source was shown
// at 50 FPS for seconds at a time.
#define CADENCE_MAX_HOLD_INTERVALS 1.5

// Tearing stops once the source reaches this fraction of the display's refresh
// rate, where the display can show every frame without it, and resumes a little
// below. ML_PACING_NO_TEAR_PCT sets the fraction as a percentage.
#define CADENCE_NO_TEAR_FRACTION 0.96
#define CADENCE_TEAR_HYSTERESIS 0.02

// Least time between turning tearing on and off. With the hysteresis alone, a source
// hovering at 94-96% of a 100 Hz display switched 25 times in 11 minutes, six of them
// within 0.7 s of the switch before and the shortest after 0.22 s.
#define CADENCE_TEAR_MIN_SWITCH_US 2000000

// Longest a tearing present is held to keep it out of the previous frame's scanout.
// The display takes about one period at its top refresh rate to scan a frame out, and
// a present landing inside that window tears across the picture, lower down the
// closer it lands to the end. A frame needing longer is still held this far, which
// moves its tear down the picture rather than leaving it where it was.
//
// A source capped just under the refresh rate lands inside the window often, but
// barely: at 96 FPS on a 100 Hz panel with no hold, 378 of 8275 presents did, by 89 us
// at the median and 510 us at the 90th percentile, nearly all tearing in the bottom
// tenth of the picture. The hold used to be 3000 us, and a frame needing longer was
// presented on schedule instead. With the margin below, holds pushed each frame
// behind them further back until one passed that and went out on schedule, 7 ms
// after the frame before it: 72 tears 70% of the way down in 31 s at 97 FPS.
// ML_PACING_TEAR_GUARD_US sets it, and 0 turns it off.
#define CADENCE_TEAR_GUARD_US 1000

// Held this far past the end of the scanout, so that the jitter in when Present()
// returns does not leave the frame just inside it after all. Kept small, since a
// source a little under the refresh rate has only a few hundred microseconds a frame
// to catch up from a hold: at 400 us, a 97 FPS source had almost none.
#define CADENCE_TEAR_GUARD_MARGIN_US 100

// Longest believable gap between two host frames. Past it the timeline is learned again.
#define CADENCE_MAX_HOST_GAP_US 1000000

// Longest a host timestamp step may last before its offset is taken to be where the
// host's timeline now is, and frames are paced by it again. Runs measured on earlier
// builds lasted up to about a second and a half.
#define CADENCE_HOST_STEP_MAX_US 2000000

// Left for busy-spinning at the end of a wait, depending on how precise the timer
// is. No sleep lands within a few hundred microseconds of a target, and at a frame
// rate the display follows that error is on screen: measured at 90 FPS on 100 Hz,
// late starts made presented intervals less even than the host's own.
//
// Once drawing was scheduled, a frame usually reached this thread 1-2 ms before it
// was due to start drawing, and with 1000 us of spinning that left a timer sleep of
// a few hundred microseconds. Now and then that sleep ended 2-3 ms late, three times
// in a 105 s session, each a hitch of several milliseconds with the schedule itself
// steady. Spinning 2000 us leaves no sleep that short. ML_PACING_SPIN_US sets it.
#define CADENCE_SPIN_US 2000
#define CADENCE_SPIN_LOW_RES_US 3000

// Frames are scheduled with room to draw and present them: this percentile of recent
// draw times, the usual Present() call, and a margin, so that a slow draw rarely
// holds up the Present() call behind it.
//
// Before the renderer waited for the GPU to finish drawing, the margin was also the
// GPU's time to finish, and 1000 us kept Present() calls steady. That time is now
// part of the draw times, so the margin only covers draws slower than the
// percentile. It is latency, since every frame waits for it. ML_PACING_DRAW_MARGIN_US
// sets it.
#define CADENCE_DRAW_PERCENTILE 95
#define CADENCE_DRAW_MARGIN_US 200

// A frame waiting in the display's queue behind every present for this long, while
// presenting without tearing, is cleared by skipping one frame, at most once per
// CADENCE_DRAIN_MIN_GAP_US. See presentAt().
#define CADENCE_DRAIN_BACKLOG_SECONDS 2
#define CADENCE_DRAIN_MIN_GAP_US 10000000

// A frame still arriving when it should be ready to draw is cut short then, where the
// decoder can show what arrived of it (PyroWave), rather than shown late. See
// updatePartialDeadline().
//
// On a link the stream nearly filled, receiving a frame took 10.8 ms at the median at
// 76 FPS, and 163 frames in two minutes took over 15 ms. Their first packets arrived on
// time; the rest of the frame was slow. Each was shown 5-6 ms late and the frame after
// it 4-6 ms early. PyroWave sends the coarsest detail first, so a frame cut short is
// missing its finest detail rather than part of the picture.
//
// The cut is when the frame's data must be in for it to be ready to draw on time: its
// draw start less this percentile of recent times from a frame's last packet to its
// being ready (decoding, and waiting for the GPU to finish it), less a margin. Frames
// with less than the minimum share of their packets in are left to arrive late, since
// so little of a frame is barely recognisable. ML_PACING_PARTIAL=0 turns this off;
// ML_PACING_PARTIAL_MIN_PCT and ML_PACING_PARTIAL_MARGIN_US set the other two.
#define CADENCE_PARTIAL_READY_PERCENTILE 90
#define CADENCE_PARTIAL_MIN_PERCENT 50
// The minimum with the PyroWave late frames setting at Smoother
#define CADENCE_PARTIAL_SMOOTHER_MIN_PERCENT 30
#define CADENCE_PARTIAL_MARGIN_US 0

// A frame with this much of it in at its deadline gets up to this much longer to complete
// before it is cut (see LiSetPartialFrameGrace()). At 4K and 700 Mbps, 65 of 97 frames cut
// had the rest of them in within 50 us, and 48 of those would still have been ready on time,
// so the cut lost their finest detail for nothing; 75 of the 97 were 97% or more in.
// ML_PACING_PARTIAL_GRACE_US (0 turns it off) and ML_PACING_PARTIAL_GRACE_PCT set them.
#define CADENCE_PARTIAL_GRACE_US 200
#define CADENCE_PARTIAL_GRACE_MIN_PERCENT 97
#define CADENCE_PARTIAL_MIN_SAMPLES 16

Pacer::Pacer(IFFmpegRenderer* renderer, GpuTimer* decodeTimer, PVIDEO_STATS videoStats) :
    m_RenderThread(nullptr),
    m_VsyncThread(nullptr),
    m_DeferredFreeFrame(nullptr),
    m_Stopping(false),
    m_VsyncSource(nullptr),
    m_VsyncRenderer(renderer),
    m_DecodeTimer(decodeTimer),
    m_DrawTimer(new GpuTimer(renderer, "DrawTimer")),
    m_MaxVideoFps(0),
    m_DisplayFps(0),
    m_VideoStats(videoStats),
    m_RendererAttributes(0),
    m_CadenceThread(nullptr),
    m_Trace(nullptr),
    m_WaitTimer(nullptr),
    m_WaitTimerHighRes(false),
    m_SmoothGain(CADENCE_SMOOTH_GAIN),
    m_SmoothMaxUs(CADENCE_SMOOTH_MAX_US),
    m_TrackerEnabled(false),
    m_TrackerAlpha(CADENCE_TRACKER_ALPHA),
    m_TrackerBeta(CADENCE_TRACKER_BETA),
    m_TrackerResyncUs(CADENCE_TRACKER_RESYNC_US),
    m_ArrivalPercentile(CADENCE_ARRIVAL_PERCENTILE),
    m_NoTearFraction(CADENCE_NO_TEAR_FRACTION),
    m_TearGuardUs(CADENCE_TEAR_GUARD_US),
    m_DrawAheadEnabled(true),
    m_LearnFramesLeft(0),
    m_LastHostUs(0),
    m_IntervalUs(0),
    m_SmoothedUs(0),
    m_TrackerOutlier(false),
    m_HostIntervalsUs{},
    m_HostIntervalCount(0),
    m_NextHostInterval(0),
    m_TransitUs{},
    m_TransitCount(0),
    m_NextTransit(0),
    m_TimelineArrivals(0),
    m_DelayUs(0),
    m_Tearing(true),
    m_CanTear(false),
    m_LastTearSwitchUs(0),
    m_RenderCostUs(0),
    m_DrawCostsUs{},
    m_DrawCostCount(0),
    m_NextDrawCost(0),
    m_PresentCostUs(0),
    m_DrawMarginUs(CADENCE_DRAW_MARGIN_US),
    m_DrawLeadUs(0),
    m_SpinUs(CADENCE_SPIN_US),
    m_HostStepsEnabled(true),
    m_HostStepActive(false),
    m_HostStepStartUs(0),
    m_HostStepLatenessUs(0),
    m_LastArrivalUs(0),
    m_LastPacedHoldUs(0),
    m_PartialEnabled(true),
    m_PartialMinPercent(CADENCE_PARTIAL_MIN_PERCENT),
    m_PartialMarginUs(CADENCE_PARTIAL_MARGIN_US),
    m_PartialGraceUs(CADENCE_PARTIAL_GRACE_US),
    m_PartialGraceMinPercent(CADENCE_PARTIAL_GRACE_MIN_PERCENT),
    m_ReadyCostsUs{},
    m_ReadyCostCount(0),
    m_NextReadyCost(0),
    m_PartialDeadlineSet(true),
    m_QueueDrainEnabled(true),
    m_BacklogFrames(0),
    m_DrainNext(false),
    m_LastDrainUs(0),
    m_LastPresentUs(0),
    m_FrameIndex(0),
    m_DroppedSinceRow(0),
    m_DrainedSinceRow(0),
    m_EvictedFrames(0),
    m_RedrawRequested(false),
    m_RedrawDueUs(0)
{

}

Pacer::~Pacer()
{
    m_Stopping = true;

    // Stop the V-sync thread
    if (m_VsyncThread != nullptr) {
        m_PacingQueueNotEmpty.wakeAll();
        m_VsyncSignalled.wakeAll();
        SDL_WaitThread(m_VsyncThread, nullptr);
    }

    // Stop V-sync callbacks
    delete m_VsyncSource;
    m_VsyncSource = nullptr;

    // Stop the cadence thread. It renders for itself and cleans up the render
    // context on its own way out.
    if (m_CadenceThread != nullptr) {
        m_PacingQueueNotEmpty.wakeAll();
        SDL_WaitThread(m_CadenceThread, nullptr);
    }

    // Stop the render thread
    if (m_RenderThread != nullptr) {
        m_RenderQueueNotEmpty.wakeAll();
        SDL_WaitThread(m_RenderThread, nullptr);
    }
    else if (m_CadenceThread == nullptr) {
        // Notify the renderer that it is being destroyed soon
        // NB: This must happen on the same thread that calls renderFrame().
        m_VsyncRenderer->cleanupRenderContext();
    }

    // Nothing draws any more
    delete m_DrawTimer;

    // Delete any remaining unconsumed frames
    while (!m_RenderQueue.isEmpty()) {
        AVFrame* frame = m_RenderQueue.dequeue();
        av_frame_free(&frame);
    }
    while (!m_PacingQueue.isEmpty()) {
        AVFrame* frame = m_PacingQueue.dequeue();
        av_frame_free(&frame);
    }
    av_frame_free(&m_DeferredFreeFrame);

    // Written out once every row is in
    delete m_Trace;

#ifdef Q_OS_WIN32
    if (m_WaitTimer != nullptr) {
        CloseHandle((HANDLE)m_WaitTimer);
    }
#endif
}

void Pacer::renderOnMainThread()
{
    // Ignore this call for renderers that work on a dedicated render thread,
    // and when the cadence thread is rendering for itself
    if (m_RenderThread != nullptr || m_CadenceThread != nullptr) {
        return;
    }

    m_FrameQueueLock.lock();

    if (!m_RenderQueue.isEmpty()) {
        AVFrame* frame = m_RenderQueue.dequeue();
        m_RedrawRequested = false;
        m_FrameQueueLock.unlock();

        renderFrame(frame, frame->pkt_dts);
    }
    else if (m_RedrawRequested) {
        // Drawn now rather than waiting for a new frame, which would take another event
        m_RedrawRequested = false;
        m_FrameQueueLock.unlock();

        redrawLastFrame();
    }
    else {
        m_FrameQueueLock.unlock();
    }
}

int Pacer::vsyncThread(void *context)
{
    Pacer* me = reinterpret_cast<Pacer*>(context);

#if SDL_VERSION_ATLEAST(2, 0, 9)
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
#else
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
#endif

    bool async = me->m_VsyncSource->isAsync();
    while (!me->m_Stopping) {
        if (async) {
            // Wait for the VSync source to invoke signalVsync() or 100ms to elapse
            me->m_FrameQueueLock.lock();
            me->m_VsyncSignalled.wait(&me->m_FrameQueueLock, 100);
            me->m_FrameQueueLock.unlock();
        }
        else {
            // Let the VSync source wait in the context of our thread
            me->m_VsyncSource->waitForVsync();
        }

        if (me->m_Stopping) {
            break;
        }

        me->handleVsync(1000 / me->m_DisplayFps);
    }

    return 0;
}

int Pacer::renderThread(void* context)
{
    Pacer* me = reinterpret_cast<Pacer*>(context);

    if (SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH) < 0) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Unable to set render thread to high priority: %s",
                    SDL_GetError());
    }

    while (!me->m_Stopping) {
        // Wait for the renderer to be ready for the next frame
        me->m_VsyncRenderer->waitToRender();

        // Acquire the frame queue lock to protect the queue and
        // the not empty condition
        me->m_FrameQueueLock.lock();

        // Wait for a frame to be ready to render, or for a redraw to come due
        bool redraw = me->waitForFrameOrRedraw(me->m_RenderQueueNotEmpty, me->m_RenderQueue);

        if (me->m_Stopping) {
            // Exit this thread
            me->m_FrameQueueLock.unlock();
            break;
        }

        if (redraw) {
            me->m_FrameQueueLock.unlock();
            me->redrawLastFrame();
            continue;
        }

        AVFrame* frame = me->m_RenderQueue.dequeue();
        me->m_RedrawRequested = false;
        me->m_FrameQueueLock.unlock();

        me->renderFrame(frame, frame->pkt_dts);
    }

    // Notify the renderer that it is being destroyed soon
    // NB: This must happen on the same thread that calls renderFrame().
    me->m_VsyncRenderer->cleanupRenderContext();

    return 0;
}

void Pacer::enqueueFrameForRenderingAndUnlock(AVFrame *frame)
{
    dropFrameForEnqueue(m_RenderQueue);
    m_RenderQueue.enqueue(frame);

    m_FrameQueueLock.unlock();

    if (m_RenderThread != nullptr) {
        m_RenderQueueNotEmpty.wakeOne();
    }
    else {
        SDL_Event event;

        // For main thread rendering, we'll push an event to trigger a callback
        event.type = SDL_USEREVENT;
        event.user.code = SDL_CODE_FRAME_READY;
        SDL_PushEvent(&event);
    }
}

// Called in an arbitrary thread by the IVsyncSource on V-sync
// or an event synchronized with V-sync
void Pacer::handleVsync(int timeUntilNextVsyncMillis)
{
    // Make sure initialize() has been called
    SDL_assert(m_MaxVideoFps != 0);

    m_FrameQueueLock.lock();

    // If the queue length history entries are large, be strict
    // about dropping excess frames.
    int frameDropTarget = 1;

    // If we may get more frames per second than we can display, use
    // frame history to drop frames only if consistently above the
    // one queued frame mark.
    if (m_MaxVideoFps >= m_DisplayFps) {
        for (int queueHistoryEntry : std::as_const(m_PacingQueueHistory)) {
            if (queueHistoryEntry <= 1) {
                // Be lenient as long as the queue length
                // resolves before the end of frame history
                frameDropTarget = 3;
                break;
            }
        }

        // Keep a rolling 500 ms window of pacing queue history
        if (m_PacingQueueHistory.count() == m_DisplayFps / 2) {
            m_PacingQueueHistory.dequeue();
        }

        m_PacingQueueHistory.enqueue(m_PacingQueue.count());
    }

    // Catch up if we're several frames ahead
    while (m_PacingQueue.count() > frameDropTarget) {
        AVFrame* frame = m_PacingQueue.dequeue();

        // Drop the lock while we call av_frame_free()
        m_FrameQueueLock.unlock();
        m_VideoStats->pacerDroppedFrames++;
        av_frame_free(&frame);
        m_FrameQueueLock.lock();
    }

    if (m_PacingQueue.isEmpty()) {
        // Wait for a frame to arrive or our V-sync timeout to expire
        if (!m_PacingQueueNotEmpty.wait(&m_FrameQueueLock, SDL_max(timeUntilNextVsyncMillis, TIMER_SLACK_MS) - TIMER_SLACK_MS)) {
            // Wait timed out - unlock and bail
            m_FrameQueueLock.unlock();
            return;
        }

        if (m_Stopping) {
            m_FrameQueueLock.unlock();
            return;
        }
    }

    // Place the first frame on the render queue
    enqueueFrameForRenderingAndUnlock(m_PacingQueue.dequeue());
}

bool Pacer::initialize(PDECODER_PARAMETERS params, bool enablePacing)
{
    SDL_Window* window = params->window;

    m_MaxVideoFps = params->frameRate;
    m_DisplayFps = StreamUtils::getDisplayRefreshRate(window);
    m_RendererAttributes = m_VsyncRenderer->getRendererAttributes();

    // Follow the host's cadence where the renderer can time its own presents (D3D11VA,
    // and the Vulkan renderer outside macOS), which it only reports when frame pacing
    // was asked for, in a window or full screen. Pacing a renderer forces on without
    // that, and other renderers, keep the V-blank pacer below. ML_PACING_CADENCE=0 uses
    // the V-blank pacer everywhere; the renderers' initialize() checks it as well.
    bool cadenceAllowed = !(qEnvironmentVariableIsSet("ML_PACING_CADENCE") && qEnvironmentVariableIntValue("ML_PACING_CADENCE") == 0);

    if (enablePacing && cadenceAllowed &&
            m_VsyncRenderer->isRenderThreadSupported() && m_VsyncRenderer->supportsCadencePacing()) {
        // What the user chose, which the environment variables below override
        m_SmoothGain = qBound(1, params->pacingSmoothingPercent, 100) / 100.0;
        m_TrackerEnabled = m_SmoothGain < 1.0;
        m_ArrivalPercentile = qBound(50, params->pacingArrivalPercentile, 100);
        m_NoTearFraction = qBound(0, params->pacingTearPercent, 100) / 100.0;

        setPyrowaveLateFrames(params->pyrowaveLateFrames);

        if (qEnvironmentVariableIsSet("ML_PACING_SMOOTH")) {
            m_SmoothGain = qBound(1, qEnvironmentVariableIntValue("ML_PACING_SMOOTH"), 100) / 100.0;
            m_TrackerEnabled = m_SmoothGain < 1.0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_SMOOTH_MAX_US")) {
            m_SmoothMaxUs = qBound(0, qEnvironmentVariableIntValue("ML_PACING_SMOOTH_MAX_US"), 100000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_TRACKER")) {
            m_TrackerEnabled = qEnvironmentVariableIntValue("ML_PACING_TRACKER") != 0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_TRACKER_ALPHA")) {
            m_TrackerAlpha = qBound(1, qEnvironmentVariableIntValue("ML_PACING_TRACKER_ALPHA"), 100) / 100.0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_TRACKER_BETA")) {
            m_TrackerBeta = qBound(0, qEnvironmentVariableIntValue("ML_PACING_TRACKER_BETA"), 100) / 100.0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_TRACKER_RESYNC_US")) {
            m_TrackerResyncUs = qBound(0, qEnvironmentVariableIntValue("ML_PACING_TRACKER_RESYNC_US"), 100000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_PERCENTILE")) {
            m_ArrivalPercentile = qBound(50, qEnvironmentVariableIntValue("ML_PACING_PERCENTILE"), 100);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_DRAW_MARGIN_US")) {
            m_DrawMarginUs = qBound(0, qEnvironmentVariableIntValue("ML_PACING_DRAW_MARGIN_US"), 20000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_SPIN_US")) {
            m_SpinUs = qBound(0, qEnvironmentVariableIntValue("ML_PACING_SPIN_US"), 20000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_HOST_STEPS")) {
            m_HostStepsEnabled = qEnvironmentVariableIntValue("ML_PACING_HOST_STEPS") != 0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_QUEUE_DRAIN")) {
            m_QueueDrainEnabled = qEnvironmentVariableIntValue("ML_PACING_QUEUE_DRAIN") != 0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_TEAR_GUARD_US")) {
            m_TearGuardUs = qBound(0, qEnvironmentVariableIntValue("ML_PACING_TEAR_GUARD_US"), 20000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_NO_TEAR_PCT")) {
            m_NoTearFraction = qBound(10, qEnvironmentVariableIntValue("ML_PACING_NO_TEAR_PCT"), 1000) / 100.0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_PARTIAL")) {
            m_PartialEnabled = qEnvironmentVariableIntValue("ML_PACING_PARTIAL") != 0;
        }
        if (qEnvironmentVariableIsSet("ML_PACING_PARTIAL_MIN_PCT")) {
            m_PartialMinPercent = qBound(0, qEnvironmentVariableIntValue("ML_PACING_PARTIAL_MIN_PCT"), 100);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_PARTIAL_MARGIN_US")) {
            m_PartialMarginUs = qBound(-20000, qEnvironmentVariableIntValue("ML_PACING_PARTIAL_MARGIN_US"), 20000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_PARTIAL_GRACE_US")) {
            m_PartialGraceUs = qBound(0, qEnvironmentVariableIntValue("ML_PACING_PARTIAL_GRACE_US"), 20000);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_PARTIAL_GRACE_PCT")) {
            m_PartialGraceMinPercent = qBound(0, qEnvironmentVariableIntValue("ML_PACING_PARTIAL_GRACE_PCT"), 100);
        }
        if (qEnvironmentVariableIsSet("ML_PACING_DRAW_AHEAD")) {
            m_DrawAheadEnabled = qEnvironmentVariableIntValue("ML_PACING_DRAW_AHEAD") != 0;
        }

        m_LearnFramesLeft = qMax(CADENCE_MIN_LEARN_FRAMES, m_MaxVideoFps);

        // A renderer that can't tear presents every frame without it
        m_CanTear = m_VsyncRenderer->supportsPresentTearing();
        m_Tearing = m_CanTear;

#ifdef Q_OS_WIN32
        m_WaitTimer = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);
        m_WaitTimerHighRes = m_WaitTimer != nullptr;
        if (m_WaitTimer == nullptr) {
            m_WaitTimer = CreateWaitableTimerW(nullptr, FALSE, nullptr);
        }
#else
        // nanosleep() is precise to within the thread's timer slack, which the cadence
        // thread lowers on Linux
        m_WaitTimerHighRes = true;
#endif

        QString smoothing = m_TrackerEnabled ?
                    QString("tracker alpha %1% beta %2% restarting past %3 us")
                        .arg((int)std::lround(m_TrackerAlpha * 100))
                        .arg((int)std::lround(m_TrackerBeta * 100))
                        .arg((int)m_TrackerResyncUs) :
                    QString("smoothing gain %1% on errors up to %2 us")
                        .arg((int)std::lround(m_SmoothGain * 100))
                        .arg((int)m_SmoothMaxUs);
        QString settings = QString("%1, arrival percentile %2, "
                                   "no tearing from %3% of the refresh rate, %4 wait timer, host timestamp steps %5, %6 us drawing margin, %7 us spin, display queue drain %8, %9 us tear guard, "
                                   "late frames cut short %10, %11")
                .arg(smoothing)
                .arg(m_ArrivalPercentile.load())
                .arg((int)std::lround(m_NoTearFraction * 100))
                .arg(m_WaitTimerHighRes ? "high resolution" : "standard")
                .arg(m_HostStepsEnabled ? "handled" : "ignored")
                .arg((int)m_DrawMarginUs)
                .arg(m_WaitTimerHighRes ? m_SpinUs : qMax(m_SpinUs, CADENCE_SPIN_LOW_RES_US))
                .arg(m_QueueDrainEnabled ? "on" : "off")
                .arg(m_TearGuardUs)
                .arg(m_PartialEnabled ?
                         QString("with %1% of their packets in, %2 us margin, %3 us grace from %4% in")
                             .arg(m_PartialMinPercent.load()).arg(m_PartialMarginUs)
                             .arg(m_PartialGraceUs).arg(m_PartialGraceMinPercent) :
                         QString("off"))
                .arg(!m_DrawAheadEnabled ? "drawing after the decode" :
                     m_VsyncRenderer->canPrepareBeforeDecode() ? "drawing ahead of the decode" :
                                                                 "drawing after the decode (renderer can't draw ahead)");

        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Frame pacing: following the host's cadence, %d FPS stream on a %d Hz display (%s)",
                    m_MaxVideoFps, m_DisplayFps, qPrintable(settings));

        m_Trace = PacerTrace::startIfRequested(m_DisplayFps, m_MaxVideoFps, settings);

        m_CadenceThread = SDL_CreateThread(Pacer::cadenceThread, "PacerCadence", this);
        if (m_CadenceThread == nullptr) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "Unable to create frame pacing thread: %s",
                         SDL_GetError());
            return false;
        }

        return true;
    }

    if (enablePacing) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Frame pacing: target %d Hz with %d FPS stream",
                    m_DisplayFps, m_MaxVideoFps);

        SDL_SysWMinfo info;
        SDL_VERSION(&info.version);
        if (!SDL_GetWindowWMInfo(window, &info)) {
            SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                         "SDL_GetWindowWMInfo() failed: %s",
                         SDL_GetError());
            return false;
        }

        switch (info.subsystem) {
    #ifdef Q_OS_WIN32
        case SDL_SYSWM_WINDOWS:
            m_VsyncSource = new DxVsyncSource(this);
            break;
    #endif

    #if defined(SDL_VIDEO_DRIVER_WAYLAND) && defined(HAS_WAYLAND)
        case SDL_SYSWM_WAYLAND:
            m_VsyncSource = new WaylandVsyncSource(this);
            break;
    #endif

        default:
            // Platforms without a VsyncSource will just render frames
            // immediately like they used to.
            break;
        }

        SDL_assert(m_VsyncSource != nullptr || !(m_RendererAttributes & RENDERER_ATTRIBUTE_FORCE_PACING));

        if (m_VsyncSource != nullptr && !m_VsyncSource->initialize(window, m_DisplayFps)) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "Vsync source failed to initialize. Frame pacing will not be available!");
            delete m_VsyncSource;
            m_VsyncSource = nullptr;
        }
    }
    else {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Frame pacing disabled: target %d Hz with %d FPS stream",
                    m_DisplayFps, m_MaxVideoFps);
    }

    if (m_VsyncSource != nullptr) {
        m_VsyncThread = SDL_CreateThread(Pacer::vsyncThread, "PacerVsync", this);
    }

    if (m_VsyncRenderer->isRenderThreadSupported()) {
        m_RenderThread = SDL_CreateThread(Pacer::renderThread, "PacerRender", this);
    }

    return true;
}

void Pacer::requestRedraw()
{
    m_FrameQueueLock.lock();
    if (!m_RedrawRequested) {
        m_RedrawRequested = true;

        // A new frame would show the change anyway, so this gives the host a couple of
        // frame intervals to send one before drawing the last frame again
        m_RedrawDueUs = (int64_t)LiGetMicroseconds() + 2 * 1000000 / qMax(m_MaxVideoFps, 1);
    }
    m_FrameQueueLock.unlock();

    // Whichever thread renders waits for its queue (see waitForFrameOrRedraw()). Only the
    // cadence thread waits on the pacing queue's condition untimed; the V-sync thread's timed
    // wait on it is left alone.
    if (m_CadenceThread != nullptr) {
        m_PacingQueueNotEmpty.wakeAll();
    }
    else if (m_RenderThread != nullptr) {
        m_RenderQueueNotEmpty.wakeAll();
    }
    else {
        SDL_Event event;
        event.type = SDL_USEREVENT;
        event.user.code = SDL_CODE_FRAME_READY;
        SDL_PushEvent(&event);
    }
}

// Called with m_FrameQueueLock held, which it keeps. Waits for a frame in the queue, or
// for a requested redraw to come due with no frame to draw. True for the redraw, false
// for a frame or for stopping.
bool Pacer::waitForFrameOrRedraw(QWaitCondition& queueNotEmpty, const QQueue<AVFrame*>& queue)
{
    while (!m_Stopping && queue.isEmpty()) {
        if (!m_RedrawRequested) {
            queueNotEmpty.wait(&m_FrameQueueLock);
            continue;
        }

        int64_t remainingUs = m_RedrawDueUs - (int64_t)LiGetMicroseconds();
        if (remainingUs <= 0) {
            m_RedrawRequested = false;
            return true;
        }

        queueNotEmpty.wait(&m_FrameQueueLock, (unsigned long)((remainingUs + 999) / 1000));
    }

    return false;
}

// Draws and presents the last frame again, on the thread that renders. It's still held (see
// finishFrame()), so its surface is intact. Not counted in the statistics or the trace.
void Pacer::redrawLastFrame()
{
    if (m_DeferredFreeFrame != nullptr) {
        m_VsyncRenderer->renderFrame(m_DeferredFreeFrame);
    }
}

void Pacer::setArrivalPercentile(int percentile)
{
    m_ArrivalPercentile = qBound(50, percentile, 100);
}

// The PyroWave late frames setting: Off never cuts, and Smoother cuts frames with less of
// them in, showing more blurred frames rather than holding one on screen. Set as the pacer
// starts, before ML_PACING_PARTIAL and ML_PACING_PARTIAL_MIN_PCT, and again from the
// overlay menu, which wins over them.
void Pacer::setPyrowaveLateFrames(int lateFrames)
{
    m_PartialEnabled = lateFrames != StreamingPreferences::PLF_OFF;
    m_PartialMinPercent = lateFrames == StreamingPreferences::PLF_SMOOTHER ?
                              CADENCE_PARTIAL_SMOOTHER_MIN_PERCENT : CADENCE_PARTIAL_MIN_PERCENT;
}

void Pacer::recordCutFrameTail(int64_t hostUs, int64_t completeUs)
{
    if (m_Trace != nullptr) {
        m_Trace->recordCutFrameTail(hostUs, completeUs);
    }
}

void Pacer::signalVsync()
{
    m_VsyncSignalled.wakeOne();
}

// Draws and presents a frame in one call. handedOverUs is when the decoder handed it over.
void Pacer::renderFrame(AVFrame* frame, int64_t handedOverUs)
{
    int64_t renderStartUs = (int64_t)LiGetMicroseconds();

    m_VsyncRenderer->renderFrame(frame);

    int64_t presentUs = (int64_t)LiGetMicroseconds();
    finishFrame(frame, handedOverUs, renderStartUs, renderStartUs, renderStartUs, presentUs);
}

// Counts a rendered frame, then releases the one before it and trims the render queue.
// handedOverUs is when the decoder handed it over. It was drawn from renderStartUs to
// drawEndUs, and presented by a Present() call from presentStartUs that returned at
// presentUs. A renderer that draws and presents in one call has all three starts the same.
void Pacer::finishFrame(AVFrame* frame, int64_t handedOverUs, int64_t renderStartUs, int64_t drawEndUs,
                        int64_t presentStartUs, int64_t presentUs)
{
    m_VideoStats->renderedFrames++;

    // Its statistics run to when the GPU finished drawing it, which without frame pacing
    // can be well after Present() returned, so they are counted once that is known. See
    // countFrameStats().
    PACER_PENDING_STATS stats = {};
    GPU_MARK drawMark;
    stats.drawTicket = m_DrawTimer->track(frame, m_VsyncRenderer->markDrawEnd(&drawMark) ? &drawMark : nullptr);
    stats.decodeTicket = m_DecodeTimer != nullptr ? m_DecodeTimer->ticketFor(frame) : 0;
    stats.handedOverUs = handedOverUs;
    if (ML_FRAME_RECEIVE_TIMING(frame) != 0) {
        stats.firstPacketUs = ML_FRAME_FIRST_PACKET_US(frame);
        stats.lastPacketUs = ML_FRAME_LAST_PACKET_US(frame);
    }
    stats.renderStartUs = renderStartUs;
    stats.drawEndUs = drawEndUs;
    stats.presentStartUs = presentStartUs;
    stats.presentUs = presentUs;
    stats.hostUs = frame->pts;
    stats.hostLatency = ML_FRAME_HOST_LATENCY(frame);

    m_PendingStats.enqueue(stats);
    countPendingStats();

    // Wait until after next frame to free this one to ensure the GPU
    // doesn't stall or read garbage if the backing buffer gets returned
    // to the pool and the decoder tries to write a new frame into it
    std::swap(frame, m_DeferredFreeFrame);
    av_frame_free(&frame);

    // Drop frames if we have too many queued up for a while
    m_FrameQueueLock.lock();

    int frameDropTarget;

    if (m_RendererAttributes & RENDERER_ATTRIBUTE_NO_BUFFERING) {
        // Renderers that don't buffer any frames but don't support waitToRender() need us to buffer
        // an extra frame to ensure they don't starve while waiting to present.
        frameDropTarget = 1;
    }
    else {
        frameDropTarget = 0;
        for (int queueHistoryEntry : std::as_const(m_RenderQueueHistory)) {
            if (queueHistoryEntry == 0) {
                // Be lenient as long as the queue length
                // resolves before the end of frame history
                frameDropTarget = 2;
                break;
            }
        }

        // Keep a rolling 500 ms window of render queue history
        if (m_RenderQueueHistory.count() == m_MaxVideoFps / 2) {
            m_RenderQueueHistory.dequeue();
        }

        m_RenderQueueHistory.enqueue(m_RenderQueue.count());
    }

    // Catch up if we're several frames ahead
    while (m_RenderQueue.count() > frameDropTarget) {
        AVFrame* frame = m_RenderQueue.dequeue();

        // Drop the lock while we call av_frame_free()
        m_FrameQueueLock.unlock();
        m_VideoStats->pacerDroppedFrames++;
        av_frame_free(&frame);
        m_FrameQueueLock.lock();
    }

    m_FrameQueueLock.unlock();
}

// Counts the frames waiting for their statistics whose GPU times are known, in the order
// they were presented. Never waits: a frame the GPU hasn't finished, or whose times
// haven't been noted yet, waits for a later call.
void Pacer::countPendingStats()
{
    while (!m_PendingStats.isEmpty()) {
        const PACER_PENDING_STATS& stats = m_PendingStats.head();

        int64_t gpuDecodedUs = stats.decodeTicket != 0 ? m_DecodeTimer->noteUs(stats.decodeTicket) : -1;
        int64_t gpuDrawnUs = stats.drawTicket != 0 ? m_DrawTimer->noteUs(stats.drawTicket) : -1;

        if ((gpuDecodedUs == 0 || gpuDrawnUs == 0) && m_PendingStats.size() <= PACER_MAX_PENDING_STATS) {
            break;
        }

        countFrameStats(m_PendingStats.dequeue(), gpuDecodedUs, gpuDrawnUs);
    }
}

// Counts a presented frame's statistics. gpuDecodedUs and gpuDrawnUs are when the GPU
// finished decoding and drawing it, or 0 or less where that isn't known.
//
// The frame's time ends when it was both presented and drawn: when Present() returned,
// or the GPU finished drawing it if that was later. With frame pacing the pacer waits
// for the drawing before Present(); without it Present() returns as soon as the drawing
// is submitted, before the GPU has decoded the frame, let alone drawn it.
void Pacer::countFrameStats(const PACER_PENDING_STATS& stats, int64_t gpuDecodedUs, int64_t gpuDrawnUs)
{
    int64_t endUs = qMax(stats.presentUs, gpuDrawnUs);

    // The frame's capture on our clock, through the clock sync. A frame without a host
    // latency has no capture time of its own (the host repeated a frame), and one more than
    // a second before its end means the sync must be wrong.
    uint64_t captureUs = 0;
    bool haveCapture = stats.hostLatency != 0 && stats.hostUs != 0 &&
                       LiGetHostTimeOnLocalClock((uint64_t)stats.hostUs, &captureUs) &&
                       endUs - (int64_t)captureUs >= 0 && endUs - (int64_t)captureUs < 1000000;

    // The frame's time on the client, in four parts. With the host's latency they add up to
    // capture to present:
    // - Receiving, from when the host was done with the frame to its last packet, so the
    //   one-way network transit and the time on the wire after the host finished. The
    //   host's latency runs to when the whole frame was encoded, and a host that sends a
    //   frame in parts while it encodes has sent most of it by then, so that sending is
    //   counted once, in the host's latency. Where the host's finish can't be put on our
    //   clock (no clock sync), from the frame's first packet to its last instead.
    // - Decoding, from its last packet until the decoder had handed it over and, where
    //   the GPU decodes it, the GPU had finished. A hardware decoder hands frames over
    //   once their decode is submitted, so the GPU's part can take far longer.
    // - Rendering, the drawing and Present() call after that, and the GPU finishing the
    //   drawing after Present() returned. Drawing started ahead of the decode spends the
    //   time before it waiting on the GPU for the decode.
    // - Queueing, the rest: waiting in the pacer's queues, and for the time to draw or
    //   present the frame
    if (stats.firstPacketUs != 0) {
        int64_t decodedUs = stats.handedOverUs;
        if (gpuDecodedUs > 0) {
            decodedUs = qMax(decodedUs, gpuDecodedUs);
        }
        decodedUs = qBound(stats.lastPacketUs, decodedUs, endUs);

        auto afterDecodeUs = [decodedUs](int64_t fromUs, int64_t toUs) {
            return qMax<int64_t>(0, toUs - qMax(fromUs, decodedUs));
        };
        int64_t renderUs = afterDecodeUs(stats.renderStartUs, stats.drawEndUs) + afterDecodeUs(stats.presentStartUs, endUs);

        // For a frame sent in parts the host's latency is an estimate, which can put its
        // finish after the last packet. Nothing was left to receive then.
        int64_t receiveFromUs = haveCapture ? (int64_t)captureUs + (int64_t)stats.hostLatency * 100 : stats.firstPacketUs;
        int64_t receiveUs = qMax<int64_t>(0, stats.lastPacketUs - receiveFromUs);

        m_VideoStats->totalReassemblyTimeUs += (uint64_t)receiveUs;
        m_VideoStats->totalDecodeTimeUs += (uint64_t)(decodedUs - stats.lastPacketUs);
        m_VideoStats->totalRenderTimeUs += (uint64_t)renderUs;
        m_VideoStats->totalPacerTimeUs += (uint64_t)(endUs - decodedUs - renderUs);
        m_VideoStats->framesWithClientLatency++;
        if (haveCapture) {
            m_VideoStats->framesReceivedAfterHost++;
        }
    }

    // Capture to present. A frame without a host latency is left out either way.
    if (haveCapture) {
        // With clock sync, measured directly
        m_VideoStats->totalCaptureToPresentUs += (uint64_t)(endUs - (int64_t)captureUs);
        m_VideoStats->framesWithCaptureToPresent++;
    }
    else if (stats.hostLatency != 0 && stats.firstPacketUs != 0) {
        // Without it, less the network transit, which nothing measures per frame. The host
        // part is on the host's clock and the rest on ours, so each is exact on its own and
        // they add without needing the clocks to agree.
        uint64_t hostUs = (uint64_t)stats.hostLatency * 100;
        uint64_t clientUs = (uint64_t)qMax<int64_t>(0, endUs - stats.firstPacketUs);

        m_VideoStats->totalCaptureToPresentUs += hostUs + clientUs;
        m_VideoStats->framesWithCaptureToPresent++;
        m_VideoStats->framesWithoutNetworkTransit++;
    }
}

void Pacer::dropFrameForEnqueue(QQueue<AVFrame*>& queue)
{
    SDL_assert(queue.size() <= MAX_QUEUED_FRAMES);
    if (queue.size() == MAX_QUEUED_FRAMES) {
        AVFrame* frame = queue.dequeue();
        av_frame_free(&frame);

        // Only the cadence thread reads this, under the same lock
        m_EvictedFrames++;
    }
}

void Pacer::submitFrame(AVFrame* frame)
{
    // Make sure initialize() has been called
    SDL_assert(m_MaxVideoFps != 0);

    // Queue the frame and possibly wake up the render thread
    m_FrameQueueLock.lock();
    if (m_VsyncSource != nullptr || m_CadenceThread != nullptr) {
        dropFrameForEnqueue(m_PacingQueue);
        m_PacingQueue.enqueue(frame);
        m_FrameQueueLock.unlock();
        m_PacingQueueNotEmpty.wakeOne();
    }
    else {
        enqueueFrameForRenderingAndUnlock(frame);
    }
}

// Takes frames in order, waits until each one is due, then draws and presents it
// from this thread, so nothing sits between the wait ending and the present.
int Pacer::cadenceThread(void* context)
{
    Pacer* me = reinterpret_cast<Pacer*>(context);

#if SDL_VERSION_ATLEAST(2, 0, 9)
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_TIME_CRITICAL);
#else
    SDL_SetThreadPriority(SDL_THREAD_PRIORITY_HIGH);
#endif

#ifdef Q_OS_LINUX
    // Sleeps on Linux can end up to the timer slack late, 50 us by default for a
    // normal thread. Applies to this thread only.
    prctl(PR_SET_TIMERSLACK, 1UL, 0, 0, 0);
#endif

    while (!me->m_Stopping) {
        me->m_FrameQueueLock.lock();

        bool redraw = me->waitForFrameOrRedraw(me->m_PacingQueueNotEmpty, me->m_PacingQueue);

        if (me->m_Stopping) {
            me->m_FrameQueueLock.unlock();
            break;
        }

        if (redraw) {
            me->m_FrameQueueLock.unlock();
            me->redrawLastFrame();
            continue;
        }

        AVFrame* frame = me->m_PacingQueue.dequeue();
        me->m_RedrawRequested = false;
        int waiting = me->m_PacingQueue.count();
        me->m_DroppedSinceRow += me->m_EvictedFrames;
        me->m_EvictedFrames = 0;
        me->m_FrameQueueLock.unlock();

        // Two frames already waiting behind this one means we have fallen behind the
        // host, and showing it would only keep us there. Decided before waiting for the
        // frame to decode: a frame about to be dropped is not worth waiting for, and
        // waiting for each one kept a slow decoder falling further behind. With decodes
        // taking about 9 ms at 120 FPS, 7 of 36 drops in one session threw away 4-8
        // frames at once as the queue overflowed behind those waits.
        if (waiting >= 2) {
            me->m_VideoStats->pacerDroppedFrames++;
            me->m_DroppedSinceRow++;
            me->m_FrameIndex++;
            av_frame_free(&frame);
            continue;
        }

        PACER_TRACE_ROW row = {};
        row.dequeueUs = (int64_t)LiGetMicroseconds();

        // When the frame's packets arrived and when the decoder handed it over, before
        // waiting for the decode below moves its arrival
        row.decodedUs = frame->pkt_dts;
        if (ML_FRAME_RECEIVE_TIMING(frame) != 0) {
            row.firstPacketUs = ML_FRAME_FIRST_PACKET_US(frame);
            row.lastPacketUs = ML_FRAME_LAST_PACKET_US(frame);
        }
        row.partial = (uint8_t)ML_FRAME_PARTIAL_KIND(frame);
        row.partialPercent = (uint8_t)ML_FRAME_PARTIAL_PERCENT(frame);
        row.frameBytes = ML_FRAME_BYTES(frame);

        // The frame's capture on our clock, as the statistics' capture to present uses it
        // (see countFrameStats()), so a trace can be lined up with the host's own times
        uint64_t captureLocalUs;
        if (ML_FRAME_HOST_LATENCY(frame) != 0 && frame->pts != 0 &&
                LiGetHostTimeOnLocalClock((uint64_t)frame->pts, &captureLocalUs)) {
            row.captureLocalUs = (int64_t)captureLocalUs;
        }

        // Moves the frame's arrival to now. The packet times are kept relative to the
        // arrival, so they move with it.
        auto arriveNow = [frame]() {
            int64_t nowUs = (int64_t)LiGetMicroseconds();

            if (ML_FRAME_RECEIVE_TIMING(frame) != 0) {
                uint64_t timing = (uint64_t)ML_FRAME_RECEIVE_TIMING(frame);
                uint64_t movedUs = (uint64_t)qMax<int64_t>(0, nowUs - frame->pkt_dts);
                uint64_t sinceFirstUs = qMin<uint64_t>((timing >> 32) + movedUs, UINT32_MAX);
                uint64_t sinceLastUs = qMin<uint64_t>((timing & 0xFFFFFFFF) + movedUs, UINT32_MAX);
                ML_FRAME_RECEIVE_TIMING(frame) = (int64_t)(sinceFirstUs << 32 | sinceLastUs);
            }

            frame->pkt_dts = nowUs;
        };

        // Draw the frame now, with the drawing waiting on the GPU for the decode, and
        // count it as arriving once the GPU has finished both. Only the Present() call
        // is then scheduled.
        //
        // Waiting for the decode on the CPU and only then drawing costs the drawing, and
        // the wait to start it, after every decode. On a Radeon 760M at 120 FPS, with the
        // GPU finishing decodes 10.6 ms after the decoder handed frames over, frames were
        // presented 4.5 ms after their decode finished, 2.9 ms of it drawing. With one
        // device, the drawing queued behind the decode and frames were presented 4.4 ms
        // sooner, but drawing then took as long as the rest of the decode, which the pacer
        // could not foresee: 44% of frames were presented over 1 ms late.
        //
        // Not where the frame is about to be skipped to clear the display's queue, which
        // must not be drawn into the back buffer. ML_PACING_DRAW_AHEAD=0 turns this off.
        if (me->m_DrawAheadEnabled && !me->m_DrainNext && me->m_VsyncRenderer->canPrepareBeforeDecode()) {
            row.renderStartUs = (int64_t)LiGetMicroseconds();
            row.drawDueUs = row.renderStartUs;

            if (me->m_VsyncRenderer->prepareFrame(frame)) {
                row.drawnAhead = 1;
                row.drawEndUs = (int64_t)LiGetMicroseconds();
                arriveNow();
            }
        }

        // Otherwise wait for the GPU to finish decoding the frame, and count it as
        // arriving once it has, so it is scheduled from when it can actually be drawn.
        // Only a wait that blocked moves the arrival: a frame that finished decoding
        // while it queued arrived when the decoder handed it over.
        if (!row.drawnAhead && me->m_VsyncRenderer->waitForDecode(frame)) {
            arriveNow();
        }

        // When the GPU finished decoding the frame, and how long a frame drawn ahead
        // then waited in the queue behind the frame before it. Drawing ahead starts as
        // the frame is taken, so that wait made its arrival as much later, and the delay
        // must not learn from it (see scheduleFrame()). Where it isn't known when the GPU
        // finished, the frame may still have been decoding while it queued, so nothing is
        // taken out.
        if (me->m_DecodeTimer != nullptr) {
            int64_t nowUs = (int64_t)LiGetMicroseconds();
            int64_t gpuDecodedUs = me->m_DecodeTimer->completionUs(me->m_DecodeTimer->ticketFor(frame), nowUs);
            if (gpuDecodedUs != nowUs) {
                row.gpuDecodedUs = gpuDecodedUs;
            }
        }
        if (row.drawnAhead && row.gpuDecodedUs != 0) {
            row.queuedUs = qMax<int64_t>(0, row.dequeueUs - qMax(row.decodedUs, row.gpuDecodedUs));
        }

        int64_t targetUs = me->scheduleFrame(frame, &row);

        // A frame held up in the display's queue is cleared by skipping one. See
        // presentAt().
        if (me->m_DrainNext) {
            me->m_DrainNext = false;
            me->m_LastDrainUs = (int64_t)LiGetMicroseconds();
            me->m_DrainedSinceRow++;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Frame pacing: a frame kept waiting in the display's queue; skipped one frame to clear it");

            me->m_VideoStats->pacerDroppedFrames++;
            me->m_DroppedSinceRow++;
            av_frame_free(&frame);
            continue;
        }

        if (me->m_CanTear) {
            me->m_VsyncRenderer->setPresentTearing(row.tear != 0);
        }
        me->presentAt(frame, targetUs, &row);

        if (me->m_Trace != nullptr) {
            row.queueDepth = (uint16_t)waiting;
            row.droppedBefore = (uint16_t)qMin<uint32_t>(me->m_DroppedSinceRow, 65535);
            row.drainedBefore = (uint8_t)qMin<uint32_t>(me->m_DrainedSinceRow, 255);
            me->m_Trace->record(row);
        }

        me->m_DroppedSinceRow = 0;
        me->m_DrainedSinceRow = 0;
    }

    // NB: This must happen on the same thread that calls renderFrame().
    me->m_VsyncRenderer->cleanupRenderContext();

    return 0;
}

// Works out when a frame should be presented, and whether it may tear.
//
// The host's capture timestamps carry its cadence. Each one is predicted from the
// tracked interval and corrected only part of the way towards its real value, which
// irons out the host's jitter while still following real changes of pace. The
// smoothed time is mapped onto our clock by a delay just long enough for nearly
// every recent frame to have arrived, so frames go out on the host's rhythm instead
// of the network's. For the first second nothing is paced while this is learned.
//
// Tearing lets a frame reach the display the moment it is presented, which is the
// lowest latency there is. Once the source runs close to the refresh rate the
// display can show every frame without it, so tearing stops there.
int64_t Pacer::scheduleFrame(AVFrame* frame, PPACER_TRACE_ROW row)
{
    int64_t hostUs = frame->pts;
    int64_t arrivalUs = frame->pkt_dts;

    // When the frame would have arrived had it not waited in the queue behind the frame
    // before it, which is what the delay, the time frames take to get ready and host
    // timestamp steps are judged from. Its schedule still can't be earlier than its
    // arrival.
    //
    // With the arrival itself, a frame that waited took the wait into the delay, which
    // held the next frame as long, so it waited too. With the pacing thread busy for
    // nearly a whole frame interval with each frame, the queue then never emptied: one
    // session at 120 FPS started with a backlog that was still draining when the cadence
    // was learned, and every frame after waited 8.6 ms in the queue, 8 ms more capture to
    // present than a session that learned it without one.
    int64_t readyUs = arrivalUs - row->queuedUs;

    row->frame = m_FrameIndex++;
    row->hostUs = hostUs;
    row->arrivalUs = arrivalUs;
    row->targetUs = arrivalUs;
    row->learning = 1;
    row->tear = m_Tearing ? 1 : 0;

    // How long before its target a frame starts drawing: long enough for nearly all
    // recent draws and the Present() call after them. Paced frames are scheduled that
    // much later, so the time a frame needs to draw is not taken out of its schedule.
    // Without it, frames drawing for about 2.8 ms were given about 1.5 ms: 96% of them
    // started drawing as they arrived and were presented when drawing finished, a
    // median 1.4 ms late, and presented intervals varied six times more than the
    // schedule.
    //
    // A frame drawn ahead already has been, so only the Present() call is left.
    m_DrawLeadUs = m_RenderCostUs;
    if (row->drawnAhead) {
        m_DrawLeadUs = m_PresentCostUs;
    }
    else if (m_DrawCostCount > 0) {
        uint32_t costs[PACER_CADENCE_DRAW_SAMPLES];
        std::copy(m_DrawCostsUs, m_DrawCostsUs + m_DrawCostCount, costs);
        uint32_t* percentile = costs + (m_DrawCostCount - 1) * CADENCE_DRAW_PERCENTILE / 100;
        std::nth_element(costs, percentile, costs + m_DrawCostCount);
        m_DrawLeadUs = *percentile + m_PresentCostUs;
    }
    m_DrawLeadUs += m_DrawMarginUs;

    // How long frames take from their last packet to being ready to draw
    if (row->lastPacketUs != 0 && readyUs >= row->lastPacketUs) {
        m_ReadyCostsUs[m_NextReadyCost] = (uint32_t)qMin<int64_t>(readyUs - row->lastPacketUs, UINT32_MAX);
        m_NextReadyCost = (m_NextReadyCost + 1) % PACER_CADENCE_READY_SAMPLES;
        m_ReadyCostCount = qMin(m_ReadyCostCount + 1, PACER_CADENCE_READY_SAMPLES);
    }

    if (hostUs <= 0) {
        // Nothing to pace against
        updatePartialDeadline(hostUs, false);
        return arrivalUs;
    }

    int64_t hostIntervalUs = m_LastHostUs != 0 ? hostUs - m_LastHostUs : 0;
    m_LastHostUs = hostUs;

    if (hostIntervalUs <= 0 || hostIntervalUs > CADENCE_MAX_HOST_GAP_US) {
        // A new timeline, or a break in this one. Learn it again.
        m_SmoothedUs = (double)hostUs;
        m_TransitCount = 0;
        m_NextTransit = 0;
        m_TimelineArrivals = 0;
        m_LearnFramesLeft = qMax(CADENCE_MIN_LEARN_FRAMES, m_MaxVideoFps);
        m_HostStepActive = false;
        m_TrackerOutlier = false;
    }
    else {
        m_HostIntervalsUs[m_NextHostInterval] = hostIntervalUs;
        m_NextHostInterval = (m_NextHostInterval + 1) % PACER_CADENCE_INTERVAL_SAMPLES;
        m_HostIntervalCount = qMin(m_HostIntervalCount + 1, PACER_CADENCE_INTERVAL_SAMPLES);

        if (m_TrackerEnabled) {
            if (m_IntervalUs <= 0) {
                m_IntervalUs = (double)hostIntervalUs;
                m_SmoothedUs = (double)hostUs;
            }
            else {
                double predictedUs = m_SmoothedUs + m_IntervalUs;
                double errorUs = hostUs - predictedUs;

                double resyncUs = m_IntervalUs * CADENCE_RESYNC_INTERVALS;
                if (m_TrackerResyncUs > 0) {
                    resyncUs = qMin(resyncUs, m_TrackerResyncUs);
                }

                if (std::fabs(errorUs) > resyncUs && !m_TrackerOutlier) {
                    // One stamp this far out is taken as an outlier and the prediction
                    // stands. The WGC host sometimes stamps a single frame 4-6 ms off while
                    // its frames keep arriving 10 ms apart; restarting on it showed as a
                    // 13 / 13 / 7 ms hitch, and the stamp after it is back in line.
                    m_TrackerOutlier = true;
                    m_SmoothedUs = predictedUs;
                }
                else if (std::fabs(errorUs) > resyncUs) {
                    // Two in a row are a change of pace or a stall. Restart from this stamp
                    // and the median of the latest intervals: either interval alone could
                    // be the odd one out, and a wrong one restarted again on the next frame.
                    int count = qMin(CADENCE_TRACKER_RESTART_INTERVALS, m_HostIntervalCount);
                    int64_t intervals[CADENCE_TRACKER_RESTART_INTERVALS];
                    for (int i = 0; i < count; i++) {
                        intervals[i] = m_HostIntervalsUs[(m_NextHostInterval - 1 - i + PACER_CADENCE_INTERVAL_SAMPLES) % PACER_CADENCE_INTERVAL_SAMPLES];
                    }
                    int64_t* median = intervals + count / 2;
                    std::nth_element(intervals, median, intervals + count);

                    m_TrackerOutlier = false;
                    m_IntervalUs = (double)*median;
                    m_SmoothedUs = (double)hostUs;
                }
                else {
                    m_TrackerOutlier = false;
                    m_SmoothedUs = predictedUs + errorUs * m_TrackerAlpha;
                    m_IntervalUs = qMax(1.0, m_IntervalUs + errorUs * m_TrackerBeta);
                }
            }
        }
        else {
            // Tracked for prediction. A single long gap is limited so it cannot drag the
            // prediction far, but a real change of pace still comes through in a few frames.
            m_IntervalUs = m_IntervalUs > 0 ?
                        m_IntervalUs + (qBound(m_IntervalUs / 4, (double)hostIntervalUs, m_IntervalUs * 4) - m_IntervalUs) / CADENCE_INTERVAL_EMA_DIVISOR :
                        (double)hostIntervalUs;

            double predictedUs = m_SmoothedUs + m_IntervalUs;
            double errorUs = hostUs - predictedUs;

            double resyncUs = m_IntervalUs * CADENCE_RESYNC_INTERVALS;
            if (m_SmoothMaxUs > 0) {
                resyncUs = qMin(resyncUs, m_SmoothMaxUs);
            }

            if (std::fabs(errorUs) > resyncUs) {
                m_SmoothedUs = (double)hostUs;
            }
            else {
                m_SmoothedUs = predictedUs + errorUs * m_SmoothGain;
            }
        }
    }

    int64_t targetUs = arrivalUs;

    // Is this frame part of a host timestamp step?
    //
    // While a game renders below the stream rate the host sometimes stamps a frame a
    // few milliseconds after the one before, although it arrives a whole game frame
    // later, and keeps stamping the frames after it that much early until one long
    // gap brings the stamps back into line. Paced by their stamps, those frames were
    // released on arrival while their neighbours were held: in a 433 s session that
    // was 150 of the 196 spacing errors over 5 ms, and counting their lateness held
    // the delay up by a frame even at a steady 100 FPS.
    //
    // A step opens when a frame arrives later after the previous one than its stamp
    // says by more than a stream frame interval, and later than its schedule by more
    // than half of one. Its frames are held as long as the last paced frame was, so
    // they keep the arrivals' spacing and the stream's latency, and they are left out
    // of the delay. It closes on the first frame back within half the lateness it
    // opened with, or after CADENCE_HOST_STEP_MAX_US. ML_PACING_HOST_STEPS=0 turns
    // this off.
    bool hostStep = false;

    if (m_HostStepsEnabled && m_LearnFramesLeft == 0 && m_TransitCount > 0 && m_MaxVideoFps > 0) {
        double streamIntervalUs = 1000000.0 / m_MaxVideoFps;
        double latenessUs = readyUs - (m_SmoothedUs + m_DelayUs);
        int64_t arrivalIntervalUs = m_LastArrivalUs != 0 ? readyUs - m_LastArrivalUs : 0;

        if (!m_HostStepActive && hostIntervalUs > 0 &&
                arrivalIntervalUs - hostIntervalUs > streamIntervalUs &&
                latenessUs > streamIntervalUs / 2) {
            m_HostStepActive = true;
            m_HostStepStartUs = readyUs;
            m_HostStepLatenessUs = latenessUs;
        }

        if (m_HostStepActive) {
            if (latenessUs < m_HostStepLatenessUs / 2 ||
                    readyUs - m_HostStepStartUs > CADENCE_HOST_STEP_MAX_US) {
                // Back in line with its stamps, or the offset has lasted long
                // enough to be the timeline now
                m_HostStepActive = false;
            }
            else {
                hostStep = true;
                targetUs = arrivalUs + (int64_t)m_LastPacedHoldUs;
                row->learning = 0;
                row->hostStep = 1;
            }
        }
    }

    m_LastArrivalUs = readyUs;

    if (!hostStep) {
        // The first arrivals of a timeline are dropped from the delay once they have
        // been passed. See CADENCE_STARTUP_ARRIVALS.
        if (m_TimelineArrivals < CADENCE_STARTUP_ARRIVALS) {
            m_TimelineArrivals++;
        }
        else if (m_TimelineArrivals == CADENCE_STARTUP_ARRIVALS) {
            m_TimelineArrivals++;
            m_TransitCount = 0;
            m_NextTransit = 0;
        }

        // How late this frame arrived relative to its smoothed host time, and how long
        // frames have to wait for nearly all of the recent ones to have arrived
        m_TransitUs[m_NextTransit] = readyUs - (int64_t)m_SmoothedUs;
        m_NextTransit = (m_NextTransit + 1) % PACER_CADENCE_TRANSIT_SAMPLES;
        m_TransitCount = qMin(m_TransitCount + 1, PACER_CADENCE_TRANSIT_SAMPLES);

        int64_t sorted[PACER_CADENCE_TRANSIT_SAMPLES];
        std::copy(m_TransitUs, m_TransitUs + m_TransitCount, sorted);
        int64_t* percentile = sorted + (m_TransitCount - 1) * m_ArrivalPercentile / 100;
        std::nth_element(sorted, percentile, sorted + m_TransitCount);
        int64_t fastestUs = *std::min_element(sorted, sorted + m_TransitCount);

        double wantedDelayUs = (double)*percentile + CADENCE_DELAY_GUARD_US;
        if (m_IntervalUs > 0) {
            wantedDelayUs = qMin(wantedDelayUs, fastestUs + CADENCE_MAX_HOLD_INTERVALS * m_IntervalUs);
        }

        if (m_LearnFramesLeft > 0) {
            m_LearnFramesLeft--;
            m_DelayUs = wantedDelayUs;
        }
        else {
            double stepUs = wantedDelayUs - m_DelayUs;

            if (stepUs < 0) {
                // A share of the way down, at least the fixed step, never past the target
                stepUs = qMax(qMin(stepUs / CADENCE_DELAY_FALL_DIVISOR, -(double)CADENCE_DELAY_FALL_US), stepUs);
            }
            else {
                stepUs = qMin(stepUs, (double)CADENCE_DELAY_RISE_US);
            }

            m_DelayUs += stepUs;

            // The hold limit binds on the delay itself, so a delay built up while the
            // source was slow cannot outlast the source speeding up
            if (m_IntervalUs > 0) {
                m_DelayUs = qMin(m_DelayUs, fastestUs + CADENCE_MAX_HOLD_INTERVALS * m_IntervalUs);
            }

            targetUs = qMax(arrivalUs, (int64_t)(m_SmoothedUs + m_DelayUs + m_DrawLeadUs));
            m_LastPacedHoldUs = (double)(targetUs - arrivalUs);
            row->learning = 0;
        }
    }

    // Tear below the no-tearing threshold, judged from the median host interval so a
    // single stall cannot flip it, and switched at most once every
    // CADENCE_TEAR_MIN_SWITCH_US
    int64_t medianIntervalUs = 0;
    if (m_HostIntervalCount > 0) {
        int64_t intervals[PACER_CADENCE_INTERVAL_SAMPLES];
        std::copy(m_HostIntervalsUs, m_HostIntervalsUs + m_HostIntervalCount, intervals);
        int64_t* median = intervals + m_HostIntervalCount / 2;
        std::nth_element(intervals, median, intervals + m_HostIntervalCount);
        medianIntervalUs = *median;
    }

    bool tearSwitchAllowed = m_LastTearSwitchUs == 0 ||
            arrivalUs - m_LastTearSwitchUs >= CADENCE_TEAR_MIN_SWITCH_US;

    if (medianIntervalUs > 0 && m_DisplayFps > 0 && tearSwitchAllowed) {
        double sourceFps = 1000000.0 / medianIntervalUs;

        if (m_Tearing && sourceFps >= m_NoTearFraction * m_DisplayFps) {
            m_Tearing = false;
            m_LastTearSwitchUs = arrivalUs;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Frame pacing: source at %.1f FPS on a %d Hz display, presenting without tearing",
                        sourceFps, m_DisplayFps);
        }
        else if (!m_Tearing && m_CanTear && sourceFps < (m_NoTearFraction - CADENCE_TEAR_HYSTERESIS) * m_DisplayFps) {
            m_Tearing = true;
            m_LastTearSwitchUs = arrivalUs;
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                        "Frame pacing: source at %.1f FPS on a %d Hz display, presenting with tearing",
                        sourceFps, m_DisplayFps);
        }
    }

    // Keep a tearing present out of the previous frame's scanout, where it would tear
    // across the picture, holding it no longer than CADENCE_TEAR_GUARD_US.
    if (m_Tearing && m_TearGuardUs > 0 && m_DisplayFps > 0 && m_LastPresentUs != 0) {
        int64_t scanoutEndUs = m_LastPresentUs + 1000000 / m_DisplayFps + CADENCE_TEAR_GUARD_MARGIN_US;

        if (targetUs < scanoutEndUs) {
            targetUs = qMin(scanoutEndUs, targetUs + m_TearGuardUs);
            row->tearGuard = 1;
        }
    }

    row->smoothedUs = (int64_t)m_SmoothedUs;
    row->delayUs = (int64_t)m_DelayUs;
    row->targetUs = targetUs;
    row->intervalUs = (int32_t)qMin<int64_t>(medianIntervalUs, INT32_MAX);
    row->tear = m_Tearing ? 1 : 0;

    updatePartialDeadline(hostUs, !row->learning && !hostStep && !m_HostStepActive);

    return targetUs;
}

// Tells the receive side when the frames after this one are cut short if they are still
// arriving (see CADENCE_PARTIAL_READY_PERCENTILE). A frame is ready to draw on time if
// it arrives by its smoothed host time plus the delay, so its data must be in that much
// earlier than it takes to get ready. The smoothed time is taken to sit as far from the
// host's stamp as this frame's did. Off while the cadence is being learned and during a
// host timestamp step, where frames aren't paced by their stamps.
void Pacer::updatePartialDeadline(int64_t hostUs, bool paced)
{
    // Turned off mid-session too (see setPyrowaveLateFrames()), so a deadline already set
    // is cleared
    if (!m_PartialEnabled || !paced || m_ReadyCostCount < CADENCE_PARTIAL_MIN_SAMPLES) {
        if (m_PartialDeadlineSet) {
            LiSetPartialFrameDeadline(false, 0, 0);
            m_PartialDeadlineSet = false;
        }
        return;
    }

    uint32_t costs[PACER_CADENCE_READY_SAMPLES];
    std::copy(m_ReadyCostsUs, m_ReadyCostsUs + m_ReadyCostCount, costs);
    uint32_t* percentile = costs + (m_ReadyCostCount - 1) * CADENCE_PARTIAL_READY_PERCENTILE / 100;
    std::nth_element(costs, percentile, costs + m_ReadyCostCount);

    int64_t offsetUs = (int64_t)(m_SmoothedUs - (double)hostUs + m_DelayUs) - (int64_t)*percentile - m_PartialMarginUs;

    LiSetPartialFrameGrace(m_PartialGraceUs, m_PartialGraceMinPercent);
    LiSetPartialFrameDeadline(true, offsetUs, m_PartialMinPercent);
    m_PartialDeadlineSet = true;
}

// Draws a frame and presents it so that Present() returns at the target.
//
// Drawing takes a varying time, much of it waiting on the decoder's context lock,
// and drawing and presenting in one call put all of that variation on screen: at
// 90 FPS on a 100 Hz panel, draw time accounted for nearly all of how far Present()
// missed its target, and presented intervals varied more than the host's. Where the
// renderer can separate the two, the frame is drawn ahead with room for a slow draw
// and only the Present() call, which takes a steady fraction of a millisecond, is
// timed. Drawing starts the lead scheduleFrame() worked out before the target.
void Pacer::presentAt(AVFrame* frame, int64_t targetUs, PPACER_TRACE_ROW row)
{
    int64_t presentCostUs = (int64_t)m_PresentCostUs;

    row->presentationMode = -1;

    // A frame drawn ahead (see cadenceThread()) only waits for its Present()
    if (!row->drawnAhead) {
        row->drawDueUs = targetUs - (int64_t)m_DrawLeadUs;
        waitUntilUs(row->drawDueUs);
        row->renderStartUs = (int64_t)LiGetMicroseconds();
    }

    if (row->drawnAhead) {
        // Drawn already
    }
    else if (!m_VsyncRenderer->prepareFrame(frame)) {
        // This renderer only draws and presents together, so start that by what
        // the two usually take
        waitUntilUs(targetUs - (int64_t)m_RenderCostUs);

        row->renderStartUs = (int64_t)LiGetMicroseconds();
        renderFrame(frame, row->decodedUs);
        row->presentUs = (int64_t)LiGetMicroseconds();
        m_LastPresentUs = row->presentUs;
        row->drawEndUs = row->renderStartUs;
        row->presentStartUs = row->renderStartUs;

        m_RenderCostUs += ((row->presentUs - row->renderStartUs) - m_RenderCostUs) / 16;
        return;
    }
    else {
        row->drawEndUs = (int64_t)LiGetMicroseconds();
    }

    waitUntilUs(targetUs - presentCostUs);

    row->presentStartUs = (int64_t)LiGetMicroseconds();
    m_VsyncRenderer->presentPreparedFrame();
    row->presentUs = (int64_t)LiGetMicroseconds();
    m_LastPresentUs = row->presentUs;

    // What the display has done with frames so far, where the renderer reads it back.
    // After the timestamp, so reading it never counts as part of the Present() call.
    PRESENT_FEEDBACK feedback;
    bool haveFeedback = m_VsyncRenderer->getPresentFeedback(&feedback);
    if (haveFeedback) {
        row->presentId = feedback.presentId;
        row->displayedId = feedback.displayedId;
        row->displayedUs = feedback.displayedUs;
        row->displayedRefresh = feedback.displayedRefresh;
        row->syncRefresh = feedback.syncRefresh;
        row->presentationMode = (int8_t)feedback.presentationMode;
    }

    // Is a frame being held up in the display's queue?
    //
    // Presented without tearing, a frame waits for the display's next refresh. When two
    // frames reach the queue within one refresh, one is left waiting behind every
    // present from then on, since at the display's own rate nothing takes it out, and
    // every frame reaches the screen a refresh later than it could. On a 60 Hz laptop
    // panel streaming 60 FPS, the display was two presents behind for a whole session
    // that started that way and one behind for one that didn't, a refresh of latency
    // decided by how the session happened to start. A refresh without a new frame
    // clears it, so a late frame or a host stall does that on its own; if nothing has
    // after CADENCE_DRAIN_BACKLOG_SECONDS, the next frame is skipped.
    // ML_PACING_QUEUE_DRAIN=0 turns this off.
    if (m_QueueDrainEnabled && haveFeedback) {
        bool backlog = !row->tear && !row->learning && feedback.displayedId != 0 &&
                feedback.presentId >= feedback.displayedId + 2;
        m_BacklogFrames = backlog ? m_BacklogFrames + 1 : 0;

        if (m_BacklogFrames >= CADENCE_DRAIN_BACKLOG_SECONDS * qMax(CADENCE_MIN_LEARN_FRAMES, m_MaxVideoFps) &&
                (m_LastDrainUs == 0 || row->presentUs - m_LastDrainUs >= CADENCE_DRAIN_MIN_GAP_US)) {
            m_DrainNext = true;
            m_BacklogFrames = 0;
        }
    }

    int64_t drawUs = row->drawEndUs - row->renderStartUs;
    int64_t presentCallUs = row->presentUs - row->presentStartUs;

    // A frame drawn ahead spent most of its drawing waiting for the decode, which says
    // nothing about how long drawing takes
    if (!row->drawnAhead) {
        m_DrawCostsUs[m_NextDrawCost] = (uint32_t)qBound<int64_t>(0, drawUs, UINT32_MAX);
        m_NextDrawCost = (m_NextDrawCost + 1) % PACER_CADENCE_DRAW_SAMPLES;
        m_DrawCostCount = qMin(m_DrawCostCount + 1, PACER_CADENCE_DRAW_SAMPLES);
    }
    m_PresentCostUs += (presentCallUs - m_PresentCostUs) / 16;

    finishFrame(frame, row->decodedUs, row->renderStartUs, row->drawEndUs, row->presentStartUs, row->presentUs);
}

// Sleeps until a moment on the LiGetMicroseconds() clock, spinning for the last
// stretch because no sleep is precise enough to land on it
void Pacer::waitUntilUs(int64_t targetUs)
{
    const int64_t spinUs = m_WaitTimerHighRes ? m_SpinUs : qMax(m_SpinUs, CADENCE_SPIN_LOW_RES_US);

    for (;;) {
        int64_t remainingUs = targetUs - (int64_t)LiGetMicroseconds();
        if (remainingUs <= 0 || m_Stopping) {
            return;
        }

        if (remainingUs <= spinUs) {
            // Spin the rest of the way. Yielding through SDL_Delay(0) slept instead
            // and started frames anywhere from 23 to 556 us late.
#if defined(Q_OS_WIN32)
            YieldProcessor();
#elif defined(__x86_64__) || defined(__i386__)
            __builtin_ia32_pause();
#elif defined(__aarch64__) || defined(__arm__)
            __asm__ __volatile__("yield");
#endif
            continue;
        }

        // In bounded steps, so shutting down never waits long
        int64_t sleepUs = qMin<int64_t>(remainingUs, 100000) - spinUs;

#ifdef Q_OS_WIN32
        if (m_WaitTimer != nullptr) {
            LARGE_INTEGER dueTime;
            dueTime.QuadPart = -sleepUs * 10;

            if (SetWaitableTimer((HANDLE)m_WaitTimer, &dueTime, 0, nullptr, nullptr, FALSE)) {
                WaitForSingleObject((HANDLE)m_WaitTimer, INFINITE);
                continue;
            }
        }
#else
        struct timespec sleepTime;
        sleepTime.tv_sec = (time_t)(sleepUs / 1000000);
        sleepTime.tv_nsec = (long)(sleepUs % 1000000) * 1000;
        nanosleep(&sleepTime, nullptr);
        continue;
#endif

        SDL_Delay((Uint32)qMax<int64_t>(1, sleepUs / 1000));
    }
}
