#include "audiooutput.h"

#include "SDL_compat.h"

#ifdef Q_OS_WIN32
#include <Windows.h>
#include <mmdeviceapi.h>
#include <mmreg.h>
#include <propsys.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
#endif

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

QMap<QString, int> disconnectedDevices()
{
    QMap<QString, int> found;
#ifdef Q_OS_WIN32
    // PKEY_Device_FriendlyName, which SDL names devices by too, and PKEY_AudioEngine_DeviceFormat
    static const PROPERTYKEY k_Name = { { 0xa45c254e, 0xdf1c, 0x4efd, { 0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0 } }, 14 };
    static const PROPERTYKEY k_Format = { { 0xf19f064d, 0x082c, 0x4e27, { 0xbc, 0x73, 0x68, 0x82, 0xa1, 0xbb, 0x8e, 0x4c } }, 0 };

    // Fails harmlessly where Qt already did it
    const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    {
        ComPtr<IMMDeviceEnumerator> enumerator;
        ComPtr<IMMDeviceCollection> endpoints;
        UINT count = 0;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator))) &&
                SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_UNPLUGGED, &endpoints))) {
            endpoints->GetCount(&count);
        }
        for (UINT i = 0; i < count; i++) {
            ComPtr<IMMDevice> endpoint;
            ComPtr<IPropertyStore> properties;
            if (FAILED(endpoints->Item(i, &endpoint)) || FAILED(endpoint->OpenPropertyStore(STGM_READ, &properties))) {
                continue;
            }

            QString name;
            int channels = 0;
            PROPVARIANT value;
            PropVariantInit(&value);
            if (SUCCEEDED(properties->GetValue(k_Name, &value)) && value.vt == VT_LPWSTR) {
                name = QString::fromWCharArray(value.pwszVal);
            }
            PropVariantClear(&value);
            if (SUCCEEDED(properties->GetValue(k_Format, &value)) && value.vt == VT_BLOB &&
                    value.blob.cbSize >= sizeof(PCMWAVEFORMAT)) {
                channels = SDL_min(((const WAVEFORMATEX*)value.blob.pBlobData)->nChannels, 8);
            }
            PropVariantClear(&value);

            if (!name.isEmpty()) {
                found[name] = SDL_max(channels, found.value(name));
            }
        }
    }
    if (SUCCEEDED(com)) {
        CoUninitialize();
    }
#endif
    return found;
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
