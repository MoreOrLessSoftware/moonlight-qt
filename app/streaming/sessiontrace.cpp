#include "sessiontrace.h"

#include "backend/nvcomputer.h"
#include "backend/nvhttp.h"
#include "path.h"

#include <QAtomicInt>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QSslCertificate>
#include <QThread>
#include <QUrlQuery>
#include <QtDebug>

// The host takes the client's parts for 15 minutes after the session ends. A little less,
// so we don't send what it will refuse.
#define SESSION_TRACE_UPLOAD_WINDOW_SECS (14 * 60)

// Long enough for a trace of an hour or so over Wi-Fi
#define SESSION_TRACE_UPLOAD_TIMEOUT_MS 120000

// Local copies of traces are kept for a week
#define SESSION_TRACE_KEEP_SECS (7 * 24 * 60 * 60)

#define PENDING_SUFFIX ".pending.json"

namespace
{
    QMutex s_Lock;
    QString s_TraceId;
    int s_NextSegment = 0;
    bool s_UploadsDeferred = false;
    QAtomicInt s_Uploading;

    // Sends one file as a part of the trace. Returns the HTTP status, or 0 if no response came.
    int uploadPart(NvHTTP& http, const QString& traceId, const QString& part, int segment, const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            qWarning() << "Session trace: unable to read" << path << file.errorString();
            return -1;
        }

        // qCompress() puts the length in front of a zlib stream
        QByteArray compressed = qCompress(file.readAll(), 6).mid(4);

        QUrlQuery query;
        query.addQueryItem("id", traceId);
        query.addQueryItem("part", part);
        if (segment > 0) {
            query.addQueryItem("segment", QString::number(segment));
        }

        QByteArray body;
        int status = http.requestHttps("sessiontrace", query.toString(QUrl::FullyEncoded),
                                       SESSION_TRACE_UPLOAD_TIMEOUT_MS, body,
                                       &compressed, "deflate");
        if (status != 200) {
            qWarning() << "Session trace: host answered" << status << "for" << part << segment << body;
        }
        return status;
    }

    // Whether the host will never take this trace, so it shouldn't be tried again
    bool isPermanentFailure(int status)
    {
        return status == -1 || (status >= 400 && status < 500);
    }

    // Sends one waiting trace. Returns true when it's done with, sent or not.
    bool uploadTrace(const QString& recordPath)
    {
        QFile recordFile(recordPath);
        if (!recordFile.open(QIODevice::ReadOnly)) {
            return true;
        }
        QJsonObject record = QJsonDocument::fromJson(recordFile.readAll()).object();
        recordFile.close();

        QString traceId = record["id"].toString();
        qint64 queued = (qint64)record["queued"].toDouble();
        if (traceId.isEmpty() || QDateTime::currentSecsSinceEpoch() - queued > SESSION_TRACE_UPLOAD_WINDOW_SECS) {
            qInfo() << "Session trace: dropping" << traceId << "which the host no longer takes";
            return true;
        }

        NvAddress address(record["address"].toString(), (uint16_t)record["port"].toInt());
        if (address.isNull()) {
            return true;
        }
        NvHTTP http(address,
                    (uint16_t)record["httpsPort"].toInt(),
                    QSslCertificate(record["serverCert"].toString().toUtf8()),
                    record["useTrueUid"].toBool(true));

        qInfo() << "Session trace: sending" << traceId << "to" << record["hostName"].toString();

        int segments = record["segments"].toInt();
        for (int segment = 0; segment < segments; segment++) {
            QString path = SessionTrace::pacingPath(traceId, segment);
            if (!QFileInfo::exists(path)) {
                continue;
            }

            int status = uploadPart(http, traceId, "client-pacing", segment, path);
            if (status != 200) {
                return isPermanentFailure(status);
            }
        }

        QString logPath = record["log"].toString();
        if (!logPath.isEmpty() && QFileInfo::exists(logPath)) {
            int status = uploadPart(http, traceId, "client-log", 0, logPath);
            if (status != 200) {
                return isPermanentFailure(status);
            }
        }

        qInfo() << "Session trace: sent" << traceId;
        return true;
    }

    void removeOldTraces(const QDir& dir)
    {
        QDateTime oldest = QDateTime::currentDateTime().addSecs(-SESSION_TRACE_KEEP_SECS);
        const QFileInfoList files = dir.entryInfoList(QStringList("*.csv"), QDir::Files);
        for (const QFileInfo& file : files) {
            if (file.lastModified() < oldest) {
                QFile::remove(file.absoluteFilePath());
            }
        }
    }

    void uploadAll()
    {
        QDir dir(SessionTrace::directory());
        const QFileInfoList records = dir.entryInfoList(QStringList("*" PENDING_SUFFIX), QDir::Files, QDir::Time | QDir::Reversed);
        for (const QFileInfo& record : records) {
            if (uploadTrace(record.absoluteFilePath())) {
                QFile::remove(record.absoluteFilePath());
            }
        }

        removeOldTraces(dir);
    }
}

QString SessionTrace::directory()
{
    QDir dir(Path::getLogDir());
    dir.mkpath("traces");
    return dir.filePath("traces");
}

QString SessionTrace::pacingPath(const QString& traceId, int segment)
{
    QString name = segment == 0 ? QString("%1.csv").arg(traceId) : QString("%1-%2.csv").arg(traceId).arg(segment);
    return QDir(directory()).filePath(name);
}

QString SessionTrace::nextPacingPath()
{
    QMutexLocker locker(&s_Lock);
    if (s_TraceId.isEmpty()) {
        return QString();
    }
    return pacingPath(s_TraceId, s_NextSegment++);
}

QString SessionTrace::activeTraceId()
{
    QMutexLocker locker(&s_Lock);
    return s_TraceId;
}

void SessionTrace::setActiveTrace(const QString& traceId)
{
    QMutexLocker locker(&s_Lock);
    s_TraceId = traceId;
    s_NextSegment = 0;
}

void SessionTrace::queueUpload(NvComputer* computer, const QString& traceId)
{
    int segments;
    {
        QMutexLocker locker(&s_Lock);
        segments = traceId == s_TraceId ? s_NextSegment : 1;
    }

    QJsonObject record;
    record["id"] = traceId;
    record["address"] = computer->activeAddress.address();
    record["port"] = computer->activeAddress.port();
    record["httpsPort"] = computer->activeHttpsPort;
    record["serverCert"] = QString::fromUtf8(computer->serverCert.toPem());
    record["useTrueUid"] = !computer->isNvidiaServerSoftware;
    record["hostName"] = computer->name;
    record["log"] = Path::getLogFile();
    record["segments"] = segments;
    record["queued"] = (double)QDateTime::currentSecsSinceEpoch();

    QFile file(QDir(directory()).filePath(traceId + PENDING_SUFFIX));
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        qWarning() << "Session trace: unable to queue" << traceId << file.errorString();
        return;
    }
    file.write(QJsonDocument(record).toJson());
    qInfo() << "Session trace" << traceId << "is ready to send," << segments << "pacing trace segments";
}

void SessionTrace::setUploadsDeferred(bool deferred)
{
    s_UploadsDeferred = deferred;
}

bool SessionTrace::uploadsDeferred()
{
    return s_UploadsDeferred;
}

void SessionTrace::uploadPendingNow()
{
    if (!s_Uploading.testAndSetOrdered(0, 1)) {
        return;
    }
    uploadAll();
    s_Uploading.storeRelease(0);
}

void SessionTrace::uploadPending()
{
    if (s_UploadsDeferred || !s_Uploading.testAndSetOrdered(0, 1)) {
        return;
    }

    QDir dir(directory());
    if (dir.entryList(QStringList("*" PENDING_SUFFIX), QDir::Files).isEmpty()) {
        s_Uploading.storeRelease(0);
        return;
    }

    QThread* thread = QThread::create([] {
        uploadAll();
        s_Uploading.storeRelease(0);
    });
    thread->setObjectName("Session Trace Upload");
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start(QThread::LowPriority);
}
