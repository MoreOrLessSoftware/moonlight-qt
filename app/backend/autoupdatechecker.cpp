#include "autoupdatechecker.h"

#include "settings/streamingpreferences.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSettings>
#include <QTemporaryFile>

#ifdef Q_OS_WIN32
#include <qt_windows.h>
#else
#include <cstdio>
#endif

#define SER_LAST_CHECK "updates/lastcheck"
#define SER_FOUND_VERSION "updates/found"

// Without any data for this long, a check or download has failed
#define NETWORK_TIMEOUT_MS 30000

#define HOUR_SECS (60 * 60)
#define DAY_SECS (24 * HOUR_SECS)

// In the package's folder, so moving files in and out of it is only a rename
#define WORK_DIR "MoonlightUpdate"

static QString s_RestartProgram;
static QString s_RestartDir;

AutoUpdateChecker::AutoUpdateChecker(QObject *parent) :
    QObject(parent),
    m_Nam(new QNetworkAccessManager(this)),
    m_State(StateIdle),
    m_AssetSize(0),
    m_Download(nullptr),
    m_Progress(0),
    m_Extractor(nullptr)
{
    // Never communicate over HTTP
    m_Nam->setStrictTransportSecurityEnabled(true);

    // Allow HTTP redirects
    m_Nam->setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);

    // Release builds are made from their tag. VERSION_STR is upstream's version, which this
    // was last merged with.
#ifdef DISPLAY_VERSION_STR
    QString version(DISPLAY_VERSION_STR);
    static const QRegularExpression k_ReleaseTag("^v?\\d+(\\.\\d+)+$");
    if (k_ReleaseTag.match(version).hasMatch()) {
        m_CurrentVersion = version.startsWith('v') ? version.mid(1) : version;
    }
#endif

    m_InstallTarget = findInstallTarget();
    removeOldFiles();
}

AutoUpdateChecker::~AutoUpdateChecker()
{
    if (m_Download != nullptr) {
        m_Download->disconnect(this);
        m_Download->abort();
    }
}

bool AutoUpdateChecker::isSupported() const
{
    // Only where nothing else keeps Moonlight up to date
#if defined(UPDATE_URL_STR) && !defined(DISABLE_UPDATE_CHECK) && (defined(Q_OS_WIN32) || defined(APP_IMAGE))
    return true;
#else
    return false;
#endif
}

QString AutoUpdateChecker::getCurrentVersion() const
{
    return m_CurrentVersion;
}

AutoUpdateChecker::State AutoUpdateChecker::getState() const
{
    return m_State;
}

QString AutoUpdateChecker::getLatestVersion() const
{
    return m_LatestVersion;
}

QString AutoUpdateChecker::getReleaseUrl() const
{
    return m_ReleaseUrl;
}

bool AutoUpdateChecker::canInstall() const
{
    return !m_InstallTarget.isEmpty() && m_AssetUrl.isValid();
}

QString AutoUpdateChecker::getErrorText() const
{
    return m_ErrorText;
}

qreal AutoUpdateChecker::getProgress() const
{
    return m_Progress;
}

void AutoUpdateChecker::setState(State state, const QString& error)
{
    m_State = state;
    m_ErrorText = error;
    emit stateChanged();
}

QVector<int> AutoUpdateChecker::parseVersion(const QString& version)
{
    QVector<int> numbers;
    const QStringList list = (version.startsWith('v') ? version.mid(1) : version).split('.');
    for (const QString& component : list) {
        numbers.append(component.toInt());
    }
    return numbers;
}

int AutoUpdateChecker::compareVersion(const QVector<int>& version1, const QVector<int>& version2)
{
    for (int i = 0; i < qMax(version1.count(), version2.count()); i++) {
        // Treat missing decimal places as 0
        int v1Val = i < version1.count() ? version1[i] : 0;
        int v2Val = i < version2.count() ? version2[i] : 0;
        if (v1Val != v2Val) {
            return v1Val < v2Val ? -1 : 1;
        }
    }
    return 0;
}

bool AutoUpdateChecker::isAllowedUrl(const QUrl& url)
{
    // Plain HTTP only from this PC, to try a release out before it's published
    return url.isValid() && (url.scheme() == "https" ||
                             (url.scheme() == "http" && QHostAddress(url.host()).isLoopback()));
}

void AutoUpdateChecker::checkIfDue()
{
    // A development build can be newer than any release, so it's only compared when asked to
    if (!isSupported() || m_CurrentVersion.isEmpty() || (m_State != StateIdle && m_State != StateUpToDate)) {
        return;
    }

    qint64 interval;
    switch (StreamingPreferences::get()->updateCheckInterval) {
    case StreamingPreferences::UCI_DAILY:
        interval = DAY_SECS;
        break;
    case StreamingPreferences::UCI_WEEKLY:
        interval = 7 * DAY_SECS;
        break;
    default:
        return;
    }

    // The one found before and not installed yet is looked up again each time we start
    QSettings settings;
    bool found = m_State == StateIdle &&
            compareVersion(parseVersion(m_CurrentVersion), parseVersion(settings.value(SER_FOUND_VERSION).toString())) < 0;

    QDateTime lastCheck = settings.value(SER_LAST_CHECK).toDateTime();
    QDateTime now = QDateTime::currentDateTimeUtc();
    if (!found && lastCheck.isValid() && lastCheck <= now && lastCheck.secsTo(now) < interval) {
        return;
    }

    checkNow();
}

void AutoUpdateChecker::checkNow()
{
    if (!isSupported() || m_State == StateChecking || m_State >= StateDownloading) {
        return;
    }

#ifdef UPDATE_URL_STR
    QUrl url(QStringLiteral(UPDATE_URL_STR));
    if (!isAllowedUrl(url)) {
        qWarning() << "Not checking for updates at" << url;
        setState(StateIdle, tr("This build's update address isn't valid."));
        return;
    }

    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Moonlight");
    request.setRawHeader("Accept", "application/json");
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    request.setTransferTimeout(NETWORK_TIMEOUT_MS);
#endif

    setState(StateChecking);
    QNetworkReply* reply = m_Nam->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        onCheckFinished(reply);
    });
#endif
}

void AutoUpdateChecker::onCheckFinished(QNetworkReply* reply)
{
    if (reply->error() != QNetworkReply::NoError) {
        qWarning() << "Update check failed:" << reply->error() << reply->errorString();
        setState(StateIdle, tr("Couldn't check for updates: %1").arg(reply->errorString()));
        return;
    }

    QJsonObject release = QJsonDocument::fromJson(reply->readAll()).object();
    QString version = release["tag_name"].toString();
    static const QRegularExpression k_Version("^v?\\d+(\\.\\d+)+$");
    if (!k_Version.match(version).hasMatch()) {
        qWarning() << "Update check found no version in the release:" << version;
        setState(StateIdle, tr("Couldn't check for updates: the latest release has no version number."));
        return;
    }

    m_LatestVersion = version.startsWith('v') ? version.mid(1) : version;
    QUrl page(release["html_url"].toString());
    m_ReleaseUrl = isAllowedUrl(page) ? page.toString() : QString();

    QSettings settings;
    settings.setValue(SER_LAST_CHECK, QDateTime::currentDateTimeUtc());

    if (!m_CurrentVersion.isEmpty() &&
            compareVersion(parseVersion(m_CurrentVersion), parseVersion(m_LatestVersion)) >= 0) {
        qInfo() << "Up to date: this is" << m_CurrentVersion << "and the latest is" << m_LatestVersion;
        settings.remove(SER_FOUND_VERSION);
        setState(StateUpToDate);
        return;
    }

    settings.setValue(SER_FOUND_VERSION, m_LatestVersion);
    findAsset(release["assets"].toArray());
    qInfo() << "Update available:" << m_LatestVersion << "over" << (m_CurrentVersion.isEmpty() ? "a development build" : m_CurrentVersion)
            << (canInstall() ? "from" : "(not installable here)") << m_AssetUrl;
    setState(StateAvailable);
}

// The file for this kind of install, as release.yml names them
void AutoUpdateChecker::findAsset(const QJsonArray& assets)
{
    m_AssetUrl.clear();

    QString arch = QSysInfo::buildCpuArchitecture() == "x86_64" ? QString("x64") : QSysInfo::buildCpuArchitecture();
#ifdef Q_OS_WIN32
    QString prefix = QString("Moonlight-Windows-%1-").arg(arch);
    QString suffix = ".zip";
#else
    if (arch != "x64") {
        return;
    }
    QString prefix = "Moonlight-LinuxAppImage-";
    QString suffix = ".AppImage";
#endif

    for (const QJsonValue& value : assets) {
        QJsonObject asset = value.toObject();
        QString name = asset["name"].toString();
        if (!name.startsWith(prefix) || !name.endsWith(suffix)) {
            continue;
        }

        QUrl url(asset["browser_download_url"].toString());
        QString digest = asset["digest"].toString();
        m_AssetSize = (qint64)asset["size"].toDouble();
        m_AssetHash = QByteArray::fromHex(digest.mid(digest.indexOf(':') + 1).toLatin1());
        // Nothing gets installed that can't be checked
        if (!isAllowedUrl(url) || !digest.startsWith("sha256:") || m_AssetHash.size() != 32 || m_AssetSize <= 0) {
            qWarning() << "Unable to install" << name << "from" << url << "with digest" << digest;
            return;
        }
        m_AssetUrl = url;
        return;
    }
    qWarning() << "The release has no" << prefix + "*" + suffix;
}

QString AutoUpdateChecker::findInstallTarget() const
{
#if defined(Q_OS_WIN32)
    // A package has everything it needs beside it, unlike a build folder
    QDir dir(QCoreApplication::applicationDirPath());
    if (!dir.exists("Qt6Core.dll") || !dir.exists("MoonlightStream.exe")) {
        return QString();
    }
    // An MSI's folder is only for administrators
    QTemporaryFile test(dir.filePath("MoonlightUpdateTest-XXXXXX"));
    return test.open() ? dir.absolutePath() : QString();
#elif defined(APP_IMAGE)
    // Set by the AppImage's runtime
    QFileInfo image(qEnvironmentVariable("APPIMAGE"));
    return image.isFile() && image.isWritable() && QFileInfo(image.absolutePath()).isWritable() ?
                image.canonicalFilePath() : QString();
#else
    return QString();
#endif
}

void AutoUpdateChecker::install()
{
    if (m_State != StateAvailable || !canInstall()) {
        return;
    }

#ifdef Q_OS_WIN32
    m_WorkPath = QDir(m_InstallTarget).filePath(WORK_DIR);
    if (QDir(m_WorkPath).exists("old") && !QDir(m_WorkPath).exists("done")) {
        // An update was cut short while it moved files, so these can be the only ones left
        setState(StateAvailable, tr("An earlier update didn't finish. Its files are in %1.")
                                     .arg(QDir::toNativeSeparators(m_WorkPath)));
        return;
    }
    QDir(m_WorkPath).removeRecursively();
    if (!QDir().mkpath(m_WorkPath)) {
        failInstall(tr("Unable to write to %1.").arg(QDir::toNativeSeparators(m_InstallTarget)));
        return;
    }
    m_DownloadFile = std::make_unique<QFile>(QDir(m_WorkPath).filePath("package.zip"));
#else
    m_WorkPath = m_InstallTarget + ".update";
    m_DownloadFile = std::make_unique<QFile>(m_WorkPath);
#endif
    if (!m_DownloadFile->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        failInstall(tr("Unable to write to %1.").arg(QDir::toNativeSeparators(m_DownloadFile->fileName())));
        return;
    }
    m_DownloadHash = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);

    QNetworkRequest request(m_AssetUrl);
    request.setHeader(QNetworkRequest::UserAgentHeader, "Moonlight");
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    request.setTransferTimeout(NETWORK_TIMEOUT_MS);
#endif

    qInfo() << "Downloading" << m_AssetUrl;
    m_Progress = 0;
    emit progressChanged();
    setState(StateDownloading);
    m_Download = m_Nam->get(request);
    connect(m_Download, &QNetworkReply::readyRead, this, &AutoUpdateChecker::onDownloadData);
    connect(m_Download, &QNetworkReply::finished, this, &AutoUpdateChecker::onDownloadFinished);
}

void AutoUpdateChecker::cancelInstall()
{
    if (m_State == StateDownloading) {
        failInstall(QString());
    }
}

void AutoUpdateChecker::onDownloadData()
{
    QByteArray data = m_Download->readAll();
    m_DownloadHash->addData(data);
    if (m_DownloadFile->write(data) != data.size()) {
        failInstall(tr("Unable to save the update: %1").arg(m_DownloadFile->errorString()));
        return;
    }
    if (m_DownloadFile->pos() > m_AssetSize) {
        failInstall(tr("The download doesn't match the file in the release, so it wasn't installed."));
        return;
    }

    m_Progress = (qreal)m_DownloadFile->pos() / m_AssetSize;
    emit progressChanged();
}

void AutoUpdateChecker::onDownloadFinished()
{
    if (m_Download->error() != QNetworkReply::NoError) {
        failInstall(tr("The download failed: %1").arg(m_Download->errorString()));
        return;
    }
    if (m_Download->bytesAvailable() > 0) {
        onDownloadData();
        if (m_Download == nullptr) {
            return;
        }
    }
    m_Download->deleteLater();
    m_Download = nullptr;

    bool saved = m_DownloadFile->flush();
    bool matches = m_DownloadFile->pos() == m_AssetSize && m_DownloadHash->result() == m_AssetHash;
    m_DownloadFile->close();
    if (!saved) {
        failInstall(tr("Unable to save the update: %1").arg(m_DownloadFile->errorString()));
        return;
    }
    if (!matches) {
        failInstall(tr("The download doesn't match the file in the release, so it wasn't installed."));
        return;
    }

    setState(StateInstalling);
#ifdef Q_OS_WIN32
    extract();
#else
    // A running AppImage keeps the file it was started from, even once it's replaced
    QFile::setPermissions(m_WorkPath, QFile::permissions(m_InstallTarget) |
                                      QFileDevice::ReadOwner | QFileDevice::ExeOwner);
    if (rename(QFile::encodeName(m_WorkPath).constData(), QFile::encodeName(m_InstallTarget).constData()) != 0) {
        failInstall(tr("Unable to replace %1.").arg(m_InstallTarget));
        return;
    }
    finishInstall(m_InstallTarget);
#endif
}

// Back to where it can be tried again. Without an error, it was canceled.
void AutoUpdateChecker::failInstall(const QString& error)
{
    if (!error.isEmpty()) {
        qWarning() << "Update failed:" << error;
    }

    if (m_Download != nullptr) {
        QNetworkReply* download = m_Download;
        m_Download = nullptr;
        download->disconnect(this);
        download->abort();
        download->deleteLater();
    }
    if (m_DownloadFile != nullptr) {
        m_DownloadFile->close();
        m_DownloadFile->remove();
        m_DownloadFile.reset();
    }
#ifdef Q_OS_WIN32
    // Unless some of our files are still in there
    if (!QDir(m_WorkPath).exists("old")) {
        QDir(m_WorkPath).removeRecursively();
    }
#endif
    setState(StateAvailable, error);
}

void AutoUpdateChecker::extract()
{
#ifdef Q_OS_WIN32
    QDir work(m_WorkPath);
    if (!work.mkpath("new")) {
        failInstall(tr("Unable to write to %1.").arg(QDir::toNativeSeparators(m_WorkPath)));
        return;
    }

    // Windows' own tar (since Windows 10 1803) reads zip files, and leaves out any path that
    // goes outside the folder
    wchar_t systemDir[MAX_PATH];
    UINT length = GetSystemDirectoryW(systemDir, MAX_PATH);
    m_Extractor = new QProcess(this);
    m_Extractor->setProgram(QString::fromWCharArray(systemDir, length) + "/tar.exe");
    m_Extractor->setArguments({ "-x", "-f", "package.zip", "-C", "new" });
    m_Extractor->setWorkingDirectory(m_WorkPath);

    // Not on its error signal too, which comes as well as this one if it crashes
    auto done = [this](bool extracted) {
        QString output = QString::fromLocal8Bit(m_Extractor->readAllStandardError()).trimmed();
        m_Extractor->deleteLater();
        m_Extractor = nullptr;

        QDir files(QDir(m_WorkPath).filePath("new"));
        if (!extracted || !files.exists("Moonlight.exe") || !files.exists("MoonlightStream.exe")) {
            qWarning() << "Extracting the update failed:" << output;
            failInstall(tr("Unable to extract the update."));
            return;
        }

        QString error = replaceFiles();
        if (!error.isEmpty()) {
            failInstall(error);
            return;
        }
        finishInstall(QDir(m_InstallTarget).filePath("Moonlight.exe"));
    };
    connect(m_Extractor, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished), this,
            [done](int exitCode, QProcess::ExitStatus status) {
        done(status == QProcess::NormalExit && exitCode == 0);
    });
    connect(m_Extractor, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(false);
        }
    });
    m_Extractor->start();
#endif
}

// Moves the new files in and the ones they replace out, or changes nothing and returns an
// error. Windows lets the files of a running program be renamed, just not written or deleted.
QString AutoUpdateChecker::replaceFiles()
{
#ifdef Q_OS_WIN32
    QDir target(m_InstallTarget);
    QDir added(QDir(m_WorkPath).filePath("new"));
    QDir removed(QDir(m_WorkPath).filePath("old"));

    QStringList files;
    QDirIterator it(added.path(), QDir::Files | QDir::Hidden | QDir::System, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        files.append(added.relativeFilePath(it.next()));
    }
    // Whether settings are kept beside the program stays as it is
    files.removeAll("portable.dat");
    files.removeAll("portable.dat.inactive");

    auto move = [](const QString& from, const QString& to) {
        return MoveFileExW((LPCWSTR)QDir::toNativeSeparators(from).utf16(),
                           (LPCWSTR)QDir::toNativeSeparators(to).utf16(), 0) != FALSE;
    };

    QStringList movedOut, movedIn;
    QString failed;
    DWORD error = 0;
    removed.mkpath(".");
    for (const QString& file : std::as_const(files)) {
        QString folder = QFileInfo(file).path();
        target.mkpath(folder);
        removed.mkpath(folder);
        if (target.exists(file)) {
            if (!move(target.filePath(file), removed.filePath(file))) {
                error = GetLastError();
                failed = file;
                break;
            }
            movedOut.append(file);
        }
        if (!move(added.filePath(file), target.filePath(file))) {
            error = GetLastError();
            failed = file;
            break;
        }
        movedIn.append(file);
    }
    if (failed.isEmpty()) {
        qInfo() << "Replaced" << movedOut.size() << "files and added" << movedIn.size() - movedOut.size();
        return QString();
    }

    qWarning() << "Unable to replace" << failed << ":" << error;
    bool restored = true;
    for (const QString& file : std::as_const(movedIn)) {
        restored &= move(target.filePath(file), added.filePath(file));
    }
    for (const QString& file : std::as_const(movedOut)) {
        restored &= move(removed.filePath(file), target.filePath(file));
    }
    if (!restored) {
        return tr("Unable to replace %1, and some of the files from before are still in %2.")
                .arg(QDir::toNativeSeparators(failed), QDir::toNativeSeparators(removed.path()));
    }
    removed.removeRecursively();
    return tr("Unable to replace %1. Nothing was changed.").arg(QDir::toNativeSeparators(failed));
#else
    return QString();
#endif
}

void AutoUpdateChecker::finishInstall(const QString& program)
{
    qInfo() << "Installed" << m_LatestVersion;

#ifdef Q_OS_WIN32
    // Tells removeOldFiles() that nothing in there is needed anymore
    QFile done(QDir(m_WorkPath).filePath("done"));
    done.open(QIODevice::WriteOnly);
#endif

    // From the same folder, which is where portable.dat is looked for
    s_RestartProgram = program;
    s_RestartDir = QDir::currentPath();
    setState(StateInstalled);
}

void AutoUpdateChecker::restartIfInstalled()
{
    if (!s_RestartProgram.isEmpty() && !QProcess::startDetached(s_RestartProgram, {}, s_RestartDir)) {
        qWarning() << "Unable to start" << s_RestartProgram;
    }
}

// What the last update left. The version before may still be exiting, which keeps its files.
void AutoUpdateChecker::removeOldFiles()
{
#ifdef Q_OS_WIN32
    if (m_InstallTarget.isEmpty()) {
        return;
    }
    QDir work(QDir(m_InstallTarget).filePath(WORK_DIR));
    if (!work.exists("done")) {
        return;
    }

    // The mark goes last, so what can't be removed yet is tried again
    bool removed = QDir(work.filePath("new")).removeRecursively();
    removed &= QDir(work.filePath("old")).removeRecursively();
    if (removed) {
        work.removeRecursively();
    }
    else {
        QTimer::singleShot(10000, this, &AutoUpdateChecker::removeOldFiles);
    }
#endif
}
