#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <atomic>
#include <memory>
#include <thread>

// The sound of a local game in a split screen: sets its volume, and sends it to some of the
// speakers or to another audio device, as the stream on the other side can be. Windows only.
//
// Windows lets us change the volume of another program's sound, but not where it goes. So for
// that, it's captured (Windows can do that for one program), turned down where the game plays it
// until nobody hears it, and played again where it belongs. The capture is what the game plays
// after it was turned down, but as floating point, so nothing is lost by turning it up again.
// It's heard 50 to 60 ms later that way, nearly all of it Windows' own.
// With only the volume to change, nothing is captured and the sound isn't delayed.
//
// Windows remembers a program's volume. The ones we change are noted in the settings, so a later
// run can undo it after a crash.
class GameAudio : public QObject
{
    Q_OBJECT

public:
    // See SdlAudioRenderer for the device and output
    GameAudio(const QString& device, const QString& output, QObject* parent = nullptr);

    // Puts the game's own volume back
    ~GameAudio();

    // Takes on the sound of the process that has this window (an HWND), and the ones it started
    void start(void* window);

    // In percent
    void setVolume(int percent);

    // Undoes what a run that has ended without putting the volume back left behind. Windows only
    // gives access to it while the program plays something, so this goes on trying.
    static void restoreAfterCrash();

private:
    void stop();
    void update();
    void run(unsigned long pid);
    bool capture(unsigned long pid);
    bool waitToRetry();

    struct Sessions;

    const QString m_Device;
    const QString m_Output;
    const bool m_Replays;               // rather than only setting the volume
    unsigned long m_Pid;
    std::unique_ptr<Sessions> m_Sessions;
    QTimer m_Timer;

    std::thread m_Thread;
    std::atomic<int> m_Volume;
    std::atomic<bool> m_Stopping;
    std::atomic<bool> m_CanReplay;      // it's being captured, and there's a device to play on
    std::atomic<qint64> m_LoweredTime;  // since when the game's own sound is down, or 0
    bool m_LoggedFailure;
};
