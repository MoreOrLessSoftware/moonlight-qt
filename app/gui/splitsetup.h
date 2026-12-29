#pragma once

#include <QObject>
#include <QSize>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>

// For the split screen pages: the saved profiles (SplitProfilesView.qml), and for the setup page
// (SplitSetupView.qml) the stream heights each side can have, and the games on this PC a side can
// run instead
class SplitSetup : public QObject
{
    Q_OBJECT

public:
    explicit SplitSetup(QObject* parent = nullptr);

    // The saved profiles, as maps (see SplitProfiles)
    Q_INVOKABLE QVariantList getProfiles() const;
    Q_INVOKABLE QVariantMap getProfile(const QString& id) const;

    // Adds it, or replaces the one with its id. Returns it as saved.
    Q_INVOKABLE QVariantMap saveProfile(const QVariantMap& profile) const;
    Q_INVOKABLE void renameProfile(const QString& id, const QString& name) const;
    Q_INVOKABLE QString duplicateProfile(const QString& id) const;
    Q_INVOKABLE void deleteProfile(const QString& id) const;
    Q_INVOKABLE QString cleanName(const QString& name) const;
    Q_INVOKABLE bool isNameTaken(const QString& name, const QString& exceptId) const;
    Q_INVOKABLE QString getFreeName(const QString& name, const QString& exceptId) const;
    Q_INVOKABLE QString getLastProfile() const;
    Q_INVOKABLE void setLastProfile(const QString& id) const;

    // Puts the command that starts a profile on the clipboard
    Q_INVOKABLE void copyProfileCommand(const QString& name) const;

    // The size of each side's half (at an even split) of the display with this top left
    // corner, in pixels, as the split screen lays it out
    Q_INVOKABLE QSize getHalfSize(int x, int y, bool horizontal) const;

    // The heights a side can stream at, from lowest to highest: the ones in the resolution
    // list in the settings (the usual ones, the displays' and any custom ones) and the half's own
    Q_INVOKABLE QVariantList getHeights(int x, int y, bool horizontal) const;

    // Whether a side can run a game on this PC
    Q_INVOKABLE bool canPlayLocally() const;

    // The games on this PC, by name: maps with their id, name, takesArguments, steam (whether
    // Steam starts it) and usesSteamInput
    Q_INVOKABLE QVariantList getLocalGames() const;

    // Adds a program to them, returning its id, or an empty string if it isn't one
    Q_INVOKABLE QString addLocalGame(const QUrl& file) const;

    // A chosen file's path, as Windows shows it
    Q_INVOKABLE QString getFilePath(const QUrl& file) const;

    // Whether the other side's gamepads can be hidden from a game on this PC
    Q_INVOKABLE bool canHideGamepads() const;

    // Whether GameInput is installed. Without it, a hidden Xbox controller can be lost to the
    // side it plays on too.
    Q_INVOKABLE bool hasGameInput() const;

    // The audio devices a side can play on: maps with their value (the name, or empty for the
    // default device) and text. The ones that aren't connected are at the end, and the selected
    // one is always among them.
    Q_INVOKABLE QVariantList getAudioDevices(const QString& selected) const;

    // The speakers a side can play on, of the ones that device has: maps with their value (see
    // AudioOutput::names()) and text. The selected one is always among them.
    Q_INVOKABLE QVariantList getAudioOutputs(const QString& device, const QString& selected) const;

    // The stream executable, which runs split screens, as a native path
    Q_INVOKABLE QString getProgramPath() const;
};
