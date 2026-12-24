#pragma once

#include "renderer.h"
#include "../audiocatchup.h"
#include "SDL_compat.h"

#include <memory>

class SdlAudioRenderer : public IAudioRenderer
{
public:
    explicit SdlAudioRenderer(bool catchUpEnabled);

    virtual ~SdlAudioRenderer();

    virtual bool prepareForPlayback(const OPUS_MULTISTREAM_CONFIGURATION* opusConfig);

    virtual void* getAudioBuffer(int* size);

    virtual bool submitAudio(int bytesWritten);

    virtual AudioFormat getAudioBufferFormat();

private:
    int updateCatchUp();
    bool shouldLogEvent();
    void logDiscardedPackets();

    SDL_AudioDeviceID m_AudioDevice;
    void* m_AudioBuffer;
    Uint32 m_FrameSize;
    Uint32 m_FrameDurationMs;
    int m_ChannelCount;

    const bool m_CatchUpEnabled;
    std::unique_ptr<AudioCatchUp> m_CatchUp;
    void* m_ShortenedAudioBuffer;
    double m_DeviceBufferMs;
    double m_QueuedAfterLastSubmitMs;
    Uint64 m_LastSubmitTime;
    int m_LoggedEvents;
    int m_DiscardedInARow;
};
