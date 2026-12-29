#include "splitsetup.h"

#include "settings/streamingpreferences.h"
#include "streaming/audio/audiooutput.h"
#include "streaming/hiddengamepads.h"
#include "streaming/localgame.h"
#include "streaming/splitprofiles.h"
#include "streaming/splitxboxgamepads.h"
#include "streaming/streamprocess.h"

#include <QClipboard>
#include <QDir>
#include <QGuiApplication>
#include <QScreen>

#include <algorithm>

// As the split screen aligns stream sizes
#define STREAM_SIZE_ALIGNMENT 8

static QSize screenPixelSize(QScreen* screen)
{
    QSize size = screen->geometry().size();
    qreal ratio = screen->devicePixelRatio();
    return QSize(qRound(size.width() * ratio), qRound(size.height() * ratio));
}

SplitSetup::SplitSetup(QObject* parent)
    : QObject(parent)
{
}

QVariantList SplitSetup::getProfiles() const
{
    return SplitProfiles::all();
}

QVariantMap SplitSetup::getProfile(const QString& id) const
{
    return SplitProfiles::get(id);
}

QVariantMap SplitSetup::saveProfile(const QVariantMap& profile) const
{
    QString id = SplitProfiles::save(profile);
    SplitProfiles::setLastId(id);
    return SplitProfiles::get(id);
}

void SplitSetup::renameProfile(const QString& id, const QString& name) const
{
    QVariantMap profile = SplitProfiles::get(id);
    if (!profile.isEmpty()) {
        profile["name"] = name;
        SplitProfiles::save(profile);
    }
}

QString SplitSetup::duplicateProfile(const QString& id) const
{
    return SplitProfiles::duplicate(id);
}

void SplitSetup::deleteProfile(const QString& id) const
{
    SplitProfiles::remove(id);
}

QString SplitSetup::cleanName(const QString& name) const
{
    return SplitProfiles::cleanName(name);
}

bool SplitSetup::isNameTaken(const QString& name, const QString& exceptId) const
{
    return SplitProfiles::isNameTaken(name, exceptId);
}

QString SplitSetup::getFreeName(const QString& name, const QString& exceptId) const
{
    return SplitProfiles::freeName(name, exceptId);
}

QString SplitSetup::getLastProfile() const
{
    return SplitProfiles::lastId();
}

void SplitSetup::setLastProfile(const QString& id) const
{
    SplitProfiles::setLastId(id);
}

void SplitSetup::copyProfileCommand(const QString& name) const
{
    // Names have no quotes in them (see SplitProfiles::cleanName())
    QGuiApplication::clipboard()->setText(QString("\"%1\" split \"%2\"").arg(getProgramPath(), name));
}

bool SplitSetup::canPlayLocally() const
{
#ifdef Q_OS_WIN32
    return true;
#else
    return false;
#endif
}

QVariantList SplitSetup::getLocalGames() const
{
    QVariantList list;
    const QList<LocalGame> games = LocalGame::all();
    for (const LocalGame& game : games) {
        list.append(QVariantMap {
            { "id", game.id },
            { "name", game.name },
            { "takesArguments", game.takesArguments() },
            { "steam", game.isSteamGame() },
            { "usesSteamInput", game.usesSteamInput() },
        });
    }
    return list;
}

QString SplitSetup::addLocalGame(const QUrl& file) const
{
    return LocalGame::add(file.toLocalFile()).id;
}

QString SplitSetup::getFilePath(const QUrl& file) const
{
    return QDir::toNativeSeparators(file.toLocalFile());
}

bool SplitSetup::canHideGamepads() const
{
    return HiddenGamepads::isAvailable();
}

bool SplitSetup::hasGameInput() const
{
    return SplitXboxGamepads::isInstalled();
}

QVariantList SplitSetup::getAudioDevices(const QString& selected) const
{
    QVariantList list = { QVariantMap { { "value", "" }, { "text", tr("Default device") } } };
    const QStringList devices = AudioOutput::devices();
    for (const QString& device : devices) {
        list.append(QVariantMap { { "value", device }, { "text", device } });
    }

    // The side plays on the default device until these are connected
    QStringList disconnected = AudioOutput::disconnectedDevices().keys();
    if (!selected.isEmpty() && !disconnected.contains(selected)) {
        disconnected.append(selected);
    }
    for (const QString& device : std::as_const(disconnected)) {
        if (devices.contains(device)) {
            continue;
        }
        list.append(QVariantMap { { "value", device }, { "text", tr("%1 (not connected)").arg(device) } });
    }
    return list;
}

QVariantList SplitSetup::getAudioOutputs(const QString& device, const QString& selected) const
{
    int channels = AudioOutput::deviceChannels(device);
    if (channels == 0 && !device.isEmpty()) {
        channels = AudioOutput::disconnectedDevices().value(device);
    }

    auto text = [channels](const QString& name) {
        if (name == "left") return channels == 2 ? tr("Left speaker") : tr("Left speakers");
        if (name == "right") return channels == 2 ? tr("Right speaker") : tr("Right speakers");
        if (name == "front-left") return tr("Front left");
        if (name == "front-right") return tr("Front right");
        if (name == "center") return tr("Center");
        if (name == "side-left") return tr("Side left");
        if (name == "side-right") return tr("Side right");
        // 5.1 has one pair behind the front, which are called surrounds
        if (name == "rear-left") return channels == 6 ? tr("Surround left") : tr("Rear left");
        if (name == "rear-right") return channels == 6 ? tr("Surround right") : tr("Rear right");
        return tr("All speakers");
    };

    QVariantList list;
    for (const QString& name : AudioOutput::names()) {
        bool available = AudioOutput::isAll(name) || !AudioOutput::channelsFor(name, channels).empty();
        // On stereo, the left and right speakers are the front ones
        bool offered = available && !(channels == 2 && name.startsWith("front-"));
        if (!offered && name != selected) {
            continue;
        }
        list.append(QVariantMap {
            { "value", name },
            { "text", available || channels == 0 ? text(name) : tr("%1 (not on this audio device)").arg(text(name)) },
        });
    }
    return list;
}

QString SplitSetup::getProgramPath() const
{
    return QDir::toNativeSeparators(StreamProcess::executablePath());
}

QSize SplitSetup::getHalfSize(int x, int y, bool horizontal) const
{
    QScreen* screen = QGuiApplication::primaryScreen();
    for (QScreen* candidate : QGuiApplication::screens()) {
        if (candidate->geometry().topLeft() == QPoint(x, y)) {
            screen = candidate;
            break;
        }
    }
    if (screen == nullptr) {
        return QSize();
    }

    QSize size = screenPixelSize(screen);
    if (horizontal) {
        size.setHeight(size.height() / 2);
    }
    else {
        size.setWidth(size.width() / 2);
    }
    return QSize(size.width() & ~(STREAM_SIZE_ALIGNMENT - 1), size.height() & ~(STREAM_SIZE_ALIGNMENT - 1));
}

QVariantList SplitSetup::getHeights(int x, int y, bool horizontal) const
{
    QList<int> heights = { 720, 1080, 1440, 2160 };
    for (QScreen* screen : QGuiApplication::screens()) {
        heights.append(screenPixelSize(screen).height());
    }
    for (const QString& resolution : StreamingPreferences::get()->customResolutions) {
        int height = resolution.section('x', 1, 1).toInt();
        if (height > 0) {
            heights.append(height);
        }
    }
    int halfHeight = getHalfSize(x, y, horizontal).height();
    if (halfHeight > 0) {
        heights.append(halfHeight);
    }

    std::sort(heights.begin(), heights.end());
    QVariantList list;
    int last = 0;
    for (int height : heights) {
        if (height != last) {
            list.append(height);
            last = height;
        }
    }
    return list;
}
