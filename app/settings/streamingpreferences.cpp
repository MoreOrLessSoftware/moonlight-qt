#include "streamingpreferences.h"
#include "utils.h"

#include <QSettings>
#include <QTranslator>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QScreen>
#include <QLocale>
#include <QReadWriteLock>
#include <QtMath>
#include <QList>
#include <QSet>

#include <QtDebug>

#define SER_STREAMSETTINGS "streamsettings"
#define SER_WIDTH "width"
#define SER_HEIGHT "height"
#define SER_FPS "fps"
#define SER_BITRATE "bitrate"
#define SER_FPSLIMITMODE "fpslimitmode"
#define SER_CUSTOMFPSLIMIT "customfpslimitx1000"
#define SER_AUTOADJUSTBITRATE "autoadjustbitrate"
#define SER_FULLSCREEN "fullscreen"
#define SER_VSYNC "vsync"
#define SER_GAMEOPTS "gameopts"
#define SER_HOSTAUDIO "hostaudio"
#define SER_MULTICONT "multicontroller"
#define SER_AUDIOCFG "audiocfg"
#define SER_VIDEOCFG "videocfg"
#define SER_HDR "hdr"
#define SER_YUV444 "yuv444"
#define SER_VIDEODEC "videodec"
#define SER_WINDOWMODE "windowmode"
#define SER_MDNS "mdns"
#define SER_QUITAPPAFTER "quitAppAfter"
#define SER_ABSMOUSEMODE "mouseacceleration"
#define SER_ABSTOUCHMODE "abstouchmode"
#define SER_STARTWINDOWED "startwindowed"
#define SER_FRAMEPACING "framepacing"
#define SER_PACINGTEARPCT "pacingtearpct"
#define SER_PACINGSMOOTHING "pacingsmoothing"
#define SER_PACINGPERCENTILE "pacingpercentile"
#define SER_FECPERCENT "fecpercent"
#define SER_EXACTFRAMERATE "exactframerate"
#define SER_VIDEOSENDRATE "videosendrate"

// How far under the stream's frame rate the VRR limit is, and the limits Sunshine takes
#define VRR_FPS_LIMIT_MARGIN 3
#define MIN_FPS_LIMIT_X1000 1000
#define MAX_FPS_LIMIT_X1000 1000000

static StreamingPreferences::FpsLimitMode fpsLimitModeFromSetting(const QVariant& value)
{
    int mode = value.toInt();
    return mode >= StreamingPreferences::FLM_MATCH_STREAM && mode <= StreamingPreferences::FLM_CUSTOM ?
                static_cast<StreamingPreferences::FpsLimitMode>(mode) : StreamingPreferences::FLM_MATCH_STREAM;
}

static int fpsLimitX1000(StreamingPreferences::FpsLimitMode mode, int customX1000, int fps)
{
    switch (mode) {
    case StreamingPreferences::FLM_VRR:
        return qMax(fps - VRR_FPS_LIMIT_MARGIN, 1) * 1000;
    case StreamingPreferences::FLM_CUSTOM:
        return customX1000 > 0 ? customX1000 : fps * 1000;
    case StreamingPreferences::FLM_MATCH_STREAM:
    default:
        return 0;
    }
}

// The video send rates Sunshine takes (its video_send_rate range)

#define SER_CONNWARNINGS "connwarnings"
#define SER_CONFWARNINGS "confwarnings"
#define SER_UIDISPLAYMODE "uidisplaymode"
#define SER_UIWINDOWGEOMETRY "uiwindowgeometry"
#define SER_RICHPRESENCE "richpresence"
#define SER_GAMEPADMOUSE "gamepadmouse"
#define SER_DEFAULTVER "defaultver"
#define SER_PACKETSIZE "packetsize"
#define SER_DETECTNETBLOCKING "detectnetblocking"
#define SER_SESSIONTRACING "sessiontracing"
#define SER_OPENLASTPC "openlastpc"
#define SER_UPDATECHECKINTERVAL "updatecheckinterval"
#define SER_CUSTOMRESOLUTIONS "customresolutions"
#define SER_CUSTOMFRAMERATES "customframerates"
#define SER_SHOWPERFOVERLAY "showperfoverlay"
#define SER_PERFOVERLAYMODE "perfoverlaymode"
#define SER_PYROWAVELATEFRAMES "pyrowavelateframes"
#define SER_OVERLAYCOLOR "overlaycolor"
#define SER_SWAPMOUSEBUTTONS "swapmousebuttons"
#define SER_MUTEONFOCUSLOSS "muteonfocusloss"
#define SER_BACKGROUNDGAMEPAD "backgroundgamepad"
#define SER_GAMEINPUTGAMEPADS "gameinputgamepads"
#define SER_REVERSESCROLL "reversescroll"
#define SER_CAPTURESYSKEYS "capturesyskeys"
#define SER_OVERLAYMENUTRIGGER "overlaymenutrigger"
#define SER_OVERLAYMENUHOLDMS "overlaymenuholdms"
#define SER_OVERLAYMENUSESSIONONLY "overlaymenusessiononly"
#define SER_KEEPAWAKE "keepawake"
#define SER_PYROWAVEKEEPWARM "pyrowavekeepwarm"
#define SER_AUDIOCATCHUP "audiocatchup"
#define SER_UIGAMEPADNAV "uigamepadnav"
#define SER_LANGUAGE "language"
#define SER_RENDERER "renderer"
#define SER_VIDEOPRESETS "videopresets"
#define SER_PRESET_NAME "name"

#define CURRENT_DEFAULT_VER 2

static StreamingPreferences* s_GlobalPrefs;

Q_GLOBAL_STATIC(QReadWriteLock, s_GlobalPrefsLock)

StreamingPreferences::StreamingPreferences(QObject *qmlEngine)
    : m_QmlEngine(qmlEngine)
{
    reload();
}

StreamingPreferences* StreamingPreferences::get(QObject *qmlEngine)
{
    {
        QReadLocker readGuard(s_GlobalPrefsLock);

        // If we have a preference object and it's associated with a QML engine or
        // if the caller didn't specify a QML engine, return the existing object.
        if (s_GlobalPrefs && (s_GlobalPrefs->m_QmlEngine || !qmlEngine)) {
            // The lifetime logic here relies on the QML engine also being a singleton.
            Q_ASSERT(!qmlEngine || s_GlobalPrefs->m_QmlEngine == qmlEngine);
            return s_GlobalPrefs;
        }
    }

    {
        QWriteLocker writeGuard(s_GlobalPrefsLock);

        // If we already have an preference object but the QML engine is now available,
        // associate the QML engine with the preferences.
        if (s_GlobalPrefs) {
            if (!s_GlobalPrefs->m_QmlEngine) {
                s_GlobalPrefs->m_QmlEngine = qmlEngine;
            }
            else {
                // We could reach this codepath if another thread raced with us
                // and created the object while we were outside the pref lock.
                Q_ASSERT(!qmlEngine || s_GlobalPrefs->m_QmlEngine == qmlEngine);
            }
        }
        else {
            s_GlobalPrefs = new StreamingPreferences(qmlEngine);
        }

        return s_GlobalPrefs;
    }
}

void StreamingPreferences::reload()
{
    QSettings settings;

    int defaultVer = settings.value(SER_DEFAULTVER, 0).toInt();

#ifdef Q_OS_DARWIN
    recommendedFullScreenMode = WindowMode::WM_FULLSCREEN_DESKTOP;
#elif defined(Q_OS_WIN32)
    // The D3D11 renderer presents through a windowed flip-model swapchain either way,
    // so borderless gets the same path to the display without changing display modes.
    recommendedFullScreenMode = WindowMode::WM_FULLSCREEN_DESKTOP;
#else
    // Wayland doesn't support modesetting, so use fullscreen desktop mode
    // unless we have a slow GPU (which can take advantage of wp_viewporter
    // to reduce GPU load with lower resolution video streams).
    if (WMUtils::isRunningWayland() && !WMUtils::isGpuSlow()) {
        recommendedFullScreenMode = WindowMode::WM_FULLSCREEN_DESKTOP;
    }
    else {
        recommendedFullScreenMode = WindowMode::WM_FULLSCREEN;
    }
#endif

    width = settings.value(SER_WIDTH, 1280).toInt();
    height = settings.value(SER_HEIGHT, 720).toInt();
    fps = settings.value(SER_FPS, 60).toInt();
    enableYUV444 = settings.value(SER_YUV444, false).toBool();
    bitrateKbps = settings.value(SER_BITRATE, getDefaultBitrate(width, height, fps, enableYUV444,
                                                                settings.value(SER_VIDEOCFG, VCC_AUTO).toInt())).toInt();
    fpsLimitMode = fpsLimitModeFromSetting(settings.value(SER_FPSLIMITMODE));
    customFpsLimitX1000 = settings.value(SER_CUSTOMFPSLIMIT, 0).toInt();
    autoAdjustBitrate = settings.value(SER_AUTOADJUSTBITRATE, true).toBool();
    enableVsync = settings.value(SER_VSYNC, true).toBool();
    gameOptimizations = settings.value(SER_GAMEOPTS, true).toBool();
    playAudioOnHost = settings.value(SER_HOSTAUDIO, false).toBool();
    multiController = settings.value(SER_MULTICONT, true).toBool();
    enableMdns = settings.value(SER_MDNS, true).toBool();
    quitAppAfter = settings.value(SER_QUITAPPAFTER, false).toBool();
    absoluteMouseMode = settings.value(SER_ABSMOUSEMODE, false).toBool();
    absoluteTouchMode = settings.value(SER_ABSTOUCHMODE, true).toBool();
    framePacing = settings.value(SER_FRAMEPACING, false).toBool();
    pacingTearPercent = settings.value(SER_PACINGTEARPCT, 0).toInt();
    pacingSmoothingPercent = settings.value(SER_PACINGSMOOTHING, 50).toInt();
    pacingArrivalPercentile = settings.value(SER_PACINGPERCENTILE, 97).toInt();
    fecPercentage = settings.value(SER_FECPERCENT, -1).toInt();
    videoSendRateMbps = settings.value(SER_VIDEOSENDRATE, 0).toInt();
    autoExactFps = settings.value(SER_EXACTFRAMERATE, false).toBool();
    exactFps = 0;
    fpsFromDisplay = false;
    if (videoSendRateMbps < MIN_VIDEO_SEND_RATE_MBPS || videoSendRateMbps > MAX_VIDEO_SEND_RATE_MBPS) {
        // Sunshine takes 100-100000 Mbps; anything else leaves it to the host
        videoSendRateMbps = 0;
    }
    connectionWarnings = settings.value(SER_CONNWARNINGS, true).toBool();
    configurationWarnings = settings.value(SER_CONFWARNINGS, true).toBool();
    richPresence = settings.value(SER_RICHPRESENCE, true).toBool();
    gamepadMouse = settings.value(SER_GAMEPADMOUSE, true).toBool();
    detectNetworkBlocking = settings.value(SER_DETECTNETBLOCKING, true).toBool();
    sessionTracing = settings.value(SER_SESSIONTRACING, false).toBool();
    openLastPc = settings.value(SER_OPENLASTPC, false).toBool();
    updateCheckInterval = static_cast<UpdateCheckInterval>(settings.value(SER_UPDATECHECKINTERVAL,
                                                           static_cast<int>(UpdateCheckInterval::UCI_OFF)).toInt());
    customResolutions = settings.value(SER_CUSTOMRESOLUTIONS).toStringList();
    customFrameRates = settings.value(SER_CUSTOMFRAMERATES).toStringList();
    // From the old on/off setting the first time, where on was the detailed layout
    perfOverlayMode = static_cast<PerfOverlayMode>(settings.value(SER_PERFOVERLAYMODE,
                                                   static_cast<int>(settings.value(SER_SHOWPERFOVERLAY, false).toBool() ?
                                                                        PerfOverlayMode::POM_DETAILED : PerfOverlayMode::POM_OFF)).toInt());
    pyrowaveLateFrames = static_cast<PyrowaveLateFrames>(settings.value(SER_PYROWAVELATEFRAMES,
                                                                        static_cast<int>(PLF_BALANCED)).toInt());
    if (pyrowaveLateFrames < PLF_OFF || pyrowaveLateFrames > PLF_SMOOTHER) {
        pyrowaveLateFrames = PLF_BALANCED;
    }
    if (perfOverlayMode < POM_OFF || perfOverlayMode > POM_DETAILED_OFFSET) {
        perfOverlayMode = POM_OFF;
    }
    overlayColor = static_cast<OverlayColor>(settings.value(SER_OVERLAYCOLOR,
                                             static_cast<int>(OverlayColor::OC_YELLOW)).toInt());
    packetSize = settings.value(SER_PACKETSIZE, 0).toInt();
    swapMouseButtons = settings.value(SER_SWAPMOUSEBUTTONS, false).toBool();
    muteOnFocusLoss = settings.value(SER_MUTEONFOCUSLOSS, false).toBool();
    audioCatchUp = settings.value(SER_AUDIOCATCHUP, true).toBool();
    backgroundGamepad = settings.value(SER_BACKGROUNDGAMEPAD, false).toBool();
    gameInputGamepads = settings.value(SER_GAMEINPUTGAMEPADS, false).toBool();
    reverseScrollDirection = settings.value(SER_REVERSESCROLL, false).toBool();
    swapFaceButtonsOverride = -1;
    keepAwake = settings.value(SER_KEEPAWAKE, true).toBool();
    pyrowaveKeepWarm = settings.value(SER_PYROWAVEKEEPWARM, false).toBool();
    uiGamepadNavigation = settings.value(SER_UIGAMEPADNAV, true).toBool();
    enableHdr = settings.value(SER_HDR, false).toBool();
    captureSysKeysMode = static_cast<CaptureSysKeysMode>(settings.value(SER_CAPTURESYSKEYS,
                                                         static_cast<int>(CaptureSysKeysMode::CSK_OFF)).toInt());
    overlayMenuTrigger = static_cast<OverlayMenuTrigger>(settings.value(SER_OVERLAYMENUTRIGGER,
                                                         static_cast<int>(OverlayMenuTrigger::OMT_SELECT)).toInt());
    overlayMenuHoldMs = settings.value(SER_OVERLAYMENUHOLDMS, 1500).toInt();
    overlayMenuSessionOnly = settings.value(SER_OVERLAYMENUSESSIONONLY, true).toBool();
    audioConfig = static_cast<AudioConfig>(settings.value(SER_AUDIOCFG,
                                                  static_cast<int>(AudioConfig::AC_STEREO)).toInt());
    videoCodecConfig = static_cast<VideoCodecConfig>(settings.value(SER_VIDEOCFG,
                                                  static_cast<int>(VideoCodecConfig::VCC_AUTO)).toInt());
    videoDecoderSelection = static_cast<VideoDecoderSelection>(settings.value(SER_VIDEODEC,
                                                  static_cast<int>(VideoDecoderSelection::VDS_AUTO)).toInt());
    rendererSelection = static_cast<RendererSelection>(settings.value(SER_RENDERER,
                                                  static_cast<int>(RendererSelection::RS_AUTO)).toInt());
    windowMode = static_cast<WindowMode>(settings.value(SER_WINDOWMODE,
                                                        // Try to load from the old preference value too
                                                        static_cast<int>(settings.value(SER_FULLSCREEN, true).toBool() ?
                                                                             recommendedFullScreenMode : WindowMode::WM_WINDOWED)).toInt());
    uiDisplayMode = static_cast<UIDisplayMode>(settings.value(SER_UIDISPLAYMODE,
                                               static_cast<int>(settings.value(SER_STARTWINDOWED, true).toBool() ? UIDisplayMode::UI_WINDOWED
                                                                                                                 : UIDisplayMode::UI_MAXIMIZED)).toInt());
    language = static_cast<Language>(settings.value(SER_LANGUAGE,
                                                    static_cast<int>(Language::LANG_AUTO)).toInt());


    // Perform default settings updates as required based on last default version
    if (defaultVer < 1) {
#ifdef Q_OS_DARWIN
        // Update window mode setting on macOS from full-screen (old default) to borderless windowed (new default)
        if (windowMode == WindowMode::WM_FULLSCREEN) {
            windowMode = WindowMode::WM_FULLSCREEN_DESKTOP;
        }
#endif
    }
    if (defaultVer < 2) {
        if (windowMode == WindowMode::WM_FULLSCREEN && WMUtils::isRunningWayland()) {
            windowMode = WindowMode::WM_FULLSCREEN_DESKTOP;
        }
    }

    // Fixup VCC value to the new settings format with codec and HDR separate
    if (videoCodecConfig == VCC_FORCE_HEVC_HDR_DEPRECATED) {
        videoCodecConfig = VCC_AUTO;
        enableHdr = true;
    }
}

bool StreamingPreferences::retranslate()
{
    static QTranslator* translator = nullptr;

#if QT_VERSION < QT_VERSION_CHECK(5, 10, 0)
    if (m_QmlEngine != nullptr) {
        // Dynamic retranslation is not supported until Qt 5.10
        return false;
    }
#endif

    QTranslator* newTranslator = new QTranslator();
    QString languageSuffix = getSuffixFromLanguage(language);

    // Remove the old translator, even if we can't load a new one.
    // Otherwise we'll be stuck with the old translated values instead
    // of defaulting to English.
    if (translator != nullptr) {
        QCoreApplication::removeTranslator(translator);
        delete translator;
        translator = nullptr;
    }

    if (newTranslator->load(QString(":/languages/qml_") + languageSuffix)) {
        qInfo() << "Successfully loaded translation for" << languageSuffix;

        translator = newTranslator;
        QCoreApplication::installTranslator(translator);
    }
    else {
        qInfo() << "No translation available for" << languageSuffix;
        delete newTranslator;
    }

    if (m_QmlEngine != nullptr) {
#if QT_VERSION >= QT_VERSION_CHECK(5, 10, 0)
        // This is a dynamic retranslation from the settings page.
        // We have to kick the QML engine into reloading our text. It's a slot, called by
        // name so the stream process doesn't need QtQml.
        QMetaObject::invokeMethod(m_QmlEngine, "retranslate");
#else
        // Unreachable below Qt 5.10 due to the check above
        Q_ASSERT(false);
#endif
    }
    else {
        // This is a translation from a non-QML context, which means
        // it is probably app startup. There's nothing to refresh.
    }

    return true;
}

QString StreamingPreferences::getSuffixFromLanguage(StreamingPreferences::Language lang)
{
    switch (lang)
    {
    case LANG_DE:
        return "de";
    case LANG_EN:
        return "en";
    case LANG_FR:
        return "fr";
    case LANG_ZH_CN:
        return "zh_CN";
    case LANG_NB_NO:
        return "nb_NO";
    case LANG_RU:
        return "ru";
    case LANG_ES:
        return "es";
    case LANG_JA:
        return "ja";
    case LANG_VI:
        return "vi";
    case LANG_TH:
        return "th";
    case LANG_KO:
        return "ko";
    case LANG_HU:
        return "hu";
    case LANG_NL:
        return "nl";
    case LANG_SV:
        return "sv";
    case LANG_TR:
        return "tr";
    case LANG_UK:
        return "uk";
    case LANG_ZH_TW:
        return "zh_TW";
    case LANG_PT:
        return "pt";
    case LANG_PT_BR:
        return "pt_BR";
    case LANG_EL:
        return "el";
    case LANG_IT:
        return "it";
    case LANG_HI:
        return "hi";
    case LANG_PL:
        return "pl";
    case LANG_CS:
        return "cs";
    case LANG_HE:
        return "he";
    case LANG_CKB:
        return "ckb";
    case LANG_LT:
        return "lt";
    case LANG_ET:
        return "et";
    case LANG_BG:
        return "bg";
    case LANG_EO:
        return "eo";
    case LANG_TA:
        return "ta";
    case LANG_AUTO:
    default:
        return QLocale::system().name();
    }
}

void StreamingPreferences::savePacingArrivalPercentile()
{
    QSettings().setValue(SER_PACINGPERCENTILE, pacingArrivalPercentile);
}

void StreamingPreferences::savePerfOverlayMode()
{
    QSettings settings;

    settings.setValue(SER_PERFOVERLAYMODE, static_cast<int>(perfOverlayMode));
    settings.remove(SER_SHOWPERFOVERLAY);
}

void StreamingPreferences::savePyrowaveLateFrames()
{
    QSettings().setValue(SER_PYROWAVELATEFRAMES, static_cast<int>(pyrowaveLateFrames));
}

void StreamingPreferences::reloadOverlayMenuChoices()
{
    QSettings settings;

    int percentile = settings.value(SER_PACINGPERCENTILE, pacingArrivalPercentile).toInt();
    if (percentile != pacingArrivalPercentile) {
        pacingArrivalPercentile = percentile;
        emit pacingArrivalPercentileChanged();
    }

    int mode = settings.value(SER_PERFOVERLAYMODE, static_cast<int>(perfOverlayMode)).toInt();
    if (mode >= POM_OFF && mode <= POM_DETAILED_OFFSET && mode != perfOverlayMode) {
        perfOverlayMode = static_cast<PerfOverlayMode>(mode);
        emit perfOverlayModeChanged();
    }

    int lateFrames = settings.value(SER_PYROWAVELATEFRAMES, static_cast<int>(pyrowaveLateFrames)).toInt();
    if (lateFrames >= PLF_OFF && lateFrames <= PLF_SMOOTHER && lateFrames != pyrowaveLateFrames) {
        pyrowaveLateFrames = static_cast<PyrowaveLateFrames>(lateFrames);
        emit pyrowaveLateFramesChanged();
    }
}

void StreamingPreferences::save()
{
    QSettings settings;

    settings.setValue(SER_WIDTH, width);
    settings.setValue(SER_HEIGHT, height);
    settings.setValue(SER_FPS, fps);
    settings.setValue(SER_BITRATE, bitrateKbps);
    settings.setValue(SER_FPSLIMITMODE, fpsLimitMode);
    settings.setValue(SER_CUSTOMFPSLIMIT, customFpsLimitX1000);
    settings.setValue(SER_AUTOADJUSTBITRATE, autoAdjustBitrate);
    settings.setValue(SER_VSYNC, enableVsync);
    settings.setValue(SER_GAMEOPTS, gameOptimizations);
    settings.setValue(SER_HOSTAUDIO, playAudioOnHost);
    settings.setValue(SER_MULTICONT, multiController);
    settings.setValue(SER_MDNS, enableMdns);
    settings.setValue(SER_QUITAPPAFTER, quitAppAfter);
    settings.setValue(SER_ABSMOUSEMODE, absoluteMouseMode);
    settings.setValue(SER_ABSTOUCHMODE, absoluteTouchMode);
    settings.setValue(SER_FRAMEPACING, framePacing);
    settings.setValue(SER_PACINGTEARPCT, pacingTearPercent);
    settings.setValue(SER_PACINGSMOOTHING, pacingSmoothingPercent);
    settings.setValue(SER_PACINGPERCENTILE, pacingArrivalPercentile);
    settings.setValue(SER_FECPERCENT, fecPercentage);
    settings.setValue(SER_EXACTFRAMERATE, autoExactFps);
    settings.setValue(SER_VIDEOSENDRATE, videoSendRateMbps);
    settings.setValue(SER_CONNWARNINGS, connectionWarnings);
    settings.setValue(SER_CONFWARNINGS, configurationWarnings);
    settings.setValue(SER_RICHPRESENCE, richPresence);
    settings.setValue(SER_GAMEPADMOUSE, gamepadMouse);
    settings.setValue(SER_PACKETSIZE, packetSize);
    settings.setValue(SER_DETECTNETBLOCKING, detectNetworkBlocking);
    settings.setValue(SER_SESSIONTRACING, sessionTracing);
    settings.setValue(SER_OPENLASTPC, openLastPc);
    settings.setValue(SER_UPDATECHECKINTERVAL, static_cast<int>(updateCheckInterval));
    settings.setValue(SER_CUSTOMRESOLUTIONS, customResolutions);
    settings.setValue(SER_CUSTOMFRAMERATES, customFrameRates);
    settings.setValue(SER_PERFOVERLAYMODE, static_cast<int>(perfOverlayMode));
    settings.setValue(SER_PYROWAVELATEFRAMES, static_cast<int>(pyrowaveLateFrames));
    settings.remove(SER_SHOWPERFOVERLAY);
    settings.setValue(SER_OVERLAYCOLOR, static_cast<int>(overlayColor));
    settings.setValue(SER_AUDIOCFG, static_cast<int>(audioConfig));
    settings.setValue(SER_HDR, enableHdr);
    settings.setValue(SER_YUV444, enableYUV444);
    settings.setValue(SER_VIDEOCFG, static_cast<int>(videoCodecConfig));
    settings.setValue(SER_VIDEODEC, static_cast<int>(videoDecoderSelection));
    settings.setValue(SER_RENDERER, static_cast<int>(rendererSelection));
    settings.setValue(SER_WINDOWMODE, static_cast<int>(windowMode));
    settings.setValue(SER_UIDISPLAYMODE, static_cast<int>(uiDisplayMode));
    settings.setValue(SER_LANGUAGE, static_cast<int>(language));
    settings.setValue(SER_DEFAULTVER, CURRENT_DEFAULT_VER);
    settings.setValue(SER_SWAPMOUSEBUTTONS, swapMouseButtons);
    settings.setValue(SER_MUTEONFOCUSLOSS, muteOnFocusLoss);
    settings.setValue(SER_AUDIOCATCHUP, audioCatchUp);
    settings.setValue(SER_BACKGROUNDGAMEPAD, backgroundGamepad);
    settings.setValue(SER_GAMEINPUTGAMEPADS, gameInputGamepads);
    settings.setValue(SER_REVERSESCROLL, reverseScrollDirection);
    settings.setValue(SER_CAPTURESYSKEYS, captureSysKeysMode);
    settings.setValue(SER_OVERLAYMENUTRIGGER, static_cast<int>(overlayMenuTrigger));
    settings.setValue(SER_OVERLAYMENUHOLDMS, overlayMenuHoldMs);
    settings.setValue(SER_OVERLAYMENUSESSIONONLY, overlayMenuSessionOnly);
    settings.setValue(SER_KEEPAWAKE, keepAwake);
    settings.setValue(SER_PYROWAVEKEEPWARM, pyrowaveKeepWarm);
    settings.setValue(SER_UIGAMEPADNAV, uiGamepadNavigation);
}

int StreamingPreferences::getDefaultBitrate(int width, int height, int fps, bool yuv444, int videoCodecConfig)
{
    if (videoCodecConfig == VCC_FORCE_PYROWAVE) {
        // PyroWave codes every frame on its own, and Sunshine gives each one bitrate / fps
        // bytes, so the bitrate grows with pixels and frame rate alike for the same quality.
        // Bits per pixel chosen for 1500 Mbps at 4K/120 4:4:4 and 1200 Mbps at 4:2:0,
        // rounded to the bitrate slider's 5 Mbps steps and kept within what can be typed.
        const double bitsPerPixel = yuv444 ? 1500e6 / (3840.0 * 2160 * 120) : 1200e6 / (3840.0 * 2160 * 120);
        double mbps = (double)width * height * fps * bitsPerPixel / 1e6;
        return qBound(5, (int)qRound(mbps / 5) * 5, 2500) * 1000;
    }

    // Don't scale bitrate linearly beyond 60 FPS. It's definitely not a linear
    // bitrate increase for frame rate once we get to values that high.
    float frameRateFactor = (fps <= 60 ? fps : (qSqrt(fps / 60.f) * 60.f)) / 30.f;

    // TODO: Collect some empirical data to see if these defaults make sense.
    // We're just using the values that the Shield used, as we have for years.
    static const struct resTable {
        int pixels;
        int factor;
    } resTable[] {
        { 640 * 360, 1 },
        { 854 * 480, 2 },
        { 1280 * 720, 5 },
        { 1920 * 1080, 10 },
        { 2560 * 1440, 20 },
        { 3840 * 2160, 40 },
        { -1, -1 },
    };

    // Calculate the resolution factor by linear interpolation of the resolution table
    float resolutionFactor;
    int pixels = width * height;
    for (int i = 0;; i++) {
        if (pixels == resTable[i].pixels) {
            // We can bail immediately for exact matches
            resolutionFactor = resTable[i].factor;
            break;
        }
        else if (pixels < resTable[i].pixels) {
            if (i == 0) {
                // Never go below the lowest resolution entry
                resolutionFactor = resTable[i].factor;
            }
            else {
                // Interpolate between the entry greater than the chosen resolution (i) and the entry less than the chosen resolution (i-1)
                resolutionFactor = ((float)(pixels - resTable[i-1].pixels) / (resTable[i].pixels - resTable[i-1].pixels)) * (resTable[i].factor - resTable[i-1].factor) + resTable[i-1].factor;
            }
            break;
        }
        else if (resTable[i].pixels == -1) {
            // Never go above the highest resolution entry
            resolutionFactor = resTable[i-1].factor;
            break;
        }
    }

    if (yuv444) {
        // This is rough estimation based on the fact that 4:4:4 doubles the amount of raw YUV data compared to 4:2:0
        resolutionFactor *= 2;
    }

    return qRound(resolutionFactor * frameRateFactor) * 1000;
}

int StreamingPreferences::requestedFpsLimitX1000() const
{
    return fpsLimitX1000(fpsLimitMode, customFpsLimitX1000, fps);
}

QString StreamingPreferences::formatFpsX1000(int fpsX1000)
{
    QString text = QString::number(fpsX1000 / 1000.0, 'f', 3);
    while (text.endsWith('0')) {
        text.chop(1);
    }
    if (text.endsWith('.')) {
        text.chop(1);
    }
    return text;
}

int StreamingPreferences::parseFpsLimitX1000(const QString& text)
{
    bool ok;
    double value = text.trimmed().toDouble(&ok) * 1000;
    // Also false for NaN
    if (!ok || !(value >= MIN_FPS_LIMIT_X1000 && value <= MAX_FPS_LIMIT_X1000)) {
        return 0;
    }
    return qRound(value);
}

namespace {

struct VideoPreset
{
    QString name;
    int width;
    int height;
    int fps;
    int bitrateKbps;
    StreamingPreferences::FpsLimitMode fpsLimitMode;
    int customFpsLimitX1000;
    bool autoAdjustBitrate;
    bool enableVsync;
    bool framePacing;
    int videoCodecConfig;
    bool enableHdr;
    bool enableYUV444;
    int windowMode;

    // autoAdjustBitrate is deliberately not compared. It only decides whether the
    // bitrate follows the resolution and frame rate later, not what is streamed.
    bool sameSettingsAs(const VideoPreset& other) const
    {
        return width == other.width && height == other.height && fps == other.fps &&
               bitrateKbps == other.bitrateKbps &&
               fpsLimitMode == other.fpsLimitMode &&
               // Only streamed with in the custom mode
               (fpsLimitMode != StreamingPreferences::FLM_CUSTOM || customFpsLimitX1000 == other.customFpsLimitX1000) &&
               enableVsync == other.enableVsync && framePacing == other.framePacing &&
               videoCodecConfig == other.videoCodecConfig && enableHdr == other.enableHdr &&
               enableYUV444 == other.enableYUV444 && windowMode == other.windowMode;
    }
};

QList<VideoPreset> loadVideoPresets()
{
    QList<VideoPreset> presets;
    QSettings settings;

    int count = settings.beginReadArray(SER_VIDEOPRESETS);
    for (int i = 0; i < count; i++) {
        settings.setArrayIndex(i);

        VideoPreset preset;
        preset.name = settings.value(SER_PRESET_NAME).toString();
        if (preset.name.isEmpty()) {
            continue;
        }

        preset.width = settings.value(SER_WIDTH, 1280).toInt();
        preset.height = settings.value(SER_HEIGHT, 720).toInt();
        preset.fps = settings.value(SER_FPS, 60).toInt();
        preset.bitrateKbps = settings.value(SER_BITRATE, 10000).toInt();
        preset.fpsLimitMode = fpsLimitModeFromSetting(settings.value(SER_FPSLIMITMODE));
        preset.customFpsLimitX1000 = settings.value(SER_CUSTOMFPSLIMIT, 0).toInt();
        preset.autoAdjustBitrate = settings.value(SER_AUTOADJUSTBITRATE, true).toBool();
        preset.enableVsync = settings.value(SER_VSYNC, true).toBool();
        preset.framePacing = settings.value(SER_FRAMEPACING, false).toBool();
        preset.videoCodecConfig = settings.value(SER_VIDEOCFG, 0).toInt();
        preset.enableHdr = settings.value(SER_HDR, false).toBool();
        preset.enableYUV444 = settings.value(SER_YUV444, false).toBool();
        preset.windowMode = settings.value(SER_WINDOWMODE, 0).toInt();
        presets.append(preset);
    }
    settings.endArray();

    return presets;
}

void storeVideoPresets(const QList<VideoPreset>& presets)
{
    QSettings settings;

    // Drop the old array first so a shorter list doesn't leave stale entries behind
    settings.remove(SER_VIDEOPRESETS);

    settings.beginWriteArray(SER_VIDEOPRESETS, presets.size());
    for (int i = 0; i < presets.size(); i++) {
        const VideoPreset& preset = presets[i];

        settings.setArrayIndex(i);
        settings.setValue(SER_PRESET_NAME, preset.name);
        settings.setValue(SER_WIDTH, preset.width);
        settings.setValue(SER_HEIGHT, preset.height);
        settings.setValue(SER_FPS, preset.fps);
        settings.setValue(SER_BITRATE, preset.bitrateKbps);
        settings.setValue(SER_FPSLIMITMODE, preset.fpsLimitMode);
        settings.setValue(SER_CUSTOMFPSLIMIT, preset.customFpsLimitX1000);
        settings.setValue(SER_AUTOADJUSTBITRATE, preset.autoAdjustBitrate);
        settings.setValue(SER_VSYNC, preset.enableVsync);
        settings.setValue(SER_FRAMEPACING, preset.framePacing);
        settings.setValue(SER_VIDEOCFG, preset.videoCodecConfig);
        settings.setValue(SER_HDR, preset.enableHdr);
        settings.setValue(SER_YUV444, preset.enableYUV444);
        settings.setValue(SER_WINDOWMODE, preset.windowMode);
    }
    settings.endArray();
}

int indexOfVideoPreset(const QList<VideoPreset>& presets, const QString& name)
{
    for (int i = 0; i < presets.size(); i++) {
        if (presets[i].name == name) {
            return i;
        }
    }
    return -1;
}

}

QStringList StreamingPreferences::videoPresetNames()
{
    QStringList names;
    for (const VideoPreset& preset : loadVideoPresets()) {
        names.append(preset.name);
    }
    return names;
}

QString StreamingPreferences::suggestedVideoPresetName()
{
    QStringList parts;

    if (width == 1280 && height == 720) {
        parts.append("720p");
    }
    else if (width == 1920 && height == 1080) {
        parts.append("1080p");
    }
    else if (width == 2560 && height == 1440) {
        parts.append("1440p");
    }
    else if (width == 3840 && height == 2160) {
        parts.append("4K");
    }
    else {
        parts.append(QString("%1x%2").arg(width).arg(height));
    }
    parts.last() += QString(" @ %1 FPS").arg(fps);

    // The FPS limit, if it isn't just the stream's frame rate
    int limitX1000 = requestedFpsLimitX1000();
    if (fpsLimitMode == FLM_VRR) {
        parts.last() += " VRR";
    }
    else if (fpsLimitMode == FLM_CUSTOM && limitX1000 != fps * 1000) {
        parts.last() += QString(" (%1 FPS)").arg(formatFpsX1000(limitX1000));
    }

    switch (videoCodecConfig) {
    case VCC_FORCE_H264:
        parts.append("H.264");
        break;
    case VCC_FORCE_HEVC:
    case VCC_FORCE_HEVC_HDR_DEPRECATED:
        parts.append("HEVC");
        break;
    case VCC_FORCE_AV1:
        parts.append("AV1");
        break;
    case VCC_FORCE_PYROWAVE:
        parts.append("PyroWave");
        break;
    case VCC_AUTO:
    default:
        parts.append("Auto codec");
        break;
    }

    // Drops the decimal for whole Mbps values, like "200 Mbps" rather than "200.0 Mbps"
    parts.append(QString("%1 Mbps").arg(bitrateKbps / 1000.0, 0, 'f', bitrateKbps % 1000 == 0 ? 0 : 1));

    if (framePacing && enableVsync) {
        parts.append("Frame pacing");
    }
    if (enableHdr) {
        parts.append("HDR");
    }
    if (enableYUV444) {
        parts.append("4:4:4");
    }

    return parts.join(" / ");
}

QString StreamingPreferences::matchingVideoPreset()
{
    VideoPreset current;
    current.width = width;
    current.height = height;
    current.fps = fps;
    current.bitrateKbps = bitrateKbps;
    current.fpsLimitMode = fpsLimitMode;
    current.customFpsLimitX1000 = customFpsLimitX1000;
    current.enableVsync = enableVsync;
    current.framePacing = framePacing;
    current.videoCodecConfig = videoCodecConfig;
    current.enableHdr = enableHdr;
    current.enableYUV444 = enableYUV444;
    current.windowMode = windowMode;

    for (const VideoPreset& preset : loadVideoPresets()) {
        if (preset.sameSettingsAs(current)) {
            return preset.name;
        }
    }

    return QString();
}

bool StreamingPreferences::saveVideoPreset(const QString& name)
{
    VideoPreset preset;
    preset.name = name.trimmed();
    if (preset.name.isEmpty()) {
        return false;
    }

    preset.width = width;
    preset.height = height;
    preset.fps = fps;
    preset.bitrateKbps = bitrateKbps;
    preset.fpsLimitMode = fpsLimitMode;
    preset.customFpsLimitX1000 = customFpsLimitX1000;
    preset.autoAdjustBitrate = autoAdjustBitrate;
    preset.enableVsync = enableVsync;
    preset.framePacing = framePacing;
    preset.videoCodecConfig = videoCodecConfig;
    preset.enableHdr = enableHdr;
    preset.enableYUV444 = enableYUV444;
    preset.windowMode = windowMode;

    QList<VideoPreset> presets = loadVideoPresets();
    int index = indexOfVideoPreset(presets, preset.name);
    if (index >= 0) {
        // Saving over an existing name replaces it in place
        presets[index] = preset;
    }
    else {
        presets.append(preset);
    }

    storeVideoPresets(presets);
    emit videoPresetsChanged();
    return true;
}

bool StreamingPreferences::applyVideoPreset(const QString& name)
{
    QList<VideoPreset> presets = loadVideoPresets();
    int index = indexOfVideoPreset(presets, name);
    if (index < 0) {
        return false;
    }

    const VideoPreset& preset = presets[index];

    width = preset.width;
    height = preset.height;
    fps = preset.fps;
    bitrateKbps = preset.bitrateKbps;
    fpsLimitMode = preset.fpsLimitMode;
    // A preset without a custom limit leaves the last one entered alone
    if (preset.fpsLimitMode == FLM_CUSTOM) {
        customFpsLimitX1000 = preset.customFpsLimitX1000;
    }
    autoAdjustBitrate = preset.autoAdjustBitrate;
    enableVsync = preset.enableVsync;
    framePacing = preset.framePacing;
    videoCodecConfig = static_cast<VideoCodecConfig>(preset.videoCodecConfig);
    enableHdr = preset.enableHdr;
    enableYUV444 = preset.enableYUV444;
    windowMode = static_cast<WindowMode>(preset.windowMode);

    // Notify only after every field is set, so bindings never see a half-applied preset
    emit displayModeChanged();
    emit autoAdjustBitrateChanged();
    emit bitrateChanged();
    emit fpsLimitChanged();
    emit enableVsyncChanged();
    emit framePacingChanged();
    emit videoCodecConfigChanged();
    emit enableHdrChanged();
    emit enableYUV444Changed();
    emit windowModeChanged();
    return true;
}

bool StreamingPreferences::updateVideoPresets(const QStringList& originalNames, const QStringList& newNames)
{
    if (originalNames.size() != newNames.size()) {
        return false;
    }

    QList<VideoPreset> presets = loadVideoPresets();
    QList<VideoPreset> updated;
    QSet<QString> usedNames;
    for (int i = 0; i < originalNames.size(); i++) {
        int index = indexOfVideoPreset(presets, originalNames[i]);
        QString name = newNames[i].trimmed();
        if (index < 0 || name.isEmpty() || usedNames.contains(name)) {
            return false;
        }

        usedNames.insert(name);
        updated.append(presets[index]);
        updated.last().name = name;
    }

    storeVideoPresets(updated);
    emit videoPresetsChanged();
    return true;
}

QString StreamingPreferences::videoPresetDetails(const QString& name)
{
    QList<VideoPreset> presets = loadVideoPresets();
    int index = indexOfVideoPreset(presets, name);
    if (index < 0) {
        return QString();
    }

    const VideoPreset& preset = presets[index];
    auto onOff = [](bool on) { return on ? tr("On") : tr("Off"); };

    QString codec;
    switch (preset.videoCodecConfig) {
    case VCC_FORCE_H264:
        codec = "H.264";
        break;
    case VCC_FORCE_HEVC:
    case VCC_FORCE_HEVC_HDR_DEPRECATED:
        codec = "HEVC";
        break;
    case VCC_FORCE_AV1:
        codec = "AV1";
        break;
    case VCC_FORCE_PYROWAVE:
        codec = "PyroWave";
        break;
    case VCC_AUTO:
    default:
        codec = tr("Automatic");
        break;
    }

    QString displayMode;
    switch (preset.windowMode) {
    case WM_FULLSCREEN:
        displayMode = tr("Fullscreen");
        break;
    case WM_WINDOWED:
        displayMode = tr("Windowed");
        break;
    case WM_FULLSCREEN_DESKTOP:
    default:
        displayMode = tr("Borderless windowed");
        break;
    }

    // Drops the decimal for whole Mbps values, like "200 Mbps" rather than "200.0 Mbps"
    QString bitrate = tr("%1 Mbps").arg(preset.bitrateKbps / 1000.0, 0, 'f', preset.bitrateKbps % 1000 == 0 ? 0 : 1);
    if (preset.autoAdjustBitrate) {
        bitrate += " " + tr("(follows resolution and frame rate)");
    }

    QString fpsLimit = tr("Match stream");
    if (preset.fpsLimitMode != FLM_MATCH_STREAM) {
        fpsLimit = tr("%1 FPS").arg(formatFpsX1000(fpsLimitX1000(preset.fpsLimitMode, preset.customFpsLimitX1000, preset.fps)));
        if (preset.fpsLimitMode == FLM_VRR) {
            fpsLimit += " " + tr("(VRR)");
        }
    }

    QStringList lines;
    lines.append(tr("Resolution: %1x%2").arg(preset.width).arg(preset.height));
    lines.append(tr("Frame rate: %1 FPS").arg(preset.fps));
    lines.append(tr("Bitrate: %1").arg(bitrate));
    lines.append(tr("FPS limit: %1").arg(fpsLimit));
    lines.append(tr("Video codec: %1").arg(codec));
    lines.append(tr("Display mode: %1").arg(displayMode));
    lines.append(tr("V-Sync: %1").arg(onOff(preset.enableVsync)));
    lines.append(tr("Frame pacing: %1").arg(onOff(preset.enableVsync && preset.framePacing)));
    lines.append(tr("HDR: %1").arg(onOff(preset.enableHdr)));
    lines.append(tr("YUV 4:4:4: %1").arg(onOff(preset.enableYUV444)));
    return lines.join('\n');
}

QRect StreamingPreferences::uiWindowGeometry()
{
    QSettings settings;
    QRect saved = settings.value(SER_UIWINDOWGEOMETRY).toRect();

    if (saved.isValid()) {
        for (QScreen* screen : QGuiApplication::screens()) {
            QRect available = screen->availableGeometry();

            // The top of the window (where the title bar goes) has to be on this screen
            // enough to grab, or a screen that's since been removed or rearranged could
            // leave the window somewhere it can't be reached
            QRect top(saved.x(), saved.y(), saved.width(), 1);
            if (saved.y() < available.top() || top.intersected(available).width() < 100) {
                continue;
            }

            // Don't come back bigger than the screen, if its resolution has gone down
            saved.setWidth(qMin(saved.width(), available.width()));
            saved.setHeight(qMin(saved.height(), available.height()));
            return saved;
        }
    }

    // Nothing usable was saved, so start centred on the primary screen
    // at a default size, made smaller if the screen is
    QRect available(0, 0, 1280, 800);
    if (QScreen* screen = QGuiApplication::primaryScreen()) {
        available = screen->availableGeometry();
    }

    QRect geometry(0, 0, qMin(1280, available.width() * 9 / 10), qMin(800, available.height() * 9 / 10));
    geometry.moveCenter(available.center());
    return geometry;
}

void StreamingPreferences::saveUiWindowGeometry(const QRect& geometry)
{
    QSettings settings;
    settings.setValue(SER_UIWINDOWGEOMETRY, geometry);
}

QString StreamingPreferences::overlayMenuHint(const QList<int>& triggers) const
{
    // In the order of the setting's list, each once
    QStringList names;
    if (triggers.contains(OMT_SELECT)) {
        names.append(tr("Select"));
    }
    if (triggers.contains(OMT_START)) {
        names.append(tr("Start"));
    }
    if (triggers.contains(OMT_GUIDE)) {
        names.append(tr("Guide"));
    }
    if (triggers.contains(OMT_LB_RB)) {
        names.append(tr("LB+RB"));
    }

    QString shortcut = tr("Ctrl+Alt+Shift+O");
    if (names.isEmpty()) {
        return tr("Press %1 to open the in-stream menu").arg(shortcut);
    }

    QString seconds = QLocale().toString(overlayMenuHoldMs / 1000.0, 'f', 1);
    return tr("Hold %1 for %2 seconds or press %3 to open the in-stream menu")
            .arg(names.join(tr(" or ")), seconds, shortcut);
}
