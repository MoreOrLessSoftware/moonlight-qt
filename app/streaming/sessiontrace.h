#pragma once

#include <QString>

class NvComputer;

// Session tracing: a host that offers it (Sunshine with MlSessionTrace) traces a session the
// client asks it to at launch, and gives it the trace's ID. The client records its pacing
// trace under that ID, and once the stream ends sends the trace and its log to the host,
// which keeps them with its own trace of the session.
//
// The stream process only records which traces are waiting. The GUI sends them once the
// stream process exits, or the next time it starts, so the stream never waits on it.
namespace SessionTrace
{
    // The folder traces are kept in, beside the log
    QString directory();

    // The file the pacing trace of a session is written to. A renderer started again in the
    // same session writes a new segment: 0 is the first, then <id>-1.csv and so on.
    QString pacingPath(const QString& traceId, int segment);

    // The pacing trace file for a renderer starting now in the session being traced, with the
    // segment after the last one written. Empty when no session is traced.
    QString nextPacingPath();

    // The session being traced, or empty
    QString activeTraceId();

    // Starts or stops recording for a session: the ID the host gave us, or empty
    void setActiveTrace(const QString& traceId);

    // Remembers that a session's trace is ready to send to the host it came from, with this
    // process's log. Called once the stream has ended and the pacing trace is closed.
    void queueUpload(NvComputer* computer, const QString& traceId);

    // Whether this process leaves sending traces to another (the GUI, for the stream process)
    void setUploadsDeferred(bool deferred);
    bool uploadsDeferred();

    // Sends the traces that are waiting, on a thread of its own, unless that is already
    // running. A trace that can't be sent now is tried again next time, until the host would
    // no longer take it.
    void uploadPending();

    // The same, waiting for it to finish. For a command line stream, which exits when the
    // stream process does, with no GUI to send the trace later.
    void uploadPendingNow();
}
