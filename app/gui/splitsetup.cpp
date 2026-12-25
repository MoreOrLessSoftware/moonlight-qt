#include "splitsetup.h"

#include "settings/streamingpreferences.h"
#include "streaming/hiddengamepads.h"
#include "streaming/localgame.h"

#include <QDir>
#include <QGuiApplication>
#include <QScreen>
#include <QSettings>

#include <algorithm>

#define SER_LAST_SPLIT "splitscreen/last"
#define SER_GAME_ARGUMENTS "splitscreen/gamearguments"
#define SER_RESTART_STEAM "splitscreen/restartsteam"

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

QVariantMap SplitSetup::loadLastSplit() const
{
    return QSettings().value(SER_LAST_SPLIT).toMap();
}

void SplitSetup::saveLastSplit(const QVariantMap& split) const
{
    QSettings().setValue(SER_LAST_SPLIT, split);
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
    const QVariantMap arguments = QSettings().value(SER_GAME_ARGUMENTS).toMap();
    const QVariantMap restartSteam = QSettings().value(SER_RESTART_STEAM).toMap();
    const QList<LocalGame> games = LocalGame::all();
    for (const LocalGame& game : games) {
        list.append(QVariantMap {
            { "id", game.id },
            { "name", game.name },
            { "arguments", arguments.value(game.id).toString() },
            { "takesArguments", game.takesArguments() },
            { "steam", game.isSteamGame() },
            { "restartSteam", restartSteam.contains(game.id) ? restartSteam.value(game.id).toBool() : game.usesSteamInput() },
        });
    }
    return list;
}

QString SplitSetup::addLocalGame(const QUrl& file) const
{
    return LocalGame::add(file.toLocalFile()).id;
}

void SplitSetup::saveGameOptions(const QString& gameId, const QString& arguments, bool restartSteam) const
{
    QSettings settings;
    QVariantMap saved = settings.value(SER_GAME_ARGUMENTS).toMap();
    if (arguments.isEmpty()) {
        saved.remove(gameId);
    }
    else {
        saved[gameId] = arguments;
    }
    settings.setValue(SER_GAME_ARGUMENTS, saved);

    QVariantMap restart = settings.value(SER_RESTART_STEAM).toMap();
    restart[gameId] = restartSteam;
    settings.setValue(SER_RESTART_STEAM, restart);
}

bool SplitSetup::canHideGamepads() const
{
    return HiddenGamepads::isAvailable();
}

QString SplitSetup::getProgramPath() const
{
    return QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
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
