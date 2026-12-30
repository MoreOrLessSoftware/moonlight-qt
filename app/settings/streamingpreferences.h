#pragma once

#include <QObject>
#include <QRect>
#include <QStringList>

// The video send rate a client may ask for, in Mbps (0 leaves it to the host)
#define MIN_VIDEO_SEND_RATE_MBPS 100
#define MAX_VIDEO_SEND_RATE_MBPS 100000

class StreamingPreferences : public QObject
{
    Q_OBJECT

public:
    // qmlEngine is the GUI's QQmlEngine, retranslated when the language changes
    static StreamingPreferences* get(QObject *qmlEngine = nullptr);

    // videoCodecConfig is a VideoCodecConfig, an int so QML can pass the enum's value
    Q_INVOKABLE static int
    getDefaultBitrate(int width, int height, int fps, bool yuv444, int videoCodecConfig);

    Q_INVOKABLE void save();

    void reload();

    // The settings the in-stream menu saves when overlayMenuSessionOnly is off: saves only
    // the one, as the session can have changed others for itself, and reads them all again in
    // the GUI once the stream process has exited
    void savePacingArrivalPercentile();
    void savePerfOverlayMode();
    void savePyrowaveLateFrames();
    void reloadOverlayMenuChoices();

    enum AudioConfig
    {
        AC_STEREO,
        AC_51_SURROUND,
        AC_71_SURROUND
    };
    Q_ENUM(AudioConfig)

    enum VideoCodecConfig
    {
        VCC_AUTO,
        VCC_FORCE_H264,
        VCC_FORCE_HEVC,
        VCC_FORCE_HEVC_HDR_DEPRECATED, // Kept for backwards compatibility
        VCC_FORCE_AV1,
        VCC_FORCE_PYROWAVE
    };
    Q_ENUM(VideoCodecConfig)

    // The frame rate limit to ask the host for
    enum FpsLimitMode
    {
        FLM_MATCH_STREAM, // None, which leaves it to the host
        FLM_VRR, // A little under the stream's frame rate
        FLM_CUSTOM
    };
    Q_ENUM(FpsLimitMode)

    enum VideoDecoderSelection
    {
        VDS_AUTO,
        VDS_FORCE_HARDWARE,
        VDS_FORCE_SOFTWARE
    };
    Q_ENUM(VideoDecoderSelection)

    // Mac only (for now)
    enum RendererSelection
    {
        RS_PROBE_ONLY = -1, // Only valid for probing decoder properties
        RS_AUTO,
        RS_VULKAN,
        RS_METAL,
        RS_AVSBDL
    };
    Q_ENUM(RendererSelection)

    enum WindowMode
    {
        WM_FULLSCREEN,
        WM_FULLSCREEN_DESKTOP,
        WM_WINDOWED
    };
    Q_ENUM(WindowMode)

    enum UIDisplayMode
    {
        UI_WINDOWED,
        UI_MAXIMIZED,
        UI_FULLSCREEN
    };
    Q_ENUM(UIDisplayMode)

    enum UpdateCheckInterval
    {
        UCI_OFF,
        UCI_DAILY,
        UCI_WEEKLY,
    };
    Q_ENUM(UpdateCheckInterval)

    // New entries must go at the end of the enum
    // to avoid renumbering existing entries (which
    // would affect existing user preferences).
    enum Language
    {
        LANG_AUTO,
        LANG_EN,
        LANG_FR,
        LANG_ZH_CN,
        LANG_DE,
        LANG_NB_NO,
        LANG_RU,
        LANG_ES,
        LANG_JA,
        LANG_VI,
        LANG_TH,
        LANG_KO,
        LANG_HU,
        LANG_NL,
        LANG_SV,
        LANG_TR,
        LANG_UK,
        LANG_ZH_TW,
        LANG_PT,
        LANG_PT_BR,
        LANG_EL,
        LANG_IT,
        LANG_HI,
        LANG_PL,
        LANG_CS,
        LANG_HE,
        LANG_CKB,
        LANG_LT,
        LANG_ET,
        LANG_BG,
        LANG_EO,
        LANG_TA,
    };
    Q_ENUM(Language);

    enum CaptureSysKeysMode
    {
        CSK_OFF,
        CSK_FULLSCREEN,
        CSK_ALWAYS,
    };
    Q_ENUM(CaptureSysKeysMode);

    enum OverlayColor
    {
        OC_YELLOW,
        OC_RED,
        OC_BLUE,
        OC_GREEN,
        OC_MAGENTA,
        OC_CYAN,
    };
    Q_ENUM(OverlayColor);

    // The stats overlay's layouts, as on the Android client, in the order the settings list them
    enum PerfOverlayMode
    {
        POM_OFF,
        POM_MINIMAL,
        POM_MINIMAL_LATENCY,
        POM_COMPACT,
        POM_COMPACT_LATENCY,
        POM_BASIC,
        POM_DETAILED,
        // Detailed, drawn a third of the way down for latency measurement (see the renderers)
        POM_DETAILED_OFFSET,
    };
    Q_ENUM(PerfOverlayMode);

    // How PyroWave shows frames that aren't all here when they're due: cut short at the
    // pacer's deadline, or missing lost packets. See Pacer::initialize() and
    // PyrowaveDecoder::initializeStream().
    enum PyrowaveLateFrames
    {
        PLF_OFF,        // Never cut; a frame that lost packets needs 90% of its blocks
        PLF_BALANCED,   // Cut with half the frame in; lost packets need 90% of its blocks
        PLF_SMOOTHER,   // Cut with 30% of the frame in; lost packets need half its blocks
    };
    Q_ENUM(PyrowaveLateFrames);

    // The gamepad buttons held to open the in-stream menu
    enum OverlayMenuTrigger
    {
        OMT_SELECT,
        OMT_START,
        OMT_GUIDE,
        OMT_LB_RB,
        OMT_OFF,
    };
    Q_ENUM(OverlayMenuTrigger);

    Q_PROPERTY(int width MEMBER width NOTIFY displayModeChanged)
    Q_PROPERTY(int height MEMBER height NOTIFY displayModeChanged)
    Q_PROPERTY(int fps MEMBER fps NOTIFY displayModeChanged)
    Q_PROPERTY(int bitrateKbps MEMBER bitrateKbps NOTIFY bitrateChanged)
    Q_PROPERTY(FpsLimitMode fpsLimitMode MEMBER fpsLimitMode NOTIFY fpsLimitChanged)
    Q_PROPERTY(int customFpsLimitX1000 MEMBER customFpsLimitX1000 NOTIFY fpsLimitChanged)
    Q_PROPERTY(bool autoAdjustBitrate MEMBER autoAdjustBitrate NOTIFY autoAdjustBitrateChanged)
    Q_PROPERTY(bool enableVsync MEMBER enableVsync NOTIFY enableVsyncChanged)
    Q_PROPERTY(bool gameOptimizations MEMBER gameOptimizations NOTIFY gameOptimizationsChanged)
    Q_PROPERTY(bool playAudioOnHost MEMBER playAudioOnHost NOTIFY playAudioOnHostChanged)
    Q_PROPERTY(bool multiController MEMBER multiController NOTIFY multiControllerChanged)
    Q_PROPERTY(bool enableMdns MEMBER enableMdns NOTIFY enableMdnsChanged)
    Q_PROPERTY(bool quitAppAfter MEMBER quitAppAfter NOTIFY quitAppAfterChanged)
    Q_PROPERTY(bool absoluteMouseMode MEMBER absoluteMouseMode NOTIFY absoluteMouseModeChanged)
    Q_PROPERTY(bool absoluteTouchMode MEMBER absoluteTouchMode NOTIFY absoluteTouchModeChanged)
    Q_PROPERTY(bool framePacing MEMBER framePacing NOTIFY framePacingChanged)
    Q_PROPERTY(int pacingTearPercent MEMBER pacingTearPercent NOTIFY pacingTearPercentChanged)
    Q_PROPERTY(int pacingSmoothingPercent MEMBER pacingSmoothingPercent NOTIFY pacingSmoothingPercentChanged)
    Q_PROPERTY(int pacingArrivalPercentile MEMBER pacingArrivalPercentile NOTIFY pacingArrivalPercentileChanged)
    Q_PROPERTY(int fecPercentage MEMBER fecPercentage NOTIFY fecPercentageChanged)
    Q_PROPERTY(bool autoExactFps MEMBER autoExactFps NOTIFY autoExactFpsChanged)
    Q_PROPERTY(int videoSendRateMbps MEMBER videoSendRateMbps NOTIFY videoSendRateMbpsChanged)
    Q_PROPERTY(bool connectionWarnings MEMBER connectionWarnings NOTIFY connectionWarningsChanged)
    Q_PROPERTY(bool configurationWarnings MEMBER configurationWarnings NOTIFY configurationWarningsChanged)
    Q_PROPERTY(bool richPresence MEMBER richPresence NOTIFY richPresenceChanged)
    Q_PROPERTY(bool gamepadMouse MEMBER gamepadMouse NOTIFY gamepadMouseChanged)
    Q_PROPERTY(bool detectNetworkBlocking MEMBER detectNetworkBlocking NOTIFY detectNetworkBlockingChanged)
    Q_PROPERTY(bool sessionTracing MEMBER sessionTracing NOTIFY sessionTracingChanged)
    Q_PROPERTY(bool openLastPc MEMBER openLastPc NOTIFY openLastPcChanged)
    Q_PROPERTY(UpdateCheckInterval updateCheckInterval MEMBER updateCheckInterval NOTIFY updateCheckIntervalChanged)
    Q_PROPERTY(QStringList customResolutions MEMBER customResolutions NOTIFY customResolutionsChanged)
    Q_PROPERTY(QStringList customFrameRates MEMBER customFrameRates NOTIFY customFrameRatesChanged)
    Q_PROPERTY(PerfOverlayMode perfOverlayMode MEMBER perfOverlayMode NOTIFY perfOverlayModeChanged)
    Q_PROPERTY(PyrowaveLateFrames pyrowaveLateFrames MEMBER pyrowaveLateFrames NOTIFY pyrowaveLateFramesChanged)
    Q_PROPERTY(OverlayColor overlayColor MEMBER overlayColor NOTIFY overlayColorChanged)
    Q_PROPERTY(AudioConfig audioConfig MEMBER audioConfig NOTIFY audioConfigChanged)
    Q_PROPERTY(VideoCodecConfig videoCodecConfig MEMBER videoCodecConfig NOTIFY videoCodecConfigChanged)
    Q_PROPERTY(bool enableHdr MEMBER enableHdr NOTIFY enableHdrChanged)
    Q_PROPERTY(bool enableYUV444 MEMBER enableYUV444 NOTIFY enableYUV444Changed)
    Q_PROPERTY(VideoDecoderSelection videoDecoderSelection MEMBER videoDecoderSelection NOTIFY videoDecoderSelectionChanged)
    Q_PROPERTY(RendererSelection rendererSelection MEMBER rendererSelection NOTIFY rendererSelectionChanged)
    Q_PROPERTY(WindowMode windowMode MEMBER windowMode NOTIFY windowModeChanged)
    Q_PROPERTY(WindowMode recommendedFullScreenMode MEMBER recommendedFullScreenMode CONSTANT)
    Q_PROPERTY(UIDisplayMode uiDisplayMode MEMBER uiDisplayMode NOTIFY uiDisplayModeChanged)
    Q_PROPERTY(bool swapMouseButtons MEMBER swapMouseButtons NOTIFY mouseButtonsChanged)
    Q_PROPERTY(bool muteOnFocusLoss MEMBER muteOnFocusLoss NOTIFY muteOnFocusLossChanged)
    Q_PROPERTY(bool audioCatchUp MEMBER audioCatchUp NOTIFY audioCatchUpChanged)
    Q_PROPERTY(bool backgroundGamepad MEMBER backgroundGamepad NOTIFY backgroundGamepadChanged)
    Q_PROPERTY(bool gameInputGamepads MEMBER gameInputGamepads NOTIFY gameInputGamepadsChanged)
    Q_PROPERTY(bool reverseScrollDirection MEMBER reverseScrollDirection NOTIFY reverseScrollDirectionChanged)
    Q_PROPERTY(bool keepAwake MEMBER keepAwake NOTIFY keepAwakeChanged)
    Q_PROPERTY(bool pyrowaveKeepWarm MEMBER pyrowaveKeepWarm NOTIFY pyrowaveKeepWarmChanged)
    Q_PROPERTY(bool uiGamepadNavigation MEMBER uiGamepadNavigation NOTIFY uiGamepadNavigationChanged)
    Q_PROPERTY(CaptureSysKeysMode captureSysKeysMode MEMBER captureSysKeysMode NOTIFY captureSysKeysModeChanged)
    Q_PROPERTY(OverlayMenuTrigger overlayMenuTrigger MEMBER overlayMenuTrigger NOTIFY overlayMenuTriggerChanged)
    Q_PROPERTY(int overlayMenuHoldMs MEMBER overlayMenuHoldMs NOTIFY overlayMenuHoldMsChanged)
    Q_PROPERTY(bool overlayMenuSessionOnly MEMBER overlayMenuSessionOnly NOTIFY overlayMenuSessionOnlyChanged)
    Q_PROPERTY(Language language MEMBER language NOTIFY languageChanged);

    Q_INVOKABLE bool retranslate();

    // How to open the in-stream menu, on gamepads with these triggers (OverlayMenuTrigger) and
    // on the keyboard
    Q_INVOKABLE QString overlayMenuHint(const QList<int>& triggers) const;

    // The frame rate limit to ask the host for, in thousandths of a frame per second, or 0 for
    // none (FLM_MATCH_STREAM)
    Q_INVOKABLE int requestedFpsLimitX1000() const;
    // A rate in thousandths as "78" or "78.5", with only the decimals it needs
    Q_INVOKABLE static QString formatFpsX1000(int fpsX1000);
    // The rate entered as text in thousandths, or 0 if it isn't one that can be a limit
    Q_INVOKABLE static int parseFpsLimitX1000(const QString& text);

    // Video presets: named snapshots of the settings in the Video Settings section.
    // Unlike the other preferences, these are written to disk immediately.
    Q_INVOKABLE QStringList videoPresetNames();
    Q_INVOKABLE QString suggestedVideoPresetName();
    Q_INVOKABLE QString matchingVideoPreset();
    Q_INVOKABLE bool saveVideoPreset(const QString& name);
    Q_INVOKABLE bool applyVideoPreset(const QString& name);
    // Keeps the presets named in originalNames, in that order, renamed to the matching
    // entries of newNames, and deletes the others. Changes nothing and returns false if a
    // preset doesn't exist, or a new name is empty or used twice.
    Q_INVOKABLE bool updateVideoPresets(const QStringList& originalNames, const QStringList& newNames);
    // The settings saved in a preset, one per line, or empty if there's no such preset
    Q_INVOKABLE QString videoPresetDetails(const QString& name);

    // Where the main window goes and how big it is when Moonlight starts: where it was
    // when Moonlight was last closed, if that's still on a screen, otherwise a default
    // size centred on the primary screen. Like the presets, this is stored immediately.
    Q_INVOKABLE QRect uiWindowGeometry();
    static void saveUiWindowGeometry(const QRect& geometry);

    // Directly accessible members for preferences
    int width;
    int height;
    int fps;
    int bitrateKbps;
    FpsLimitMode fpsLimitMode;
    // The last custom limit entered, kept while another mode is chosen, or 0 if there's none yet
    int customFpsLimitX1000;
    bool autoAdjustBitrate;
    bool enableVsync;
    bool gameOptimizations;
    bool playAudioOnHost;
    bool multiController;
    bool enableMdns;
    bool quitAppAfter;
    bool absoluteMouseMode;
    bool absoluteTouchMode;
    bool framePacing;
    int pacingTearPercent;
    int pacingSmoothingPercent;
    int pacingArrivalPercentile;
    // Error correction to ask Sunshine for, as a percentage of each video frame, or -1 for the host's setting
    int fecPercentage;
    // Rate in Mbps to ask Sunshine to send each video frame's packets at, or 0 for the host's setting
    int videoSendRateMbps;
    // Whether to ask the host for the display's exact refresh rate, or a whole fraction of it
    // near the FPS (the "Match the display's exact refresh rate" setting, or --fps-auto)
    bool autoExactFps;
    // From the command line only, and never saved: the exact frame rate in Hz to ask the host
    // for (--fps 99.98), or 0 for none, and whether the FPS comes from the display (--fps-auto
    // without --fps)
    double exactFps;
    bool fpsFromDisplay;
    bool connectionWarnings;
    bool configurationWarnings;
    bool richPresence;
    bool gamepadMouse;
    bool detectNetworkBlocking;
    // Ask hosts that offer it to trace each session, and send them our pacing trace and log
    // once it ends, so they're kept together with the host's
    bool sessionTracing;
    // Open the app list of the PC last used when the app starts
    bool openLastPc;
    // How often to look for a new release (see AutoUpdateChecker)
    UpdateCheckInterval updateCheckInterval;
    // Custom resolutions ("WIDTHxHEIGHT") and frame rates entered in the settings,
    // which they keep listing until they're cleared
    QStringList customResolutions;
    QStringList customFrameRates;
    bool swapMouseButtons;
    bool muteOnFocusLoss;
    // Plays slightly faster to work off extra audio delay. See AudioCatchUp.
    bool audioCatchUp;
    bool backgroundGamepad;
    bool gameInputGamepads;
    bool reverseScrollDirection;
    // Swapping A/B and X/Y is a per-gamepad setting (see GamepadSettings). This forces it on (1)
    // or off (0) for every gamepad for one run, from the command line; -1 = per gamepad.
    int swapFaceButtonsOverride;
    bool keepAwake;
    // Keeps the GPU from powering down between PyroWave frames. See PyrowaveDecoder::startKeepWarm().
    bool pyrowaveKeepWarm;
    bool uiGamepadNavigation;
    int packetSize;
    AudioConfig audioConfig;
    VideoCodecConfig videoCodecConfig;
    bool enableHdr;
    bool enableYUV444;
    VideoDecoderSelection videoDecoderSelection;
    WindowMode windowMode;
    WindowMode recommendedFullScreenMode;
    UIDisplayMode uiDisplayMode;
    Language language;
    CaptureSysKeysMode captureSysKeysMode;
    OverlayMenuTrigger overlayMenuTrigger;
    // How long the trigger is held to open the in-stream menu
    int overlayMenuHoldMs;
    // The stats overlay, jitter tolerance and late frames picked from the in-stream menu last
    // for that session only, or are saved as the settings too
    bool overlayMenuSessionOnly;
    PerfOverlayMode perfOverlayMode;
    PyrowaveLateFrames pyrowaveLateFrames;
    OverlayColor overlayColor;
    RendererSelection rendererSelection;

signals:
    void displayModeChanged();
    void bitrateChanged();
    void fpsLimitChanged();
    void autoAdjustBitrateChanged();
    void enableVsyncChanged();
    void gameOptimizationsChanged();
    void playAudioOnHostChanged();
    void multiControllerChanged();
    void unsupportedFpsChanged();
    void enableMdnsChanged();
    void quitAppAfterChanged();
    void absoluteMouseModeChanged();
    void absoluteTouchModeChanged();
    void audioConfigChanged();
    void videoCodecConfigChanged();
    void enableHdrChanged();
    void enableYUV444Changed();
    void videoDecoderSelectionChanged();
    void uiDisplayModeChanged();
    void windowModeChanged();
    void framePacingChanged();
    void pacingTearPercentChanged();
    void pacingSmoothingPercentChanged();
    void pacingArrivalPercentileChanged();
    void fecPercentageChanged();
    void autoExactFpsChanged();
    void videoSendRateMbpsChanged();
    void connectionWarningsChanged();
    void configurationWarningsChanged();
    void richPresenceChanged();
    void gamepadMouseChanged();
    void detectNetworkBlockingChanged();
    void sessionTracingChanged();
    void openLastPcChanged();
    void updateCheckIntervalChanged();
    void customResolutionsChanged();
    void customFrameRatesChanged();
    void perfOverlayModeChanged();
    void pyrowaveLateFramesChanged();
    void overlayColorChanged();
    void mouseButtonsChanged();
    void muteOnFocusLossChanged();
    void audioCatchUpChanged();
    void backgroundGamepadChanged();
    void gameInputGamepadsChanged();
    void reverseScrollDirectionChanged();
    void captureSysKeysModeChanged();
    void overlayMenuTriggerChanged();
    void overlayMenuHoldMsChanged();
    void overlayMenuSessionOnlyChanged();
    void keepAwakeChanged();
    void pyrowaveKeepWarmChanged();
    void uiGamepadNavigationChanged();
    void languageChanged();
    void rendererSelectionChanged();
    void videoPresetsChanged();

private:
    explicit StreamingPreferences(QObject *qmlEngine);

    QString getSuffixFromLanguage(Language lang);

    QObject* m_QmlEngine;
};

