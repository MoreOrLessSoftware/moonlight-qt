#pragma once

#include "streaming/gamescript.h"

#include "settings/streamingpreferences.h"

#include <QMap>
#include <QPoint>
#include <QRect>
#include <QString>
#include <QStringList>

class CommandLineParser;

class GlobalCommandLineParser
{
public:
    enum ParseResult {
        NormalStartRequested,
        StreamRequested,
        QuitRequested,
        PairRequested,
        ListRequested,
        SplitRequested,
    };

    GlobalCommandLineParser();
    virtual ~GlobalCommandLineParser();

    ParseResult parse(const QStringList &args);
};

class QuitCommandLineParser
{
public:
    QuitCommandLineParser();
    virtual ~QuitCommandLineParser();

    void parse(const QStringList &args);

    QString getHost() const;

private:
    QString m_Host;
};

class PairCommandLineParser
{
public:
    PairCommandLineParser();
    virtual ~PairCommandLineParser();

    void parse(const QStringList &args);

    QString getHost() const;
    QString getPredefinedPin() const;

private:
    QString m_Host;
    QString m_PredefinedPin;
};

class StreamCommandLineParser
{
public:
    StreamCommandLineParser();
    virtual ~StreamCommandLineParser();

    void parse(const QStringList &args, StreamingPreferences *preferences);

    QString getHost() const;
    QString getAppName() const;

    // Set when the GUI hands the stream off: the app's ID (0 to find it by name), the GUI's
    // process (which waits for us, 0 if none) and the display the GUI was on
    int getAppId() const;
    qint64 getGuiPid() const;

    // Arguments for the host's plugins (--launch-arg): a JSON object keyed by plugin ID, or empty
    QString getLaunchArgs() const;

    // Whether to stream without the QML GUI, as the stream process does
    bool isStreamProcess() const;
    bool getDisplayOrigin(QPoint* origin) const;

    // Set when we're one side of a split screen (see SplitScreen)
    bool getSplit(QRect* rect, int* side, QString* pipe, QString* gamepads) const;
    // Its audio device (empty for the default one), speakers (see AudioOutput::names()) and
    // volume in percent
    QString getAudioDevice() const;
    QString getAudioOutput() const;
    int getAudioVolume() const;

private:
    friend class SplitCommandLineParser;

    // The options 'stream' takes, which 'split' takes too
    void addOptions(CommandLineParser& parser) const;
    void applyOptions(CommandLineParser& parser, StreamingPreferences* preferences) const;

    QString m_Host;
    QString m_AppName;
    int m_AppId = 0;
    qint64 m_GuiPid = 0;
    QString m_LaunchArgs;
    bool m_StreamProcess = false;
    QPoint m_DisplayOrigin;
    bool m_HasDisplayOrigin = false;
    QRect m_SplitRect;
    int m_SplitSide = 0;
    QString m_SplitPipe;
    QString m_SplitGamepads;
    QString m_AudioDevice;
    QString m_AudioOutput;
    int m_AudioVolume = 100;
    QMap<QString, StreamingPreferences::WindowMode> m_WindowModeMap;
    QMap<QString, StreamingPreferences::AudioConfig> m_AudioConfigMap;
    QMap<QString, StreamingPreferences::VideoCodecConfig> m_VideoCodecMap;
    QMap<QString, StreamingPreferences::VideoDecoderSelection> m_VideoDecoderMap;
    QMap<QString, StreamingPreferences::CaptureSysKeysMode> m_CaptureSysKeysModeMap;
    QMap<QString, StreamingPreferences::PerfOverlayMode> m_PerfOverlayModeMap;
};

// "split <host1> <app1> <host2> <app2>": two streams at once, each in half the display
class SplitCommandLineParser
{
public:
    SplitCommandLineParser();
    virtual ~SplitCommandLineParser();

    // Also applies the stream options to the preferences, as the streams will
    void parse(const QStringList &args, StreamingPreferences *preferences);

    QString getHost(int side) const;
    QString getAppName(int side) const;

    // Whether this side runs a game on this PC (its host is "local") rather than streaming.
    // At most one does. Its app is then the game's name, Steam app ID or executable.
    bool isLocal(int side) const;

    // The local game's own command line arguments (--local-args)
    QStringList getLocalArguments() const;

    // The scripts to run before and after the local game (--local-before, --local-after and
    // their arguments)
    GameScript getBeforeScript() const;
    GameScript getAfterScript() const;

    // Whether to restart Steam before the local game (--restart-steam)
    bool restartSteam() const;

    // As given with --gamepads1/2 (IDs separated with ';'), or empty
    QString getGamepads(int side) const;

    bool isHorizontal() const;
    bool skipGamepadSelector() const;
    bool getDisplayOrigin(QPoint* origin) const;

    // The stream options to pass on to a side's stream: those for both, then its own
    // (--fps1, --video-codec1 and launch arguments), which override the ones for both
    QStringList getStreamOptions(int side) const;

    // A side's stream height from --height1/2, or 0 for its half's own
    int getHeight(int side) const;

    // A side's bitrate in Kbps from --bitrate1/2, or 0 for the one for both
    int getBitrate(int side) const;

    // The audio device a side plays on, from --audio-device1/2, or empty for the default one
    QString getAudioDevice(int side) const;

    // The speakers a side plays on, from --audio-output1/2 (see AudioOutput::names())
    QString getAudioOutput(int side) const;

private:
    QString m_Hosts[2];
    QString m_AppNames[2];
    QString m_Gamepads[2];
    bool m_Horizontal = false;
    bool m_SkipGamepadSelector = false;
    QPoint m_DisplayOrigin;
    bool m_HasDisplayOrigin = false;
    QStringList m_StreamOptions;
    QStringList m_LaunchArgOptions[2];
    QStringList m_SideOptions[2];
    int m_Heights[2] = { 0, 0 };
    int m_Bitrates[2] = { 0, 0 };
    QString m_AudioDevices[2];
    QString m_AudioOutputs[2];
    QStringList m_LocalArguments;
    GameScript m_BeforeScript;
    GameScript m_AfterScript;
    bool m_RestartSteam = false;
};

class ListCommandLineParser
{
public:
    ListCommandLineParser();
    virtual ~ListCommandLineParser();

    void parse(const QStringList &args);

    QString getHost() const;
    bool isPrintCSV() const;
    bool isVerbose() const;

private:
    QString m_Host;
    bool m_PrintCSV;
    bool m_Verbose;
};
