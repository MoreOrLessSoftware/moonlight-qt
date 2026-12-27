#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QTimer>
#include <QVector>

#include <memory>

class QNetworkReply;

// Looks for a newer release, and installs it over this one where it can.
//
// Releases are read from UPDATE_URL (see common.pri), in the format of GitHub's "latest
// release" API. Its tag_name is the version, html_url the page to show, and assets has the
// files, named by the release workflow, each with its size and SHA-256 (digest).
//
// The Windows portable package and the AppImage can replace themselves. Anything else, such as
// an install in Program Files, opens the release's page instead.
class AutoUpdateChecker : public QObject
{
    Q_OBJECT

    // Whether this build has somewhere to look for updates
    Q_PROPERTY(bool supported READ isSupported CONSTANT)
    // The release this is a build of (without the "v"), or empty for a development build
    Q_PROPERTY(QString currentVersion READ getCurrentVersion CONSTANT)

    Q_PROPERTY(State state READ getState NOTIFY stateChanged)
    // With StateAvailable and on, the release found
    Q_PROPERTY(QString latestVersion READ getLatestVersion NOTIFY stateChanged)
    Q_PROPERTY(QString releaseUrl READ getReleaseUrl NOTIFY stateChanged)
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY stateChanged)
    // What went wrong with the last check or install, or empty
    Q_PROPERTY(QString errorText READ getErrorText NOTIFY stateChanged)
    // Of the download, from 0 to 1
    Q_PROPERTY(qreal progress READ getProgress NOTIFY progressChanged)

public:
    enum State {
        StateIdle,
        StateChecking,
        StateUpToDate,
        StateAvailable,
        StateDownloading,
        StateInstalling,
        StateInstalled,         // The app has to quit now, and the new version starts
    };
    Q_ENUM(State)

    explicit AutoUpdateChecker(QObject *parent = nullptr);
    ~AutoUpdateChecker();

    // Checks now if one is due by the settings. Call it now and then.
    Q_INVOKABLE void checkIfDue();

    Q_INVOKABLE void checkNow();

    Q_INVOKABLE void install();
    Q_INVOKABLE void cancelInstall();

    // Starts the version that was installed, if one was. Only once we've saved everything, as
    // the last thing before exiting.
    static void restartIfInstalled();

    bool isSupported() const;
    QString getCurrentVersion() const;
    State getState() const;
    QString getLatestVersion() const;
    QString getReleaseUrl() const;
    bool canInstall() const;
    QString getErrorText() const;
    qreal getProgress() const;

signals:
    void stateChanged();
    void progressChanged();

private:
    static QVector<int> parseVersion(const QString& version);
    static int compareVersion(const QVector<int>& version1, const QVector<int>& version2);
    static bool isAllowedUrl(const QUrl& url);

    void setState(State state, const QString& error = QString());
    void onCheckFinished(QNetworkReply* reply);
    void findAsset(const class QJsonArray& assets);
    QString findInstallTarget() const;

    void onDownloadData();
    void onDownloadFinished();
    void failInstall(const QString& error);
    void extract();
    QString replaceFiles();
    void finishInstall(const QString& program);
    void removeOldFiles();

    QNetworkAccessManager* m_Nam;
    QString m_CurrentVersion;
    State m_State;
    QString m_ErrorText;

    QString m_LatestVersion;
    QString m_ReleaseUrl;
    QUrl m_AssetUrl;
    qint64 m_AssetSize;
    QByteArray m_AssetHash;

    // The folder of the package, or the AppImage's file. Empty if we can't replace it.
    QString m_InstallTarget;
    // For the download and what's in it, or the AppImage's new file
    QString m_WorkPath;
    QNetworkReply* m_Download;
    std::unique_ptr<QFile> m_DownloadFile;
    std::unique_ptr<QCryptographicHash> m_DownloadHash;
    qreal m_Progress;
    QProcess* m_Extractor;
};
