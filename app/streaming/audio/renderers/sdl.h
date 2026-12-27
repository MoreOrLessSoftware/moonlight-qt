#pragma once

#include "renderer.h"
#include "../audiocatchup.h"
#include "../audiomixer.h"
#include "SDL_compat.h"

#include <QString>

#include <memory>

class SdlAudioRenderer : public IAudioRenderer
{
public:
    // The device is one of AudioOutput::devices(), or empty for the default one, and the output
    // one of AudioOutput::names(): the speakers to play on
    SdlAudioRenderer(bool catchUpEnabled, const QString& device, const QString& output);

    virtual ~SdlAudioRenderer();

    virtual bool prepareForPlayback(const OPUS_MULTISTREAM_CONFIGURATION* opusConfig);

    virtual void* getAudioBuffer(int* size);

    virtual bool submitAudio(int bytesWritten);

    virtual void setVolume(int percent);

    virtual AudioFormat getAudioBufferFormat();

private:
    int updateCatchUp();
    bool shouldLogEvent();
    void logDiscardedPackets();

    SDL_AudioDeviceID m_AudioDevice;
    void* m_AudioBuffer;
    Uint32 m_FrameSize;         // of a packet as decoded
    Uint32 m_DeviceFrameSize;   // of a packet as the device takes it
    Uint32 m_FrameDurationMs;
    int m_ChannelCount;

    const bool m_CatchUpEnabled;
    std::unique_ptr<AudioCatchUp> m_CatchUp;
    void* m_ShortenedAudioBuffer;

    bool deviceChanged();

    const QString m_Device;
    bool m_DeviceMissing;       // so we're on the default one until it's back
    Uint32 m_LastDeviceCheck;
    const QString m_Output;
    AudioMixer m_Mixer;
    void* m_MixedAudioBuffer;

    double m_DeviceBufferMs;
    double m_QueuedAfterLastSubmitMs;
    Uint64 m_LastSubmitTime;
    int m_LoggedEvents;
    int m_DiscardedInARow;
};
