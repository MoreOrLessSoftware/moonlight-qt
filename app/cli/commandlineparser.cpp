#include "commandlineparser.h"
#include "streaming/audio/audiooutput.h"
#include "streaming/splitprofiles.h"

#include <QCommandLineParser>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QRegularExpression>

#if defined(Q_OS_WIN)
#include <qt_windows.h>
#endif

static bool inRange(int value, int min, int max)
{
    return value >= min && value <= max;
}

// This method returns key's value from QMap where the key is a QString.
// Key matching is case insensitive.
template <typename T>
static T mapValue(QMap<QString, T> map, QString key)
{
    for(auto& item : map.toStdMap()) {
        if (QString::compare(item.first, key, Qt::CaseInsensitive) == 0) {
            return item.second;
        }
    }
    return T();
}

class CommandLineParser : public QCommandLineParser
{
public:
    enum MessageType {
        Info,
        Error
    };

    void setupCommonOptions()
    {
        setSingleDashWordOptionMode(QCommandLineParser::ParseAsLongOptions);
        addHelpOption();
        addVersionOption();
    }

    void handleHelpAndVersionOptions()
    {
        if (isSet("help")) {
            showInfo(helpText());
        }
        if (isSet("version")) {
            showVersion();
        }
    }

    void handleUnknownOptions()
    {
        if (!unknownOptionNames().isEmpty()) {
            showError(QString("Unknown options: %1").arg(unknownOptionNames().join(", ")));
        }
    }

    void showMessage(QString message, MessageType type) const
    {
        message = message.endsWith('\n') ? message : message + '\n';
        fputs(qPrintable(message), type == Info ? stdout : stderr);
    }

    [[ noreturn ]] void showInfo(QString message) const
    {
        showMessage(message, Info);
        exit(0);
    }

    [[ noreturn ]] void showError(QString message) const
    {
        showMessage(message + "\n\n" + helpText(), Error);
        exit(1);
    }

    int getIntOption(QString name) const
    {
        bool ok;
        int intValue = value(name).toInt(&ok);
        if (!ok) {
            showError(QString("Invalid %1 value: %2").arg(name, value(name)));
        }
        return intValue;
    }

    // 1 for --name, 0 for --no-name (the last one given wins), -1 if neither was given
    int getToggleOptionState(QString name) const
    {
        QRegularExpression re(QString("^(%1|no-%1)$").arg(name));
        QStringList options = optionNames().filter(re);
        if (options.isEmpty()) {
            return -1;
        }
        return options.last() == name ? 1 : 0;
    }

    bool getToggleOptionValue(QString name, bool defaultValue) const
    {
        QRegularExpression re(QString("^(%1|no-%1)$").arg(name));
        QStringList options = optionNames().filter(re);
        if (options.isEmpty()) {
            return defaultValue;
        } else {
            return options.last() == name;
        }
    }

    QString getChoiceOptionValue(QString name) const
    {
        if (!m_Choices[name].contains(value(name), Qt::CaseInsensitive)) {
            showError(QString("Invalid %1 choice: %2").arg(name, value(name)));
        }
        return value(name);
    }

    QPair<int,int> getResolutionOptionValue(QString name) const
    {
        static QRegularExpression re("^(\\d+)x(\\d+)$", QRegularExpression::CaseInsensitiveOption);
        auto match = re.match(value(name));
        if (!match.hasMatch()) {
            showError(QString("Invalid %1 format: %2").arg(name, value(name)));
        }
        return qMakePair(match.captured(1).toInt(), match.captured(2).toInt());
    }

    void addFlagOption(QString name, QString descriptiveName)
    {
        addOption(QCommandLineOption(name, QString("Use %1.").arg(descriptiveName)));
    }

    void addToggleOption(QString name, QString descriptiveName)
    {
        addOption(QCommandLineOption(name, QString("Use %1.").arg(descriptiveName)));
        addOption(QCommandLineOption("no-" + name, QString("Do not use %1.").arg(descriptiveName)));
    }

    void addValueOption(QString name, QString descriptiveName)
    {
        addOption(QCommandLineOption(name, QString("Specify %1 to use.").arg(descriptiveName), name));
        m_ValueOptions.append(name);
    }

    void addValueOption(const QCommandLineOption& option)
    {
        addOption(option);
        m_ValueOptions.append(option.names());
    }

    // Whether the option is followed by a value
    bool takesValue(const QString& name) const
    {
        return m_ValueOptions.contains(name);
    }

    // For the GUI and the stream process to pass things between them
    void addHiddenValueOption(QString name)
    {
        QCommandLineOption option(name, QString(), name);
        option.setFlags(QCommandLineOption::HiddenFromHelp);
        addOption(option);
        m_ValueOptions.append(name);
    }

    void addHiddenFlagOption(QString name)
    {
        QCommandLineOption option(name, QString());
        option.setFlags(QCommandLineOption::HiddenFromHelp);
        addOption(option);
    }

    void addChoiceOption(QString name, QString descriptiveName, QStringList choices)
    {
        addOption(QCommandLineOption(name, QString("Select %1: %2.").arg(descriptiveName, choices.join('/')), name));
        m_Choices[name] = choices;
        m_ValueOptions.append(name);
    }

private:
    QMap<QString, QStringList> m_Choices;
    QStringList m_ValueOptions;
};

GlobalCommandLineParser::GlobalCommandLineParser()
{
}

GlobalCommandLineParser::~GlobalCommandLineParser()
{
}

GlobalCommandLineParser::ParseResult GlobalCommandLineParser::parse(const QStringList &args)
{
    CommandLineParser parser;
    parser.setupCommonOptions();
    parser.setApplicationDescription(
        "\n"
        "Starts Moonlight normally if no arguments are given.\n"
        "\n"
        "Available actions:\n"
        "  list            List the available apps on a host\n"
        "  quit            Quit the currently running app\n"
        "  stream          Start streaming an app\n"
        "  split           Stream from two hosts at once, side by side\n"
        "  pair            Pair a new host\n"
        "\n"
        "See 'moonlight <action> --help' for help of specific action."
    );
    parser.addPositionalArgument("action", "Action to execute", "<action>");
    parser.parse(args);
    auto posArgs = parser.positionalArguments();

    if (posArgs.isEmpty()) {
        // This method will not return and terminates the process if --version
        // or --help is specified
        parser.handleHelpAndVersionOptions();
        parser.handleUnknownOptions();
        return NormalStartRequested;
    }
    else {
        // If users supply arguments that accept values prior to the "quit"
        // or "stream" positional arguments, we will not be able to correctly
        // parse the value out of the input because this QCommandLineParser
        // doesn't know about all of the options that "quit" and "stream"
        // commands can accept. To work around this issue, we just look
        // for "quit" or "stream" positional arguments anywhere.
        for (int i = 0; i < posArgs.size(); i++) {
            QString action = posArgs.at(i).toLower();
            if (action == "quit") {
                return QuitRequested;
            } else if (action == "stream") {
                return StreamRequested;
            } else if (action == "split") {
                return SplitRequested;
            } else if (action == "pair") {
                return PairRequested;
            } else if (action == "list") {
                return ListRequested;
            }
        }

        parser.showError("Invalid action");
    }
}

QuitCommandLineParser::QuitCommandLineParser()
{
}

QuitCommandLineParser::~QuitCommandLineParser()
{
}

void QuitCommandLineParser::parse(const QStringList &args)
{
    CommandLineParser parser;
    parser.setupCommonOptions();
    parser.setApplicationDescription(
        "\n"
        "Quit the currently running app on the given host."
    );
    parser.addPositionalArgument("quit", "quit running app");
    parser.addPositionalArgument("host", "Host computer name, UUID, or IP address", "<host>");

    if (!parser.parse(args)) {
        parser.showError(parser.errorText());
    }

    parser.handleUnknownOptions();

    // This method will not return and terminates the process if --version or
    // --help is specified
    parser.handleHelpAndVersionOptions();

    // Verify that host has been provided
    auto posArgs = parser.positionalArguments();
    if (posArgs.length() < 2) {
        parser.showError("Host not provided");
    }
    m_Host = parser.positionalArguments().at(1);
}

QString QuitCommandLineParser::getHost() const
{
    return m_Host;
}

PairCommandLineParser::PairCommandLineParser()
{
}

PairCommandLineParser::~PairCommandLineParser()
{
}

void PairCommandLineParser::parse(const QStringList &args)
{
    CommandLineParser parser;
    parser.setupCommonOptions();
    parser.setApplicationDescription(
        "\n"
        "Pair with the specified host."
    );
    parser.addPositionalArgument("pair", "pair host");
    parser.addPositionalArgument("host", "Host computer name, UUID, or IP address", "<host>");
    parser.addValueOption("pin", "4 digit pairing PIN");

    if (!parser.parse(args)) {
        parser.showError(parser.errorText());
    }

    parser.handleUnknownOptions();

    // This method will not return and terminates the process if --version or
    // --help is specified
    parser.handleHelpAndVersionOptions();

    // Verify that host has been provided
    auto posArgs = parser.positionalArguments();
    if (posArgs.length() < 2) {
        parser.showError("Host not provided");
    }
    m_Host = parser.positionalArguments().at(1);
    m_PredefinedPin = parser.value("pin");
    if (!m_PredefinedPin.isEmpty() && m_PredefinedPin.length() != 4) {
        parser.showError("PIN must be 4 digits");
    }
}

QString PairCommandLineParser::getHost() const
{
    return m_Host;
}

QString PairCommandLineParser::getPredefinedPin() const
{
    return m_PredefinedPin;
}

StreamCommandLineParser::StreamCommandLineParser()
{
    m_WindowModeMap = {
        {"fullscreen", StreamingPreferences::WM_FULLSCREEN},
        {"windowed",   StreamingPreferences::WM_WINDOWED},
        {"borderless", StreamingPreferences::WM_FULLSCREEN_DESKTOP},
    };
    m_AudioConfigMap = {
        {"stereo",       StreamingPreferences::AC_STEREO},
        {"5.1-surround", StreamingPreferences::AC_51_SURROUND},
        {"7.1-surround", StreamingPreferences::AC_71_SURROUND},
    };
    m_VideoCodecMap = {
        {"auto",  StreamingPreferences::VCC_AUTO},
        {"H.264", StreamingPreferences::VCC_FORCE_H264},
        {"HEVC",  StreamingPreferences::VCC_FORCE_HEVC},
        {"AV1", StreamingPreferences::VCC_FORCE_AV1},
        {"PyroWave", StreamingPreferences::VCC_FORCE_PYROWAVE},
    };
    m_VideoDecoderMap = {
        {"auto",     StreamingPreferences::VDS_AUTO},
        {"software", StreamingPreferences::VDS_FORCE_SOFTWARE},
        {"hardware", StreamingPreferences::VDS_FORCE_HARDWARE},
    };
    m_CaptureSysKeysModeMap = {
        {"never",      StreamingPreferences::CSK_OFF},
        {"fullscreen", StreamingPreferences::CSK_FULLSCREEN},
        {"always",     StreamingPreferences::CSK_ALWAYS},
    };
    m_PerfOverlayModeMap = {
        {"off",             StreamingPreferences::POM_OFF},
        {"minimal",         StreamingPreferences::POM_MINIMAL},
        {"minimal-latency", StreamingPreferences::POM_MINIMAL_LATENCY},
        {"compact",         StreamingPreferences::POM_COMPACT},
        {"compact-latency", StreamingPreferences::POM_COMPACT_LATENCY},
        {"basic",           StreamingPreferences::POM_BASIC},
        {"detailed",        StreamingPreferences::POM_DETAILED},
        {"detailed-offset", StreamingPreferences::POM_DETAILED_OFFSET},
    };
}

StreamCommandLineParser::~StreamCommandLineParser()
{
}

void StreamCommandLineParser::parse(const QStringList &args, StreamingPreferences *preferences)
{
    CommandLineParser parser;
    parser.setupCommonOptions();
    parser.setApplicationDescription(
        "\n"
        "Starts directly streaming a given app."
    );
    parser.addPositionalArgument("stream", "Start stream");

    // Add other arguments and options
    parser.addPositionalArgument("host", "Host computer name, UUID, or IP address", "<host>");
    parser.addPositionalArgument("app", "App to stream", "\"<app>\"");

    addOptions(parser);

    // For the split screen's coordinator to tell one of its streams where it goes
    parser.addHiddenValueOption("split-rect");
    parser.addHiddenValueOption("split-side");
    parser.addHiddenValueOption("split-pipe");
    parser.addHiddenValueOption("split-gamepads");
    parser.addHiddenValueOption("split-audio-device");
    parser.addHiddenValueOption("split-audio-output");
    parser.addHiddenValueOption("split-volume");

    if (!parser.parse(args)) {
        parser.showError(parser.errorText());
    }

    parser.handleUnknownOptions();

    applyOptions(parser, preferences);

    // Verify that both host and app has been provided
    auto posArgs = parser.positionalArguments();
    if (posArgs.length() < 2) {
        parser.showError("Host not provided");
    }
    m_Host = parser.positionalArguments().at(1);

    if (posArgs.length() < 3) {
        parser.showError("App not provided");
    }
    m_AppName = parser.positionalArguments().at(2);

    // Plugin IDs can have dots in them, but argument names can't
    static const QRegularExpression k_LaunchArg("^([a-z0-9][a-z0-9._-]*)\\.([A-Za-z0-9_-]+)=(.*)$",
                                                QRegularExpression::DotMatchesEverythingOption);
    QJsonObject launchArgs;
    const QStringList launchArgValues = parser.values("launch-arg");
    for (const QString& launchArg : launchArgValues) {
        auto match = k_LaunchArg.match(launchArg);
        if (!match.hasMatch()) {
            parser.showError(QString("Invalid launch-arg: %1 (it should look like plugin.name=value)").arg(launchArg));
        }
        QJsonObject pluginArgs = launchArgs[match.captured(1)].toObject();
        pluginArgs[match.captured(2)] = match.captured(3);
        launchArgs[match.captured(1)] = pluginArgs;
    }
    if (!launchArgs.isEmpty()) {
        m_LaunchArgs = QString::fromUtf8(QJsonDocument(launchArgs).toJson(QJsonDocument::Compact));
    }

    // Passed by the GUI when it hands a stream to the stream process
    m_AppId = parser.value("app-id").toInt();
    m_GuiPid = parser.value("gui-pid").toLongLong();
    m_StreamProcess = parser.isSet("stream-process");
    if (parser.isSet("display-origin")) {
        QStringList origin = parser.value("display-origin").split(',');
        if (origin.size() == 2) {
            m_DisplayOrigin = QPoint(origin[0].toInt(), origin[1].toInt());
            m_HasDisplayOrigin = true;
        }
    }

    if (parser.isSet("split-rect")) {
        QStringList rect = parser.value("split-rect").split(',');
        if (rect.size() == 4) {
            m_SplitRect = QRect(rect[0].toInt(), rect[1].toInt(), rect[2].toInt(), rect[3].toInt());
        }
        if (m_SplitRect.isEmpty()) {
            parser.showError("Invalid split-rect");
        }
        m_SplitSide = parser.value("split-side").toInt();
        m_SplitPipe = parser.value("split-pipe");
        m_SplitGamepads = parser.value("split-gamepads");
        m_AudioDevice = parser.value("split-audio-device");
        m_AudioOutput = parser.value("split-audio-output");
        if (parser.isSet("split-volume")) {
            m_AudioVolume = parser.getIntOption("split-volume");
        }
    }
}

void StreamCommandLineParser::addOptions(CommandLineParser& parser) const
{
    parser.addFlagOption("720",  "1280x720 resolution");
    parser.addFlagOption("1080", "1920x1080 resolution");
    parser.addFlagOption("1440", "2560x1440 resolution");
    parser.addFlagOption("4K", "3840x2160 resolution");
    parser.addValueOption("resolution", "custom <width>x<height> resolution");
    parser.addToggleOption("vsync", "V-Sync");
    parser.addValueOption("fps", "FPS, or an exact rate such as 99.98 to ask the host for");
    parser.addToggleOption("fps-auto", "the display's exact refresh rate, asked of the host and allowing for its clock (as the FPS too without --fps, or a whole fraction of it near --fps)");
    parser.addValueOption(QCommandLineOption("fps-limit",
                                             "Frame rate limit to ask a MoreOrLessSoftware Sunshine host for: match (the stream's), "
                                             "vrr (3 under the stream's FPS), or an FPS such as 78 or 78.5.",
                                             "limit"));
    parser.addValueOption("bitrate", "bitrate in Kbps");
    parser.addValueOption("video-send-rate", "the rate in Mbps the host sends video at (0 for the host's own)");
    parser.addValueOption("video-fec", "the percentage of video error correction (-1 for the host's own)");
    parser.addValueOption("packet-size", "video packet size");
    parser.addChoiceOption("display-mode", "display mode", m_WindowModeMap.keys());
    parser.addChoiceOption("audio-config", "audio config", m_AudioConfigMap.keys());
    parser.addToggleOption("multi-controller", "multiple controller support");
    parser.addToggleOption("quit-after", "quit app after session");
    parser.addToggleOption("absolute-mouse", "remote desktop optimized mouse control");
    parser.addToggleOption("mouse-buttons-swap", "left and right mouse buttons swap");
    parser.addToggleOption("touchscreen-trackpad", "touchscreen in trackpad mode");
    parser.addToggleOption("game-optimization", "game optimizations");
    parser.addToggleOption("audio-on-host", "audio on host PC");
    parser.addToggleOption("frame-pacing", "frame pacing");
    parser.addToggleOption("mute-on-focus-loss", "mute audio when Moonlight window loses focus");
    parser.addToggleOption("background-gamepad", "background gamepad input");
    parser.addToggleOption("reverse-scroll-direction", "inverted scroll direction");
    parser.addToggleOption("swap-gamepad-buttons", "swap A/B and X/Y gamepad buttons (Nintendo-style) on every gamepad, instead of each gamepad's own setting");
    parser.addToggleOption("keep-awake", "prevent display sleep while streaming");
    parser.addToggleOption("performance-overlay", "show performance overlay");
    parser.addChoiceOption("stats-overlay", "performance overlay layout", m_PerfOverlayModeMap.keys());
    parser.addToggleOption("session-tracing", "session performance tracing, on hosts that offer it");
    parser.addToggleOption("hdr", "HDR streaming");
    parser.addToggleOption("yuv444", "YUV 4:4:4 sampling, if supported");
    parser.addChoiceOption("capture-system-keys", "capture system key combos", m_CaptureSysKeysModeMap.keys());
    parser.addChoiceOption("video-codec", "video codec", m_VideoCodecMap.keys());
    parser.addChoiceOption("video-decoder", "video decoder", m_VideoDecoderMap.keys());
    parser.addValueOption(QCommandLineOption("preset",
                                             "Apply a saved video preset first, so any other options override its values.",
                                             "name"));
    parser.addValueOption(QCommandLineOption("launch-arg",
                                             "Pass an argument to one of the host's plugins, such as playnite.game=Tinykin. Can be given more than once.",
                                             "plugin.name=value"));
    parser.addHiddenValueOption("app-id");
    parser.addHiddenValueOption("display-origin");
    parser.addHiddenValueOption("gui-pid");
    parser.addHiddenFlagOption("stream-process");
}

void StreamCommandLineParser::applyOptions(CommandLineParser& parser, StreamingPreferences* preferences) const
{
    // Apply the video preset before any individual option so those can override it
    if (parser.isSet("preset")) {
        QString requestedPreset = parser.value("preset");
        QStringList presetNames = preferences->videoPresetNames();

        // Exact match first, then ignore case to make it easier to type
        QString presetName;
        if (presetNames.contains(requestedPreset)) {
            presetName = requestedPreset;
        }
        else {
            for (const QString& name : presetNames) {
                if (QString::compare(name, requestedPreset, Qt::CaseInsensitive) == 0) {
                    presetName = name;
                    break;
                }
            }
        }

        if (presetName.isEmpty()) {
            parser.showError(QString("Unknown video preset: %1\nAvailable presets: %2")
                             .arg(requestedPreset,
                                  presetNames.isEmpty() ? QString("(none saved)") : presetNames.join(", ")));
        }

        preferences->applyVideoPreset(presetName);
    }

    // Resolve display's width and height
    static QRegularExpression resolutionRexExp("^(720|1080|1440|4K|resolution)$");
    QStringList resoOptions = parser.optionNames().filter(resolutionRexExp);
    bool displaySet = !resoOptions.isEmpty();
    if (displaySet) {
        QString name = resoOptions.last();
        if (name == "720") {
            preferences->width  = 1280;
            preferences->height = 720;
        } else if (name == "1080") {
            preferences->width  = 1920;
            preferences->height = 1080;
        } else if (name == "1440") {
            preferences->width  = 2560;
            preferences->height = 1440;
        } else if (name == "4K") {
            preferences->width  = 3840;
            preferences->height = 2160;
        } else if (name == "resolution") {
            auto resolution = parser.getResolutionOptionValue(name);
            preferences->width  = resolution.first;
            preferences->height = resolution.second;
        }
    }

    // Resolve --fps option
    if (parser.isSet("fps")) {
        // A decimal, such as 99.98, also asks the host for exactly that rate
        bool ok;
        QString value = parser.value("fps");
        double fps = value.toDouble(&ok);
        if (!ok || fps <= 0) {
            parser.showError(QString("Invalid fps value: %1").arg(value));
        }
        preferences->fps = qMax(1, qRound(fps));
        preferences->exactFps = value.contains('.') ? fps : 0;
        if (!inRange(preferences->fps, 10, 480)) {
            fprintf(stderr, "Warning: FPS is out of the supported range (10 - 480 FPS). Performance may suffer!\n");
        }
    }

    // Resolve --fps-auto option, which overrides the setting. With the setting on, a decimal
    // --fps still wins.
    int fpsAuto = parser.getToggleOptionState("fps-auto");
    if (fpsAuto == 1) {
        if (preferences->exactFps > 0) {
            parser.showError("--fps-auto can't be used with a decimal --fps");
        }
        preferences->autoExactFps = true;
        preferences->fpsFromDisplay = !parser.isSet("fps");
    }
    else if (fpsAuto == 0) {
        preferences->autoExactFps = false;
    }

    // Resolve --fps-limit option
    if (parser.isSet("fps-limit")) {
        QString value = parser.value("fps-limit");
        if (value.compare("match", Qt::CaseInsensitive) == 0) {
            preferences->fpsLimitMode = StreamingPreferences::FLM_MATCH_STREAM;
        }
        else if (value.compare("vrr", Qt::CaseInsensitive) == 0) {
            preferences->fpsLimitMode = StreamingPreferences::FLM_VRR;
        }
        else {
            int limitX1000 = StreamingPreferences::parseFpsLimitX1000(value);
            if (limitX1000 <= 0) {
                parser.showError(QString("Invalid fps-limit value: %1 (use match, vrr, or 1 - 1000 FPS)").arg(value));
            }
            preferences->fpsLimitMode = StreamingPreferences::FLM_CUSTOM;
            preferences->customFpsLimitX1000 = limitX1000;
        }
    }

    // Resolve --packet-size option
    if (parser.isSet("packet-size")) {
        preferences->packetSize = parser.getIntOption("packet-size");
        if (preferences->packetSize < 1024) {
            parser.showError("Packet size must be greater than 1024 bytes");
        }
    }

    // Resolve --display option
    if (parser.isSet("display-mode")) {
        preferences->windowMode = mapValue(m_WindowModeMap, parser.getChoiceOptionValue("display-mode"));
    }

    // Resolve --vsync and --no-vsync options
    preferences->enableVsync = parser.getToggleOptionValue("vsync", preferences->enableVsync);

    // Resolve --audio-config option
    if (parser.isSet("audio-config")) {
        preferences->audioConfig = mapValue(m_AudioConfigMap, parser.getChoiceOptionValue("audio-config"));
    }

    // Resolve --multi-controller and --no-multi-controller options
    preferences->multiController = parser.getToggleOptionValue("multi-controller", preferences->multiController);

    // Resolve --quit-after and --no-quit-after options
    preferences->quitAppAfter = parser.getToggleOptionValue("quit-after", preferences->quitAppAfter);

    // Resolve --absolute-mouse and --no-absolute-mouse options
    preferences->absoluteMouseMode = parser.getToggleOptionValue("absolute-mouse", preferences->absoluteMouseMode);

    // Resolve --mouse-buttons-swap and --no-mouse-buttons-swap options
    preferences->swapMouseButtons = parser.getToggleOptionValue("mouse-buttons-swap", preferences->swapMouseButtons);

    // Resolve --touchscreen-trackpad and --no-touchscreen-trackpad options
    preferences->absoluteTouchMode = !parser.getToggleOptionValue("touchscreen-trackpad", !preferences->absoluteTouchMode);

    // Resolve --game-optimization and --no-game-optimization options
    preferences->gameOptimizations = parser.getToggleOptionValue("game-optimization", preferences->gameOptimizations);

    // Resolve --audio-on-host and --no-audio-on-host options
    preferences->playAudioOnHost = parser.getToggleOptionValue("audio-on-host", preferences->playAudioOnHost);

    // Resolve --frame-pacing and --no-frame-pacing options
    preferences->framePacing = parser.getToggleOptionValue("frame-pacing", preferences->framePacing);

    // Resolve --mute-on-focus-loss and --no-mute-on-focus-loss options
    preferences->muteOnFocusLoss = parser.getToggleOptionValue("mute-on-focus-loss", preferences->muteOnFocusLoss);

    // Resolve --background-gamepad and --no-background-gamepad options
    preferences->backgroundGamepad = parser.getToggleOptionValue("background-gamepad", preferences->backgroundGamepad);

    // Resolve --reverse-scroll-direction and --no-reverse-scroll-direction options
    preferences->reverseScrollDirection = parser.getToggleOptionValue("reverse-scroll-direction", preferences->reverseScrollDirection);

    // Resolve --swap-gamepad-buttons and --no-swap-gamepad-buttons options. Swapping is set per
    // gamepad; either option overrides that for every gamepad in this session.
    preferences->swapFaceButtonsOverride = parser.getToggleOptionState("swap-gamepad-buttons");

    // Resolve --keep-awake and --no-keep-awake options
    preferences->keepAwake = parser.getToggleOptionValue("keep-awake", preferences->keepAwake);

    // Resolve --session-tracing and --no-session-tracing options
    preferences->sessionTracing = parser.getToggleOptionValue("session-tracing", preferences->sessionTracing);

    // Resolve --performance-overlay and --no-performance-overlay options
    // On is the detailed layout, unless another layout is already chosen in the settings.
    if (!parser.getToggleOptionValue("performance-overlay", preferences->perfOverlayMode != StreamingPreferences::POM_OFF)) {
        preferences->perfOverlayMode = StreamingPreferences::POM_OFF;
    }
    else if (preferences->perfOverlayMode == StreamingPreferences::POM_OFF) {
        preferences->perfOverlayMode = StreamingPreferences::POM_DETAILED;
    }

    // Resolve --stats-overlay option, which wins over the one above
    if (parser.isSet("stats-overlay")) {
        preferences->perfOverlayMode = mapValue(m_PerfOverlayModeMap, parser.getChoiceOptionValue("stats-overlay"));
    }

    // Resolve --hdr and --no-hdr options
    preferences->enableHdr = parser.getToggleOptionValue("hdr", preferences->enableHdr);

    // Resolve --yuv444 and --no-yuv444 options
    preferences->enableYUV444 = parser.getToggleOptionValue("yuv444", preferences->enableYUV444);
    
    // Resolve --capture-system-keys option
    if (parser.isSet("capture-system-keys")) {
        preferences->captureSysKeysMode = mapValue(m_CaptureSysKeysModeMap, parser.getChoiceOptionValue("capture-system-keys"));
    }

    // Resolve --video-codec option
    if (parser.isSet("video-codec")) {
        preferences->videoCodecConfig = mapValue(m_VideoCodecMap, parser.getChoiceOptionValue("video-codec"));
    }

    // Resolve --bitrate option, after the options its default depends on
    if (parser.isSet("bitrate")) {
        preferences->bitrateKbps = parser.getIntOption("bitrate");
        if (!inRange(preferences->bitrateKbps, 500, 2500000)) {
            fprintf(stderr, "Warning: Bitrate is out of the supported range (500 - 2500000 Kbps). Performance may suffer!\n");
        }
    } else if (preferences->autoAdjustBitrate &&
               (displaySet || parser.isSet("fps") || parser.isSet("yuv444") || parser.isSet("no-yuv444") ||
                parser.isSet("video-codec"))) {
        // A bitrate that follows the default follows these options, as in the settings. One
        // picked by hand, saved or from a preset, is kept.
        preferences->bitrateKbps = preferences->getDefaultBitrate(
            preferences->width, preferences->height, preferences->fps, preferences->enableYUV444,
            preferences->videoCodecConfig);
    }

    // Resolve --video-send-rate option
    if (parser.isSet("video-send-rate")) {
        int rate = parser.getIntOption("video-send-rate");
        if (rate != 0 && (rate < MIN_VIDEO_SEND_RATE_MBPS || rate > MAX_VIDEO_SEND_RATE_MBPS)) {
            parser.showError(QString("Video send rate must be 0 or %1 - %2 Mbps")
                             .arg(MIN_VIDEO_SEND_RATE_MBPS).arg(MAX_VIDEO_SEND_RATE_MBPS));
        }
        preferences->videoSendRateMbps = rate;
    }

    // Resolve --video-fec option
    if (parser.isSet("video-fec")) {
        int fec = parser.getIntOption("video-fec");
        if (fec < -1 || fec > 255) {
            parser.showError("Video FEC must be -1 (the host's own) or 0 - 255%");
        }
        preferences->fecPercentage = fec;
    }

    // Resolve --video-decoder option
    if (parser.isSet("video-decoder")) {
        preferences->videoDecoderSelection = mapValue(m_VideoDecoderMap, parser.getChoiceOptionValue("video-decoder"));
    }

    // This method will not return and terminates the process if --version or
    // --help is specified
    parser.handleHelpAndVersionOptions();
}

int StreamCommandLineParser::getAppId() const
{
    return m_AppId;
}

qint64 StreamCommandLineParser::getGuiPid() const
{
    return m_GuiPid;
}

QString StreamCommandLineParser::getLaunchArgs() const
{
    return m_LaunchArgs;
}

bool StreamCommandLineParser::isStreamProcess() const
{
    return m_StreamProcess;
}

bool StreamCommandLineParser::getDisplayOrigin(QPoint* origin) const
{
    *origin = m_DisplayOrigin;
    return m_HasDisplayOrigin;
}

bool StreamCommandLineParser::getSplit(QRect* rect, int* side, QString* pipe, QString* gamepads) const
{
    *rect = m_SplitRect;
    *side = m_SplitSide;
    *pipe = m_SplitPipe;
    *gamepads = m_SplitGamepads;
    return !m_SplitRect.isEmpty();
}

QString StreamCommandLineParser::getAudioDevice() const
{
    return m_AudioDevice;
}

QString StreamCommandLineParser::getAudioOutput() const
{
    return m_AudioOutput;
}

int StreamCommandLineParser::getAudioVolume() const
{
    return m_AudioVolume;
}

QString StreamCommandLineParser::getHost() const
{
    return m_Host;
}

QString StreamCommandLineParser::getAppName() const
{
    return m_AppName;
}

SplitCommandLineParser::SplitCommandLineParser()
{
}

SplitCommandLineParser::~SplitCommandLineParser()
{
}

// "split <profile> [options]", with the profile's arguments in place of its name. The options stay
// after them, so they win.
static QStringList expandSplitProfile(const CommandLineParser& parser, const QStringList& args)
{
    const QString name = parser.positionalArguments().at(1);
    const QVariantMap profile = SplitProfiles::find(name);
    if (profile.isEmpty()) {
        const QStringList names = SplitProfiles::names();
        parser.showError(QString("No split screen is saved as '%1'. ").arg(name) +
                         (names.isEmpty() ? QString("None are saved yet.") : "The saved ones are:\n  " + names.join("\n  ")));
    }

    // One option, with its value if that's the next argument
    const auto optionLength = [&parser](const QStringList& list, int i, QString* option) {
        *option = list[i];
        while (option->startsWith('-')) {
            option->remove(0, 1);
        }
        bool hasInlineValue = option->contains('=');
        *option = option->section('=', 0, 0);
        return parser.takesValue(*option) && !hasInlineValue && i + 1 < list.size() ? 2 : 1;
    };

    QStringList options, optionNames;
    for (int i = 1; i < args.size();) {
        if (!args[i].startsWith('-') || args[i] == "-") {
            // "split" or the name
            i++;
            continue;
        }
        QString option;
        int length = optionLength(args, i, &option);
        options.append(args.mid(i, length));
        optionNames.append(option);
        i += length;
    }

    // An option for both sides replaces the profile's for each, which would win over it
    QStringList replaced;
    for (const char* option : { "bitrate", "fps", "video-codec" }) {
        if (optionNames.contains(option) || (qstrcmp(option, "fps") == 0 && optionNames.contains("fps-auto"))) {
            replaced << QString(option) + "1" << QString(option) + "2";
        }
    }

    QStringList expanded = { args.value(0), "split" };
    const QStringList saved = profile.value("args").toStringList();
    for (int i = 0; i < saved.size();) {
        QString option;
        int length = 1;
        if (saved[i].startsWith('-')) {
            length = optionLength(saved, i, &option);
        }
        if (option.isEmpty() || !replaced.contains(option)) {
            expanded.append(saved.mid(i, length));
        }
        i += length;
    }
    return expanded + options;
}

void SplitCommandLineParser::parse(const QStringList &givenArgs, StreamingPreferences *preferences)
{
    QStringList args = givenArgs;
    CommandLineParser parser;
    parser.setupCommonOptions();
    parser.setApplicationDescription(
        "\n"
        "Streams two apps from two hosts at once, each in half of the display, with\n"
        "the stream resolution of its half. Before the streams start, a screen asks\n"
        "which gamepads go to which host. Other options are as for 'stream'.\n"
        "\n"
        "A split screen saved in the GUI starts by its name: split \"<name>\". Options\n"
        "after it win over the saved ones.\n"
        "\n"
        "Either host can be 'local', to play a game installed on this PC in that half.\n"
        "Its app is then the game's name in Steam, its Steam app ID or the path of its\n"
        "executable."
    );
    parser.addPositionalArgument("split", "Start split-screen streams");
    parser.addPositionalArgument("host1", "First (left or top) host's name, UUID, or IP address", "<host1>");
    parser.addPositionalArgument("app1", "App to stream from the first host", "\"<app1>\"");
    parser.addPositionalArgument("host2", "Second (right or bottom) host's name, UUID, or IP address", "<host2>");
    parser.addPositionalArgument("app2", "App to stream from the second host", "\"<app2>\"");

    StreamCommandLineParser streamParser;
    streamParser.addOptions(parser);

    // Only ours, not passed to the streams
    static const QStringList k_SplitOptions = { "layout", "gamepads1", "gamepads2", "launch-arg1", "launch-arg2",
                                                "skip-gamepad-selector", "height1", "height2", "fps1", "fps2",
                                                "video-codec1", "video-codec2", "bitrate1", "bitrate2",
                                                "audio-output1", "audio-output2",
                                                "audio-device1", "audio-device2",
                                                "local-args", "local-before", "local-before-args",
                                                "local-after", "local-after-args", "restart-steam" };
    parser.addChoiceOption("layout", "the split: vertical (side by side) or horizontal (one above the other)",
                           { "vertical", "horizontal" });
    parser.addValueOption("gamepads1", "the first host's gamepads, as IDs separated with ';'");
    parser.addValueOption("gamepads2", "the second host's gamepads, as IDs separated with ';'");
    parser.addValueOption(QCommandLineOption("launch-arg1",
                                             "As --launch-arg, for the first host only. Overrides a --launch-arg of the same name.",
                                             "plugin.name=value"));
    parser.addValueOption(QCommandLineOption("launch-arg2",
                                             "As --launch-arg, for the second host only. Overrides a --launch-arg of the same name.",
                                             "plugin.name=value"));
    parser.addValueOption(QCommandLineOption("local-args",
                                             "Command line arguments for the game on this PC, when a host is 'local'. "
                                             "{width} and {height} become the size of its half in pixels.",
                                             "arguments"));
    parser.addValueOption(QCommandLineOption("local-before",
                                             "A PowerShell script to run before the game on this PC, which starts once it has ended.",
                                             "script"));
    parser.addValueOption(QCommandLineOption("local-before-args",
                                             "Arguments for the --local-before script, as typed in PowerShell. {width} and {height} work here too.",
                                             "arguments"));
    parser.addValueOption(QCommandLineOption("local-after",
                                             "A PowerShell script to run once the game on this PC has closed, even if the split screen ended before.",
                                             "script"));
    parser.addValueOption(QCommandLineOption("local-after-args",
                                             "Arguments for the --local-after script, as for --local-before-args.",
                                             "arguments"));
    parser.addOption(QCommandLineOption("restart-steam",
                                        "Restart Steam before the game on this PC, so games that use Steam Input don't get the other side's gamepads."));
    parser.addFlagOption("skip-gamepad-selector", "the gamepads given (or every gamepad on the first host) without asking");
    for (int side = 1; side <= 2; side++) {
        const char* which = side == 1 ? "first" : "second";
        parser.addValueOption(QCommandLineOption(QString("height%1").arg(side),
                                                 QString("The %1 host's stream height, with the width keeping its half's shape. "
                                                         "Its half's own height otherwise.").arg(which),
                                                 "height"));
        parser.addValueOption(QCommandLineOption(QString("fps%1").arg(side),
                                                 QString("As --fps, for the %1 host only.").arg(which),
                                                 "fps"));
        parser.addValueOption(QCommandLineOption(QString("video-codec%1").arg(side),
                                                 QString("As --video-codec, for the %1 host only: %2.")
                                                     .arg(which, streamParser.m_VideoCodecMap.keys().join('/')),
                                                 "codec"));
        parser.addValueOption(QCommandLineOption(QString("bitrate%1").arg(side),
                                                 QString("As --bitrate, for the %1 host only.").arg(which),
                                                 "bitrate"));
        parser.addValueOption(QCommandLineOption(QString("audio-device%1").arg(side),
                                                 QString("The audio device the %1 host plays on, by its name in Windows. "
                                                         "The default one otherwise, and while it isn't connected.").arg(which),
                                                 "device"));
        parser.addValueOption(QCommandLineOption(QString("audio-output%1").arg(side),
                                                 QString("The speakers the %1 host plays on, with everything mixed into them: %2.")
                                                     .arg(which, AudioOutput::names().join('/')),
                                                 "speakers"));
    }

    if (!parser.parse(args)) {
        parser.showError(parser.errorText());
    }

    parser.handleUnknownOptions();
    parser.handleHelpAndVersionOptions();

    if (parser.positionalArguments().length() == 2) {
        args = expandSplitProfile(parser, args);
        if (!parser.parse(args)) {
            parser.showError(parser.errorText());
        }
    }

    auto posArgs = parser.positionalArguments();
    if (posArgs.length() < 5) {
        parser.showError("The name of a saved split screen, or two hosts and two apps, are needed. Names with spaces need quotes.");
    }
    for (int i = 0; i < 2; i++) {
        m_Hosts[i] = posArgs.at(1 + i * 2);
        m_AppNames[i] = posArgs.at(2 + i * 2);
    }
    if (QString::compare(m_Hosts[0], m_Hosts[1], Qt::CaseInsensitive) == 0) {
        parser.showError(isLocal(0) ? "Only one side can be 'local'" :
                                      "The two hosts must be different: a host streams one session at a time");
    }
    m_LocalArguments = QProcess::splitCommand(parser.value("local-args"));
    m_BeforeScript.arguments = parser.value("local-before-args");
    m_AfterScript.arguments = parser.value("local-after-args");
    for (bool before : { true, false }) {
        QString path = parser.value(before ? "local-before" : "local-after");
        if (path.isEmpty()) {
            continue;
        }
        // Checked as the game starts, since one that's gone shouldn't keep it from playing
        if (!path.endsWith(".ps1", Qt::CaseInsensitive)) {
            parser.showError(QString("Not a PowerShell script (.ps1): %1").arg(path));
        }
        (before ? m_BeforeScript : m_AfterScript).path = QDir::toNativeSeparators(QFileInfo(path).absoluteFilePath());
    }
    m_RestartSteam = parser.isSet("restart-steam");

    if (parser.isSet("layout")) {
        m_Horizontal = parser.getChoiceOptionValue("layout").compare("horizontal", Qt::CaseInsensitive) == 0;
    }
    m_Gamepads[0] = parser.value("gamepads1");
    m_Gamepads[1] = parser.value("gamepads2");
    m_SkipGamepadSelector = parser.isSet("skip-gamepad-selector");
    for (int side = 0; side < 2; side++) {
        const QStringList launchArgs = parser.values(side == 0 ? "launch-arg1" : "launch-arg2");
        for (const QString& launchArg : launchArgs) {
            m_LaunchArgOptions[side] << "--launch-arg" << launchArg;
        }

        // Each side's own settings, given to its stream after the ones for both, so they win
        QString suffix = QString::number(side + 1);
        if (parser.isSet("height" + suffix)) {
            m_Heights[side] = parser.getIntOption("height" + suffix);
            if (m_Heights[side] < 64 || m_Heights[side] > 8640) {
                parser.showError(QString("Invalid height%1 value: %2").arg(suffix).arg(m_Heights[side]));
            }
        }
        if (parser.isSet("fps" + suffix)) {
            bool ok;
            QString value = parser.value("fps" + suffix);
            if (value.toDouble(&ok) <= 0 || !ok) {
                parser.showError(QString("Invalid fps%1 value: %2").arg(suffix, value));
            }
            m_SideOptions[side] << "--fps" << value;
        }
        if (parser.isSet("video-codec" + suffix)) {
            QString value = parser.value("video-codec" + suffix);
            bool known = false;
            for (const QString& codec : streamParser.m_VideoCodecMap.keys()) {
                known = known || codec.compare(value, Qt::CaseInsensitive) == 0;
            }
            if (!known) {
                parser.showError(QString("Invalid video-codec%1 choice: %2").arg(suffix, value));
            }
            m_SideOptions[side] << "--video-codec" << value;
        }
        if (parser.isSet("bitrate" + suffix)) {
            m_Bitrates[side] = parser.getIntOption("bitrate" + suffix);
            if (m_Bitrates[side] <= 0) {
                parser.showError(QString("Invalid bitrate%1 value: %2").arg(suffix).arg(m_Bitrates[side]));
            }
        }
        m_AudioDevices[side] = parser.value("audio-device" + suffix);
        if (parser.isSet("audio-output" + suffix)) {
            m_AudioOutputs[side] = parser.value("audio-output" + suffix).toLower();
            if (!AudioOutput::names().contains(m_AudioOutputs[side])) {
                parser.showError(QString("Invalid audio-output%1 choice: %2").arg(suffix, m_AudioOutputs[side]));
            }
        }
    }

    if (parser.isSet("display-origin")) {
        QStringList origin = parser.value("display-origin").split(',');
        if (origin.size() == 2) {
            m_DisplayOrigin = QPoint(origin[0].toInt(), origin[1].toInt());
            m_HasDisplayOrigin = true;
        }
    }

    // The options for the streams: everything but the positional arguments, our own
    // options and the ones each stream gets from us
    static const QStringList k_NotForwarded = {
        "720", "1080", "1440", "4K", "resolution", "display-mode", "display-origin",
        "app-id", "gui-pid", "stream-process", "help", "version",
    };
    for (int i = 1; i < args.size(); i++) {
        const QString& arg = args.at(i);
        if (!arg.startsWith('-') || arg == "-") {
            continue;
        }

        QString name = arg;
        while (name.startsWith('-')) {
            name.remove(0, 1);
        }
        bool hasInlineValue = name.contains('=');
        if (hasInlineValue) {
            name = name.left(name.indexOf('='));
        }
        bool hasValue = parser.takesValue(name) && !hasInlineValue && i + 1 < args.size();

        if (k_SplitOptions.contains(name) || k_NotForwarded.contains(name)) {
            if (k_NotForwarded.mid(0, 5).contains(name)) {
                fprintf(stderr, "Warning: each stream's resolution is the size of its half of the display, so --%s is ignored\n",
                        qPrintable(name));
            }
        }
        else {
            m_StreamOptions.append(arg);
            if (hasValue) {
                m_StreamOptions.append(args.at(i + 1));
            }
        }

        if (hasValue) {
            i++;
        }
    }

    // The settings the streams start from, with these options, to pass on what they
    // can't work out alone (the bitrate, which would otherwise follow the resolution).
    // Each side's launch arguments are only there to be checked before anything starts.
    QStringList streamArgs = { args.value(0), "stream", m_Hosts[isLocal(0) ? 1 : 0], m_AppNames[isLocal(0) ? 1 : 0] };
    streamArgs.append(m_StreamOptions);
    streamArgs.append(m_LaunchArgOptions[0]);
    streamArgs.append(m_LaunchArgOptions[1]);
    streamParser.parse(streamArgs, preferences);
}

QString SplitCommandLineParser::getHost(int side) const
{
    return m_Hosts[side];
}

QString SplitCommandLineParser::getAppName(int side) const
{
    return m_AppNames[side];
}

bool SplitCommandLineParser::isLocal(int side) const
{
    return m_Hosts[side].compare("local", Qt::CaseInsensitive) == 0;
}

bool SplitCommandLineParser::restartSteam() const
{
    return m_RestartSteam;
}

GameScript SplitCommandLineParser::getBeforeScript() const
{
    return m_BeforeScript;
}

GameScript SplitCommandLineParser::getAfterScript() const
{
    return m_AfterScript;
}

QStringList SplitCommandLineParser::getLocalArguments() const
{
    return m_LocalArguments;
}

QString SplitCommandLineParser::getGamepads(int side) const
{
    return m_Gamepads[side];
}

bool SplitCommandLineParser::isHorizontal() const
{
    return m_Horizontal;
}

bool SplitCommandLineParser::skipGamepadSelector() const
{
    return m_SkipGamepadSelector;
}

bool SplitCommandLineParser::getDisplayOrigin(QPoint* origin) const
{
    *origin = m_DisplayOrigin;
    return m_HasDisplayOrigin;
}

QStringList SplitCommandLineParser::getStreamOptions(int side) const
{
    return m_StreamOptions + m_SideOptions[side] + m_LaunchArgOptions[side];
}

int SplitCommandLineParser::getHeight(int side) const
{
    return m_Heights[side];
}

int SplitCommandLineParser::getBitrate(int side) const
{
    return m_Bitrates[side];
}

QString SplitCommandLineParser::getAudioDevice(int side) const
{
    return m_AudioDevices[side];
}

QString SplitCommandLineParser::getAudioOutput(int side) const
{
    return m_AudioOutputs[side];
}

ListCommandLineParser::ListCommandLineParser()
{
}

ListCommandLineParser::~ListCommandLineParser()
{
}

void ListCommandLineParser::parse(const QStringList &args)
{
    CommandLineParser parser;
    parser.setupCommonOptions();
    parser.setApplicationDescription(
        "\n"
        "List the available apps on the given host."
    );
    parser.addPositionalArgument("list", "list available apps");
    parser.addPositionalArgument("host", "Host computer name, UUID, or IP address", "<host>");

    parser.addFlagOption("csv",     "Print as CSV with additional information");
    parser.addFlagOption("verbose", "Displays additional information");

    if (!parser.parse(args)) {
        parser.showError(parser.errorText());
    }

    parser.handleUnknownOptions();


    m_PrintCSV = parser.isSet("csv");
    m_Verbose = parser.isSet("verbose");

    // This method will not return and terminates the process if --version or
    // --help is specified
    parser.handleHelpAndVersionOptions();

    // Verify that host has been provided
    auto posArgs = parser.positionalArguments();
    if (posArgs.length() < 2) {
        parser.showError("Host not provided");
    }
    m_Host = parser.positionalArguments().at(1);
}

QString ListCommandLineParser::getHost() const
{
    return m_Host;
}

bool ListCommandLineParser::isPrintCSV() const
{
    return m_PrintCSV;
}

bool ListCommandLineParser::isVerbose() const
{
    return m_Verbose;
}
