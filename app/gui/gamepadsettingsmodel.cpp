#include "gamepadsettingsmodel.h"

#include <algorithm>

// How often to look for gamepads that came or went
#define REFRESH_INTERVAL_MS 1000

// Sooner at first, since GameInput takes a moment to report the ones already connected
#define FIRST_REFRESH_INTERVAL_MS 100
#define FIRST_REFRESHES 10

GamepadSettingsModel::GamepadSettingsModel(QObject* parent)
    : QObject(parent),
      m_CurrentIndex(-1),
      m_SwapFaceButtons(false),
      m_OverlayMenuTrigger(-1),
      m_Gyro(GyroFilterSettings::defaults())
{
    connect(&m_RefreshTimer, &QTimer::timeout, this, &GamepadSettingsModel::refresh);
    m_RefreshTimer.start(REFRESH_INTERVAL_MS);
    refresh();

    for (int i = 1; i < FIRST_REFRESHES; i++) {
        QTimer::singleShot(i * FIRST_REFRESH_INTERVAL_MS, this, &GamepadSettingsModel::refresh);
    }
}

QVector<GamepadSettingsModel::Gamepad> GamepadSettingsModel::connectedGamepads()
{
    QVector<Gamepad> gamepads;

    // SdlGamepadKeyNavigation keeps the subsystem up while the GUI is showing
    if (!SDL_WasInit(SDL_INIT_GAMECONTROLLER)) {
        return gamepads;
    }

    auto add = [&gamepads](const Gamepad& entry) {
        // The same gamepad can show up twice (say, over USB and Bluetooth at once)
        for (const Gamepad& existing : std::as_const(gamepads)) {
            if (existing.key == entry.key) {
                return;
            }
        }
        gamepads.append(entry);
    };

    int numJoysticks = SDL_NumJoysticks();
    for (int i = 0; i < numJoysticks; i++) {
        if (!SDL_IsGameController(i) || m_XboxGamepads.claimsSdlDevice(i)) {
            continue;
        }

        // SDL counts opens, so this doesn't disturb SdlGamepadKeyNavigation's handle
        SDL_GameController* gamepad = SDL_GameControllerOpen(i);
        if (gamepad == nullptr) {
            continue;
        }

        Gamepad entry;
        entry.key = GamepadSettings::deviceKey(gamepad);
        entry.sdlName = GamepadSettings::modelName(gamepad);
        entry.name = GamepadSettings::displayName(entry.key, entry.sdlName);
#if SDL_VERSION_ATLEAST(2, 0, 14)
        entry.hasGyro = SDL_GameControllerHasSensor(gamepad, SDL_SENSOR_GYRO);
#else
        entry.hasGyro = false;
#endif
        SDL_GameControllerClose(gamepad);

        add(entry);
    }

    // Only their arrivals and departures matter here
    QVector<SDL_Event> events;
    m_XboxGamepads.poll(events);
    const QVector<SplitXboxGamepads::Gamepad> xboxGamepads = m_XboxGamepads.gamepads();
    for (const SplitXboxGamepads::Gamepad& gamepad : xboxGamepads) {
        Gamepad entry;
        entry.key = gamepad.settingsKey;
        entry.sdlName = gamepad.modelName;
        entry.name = GamepadSettings::displayName(entry.key, entry.sdlName);
        entry.hasGyro = false;
        add(entry);
    }

    return gamepads;
}

void GamepadSettingsModel::refresh()
{
    QVector<Gamepad> gamepads = connectedGamepads();

    if (gamepads != m_Gamepads) {
        QString previousKey = currentKey();
        m_Gamepads = gamepads;
        emit gamepadsChanged();

        // Keep the same gamepad selected if it's still here
        int index = m_Gamepads.isEmpty() ? -1 : 0;
        for (int i = 0; i < m_Gamepads.size(); i++) {
            if (m_Gamepads[i].key == previousKey) {
                index = i;
                break;
            }
        }
        m_CurrentIndex = index;
        emit currentChanged();
    }

    loadCurrent();
    loadSaved();
}

void GamepadSettingsModel::loadSaved()
{
    QStringList connected;
    for (const Gamepad& gamepad : std::as_const(m_Gamepads)) {
        connected.append(GamepadSettings::storedKey(gamepad.key));
    }

    QVariantList saved;
    const QStringList keys = GamepadSettings::savedDeviceKeys();
    for (const QString& key : keys) {
        QVariantMap entry;
        entry["key"] = key;
        entry["name"] = GamepadSettings::savedDisplayName(key);
        entry["connected"] = connected.contains(key);
        saved.append(entry);
    }
    std::sort(saved.begin(), saved.end(), [](const QVariant& a, const QVariant& b) {
        return QString::localeAwareCompare(a.toMap()["name"].toString(), b.toMap()["name"].toString()) < 0;
    });

    if (saved != m_SavedGamepads) {
        m_SavedGamepads = saved;
        emit savedGamepadsChanged();
    }
}

void GamepadSettingsModel::forgetSaved(const QString& key)
{
    GamepadSettings::remove(key);

    // It may be connected, so its name and settings shown here change too
    refresh();
}

void GamepadSettingsModel::loadCurrent()
{
    bool swap = m_CurrentIndex >= 0 && GamepadSettings::loadSwapFaceButtons(m_Gamepads[m_CurrentIndex].key);
    if (swap != m_SwapFaceButtons) {
        m_SwapFaceButtons = swap;
        emit swapFaceButtonsChanged();
    }

    int trigger = m_CurrentIndex >= 0 ? GamepadSettings::loadOverlayMenuTrigger(m_Gamepads[m_CurrentIndex].key) : -1;
    if (trigger != m_OverlayMenuTrigger) {
        m_OverlayMenuTrigger = trigger;
        emit overlayMenuTriggerChanged();
    }

    GyroFilterSettings settings = m_CurrentIndex >= 0 ?
                GamepadSettings::loadGyro(m_Gamepads[m_CurrentIndex].key) :
                GyroFilterSettings::defaults();
    if (settings.enabled != m_Gyro.enabled ||
            settings.removeOffset != m_Gyro.removeOffset ||
            settings.smoothSamples != m_Gyro.smoothSamples ||
            settings.smoothBelowDps != m_Gyro.smoothBelowDps ||
            settings.deadzoneDps != m_Gyro.deadzoneDps ||
            settings.correctAccel != m_Gyro.correctAccel) {
        m_Gyro = settings;
        emit gyroSettingsChanged();
    }
}

void GamepadSettingsModel::saveGyro()
{
    if (m_CurrentIndex >= 0) {
        GamepadSettings::saveGyro(m_Gamepads[m_CurrentIndex].key, m_Gamepads[m_CurrentIndex].sdlName, m_Gyro);
    }
    emit gyroSettingsChanged();
}

void GamepadSettingsModel::resetGyroSettings()
{
    bool enabled = m_Gyro.enabled;
    m_Gyro = GyroFilterSettings::defaults();
    m_Gyro.enabled = enabled;
    saveGyro();
}

void GamepadSettingsModel::renameCurrent(const QString& name)
{
    if (m_CurrentIndex >= 0) {
        GamepadSettings::saveCustomName(m_Gamepads[m_CurrentIndex].key, m_Gamepads[m_CurrentIndex].sdlName, name);
        refresh();
    }
}

void GamepadSettingsModel::forgetCurrent()
{
    if (m_CurrentIndex >= 0) {
        GamepadSettings::remove(m_Gamepads[m_CurrentIndex].key);
        refresh();
    }
}

QStringList GamepadSettingsModel::gamepadNames() const
{
    QStringList names;
    for (const Gamepad& gamepad : m_Gamepads) {
        names.append(gamepad.name);
    }
    return names;
}

void GamepadSettingsModel::setCurrentIndex(int index)
{
    if (index < -1 || index >= m_Gamepads.size() || index == m_CurrentIndex) {
        return;
    }
    m_CurrentIndex = index;
    emit currentChanged();
    loadCurrent();
}

QString GamepadSettingsModel::currentKey() const
{
    return m_CurrentIndex >= 0 ? m_Gamepads[m_CurrentIndex].key : QString();
}

QString GamepadSettingsModel::currentDefaultName() const
{
    return m_CurrentIndex >= 0 ?
                GamepadSettings::defaultName(m_Gamepads[m_CurrentIndex].key, m_Gamepads[m_CurrentIndex].sdlName) :
                QString();
}

QString GamepadSettingsModel::currentName() const
{
    return m_CurrentIndex >= 0 ? m_Gamepads[m_CurrentIndex].name : QString();
}

bool GamepadSettingsModel::hasGyro() const
{
    return m_CurrentIndex >= 0 && m_Gamepads[m_CurrentIndex].hasGyro;
}

void GamepadSettingsModel::setSwapFaceButtons(bool value)
{
    if (m_SwapFaceButtons != value) {
        m_SwapFaceButtons = value;
        if (m_CurrentIndex >= 0) {
            GamepadSettings::saveSwapFaceButtons(m_Gamepads[m_CurrentIndex].key, m_Gamepads[m_CurrentIndex].sdlName, value);
        }
        emit swapFaceButtonsChanged();
    }
}

void GamepadSettingsModel::setOverlayMenuTrigger(int value)
{
    if (m_OverlayMenuTrigger != value) {
        m_OverlayMenuTrigger = value;
        if (m_CurrentIndex >= 0) {
            GamepadSettings::saveOverlayMenuTrigger(m_Gamepads[m_CurrentIndex].key, m_Gamepads[m_CurrentIndex].sdlName, value);
        }
        emit overlayMenuTriggerChanged();
    }
}

void GamepadSettingsModel::setGyroFilterEnabled(bool value)
{
    if (m_Gyro.enabled != value) {
        m_Gyro.enabled = value;
        saveGyro();
    }
}

void GamepadSettingsModel::setGyroRemoveOffset(bool value)
{
    if (m_Gyro.removeOffset != value) {
        m_Gyro.removeOffset = value;
        saveGyro();
    }
}

void GamepadSettingsModel::setGyroSmoothSamples(int value)
{
    value = qBound(1, value, (int)GyroFilter::MaxSmoothSamples);
    if (m_Gyro.smoothSamples != value) {
        m_Gyro.smoothSamples = value;
        saveGyro();
    }
}

void GamepadSettingsModel::setGyroSmoothBelowDps(int value)
{
    value = qMax(value, 0);
    if (m_Gyro.smoothBelowDps != value) {
        m_Gyro.smoothBelowDps = value;
        saveGyro();
    }
}

void GamepadSettingsModel::setGyroDeadzoneDps(int value)
{
    value = qMax(value, 0);
    if (m_Gyro.deadzoneDps != value) {
        m_Gyro.deadzoneDps = value;
        saveGyro();
    }
}

void GamepadSettingsModel::setGyroCorrectAccel(bool value)
{
    if (m_Gyro.correctAccel != value) {
        m_Gyro.correctAccel = value;
        saveGyro();
    }
}
