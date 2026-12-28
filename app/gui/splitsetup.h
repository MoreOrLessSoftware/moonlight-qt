#pragma once

#include <QObject>
#include <QSize>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

// For the split screen setup page (SplitSetupView.qml): the last split chosen on it, the
// stream heights each side can have, and the games on this PC a side can run instead
class SplitSetup : public QObject
{
    Q_OBJECT

public:
    explicit SplitSetup(QObject* parent = nullptr);

    // The values last chosen on the page, or an empty map
    Q_INVOKABLE QVariantMap loadLastSplit() const;
    Q_INVOKABLE void saveLastSplit(const QVariantMap& split) const;

    // The size of each side's half (at an even split) of the display with this top left
    // corner, in pixels, as the split screen lays it out
    Q_INVOKABLE QSize getHalfSize(int x, int y, bool horizontal) const;

    // The heights a side can stream at, from lowest to highest: the ones in the resolution
    // list in the settings (the usual ones, the displays' and any custom ones) and the half's own
    Q_INVOKABLE QVariantList getHeights(int x, int y, bool horizontal) const;

    // Whether a side can run a game on this PC
    Q_INVOKABLE bool canPlayLocally() const;

    // The games on this PC, by name: maps with their id, name, arguments (the ones given last
    // time), takesArguments, steam (whether Steam starts it) and restartSteam (whether to
    // restart Steam first: as last time, or if the game uses Steam Input) and scripts (see
    // saveGameScripts())
    Q_INVOKABLE QVariantList getLocalGames() const;

    // Adds a program to them, returning its id, or an empty string if it isn't one
    Q_INVOKABLE QString addLocalGame(const QUrl& file) const;

    Q_INVOKABLE void saveGameOptions(const QString& gameId, const QString& arguments, bool restartSteam) const;

    // The PowerShell scripts to run around a game: a map with before, beforeArguments, after and
    // afterArguments
    Q_INVOKABLE void saveGameScripts(const QString& gameId, const QVariantMap& scripts) const;

    // A chosen file's path, as Windows shows it
    Q_INVOKABLE QString getFilePath(const QUrl& file) const;

    // Whether the other side's gamepads can be hidden from a game on this PC
    Q_INVOKABLE bool canHideGamepads() const;

    // Whether GameInput is installed. Without it, a hidden Xbox controller can be lost to the
    // side it plays on too.
    Q_INVOKABLE bool hasGameInput() const;

    // The audio devices a side can play on: maps with their value (the name, or empty for the
    // default device) and text. The selected one is always among them.
    Q_INVOKABLE QVariantList getAudioDevices(const QString& selected) const;

    // The speakers a side can play on, of the ones that device has: maps with their value (see
    // AudioOutput::names()) and text. The selected one is always among them.
    Q_INVOKABLE QVariantList getAudioOutputs(const QString& device, const QString& selected) const;

    // This executable, which takes the split command, as a native path
    Q_INVOKABLE QString getProgramPath() const;
};
