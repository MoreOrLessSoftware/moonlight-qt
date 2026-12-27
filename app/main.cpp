// Moonlight.exe: the GUI, and the command line actions other than streaming in the stream
// process. The startup and shutdown they share with MoonlightStream.exe are in appmain.cpp.

#include <cstdio>
#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QThreadPool>

// Don't let SDL hook our main function, since Qt is already
// doing the same thing. This needs to be before any headers
// that might include SDL.h themselves.
#define SDL_MAIN_HANDLED
#include "SDL_compat.h"

#include "appmain.h"
#include "cli/listapps.h"
#include "cli/quitstream.h"
#include "cli/startstream.h"
#include "cli/pair.h"
#include "cli/commandlineparser.h"
#include "gui/streamhandoff.h"
#include "gui/splitsetup.h"
#include "gui/computermodel.h"
#include "gui/appmodel.h"
#include "gui/hostgamesmodel.h"
#include "gui/overlaymenucommandmodel.h"
#include "gui/keyrecorder.h"
#include "gui/gamepadsettingsmodel.h"
#include "gui/gyrotester.h"
#include "gui/sdlgamepadkeynavigation.h"
#include "backend/autoupdatechecker.h"
#include "backend/computermanager.h"
#include "backend/systemproperties.h"
#include "streaming/hiddengamepads.h"
#include "streaming/audio/gameaudio.h"
#include "streaming/session.h"
#include "streaming/sessiontrace.h"
#include "streaming/streamprocess.h"
#include "streaming/streamprocessmain.h"
#include "settings/streamingpreferences.h"

#ifdef Q_OS_WIN32
#include <QAbstractNativeEventFilter>
#include <qt_windows.h>

// Windows shows a new window white until it's first drawn, and Qt Quick takes a moment to
// set up its renderer for the first frame. Until that frame, paint the window in the
// app's background color instead, so the window doesn't flash white when it opens.
class FirstFrameBackgroundFilter : public QAbstractNativeEventFilter
{
public:
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override
    {
        if (!m_Active || eventType != "windows_generic_MSG") {
            return false;
        }

        MSG* msg = static_cast<MSG*>(message);
        if (msg->message == WM_ERASEBKGND) {
            fill(msg->hwnd, reinterpret_cast<HDC>(msg->wParam));
            *result = 1;
            return true;
        }
        else if (msg->message == WM_PAINT) {
            // Qt still handles the paint, to draw its first frame
            HDC dc = GetDC(msg->hwnd);
            if (dc != nullptr) {
                fill(msg->hwnd, dc);
                ReleaseDC(msg->hwnd, dc);
            }
        }

        return false;
    }

    // Once Qt has drawn the window itself
    void stop()
    {
        m_Active = false;
    }

private:
    static void fill(HWND hwnd, HDC dc)
    {
        // The Material dark background the GUI uses (see doEarlyInit() in main.qml)
        HBRUSH brush = CreateSolidBrush(RGB(0x30, 0x30, 0x30));
        RECT rect;
        GetClientRect(hwnd, &rect);
        FillRect(dc, &rect, brush);
        DeleteObject(brush);
    }

    bool m_Active = true;
};
#endif

static int runGui(QGuiApplication& app, GlobalCommandLineParser&,
                  GlobalCommandLineParser::ParseResult commandLineParserResult)
{
    if (commandLineParserResult == GlobalCommandLineParser::StreamRequested) {
        // Streams from the command line go to the stream executable where there is one,
        // as they would from the GUI
        int exitCode;
        if (StreamProcess::forwardStream(app.arguments(), &exitCode)) {
            // A traced session left its trace for us to send
            SessionTrace::uploadPendingNow();
            return exitCode;
        }

#ifdef Q_OS_WIN32
        // How the GUI hands streams off without the stream executable (in a build tree,
        // with MOONLIGHT_STREAM_PROCESS=1)
        if (app.arguments().contains("--stream-process")) {
            return StreamProcessController::run(app);
        }
#endif
    }

    if (commandLineParserResult == GlobalCommandLineParser::SplitRequested) {
        // Split screens are always streamed by the stream executable
        int exitCode;
        if (StreamProcess::forwardStream(app.arguments(), &exitCode)) {
            SessionTrace::uploadPendingNow();
            return exitCode;
        }

        fprintf(stderr, "Split-screen streaming needs MoonlightStream.exe next to Moonlight.exe.\n");
        return 1;
    }

    // Register our C++ types for QML
    qmlRegisterType<ComputerModel>("ComputerModel", 1, 0, "ComputerModel");
    qmlRegisterType<AppModel>("AppModel", 1, 0, "AppModel");
    qmlRegisterType<HostGamesModel>("HostGamesModel", 1, 0, "HostGamesModel");
    qmlRegisterType<OverlayMenuCommandModel>("OverlayMenuCommandModel", 1, 0, "OverlayMenuCommandModel");
    qmlRegisterType<KeyRecorder>("KeyRecorder", 1, 0, "KeyRecorder");
    qmlRegisterType<GamepadSettingsModel>("GamepadSettingsModel", 1, 0, "GamepadSettingsModel");
    qmlRegisterType<GyroTester>("GyroTester", 1, 0, "GyroTester");
    qmlRegisterUncreatableType<Session>("Session", 1, 0, "Session", "Session cannot be created from QML");
    qmlRegisterSingletonType<ComputerManager>("ComputerManager", 1, 0,
                                              "ComputerManager",
                                              [](QQmlEngine* qmlEngine, QJSEngine*) -> QObject* {
                                                  return new ComputerManager(StreamingPreferences::get(qmlEngine));
                                              });
    qmlRegisterSingletonType<AutoUpdateChecker>("AutoUpdateChecker", 1, 0,
                                                "AutoUpdateChecker",
                                                [](QQmlEngine*, QJSEngine*) -> QObject* {
                                                    return new AutoUpdateChecker();
                                                });
    qmlRegisterSingletonType<SystemProperties>("SystemProperties", 1, 0,
                                               "SystemProperties",
                                               [](QQmlEngine*, QJSEngine*) -> QObject* {
                                                   return new SystemProperties();
                                               });
    qmlRegisterSingletonType<SdlGamepadKeyNavigation>("SdlGamepadKeyNavigation", 1, 0,
                                                      "SdlGamepadKeyNavigation",
                                                      [](QQmlEngine* qmlEngine, QJSEngine*) -> QObject* {
                                                          return new SdlGamepadKeyNavigation(StreamingPreferences::get(qmlEngine));
                                                      });
    // Only a normal start hands streams to the stream process, not a command line stream
    bool allowStreamHandoff = commandLineParserResult == GlobalCommandLineParser::NormalStartRequested;
    if (allowStreamHandoff) {
        // A split screen that crashed can have left gamepads hidden from every program, and its
        // local game silent
        HiddenGamepads::restoreAfterCrash();
        GameAudio::restoreAfterCrash();
    }
    qmlRegisterSingletonType<StreamHandoff>("StreamHandoff", 1, 0,
                                            "StreamHandoff",
                                            [allowStreamHandoff](QQmlEngine*, QJSEngine*) -> QObject* {
                                                return new StreamHandoff(allowStreamHandoff);
                                            });
    qmlRegisterSingletonType<SplitSetup>("SplitSetup", 1, 0,
                                         "SplitSetup",
                                         [](QQmlEngine*, QJSEngine*) -> QObject* {
                                             return new SplitSetup();
                                         });
    qmlRegisterSingletonType<StreamingPreferences>("StreamingPreferences", 1, 0,
                                                   "StreamingPreferences",
                                                   [](QQmlEngine* qmlEngine, QJSEngine*) -> QObject* {
                                                       return StreamingPreferences::get(qmlEngine);
                                                   });

    // We require the Material theme
    QQuickStyle::setStyle("Material");

    // Our icons are styled for a dark theme, so we do not allow the user to override this
    qputenv("QT_QUICK_CONTROLS_MATERIAL_THEME", "Dark");

    // These are defaults that we allow the user to override
    if (!qEnvironmentVariableIsSet("QT_QUICK_CONTROLS_MATERIAL_ACCENT")) {
        qputenv("QT_QUICK_CONTROLS_MATERIAL_ACCENT", "Purple");
    }
    if (!qEnvironmentVariableIsSet("QT_QUICK_CONTROLS_MATERIAL_VARIANT")) {
        qputenv("QT_QUICK_CONTROLS_MATERIAL_VARIANT", "Dense");
    }
    if (!qEnvironmentVariableIsSet("QT_QUICK_CONTROLS_MATERIAL_PRIMARY")) {
        // Qt 6.9 began to use a different shade of Material.Indigo when we use a dark theme
        // (which is all the time). The new color looks washed out, so manually specify the
        // old primary color unless the user overrides it themselves.
        qputenv("QT_QUICK_CONTROLS_MATERIAL_PRIMARY", "#3F51B5");
    }

    QQmlApplicationEngine engine;
    QString initialView;
    bool hasGUI = true;

    switch (commandLineParserResult) {
    case GlobalCommandLineParser::NormalStartRequested:
        initialView = "qrc:/gui/PcView.qml";
        break;
    case GlobalCommandLineParser::StreamRequested:
        {
            initialView = "qrc:/gui/CliStartStreamSegue.qml";
            StreamingPreferences* preferences = StreamingPreferences::get();
            StreamCommandLineParser streamParser;
            streamParser.parse(app.arguments(), preferences);
            QString host    = streamParser.getHost();
            QString appName = streamParser.getAppName();
            auto launcher   = new CliStartStream::Launcher(host, appName, preferences, &app);
            launcher->setAppId(streamParser.getAppId());
            launcher->setLaunchArgs(streamParser.getLaunchArgs());
            QPoint displayOrigin;
            if (streamParser.getDisplayOrigin(&displayOrigin)) {
                launcher->setDisplayOrigin(displayOrigin);
            }
            engine.rootContext()->setContextProperty("launcher", launcher);
            break;
        }
    case GlobalCommandLineParser::QuitRequested:
        {
            initialView = "qrc:/gui/CliQuitStreamSegue.qml";
            QuitCommandLineParser quitParser;
            quitParser.parse(app.arguments());
            auto launcher = new CliQuitStream::Launcher(quitParser.getHost(), &app);
            engine.rootContext()->setContextProperty("launcher", launcher);
            break;
        }
    case GlobalCommandLineParser::PairRequested:
        {
            initialView = "qrc:/gui/CliPair.qml";
            PairCommandLineParser pairParser;
            pairParser.parse(app.arguments());
            auto launcher = new CliPair::Launcher(pairParser.getHost(), pairParser.getPredefinedPin(), &app);
            engine.rootContext()->setContextProperty("launcher", launcher);
            break;
        }
    case GlobalCommandLineParser::ListRequested:
        {
            ListCommandLineParser listParser;
            listParser.parse(app.arguments());
            auto launcher = new CliListApps::Launcher(listParser.getHost(), listParser, &app);
            launcher->execute(new ComputerManager(StreamingPreferences::get()));
            hasGUI = false;
            break;
        }
    }

    if (hasGUI) {
        engine.rootContext()->setContextProperty("initialView", initialView);
        engine.rootContext()->setContextProperty("runConfigChecks", commandLineParserResult == GlobalCommandLineParser::NormalStartRequested);

#ifdef Q_OS_WIN32
        // Before loading, since that shows the window
        static FirstFrameBackgroundFilter firstFrameFilter;
        app.installNativeEventFilter(&firstFrameFilter);
#endif

        // Load the main.qml file
        engine.load(QUrl(QStringLiteral("qrc:/gui/main.qml")));
        if (engine.rootObjects().isEmpty())
            return -1;

#ifdef Q_OS_WIN32
        QQuickWindow* mainWindow = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
        if (mainWindow != nullptr) {
            QObject::connect(mainWindow, &QQuickWindow::frameSwapped, &app, []() {
                firstFrameFilter.stop();
                qApp->removeNativeEventFilter(&firstFrameFilter);
            }, Qt::SingleShotConnection);
        }
        else {
            app.removeNativeEventFilter(&firstFrameFilter);
        }
#endif
    }

    // Traces of sessions that ended while we weren't running to send them
    SessionTrace::uploadPending();

    int err = app.exec();

    // Remember where the window was and how big it was for next time. Only a plain
    // window counts: a maximized or full-screen window isn't the size it'll come back
    // as (that's the UI display mode setting's job), and a minimized one isn't anywhere.
    if (hasGUI && commandLineParserResult == GlobalCommandLineParser::NormalStartRequested) {
        QQuickWindow* window = qobject_cast<QQuickWindow*>(engine.rootObjects().value(0));
        if (window != nullptr && window->windowStates() == Qt::WindowNoState) {
            StreamingPreferences::saveUiWindowGeometry(window->geometry());
        }
    }

    return err;
}

int main(int argc, char *argv[])
{
    int err = MoonlightApp::run(argc, argv, "Moonlight", runGui);

    // After everything is saved, since the new version reads it as it starts
    AutoUpdateChecker::restartIfInstalled();
    return err;
}
