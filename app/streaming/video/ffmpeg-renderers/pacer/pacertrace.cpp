#include "pacertrace.h"
#include "path.h"
#include "streaming/sessiontrace.h"

#include <Limelight.h>

#include <QDateTime>
#include <QDir>
#include <QFileInfo>

#include <algorithm>
#include <utility>

// How many rows the pacing thread may get ahead of the writer before rows are
// dropped. Over a minute of slack at 120 FPS.
#define PACER_TRACE_CAPACITY 8192

// A host interval this many times the tracked one is the host pausing, not a
// frame time, so the pair across it is not charged as spacing error.
#define PACER_TRACE_STALL_INTERVALS 2.5

// The pacer cannot tell a host timestamp step from a frame held up on the way when it
// arrives, so the trace tells them apart from the frame after it. A held-up frame
// was stamped about a stream frame after the one before, at least this many stream
// intervals, and the frames queued behind it on the way arrive right after it, the
// next one's last packet within this many. A step's frame was stamped only a few ms
// after the one before, and the next frame arrives a game frame later. Across 2947
// steps in 171 traces this marked 101, and none of the 1203 in the two sessions
// of a game rendering at about 21 FPS.
#define PACER_TRACE_LATE_DELIVERY_HOST_INTERVALS 0.75
#define PACER_TRACE_LATE_DELIVERY_CATCH_UP_INTERVALS 0.5

// Reports of frames cut short kept waiting for their frame's row. The row is normally
// within a few frames; one never comes for a frame the pacer dropped.
#define PACER_TRACE_WAITING_TAILS 32

void PacerTrace::Histogram::add(int64_t us)
{
    int64_t magnitude = us < 0 ? -us : us;
    counts[qMin<int64_t>(magnitude / 100, k_Buckets - 1)]++;
    samples++;
    totalUs += magnitude;
    maxUs = qMax(maxUs, magnitude);
}

// The top of the bucket the percentile falls in, so a figure reads as "no worse
// than". The overflow bucket reports the maximum instead.
int64_t PacerTrace::Histogram::percentileUs(double percent) const
{
    if (samples == 0) {
        return 0;
    }

    uint64_t target = (uint64_t)(samples * percent / 100.0);
    uint64_t seen = 0;

    for (int i = 0; i < k_Buckets; i++) {
        seen += counts[i];
        if (seen > target) {
            return i == k_Buckets - 1 ? maxUs : qMin<int64_t>((i + 1) * 100, maxUs);
        }
    }

    return maxUs;
}

QString PacerTrace::Histogram::describe() const
{
    if (samples == 0) {
        return QStringLiteral("none");
    }

    return QString("mean %1, p50 %2, p95 %3, p99 %4, p99.9 %5, max %6 us (%7 samples)")
            .arg(totalUs / (int64_t)samples)
            .arg(percentileUs(50))
            .arg(percentileUs(95))
            .arg(percentileUs(99))
            .arg(percentileUs(99.9))
            .arg(maxUs)
            .arg(samples);
}

PacerTrace::PacerTrace(int displayHz, int streamFps) :
    m_PeriodUs(displayHz > 0 ? 1000000 / displayHz : 0),
    m_StreamIntervalUs(streamFps > 0 ? 1000000 / streamFps : 0),
    m_Thread(nullptr),
    m_Stopping(false),
    m_DroppedRows(0),
    m_HaveHeld(false),
    m_Held{},
    m_HavePrevious(false),
    m_Previous{},
    m_PreviousHostStep(0),
    m_FirstPresentUs(0),
    m_Rows(0),
    m_LearningRows(0),
    m_DroppedFrames(0),
    m_MissedTargets(0),
    m_LongFrames(0),
    m_ShortFrames(0),
    m_SourceStalls(0),
    m_TornFrames(0),
    m_PossibleTears(0),
    m_TearThirds{},
    m_TearSwitches(0),
    m_HostStepFrames(0),
    m_LateDeliveryFrames(0),
    m_LostPartials(0),
    m_LatePartials(0),
    m_LatePartialsMissed(0),
    m_LatePartialPercentTotal(0),
    m_LatePartialPercentMin(100),
    m_CutTailsComplete(0),
    m_CutTailsNever(0),
    m_CutTailsInTime(0),
    m_DrawnAheadFrames(0),
    m_PresentIds{},
    m_PresentTimesUs{},
    m_LastDisplayedId(0),
    m_StatsRows(0),
    m_QueuedCounts{},
    m_ModeCounts{},
    m_QueueDrains(0),
    m_TearGuards(0),
    m_LastDisplayedRefresh(0),
    m_RefreshSpans{},
    m_SkippedPresents(0),
    m_WorstSpacingUs{},
    m_WorstFrame{}
{
    // Reserved up front so recording a row never allocates on the pacing thread
    m_Pending.reserve(PACER_TRACE_CAPACITY);
    m_Writing.reserve(PACER_TRACE_CAPACITY);
    m_PendingTails.reserve(PACER_TRACE_CAPACITY);
    m_WritingTails.reserve(PACER_TRACE_CAPACITY);
    m_WaitingTails.reserve(PACER_TRACE_WAITING_TAILS);
}

PacerTrace* PacerTrace::startIfRequested(int displayHz, int streamFps, const QString& settings)
{
    // A session the host is tracing gets its trace under the host's ID, to send it there.
    // The setting asks for it, so ML_PACING_TRACE doesn't turn it off.
    QString traceId = SessionTrace::activeTraceId();
    QString request = traceId.isEmpty() ? qEnvironmentVariable("ML_PACING_TRACE") : SessionTrace::nextPacingPath();
    if (request.isEmpty() || request == QLatin1String("0")) {
        return nullptr;
    }

    QString path = request;
    QString directory;

    if (request == QLatin1String("1")) {
        directory = Path::getLogDir();
    }
    else if (QFileInfo(request).isDir()) {
        directory = request;
    }

    if (!directory.isEmpty()) {
        path = QDir(directory).filePath(QString("Moonlight-pacing-%1.csv")
                                        .arg(QDateTime::currentSecsSinceEpoch()));
    }

    PacerTrace* trace = new PacerTrace(displayHz, streamFps);

    trace->m_File.setFileName(path);
    if (!trace->m_File.open(QIODevice::WriteOnly | QIODevice::Text)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Unable to open pacing trace '%s': %s",
                    qPrintable(path),
                    qPrintable(trace->m_File.errorString()));
        delete trace;
        return nullptr;
    }

    trace->m_Stream.setDevice(&trace->m_File);
    // The frame timing format (moonlight-common-c's docs/frame-timing.md) that a host tracing the
    // session joins with its own trace; the columns past those it names are ours
    trace->m_Stream << "# moonlight frame timing v1\n"
                    << "# Moonlight frame pacing trace\n"
                    << "# display " << displayHz << " Hz (" << trace->m_PeriodUs << " us refresh period), stream "
                    << streamFps << " FPS, " << settings << "\n";
    if (!traceId.isEmpty()) {
        trace->m_Stream << "# session trace " << traceId << "\n";
    }
    trace->m_Stream
                    << "# All times are microseconds. host_us and smoothed_us are on the host's clock, everything else on ours.\n"
                    << "# host_interval_us, present_interval_us: time since the previous row, on each clock.\n"
                    << "# spacing_error_us = present_interval_us - host_interval_us. Positive: the previous frame stayed\n"
                    << "#   on screen longer than the host held it. This is the stutter figure.\n"
                    << "# late_us = present_us - target_us: how far Present() missed its schedule. Negative is early.\n"
                    << "# hold_us = present_us - arrival_us: time the frame spent in the pacer, drawing included.\n"
                    << "# draw_us: time spent drawing, including waiting for the GPU to finish where the renderer does.\n"
                    << "#   present_call_us: how long the Present() call took. Drawing starts\n"
                    << "#   early, and Present() is timed to return at target_us.\n"
                    << "# tear_line_pct: for a frame presented with tearing less than a refresh period after the previous\n"
                    << "#   one, where down the screen the tear lands if the display was still scanning that frame out.\n"
                    << "#   A variable refresh display that had already finished shows no tear. -1 otherwise.\n"
                    << "# A row with dropped_before > 0 follows frames that were never shown; its intervals are not frame times.\n"
                    << "# host_step: the frame appeared well after its stamp, so it was held as long as the frame before it\n"
                    << "#   instead of being paced by its stamp. 1: the host stamped it early, a timestamp step; pairs touching\n"
                    << "#   one are left out of the spacing figures. 2: it was held up on the way, the frames behind it arriving\n"
                    << "#   right after it; these count in the spacing figures.\n"
                    << "# dequeue_us: when the pacing thread took the frame from the queue. draw_due_us: when drawing was\n"
                    << "#   meant to start; render_start_us - draw_due_us is how late the thread woke for it.\n"
                    << "# drained_before: frames skipped since the previous row to clear a frame waiting in the display's queue.\n"
                    << "# tear_guard: the frame was held out of the previous frame's scanout, so it would not tear across it.\n"
                    << "# DXGI frame statistics, read by default (ML_PACING_FRAME_STATS=0 turns them off; zeros and -1 when not read):\n"
                    << "#   present_id: the swapchain's present count after this frame. displayed_id, displayed_us: the\n"
                    << "#   latest present the display had shown when this frame was presented, and when.\n"
                    << "#   presentation_mode: how that frame reached the screen: 0 composed by DWM, 1 hardware overlay,\n"
                    << "#   2 none, 3 composition failure, -1 unknown. queued_presents = present_id - displayed_id, this\n"
                    << "#   frame included. display_latency_us: present_us to displayed_us for frame displayed_id, on the\n"
                    << "#   first row that names it. displayed_refresh, sync_refresh: the display's refresh count\n"
                    << "#   when that frame was shown, and at displayed_us.\n"
                    << "# first_packet_us, last_packet_us: when the frame's first and last packets arrived, 0 if unknown.\n"
                    << "#   decoded_us: when the decoder handed it over; arrival_us is later where the pacer waited for the\n"
                    << "#   GPU to finish decoding it. receive_us = last_packet_us - first_packet_us, decode_us = decoded_us -\n"
                    << "#   last_packet_us, decode_wait_us = arrival_us - decoded_us (-1 where unknown).\n"
                    << "# partial: the frame was decoded from part of its data: 0 no, 1 packets were lost, 2 it was still\n"
                    << "#   arriving at its deadline and was cut short (last_packet_us is then when it was cut). partial_pct:\n"
                    << "#   roughly what percentage of its packets had arrived, 100 when partial is 0.\n"
                    << "# cut_tail_us: for a frame cut short, when enough of the rest of it had arrived (and been discarded)\n"
                    << "#   for the whole frame, -1 if that never happened, 0 if unknown or not cut. tail_after_cut_us =\n"
                    << "#   cut_tail_us - last_packet_us. tail_slack_us: how long before it was due the whole frame would\n"
                    << "#   have been ready, had it waited for that and then taken as long to decode and finish on the\n"
                    << "#   GPU as the cut one did: smoothed_us + delay_us - (cut_tail_us + arrival_us - queued_us -\n"
                    << "#   last_packet_us). Zero or more: cutting it gained nothing. Both empty where cut_tail_us isn't a time.\n"
                    << "# drawn_ahead: the frame was drawn as soon as the pacer took it, its drawing waiting on the GPU for\n"
                    << "#   the decode (ML_PACING_DRAW_AHEAD=0 turns this off). arrival_us is then when the GPU had finished\n"
                    << "#   both, so decode_wait_us includes the drawing and draw_us the rest of the decode, and only the\n"
                    << "#   Present() call is timed.\n"
                    << "# gpu_decoded_us: when the GPU finished decoding the frame, 0 if unknown. queued_us: how long a\n"
                    << "#   frame drawn ahead waited in the queue after it was decoded, behind the frame before it. Its\n"
                    << "#   drawing started that much late, so its arrival_us is that much late, and the delay learns from\n"
                    << "#   arrival_us - queued_us.\n"
                    << "# capture_local_us: when the host captured the frame, on our clock through the clock sync, 0 where\n"
                    << "#   the host doesn't answer clock sync or repeated the frame. capture_to_present_us = present_us -\n"
                    << "#   capture_local_us: the statistics' capture to present for the frame, which runs to when the GPU\n"
                    << "#   finished drawing where that was after Present() returned (only without frame pacing). -1 where unknown.\n"
                    << "# frame_bytes: the frame's data size as it arrived, 0 if unknown.\n"
                    << "frame,host_us,arrival_us,smoothed_us,delay_us,target_us,render_start_us,present_us,"
                       "host_interval_us,present_interval_us,spacing_error_us,late_us,hold_us,draw_us,present_call_us,"
                       "source_interval_us,tear,tear_line_pct,queue_depth,dropped_before,learning,host_step,"
                       "dequeue_us,draw_due_us,present_id,displayed_id,displayed_us,presentation_mode,queued_presents,"
                       "display_latency_us,drained_before,tear_guard,displayed_refresh,sync_refresh,"
                       "first_packet_us,last_packet_us,decoded_us,receive_us,decode_us,decode_wait_us,partial,partial_pct,drawn_ahead,"
                       "gpu_decoded_us,queued_us,capture_local_us,capture_to_present_us,cut_tail_us,tail_after_cut_us,tail_slack_us,frame_bytes\n";

    trace->m_Thread = SDL_CreateThread(PacerTrace::writerThread, "PacerTrace", trace);
    if (trace->m_Thread == nullptr) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                    "Unable to start pacing trace writer: %s",
                    SDL_GetError());
        delete trace;
        return nullptr;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Recording a pacing trace to %s",
                qPrintable(path));
    return trace;
}

PacerTrace::~PacerTrace()
{
    if (m_Thread != nullptr) {
        m_Lock.lock();
        m_Stopping = true;
        m_RowsAvailable.wakeAll();
        m_Lock.unlock();

        SDL_WaitThread(m_Thread, nullptr);
        m_Thread = nullptr;

        // Whatever the writer had not reached yet, then the summary
        drain();
        if (m_HaveHeld) {
            writeRow(m_Held, nullptr);
            m_HaveHeld = false;
        }
        writeFooter();
    }

    if (m_File.isOpen()) {
        m_Stream.flush();
        m_File.close();
    }
}

void PacerTrace::record(const PACER_TRACE_ROW& row)
{
    m_Lock.lock();

    if (m_Pending.size() < PACER_TRACE_CAPACITY) {
        m_Pending.append(row);
    }
    else {
        m_DroppedRows++;
    }

    m_Lock.unlock();
    m_RowsAvailable.wakeOne();
}

void PacerTrace::recordCutFrameTail(int64_t hostUs, int64_t completeUs)
{
    m_Lock.lock();

    if (m_PendingTails.size() < PACER_TRACE_CAPACITY) {
        m_PendingTails.append({ hostUs, completeUs });
    }

    m_Lock.unlock();
}

int PacerTrace::writerThread(void* context)
{
    PacerTrace* me = reinterpret_cast<PacerTrace*>(context);

    for (;;) {
        me->m_Lock.lock();

        while (!me->m_Stopping && me->m_Pending.isEmpty()) {
            me->m_RowsAvailable.wait(&me->m_Lock);
        }

        bool stopping = me->m_Stopping;
        me->m_Lock.unlock();

        me->drain();

        if (stopping) {
            break;
        }
    }

    return 0;
}

void PacerTrace::drain()
{
    m_Lock.lock();
    m_Writing.swap(m_Pending);
    m_Pending.clear();
    m_WritingTails.swap(m_PendingTails);
    m_PendingTails.clear();
    m_Lock.unlock();

    // A frame's report comes before the row of any frame after it, so its row is the one
    // held, in this batch, or in a later one
    for (const CutTail& tail : std::as_const(m_WritingTails)) {
        if (m_HaveHeld && m_Held.hostUs == tail.hostUs && m_Held.partial == 2) {
            m_Held.cutTailUs = tail.completeUs != 0 ? tail.completeUs : -1;
            continue;
        }
        if (m_WaitingTails.size() >= PACER_TRACE_WAITING_TAILS) {
            m_WaitingTails.removeFirst();
        }
        m_WaitingTails.append(tail);
    }
    m_WritingTails.clear();

    for (PACER_TRACE_ROW& row : m_Writing) {
        for (int i = 0; i < m_WaitingTails.size(); ) {
            const CutTail& tail = m_WaitingTails[i];
            if (tail.hostUs == row.hostUs && row.partial == 2) {
                row.cutTailUs = tail.completeUs != 0 ? tail.completeUs : -1;
                m_WaitingTails.removeAt(i);
            }
            else if (tail.hostUs < row.hostUs) {
                // Its frame was never shown
                m_WaitingTails.removeAt(i);
            }
            else {
                i++;
            }
        }

        if (m_HaveHeld) {
            writeRow(m_Held, &row);
        }
        m_Held = row;
        m_HaveHeld = true;
    }

    m_Writing.clear();
}

void PacerTrace::writeRow(const PACER_TRACE_ROW& row, const PACER_TRACE_ROW* next)
{
    int64_t hostIntervalUs = 0;
    int64_t presentIntervalUs = 0;
    int64_t spacingErrorUs = 0;

    if (m_HavePrevious) {
        hostIntervalUs = row.hostUs - m_Previous.hostUs;
        presentIntervalUs = row.presentUs - m_Previous.presentUs;
        spacingErrorUs = presentIntervalUs - hostIntervalUs;
    }
    else {
        m_FirstPresentUs = row.presentUs;
    }

    int64_t lateUs = row.presentUs - row.targetUs;
    int64_t holdUs = row.presentUs - row.arrivalUs;
    int64_t drawUs = row.drawEndUs - row.renderStartUs;
    int64_t presentCallUs = row.presentUs - row.presentStartUs;

    bool havePackets = row.firstPacketUs != 0 && row.lastPacketUs != 0;
    int64_t receiveUs = havePackets ? row.lastPacketUs - row.firstPacketUs : -1;
    int64_t decodeUs = havePackets ? row.decodedUs - row.lastPacketUs : -1;
    int64_t decodeWaitUs = row.decodedUs != 0 ? row.arrivalUs - row.decodedUs : -1;

    // For a frame cut short, when the rest of it was in, and whether waiting for it would
    // still have had the frame ready on time
    bool haveTail = row.partial == 2 && row.cutTailUs > 0 && row.lastPacketUs != 0;
    int64_t tailAfterCutUs = haveTail ? row.cutTailUs - row.lastPacketUs : 0;
    int64_t tailSlackUs = haveTail ?
            (row.smoothedUs + row.delayUs) - (row.cutTailUs + row.arrivalUs - row.queuedUs - row.lastPacketUs) : 0;

    int tearLinePct = -1;
    if (row.tear && m_HavePrevious && m_PeriodUs > 0 &&
            presentIntervalUs >= 0 && presentIntervalUs < m_PeriodUs) {
        tearLinePct = (int)(100 * presentIntervalUs / m_PeriodUs);
    }

    m_Rows++;
    m_DroppedFrames += row.droppedBefore;

    if (row.tear) {
        m_TornFrames++;
    }
    if (tearLinePct >= 0) {
        m_PossibleTears++;
        m_TearThirds[qMin(2, tearLinePct * 3 / 100)]++;
    }
    if (m_HavePrevious && row.tear != m_Previous.tear) {
        m_TearSwitches++;
    }

    // 1 a host timestamp step, 2 a frame held up on the way that the pacer took for
    // one. The frames after the first of a step go the way it went.
    int hostStep = 0;
    if (row.hostStep) {
        if (m_PreviousHostStep != 0) {
            hostStep = m_PreviousHostStep;
        }
        else if (next != nullptr && m_StreamIntervalUs > 0 &&
                 row.lastPacketUs != 0 && next->lastPacketUs != 0 &&
                 hostIntervalUs >= m_StreamIntervalUs * PACER_TRACE_LATE_DELIVERY_HOST_INTERVALS &&
                 next->lastPacketUs - row.lastPacketUs < m_StreamIntervalUs * PACER_TRACE_LATE_DELIVERY_CATCH_UP_INTERVALS) {
            hostStep = 2;
        }
        else {
            hostStep = 1;
        }
    }

    if (hostStep == 1) {
        m_HostStepFrames++;
    }
    else if (hostStep == 2) {
        m_LateDeliveryFrames++;
    }

    m_DrawnAheadFrames += row.drawnAhead;

    if (row.partial == 1) {
        m_LostPartials++;
    }
    else if (row.partial == 2) {
        m_LatePartials++;
        m_LatePartialPercentTotal += row.partialPercent;
        m_LatePartialPercentMin = qMin<int>(m_LatePartialPercentMin, row.partialPercent);
        if (!row.learning && lateUs > 1000) {
            m_LatePartialsMissed++;
        }

        if (row.cutTailUs < 0) {
            m_CutTailsNever++;
        }
        else if (haveTail) {
            m_CutTailsComplete++;
            m_CutTailAfter.add(tailAfterCutUs);
            if (tailSlackUs >= 0) {
                m_CutTailsInTime++;
            }
            else {
                m_CutTailLate.add(tailSlackUs);
            }
        }
    }

    if (row.learning) {
        m_LearningRows++;
    }
    else {
        m_Hold.add(holdUs);
        m_Draw.add(drawUs);

        if (havePackets) {
            m_Receive.add(receiveUs);
            m_Decode.add(decodeUs);
        }
        if (decodeWaitUs >= 0) {
            m_DecodeWait.add(decodeWaitUs);
        }
        if (row.drawnAhead) {
            m_Queued.add(row.queuedUs);
        }
        m_PresentCall.add(presentCallUs);

        if (lateUs > 1000) {
            m_MissedTargets++;
            m_Late.add(lateUs);
        }

        // Spacing only means a frame time across two consecutive paced frames with
        // nothing dropped between them. A frame held up on the way counts: that was
        // a frame time on screen.
        if (m_HavePrevious && !m_Previous.learning && row.droppedBefore == 0 && hostIntervalUs > 0 &&
                hostStep != 1 && m_PreviousHostStep != 1) {
            if (row.intervalUs > 0 && hostIntervalUs > row.intervalUs * PACER_TRACE_STALL_INTERVALS) {
                m_SourceStalls++;
            }
            else {
                m_Spacing.add(spacingErrorUs);

                if (row.intervalUs > 0) {
                    m_HostJitter.add(hostIntervalUs - row.intervalUs);
                }

                if (m_PeriodUs > 0 && spacingErrorUs > m_PeriodUs / 2) {
                    m_LongFrames++;
                }
                else if (m_PeriodUs > 0 && spacingErrorUs < -m_PeriodUs / 2) {
                    m_ShortFrames++;
                }

                int slot = -1;
                for (int i = 0; i < k_WorstPairs; i++) {
                    if (qAbs(spacingErrorUs) > qAbs(m_WorstSpacingUs[i]) &&
                            (slot < 0 || qAbs(m_WorstSpacingUs[i]) < qAbs(m_WorstSpacingUs[slot]))) {
                        slot = i;
                    }
                }
                if (slot >= 0) {
                    m_WorstSpacingUs[slot] = spacingErrorUs;
                    m_WorstFrame[slot] = row.frame;
                }
            }
        }
    }

    int64_t queuedPresents = -1;
    int64_t displayLatencyUs = -1;

    m_QueueDrains += row.drainedBefore;
    m_TearGuards += row.tearGuard;

    if (row.presentId != 0) {
        m_StatsRows++;
        m_ModeCounts[qBound(0, row.presentationMode + 1, 4)]++;

        m_PresentIds[row.presentId % k_PresentHistory] = row.presentId;
        m_PresentTimesUs[row.presentId % k_PresentHistory] = row.presentUs;

        if (row.displayedId != 0 && row.displayedId <= row.presentId) {
            queuedPresents = row.presentId - row.displayedId;
            m_QueuedCounts[qMin<int64_t>(queuedPresents, 4)]++;

            // The first row to name a newly shown frame gives its present-to-display time
            if (row.displayedId != m_LastDisplayedId &&
                    m_PresentIds[row.displayedId % k_PresentHistory] == row.displayedId) {
                displayLatencyUs = row.displayedUs - m_PresentTimesUs[row.displayedId % k_PresentHistory];
                if (displayLatencyUs >= 0) {
                    m_Display.add(displayLatencyUs);
                }
            }

            // How the display spent its refreshes on the frames it showed, and the
            // presents it never showed at all
            if (row.displayedId != m_LastDisplayedId) {
                if (m_LastDisplayedId != 0 && row.displayedId > m_LastDisplayedId + 1) {
                    m_SkippedPresents += row.displayedId - m_LastDisplayedId - 1;
                }

                if (m_LastDisplayedRefresh != 0 && row.displayedRefresh > m_LastDisplayedRefresh) {
                    uint32_t refreshes = row.displayedRefresh - m_LastDisplayedRefresh;
                    m_RefreshSpans[qMin<uint32_t>(refreshes, 4) - 1]++;
                }

                m_LastDisplayedRefresh = row.displayedRefresh;
            }

            m_LastDisplayedId = row.displayedId;
        }
    }

    m_Stream << row.frame << ','
             << row.hostUs << ','
             << row.arrivalUs << ','
             << row.smoothedUs << ','
             << row.delayUs << ','
             << row.targetUs << ','
             << row.renderStartUs << ','
             << row.presentUs << ','
             << hostIntervalUs << ','
             << presentIntervalUs << ','
             << spacingErrorUs << ','
             << lateUs << ','
             << holdUs << ','
             << drawUs << ','
             << presentCallUs << ','
             << row.intervalUs << ','
             << (row.tear ? 1 : 0) << ','
             << tearLinePct << ','
             << row.queueDepth << ','
             << row.droppedBefore << ','
             << (row.learning ? 1 : 0) << ','
             << hostStep << ','
             << row.dequeueUs << ','
             << row.drawDueUs << ','
             << row.presentId << ','
             << row.displayedId << ','
             << row.displayedUs << ','
             << (int)row.presentationMode << ','
             << queuedPresents << ','
             << displayLatencyUs << ','
             << (int)row.drainedBefore << ','
             << (int)row.tearGuard << ','
             << row.displayedRefresh << ','
             << row.syncRefresh << ','
             << row.firstPacketUs << ','
             << row.lastPacketUs << ','
             << row.decodedUs << ','
             << receiveUs << ','
             << decodeUs << ','
             << decodeWaitUs << ','
             << (int)row.partial << ','
             << (row.partial != 0 ? (int)row.partialPercent : 100) << ','
             << (int)row.drawnAhead << ','
             << row.gpuDecodedUs << ','
             << row.queuedUs << ','
             << row.captureLocalUs << ','
             << (row.captureLocalUs != 0 ? row.presentUs - row.captureLocalUs : -1) << ','
             << row.cutTailUs << ',';
    if (haveTail) {
        m_Stream << tailAfterCutUs << ',' << tailSlackUs;
    }
    else {
        m_Stream << ',';
    }
    m_Stream << ',' << row.frameBytes;
    m_Stream << '\n';

    m_Previous = row;
    m_HavePrevious = true;
    m_PreviousHostStep = hostStep;
}

void PacerTrace::writeFooter()
{
    if (!m_File.isOpen()) {
        return;
    }

    double seconds = m_HavePrevious ? (m_Previous.presentUs - m_FirstPresentUs) / 1000000.0 : 0;
    uint64_t pacedRows = m_Rows - m_LearningRows;

    m_Stream << "#\n# Summary\n"
             << "# frames presented: " << m_Rows << " over " << seconds << " s (" << m_LearningRows
             << " while learning the host's cadence, " << pacedRows << " paced), rows lost by the writer: "
             << m_DroppedRows << "\n";

    // How fast the host's clock ran against ours, from clock sync, once it has spanned 30 s
    double clockPpm, clockSeconds;
    if (LiGetHostClockRate(&clockPpm, &clockSeconds)) {
        m_Stream << "# host clock rate: " << QString::number(clockPpm, 'f', 2) << " ppm over "
                 << QString::number(clockSeconds, 'f', 1) << " s\n";
    }

    m_Stream << "# frames never shown (dropped behind a backlog or evicted from a full queue): " << m_DroppedFrames << "\n"
             << "# spacing error |present interval - host interval|, paced pairs: " << m_Spacing.describe() << "\n"
             << "# stutters: " << m_LongFrames << " frames held more than half a refresh longer than the host held them, "
             << m_ShortFrames << " shown more than half a refresh sooner; host stalls excluded: " << m_SourceStalls << "\n"
             << "# host cadence jitter |host interval - median host interval|: " << m_HostJitter.describe() << "\n"
             << "# missed schedule by over 1 ms: " << m_MissedTargets << " frames, lateness " << m_Late.describe() << "\n"
             << "# receive, first packet to last: " << m_Receive.describe() << "\n"
             << "# decoder, last packet to handed over: " << m_Decode.describe() << "\n"
             << "# waiting for the GPU to finish decoding: " << m_DecodeWait.describe() << "\n"
             << "# drawn ahead, the drawing waiting on the GPU for the decode: " << m_DrawnAheadFrames << " of " << m_Rows << "\n"
             << "# drawn ahead, waiting in the queue after being decoded: " << m_Queued.describe() << "\n"
             << "# hold arrival to present: " << m_Hold.describe() << "\n"
             << "# drawing: " << m_Draw.describe() << "\n"
             << "# Present() call: " << m_PresentCall.describe() << "\n"
             << "# presented with tearing: " << m_TornFrames << " of " << m_Rows << ", tearing switched on or off "
             << m_TearSwitches << " times\n"
             << "# possible tears (tearing present within a refresh of the previous frame): " << m_PossibleTears
             << ", tear line top/middle/bottom third: " << m_TearThirds[0] << '/' << m_TearThirds[1] << '/'
             << m_TearThirds[2] << "\n"
             << "# host timestamp steps: " << m_HostStepFrames
             << " frames held as long as the frame before them, left out of the spacing figures; frames held up on the way"
             << " and handled the same: " << m_LateDeliveryFrames << ", counted in them\n"
             << "# tearing presents held out of the previous frame's scanout: " << m_TearGuards << "\n"
             << "# partial frames: " << m_LatePartials << " cut short at their deadline";

    if (m_LatePartials > 0) {
        m_Stream << " with " << m_LatePartialPercentTotal / m_LatePartials << "% of their packets in on average, "
                 << m_LatePartialPercentMin << "% at least, " << m_LatePartialsMissed
                 << " still missing their schedule by over 1 ms";
    }
    m_Stream << "; " << m_LostPartials << " with lost packets\n";

    if (m_LatePartials > 0) {
        uint64_t unreported = m_LatePartials - m_CutTailsComplete - m_CutTailsNever;
        m_Stream << "# cut short, the rest of the frame: in for " << m_CutTailsComplete << ", never for " << m_CutTailsNever
                 << ", not reported for " << unreported << "; in after the cut: " << m_CutTailAfter.describe() << "\n"
                 << "# cut short, the whole frame would still have been ready on time: " << m_CutTailsInTime << " of "
                 << m_CutTailsComplete << "; where it wouldn't, by: " << m_CutTailLate.describe() << "\n";
    }

    if (m_StatsRows > 0) {
        m_Stream << "# present to display (DXGI frame statistics, frames it reported shown): " << m_Display.describe() << "\n"
                 << "# presents not yet shown when a frame was presented, that frame included, 0/1/2/3/4+: "
                 << m_QueuedCounts[0] << '/' << m_QueuedCounts[1] << '/' << m_QueuedCounts[2] << '/'
                 << m_QueuedCounts[3] << '/' << m_QueuedCounts[4] << "\n"
                 << "# presentation mode of the latest shown frame, per present: composed " << m_ModeCounts[1]
                 << ", hardware overlay " << m_ModeCounts[2] << ", none " << m_ModeCounts[3]
                 << ", composition failure " << m_ModeCounts[4] << ", unknown " << m_ModeCounts[0] << "\n"
                 << "# display queue drains (one frame skipped to clear a frame left waiting in the display's queue): "
                 << m_QueueDrains << "\n"
                 << "# refreshes between frames the display showed, 1/2/3/4+: " << m_RefreshSpans[0] << '/'
                 << m_RefreshSpans[1] << '/' << m_RefreshSpans[2] << '/' << m_RefreshSpans[3]
                 << "; presents it never showed: " << m_SkippedPresents << "\n";
    }
    else {
        m_Stream << "# DXGI frame statistics: not read\n";
    }

    int order[k_WorstPairs];
    for (int i = 0; i < k_WorstPairs; i++) {
        order[i] = i;
    }
    std::sort(order, order + k_WorstPairs, [this](int a, int b) {
        return qAbs(m_WorstSpacingUs[a]) > qAbs(m_WorstSpacingUs[b]);
    });

    m_Stream << "# worst spacing errors, signed, with the frame they ended on:\n#  ";
    for (int i = 0; i < k_WorstPairs; i++) {
        if (m_WorstSpacingUs[order[i]] != 0) {
            m_Stream << m_WorstSpacingUs[order[i]] << " us at frame " << m_WorstFrame[order[i]] << "  ";
        }
    }
    m_Stream << '\n';

    m_Stream.flush();
}
