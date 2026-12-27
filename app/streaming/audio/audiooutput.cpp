#include "audiooutput.h"

#include "SDL_compat.h"

namespace
{

enum Speaker {
    FrontLeft,
    FrontRight,
    Center,
    Subwoofer,
    RearLeft,
    RearRight,
    RearCenter,
    SideLeft,
    SideRight,
};

// SDL's channel order for each number of channels, which it matches to the device's speakers
std::vector<Speaker> speakersOf(int channels)
{
    switch (channels) {
    case 1: return { Center };
    case 2: return { FrontLeft, FrontRight };
    case 3: return { FrontLeft, FrontRight, Subwoofer };
    case 4: return { FrontLeft, FrontRight, RearLeft, RearRight };
    case 5: return { FrontLeft, FrontRight, Subwoofer, RearLeft, RearRight };
    case 6: return { FrontLeft, FrontRight, Center, Subwoofer, RearLeft, RearRight };
    case 7: return { FrontLeft, FrontRight, Center, Subwoofer, RearCenter, SideLeft, SideRight };
    case 8: return { FrontLeft, FrontRight, Center, Subwoofer, RearLeft, RearRight, SideLeft, SideRight };
    default: return {};
    }
}

const struct {
    const char* name;
    std::vector<Speaker> speakers;
} k_Outputs[] = {
    { "all", {} },
    { "left", { FrontLeft, SideLeft, RearLeft } },
    { "right", { FrontRight, SideRight, RearRight } },
    { "front-left", { FrontLeft } },
    { "front-right", { FrontRight } },
    { "center", { Center } },
    { "side-left", { SideLeft } },
    { "side-right", { SideRight } },
    { "rear-left", { RearLeft } },
    { "rear-right", { RearRight } },
};

}

namespace AudioOutput
{

QStringList names()
{
    QStringList list;
    for (const auto& output : k_Outputs) {
        list.append(output.name);
    }
    return list;
}

bool isAll(const QString& name)
{
    return name.isEmpty() || name == "all";
}

// SDL's audio, for as long as this is around
struct AudioScope {
    AudioScope() : ok(SDL_InitSubSystem(SDL_INIT_AUDIO) == 0)
    {
        if (!ok) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "SDL_InitSubSystem(SDL_INIT_AUDIO) failed: %s",
                        SDL_GetError());
        }
    }
    ~AudioScope()
    {
        if (ok) {
            SDL_QuitSubSystem(SDL_INIT_AUDIO);
        }
    }
    const bool ok;
};

static int findDeviceIndex(const QString& device)
{
    int count = SDL_GetNumAudioDevices(0);
    for (int i = 0; i < count; i++) {
        if (device.compare(QString::fromUtf8(SDL_GetAudioDeviceName(i, 0)), Qt::CaseInsensitive) == 0) {
            return i;
        }
    }
    return -1;
}

QStringList devices()
{
    QStringList list;
    AudioScope audio;
    if (audio.ok) {
        int count = SDL_GetNumAudioDevices(0);
        for (int i = 0; i < count; i++) {
            list.append(QString::fromUtf8(SDL_GetAudioDeviceName(i, 0)));
        }
    }
    return list;
}

int deviceChannels(const QString& device)
{
    int channels = 0;
#if SDL_VERSION_ATLEAST(2, 24, 0)
    AudioScope audio;
    if (!audio.ok) {
        return 0;
    }

    SDL_AudioSpec spec = {};
    if (!device.isEmpty()) {
        int index = findDeviceIndex(device);
        if (index < 0) {
            return 0;
        }
        if (SDL_GetAudioDeviceSpec(index, 0, &spec) == 0) {
            channels = spec.channels;
        }
        // It's there, so it has some
        channels = channels > 0 ? channels : 2;
    }
    else {
        char* name = nullptr;
        if (SDL_GetDefaultAudioInfo(&name, &spec, 0) == 0) {
            channels = spec.channels;
        }
        else {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION,
                        "SDL_GetDefaultAudioInfo() failed: %s",
                        SDL_GetError());
        }
        SDL_free(name);
    }
#else
    Q_UNUSED(device);
#endif
    // SDL has no more than 7.1
    return SDL_min(channels, 8);
}

QByteArray findDevice(const QString& device)
{
    int index = findDeviceIndex(device);
    return index >= 0 ? QByteArray(SDL_GetAudioDeviceName(index, 0)) : QByteArray();
}

std::vector<int> channelsFor(const QString& name, int deviceChannels)
{
    std::vector<int> channels;
    const std::vector<Speaker> device = speakersOf(deviceChannels);
    for (const auto& output : k_Outputs) {
        if (name != output.name) {
            continue;
        }
        for (Speaker speaker : output.speakers) {
            for (int i = 0; i < (int)device.size(); i++) {
                if (device[i] == speaker) {
                    channels.push_back(i);
                }
            }
        }
    }
    return channels;
}

}
