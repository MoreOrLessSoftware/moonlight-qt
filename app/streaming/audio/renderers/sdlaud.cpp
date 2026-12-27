#include "sdl.h"
#include "../audiooutput.h"

#include <Limelight.h>

// How often to look whether the device chosen has gone or come back
#define DEVICE_CHECK_INTERVAL_MS 1000

SdlAudioRenderer::SdlAudioRenderer(bool catchUpEnabled, const QString& device, const QString& output)
    : m_AudioDevice(0),
      m_AudioBuffer(nullptr),
      m_CatchUpEnabled(catchUpEnabled),
      m_ShortenedAudioBuffer(nullptr),
      m_Device(device),
      m_DeviceMissing(false),
      m_LastDeviceCheck(0),
      m_Output(output),
      m_MixedAudioBuffer(nullptr),
      m_QueuedAfterLastSubmitMs(0),
      m_LastSubmitTime(0),
      m_LoggedEvents(0),
      m_DiscardedInARow(0)
{
    SDL_assert(!SDL_WasInit(SDL_INIT_AUDIO));

    if (SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "SDL_InitSubSystem(SDL_INIT_AUDIO) failed: %s",
                     SDL_GetError());
        SDL_assert(SDL_WasInit(SDL_INIT_AUDIO));
    }
}

bool SdlAudioRenderer::prepareForPlayback(const OPUS_MULTISTREAM_CONFIGURATION* opusConfig)
{
    SDL_AudioSpec want, have;

    // The default device stands in for the one chosen while that isn't there (like headphones
    // that are off), with all of its speakers: the ones chosen were for the other device
    QByteArray deviceName;
    if (!m_Device.isEmpty()) {
        deviceName = AudioOutput::findDevice(m_Device);
        m_DeviceMissing = deviceName.isEmpty();
        m_LastDeviceCheck = SDL_GetTicks();
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Audio device: %s%s",
                    qPrintable(m_Device), m_DeviceMissing ? " isn't there, using the default one" : "");
    }

    // To play on some of the speakers, the device is opened with all of its channels. Where it
    // doesn't have them (any more), the stream plays as usual.
    int deviceChannels = 0;
    std::vector<int> speakers;
    if (!AudioOutput::isAll(m_Output) && !m_DeviceMissing) {
        deviceChannels = AudioOutput::deviceChannels(m_Device);
        speakers = AudioOutput::channelsFor(m_Output, deviceChannels);
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Audio output: %s, %d of the device's %d channels",
                    qPrintable(m_Output), (int)speakers.size(), deviceChannels);
    }
    m_Mixer.configure(opusConfig->channelCount, deviceChannels, speakers);

    SDL_zero(want);
    want.freq = opusConfig->sampleRate;
    want.format = AUDIO_F32SYS;
    want.channels = m_Mixer.outputChannels();

    // On PulseAudio systems, setting a value too small can cause underruns for other
    // applications sharing this output device. We impose a floor of 480 samples (10 ms)
    // to mitigate this issue. Otherwise, we will buffer up to 3 frames of audio which
    // is 15 ms at regular 5 ms frames and 30 ms at 10 ms frames for slow connections.
    // The buffering helps avoid audio underruns due to network jitter.
    want.samples = SDL_max(480, opusConfig->samplesPerFrame * 3);

    m_FrameDurationMs = opusConfig->samplesPerFrame / (opusConfig->sampleRate / 1000);
    m_FrameSize = opusConfig->samplesPerFrame *
                  opusConfig->channelCount *
                  getAudioBufferSampleSize();
    m_DeviceFrameSize = opusConfig->samplesPerFrame *
                        m_Mixer.outputChannels() *
                        getAudioBufferSampleSize();

    m_AudioDevice = SDL_OpenAudioDevice(deviceName.isEmpty() ? NULL : deviceName.constData(), 0, &want, &have, 0);
    if (m_AudioDevice == 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Failed to open audio device: %s",
                     SDL_GetError());
        return false;
    }

    m_AudioBuffer = SDL_malloc(m_FrameSize);
    m_ShortenedAudioBuffer = SDL_malloc(m_FrameSize);
    m_MixedAudioBuffer = SDL_malloc(m_DeviceFrameSize);
    if (m_AudioBuffer == nullptr || m_ShortenedAudioBuffer == nullptr || m_MixedAudioBuffer == nullptr) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Failed to allocate audio buffer");
        return false;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Desired audio buffer: %u samples (%u bytes)",
                want.samples,
                want.samples * want.channels * getAudioBufferSampleSize());

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Obtained audio buffer: %u samples (%u bytes)",
                have.samples,
                have.size);

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "SDL audio driver: %s",
                SDL_GetCurrentAudioDriver());

    m_ChannelCount = opusConfig->channelCount;
    m_DeviceBufferMs = have.samples * 1000.0 / have.freq;

    m_CatchUp = std::make_unique<AudioCatchUp>(opusConfig->sampleRate,
                                               opusConfig->samplesPerFrame,
                                               m_CatchUpEnabled);

    // Start playback
    SDL_PauseAudioDevice(m_AudioDevice, 0);

    return true;
}

SdlAudioRenderer::~SdlAudioRenderer()
{
    if (m_AudioDevice != 0) {
        // Stop playback
        SDL_PauseAudioDevice(m_AudioDevice, 1);
        SDL_CloseAudioDevice(m_AudioDevice);
    }

    if (m_AudioBuffer != nullptr) {
        SDL_free(m_AudioBuffer);
    }

    if (m_ShortenedAudioBuffer != nullptr) {
        SDL_free(m_ShortenedAudioBuffer);
    }

    if (m_MixedAudioBuffer != nullptr) {
        SDL_free(m_MixedAudioBuffer);
    }

    if (m_CatchUp && m_CatchUp->hasStats()) {
        logDiscardedPackets();
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Audio queue: p1 %d ms, p50 %d ms, p99 %d ms; low point first %.0f ms, highest %.0f ms, last %.0f ms; "
                    "%d dropouts, %d packets discarded, reserve %d ms, caught up %d ms (%s, %d s)",
                    m_CatchUp->percentileMs(1), m_CatchUp->percentileMs(50), m_CatchUp->percentileMs(99),
                    m_CatchUp->firstLowMs(), m_CatchUp->highestLowMs(), m_CatchUp->lastLowMs(),
                    m_CatchUp->dropouts(), m_CatchUp->discardedPackets(),
                    m_CatchUp->reserveMs(), m_CatchUp->removedMs(),
                    m_CatchUp->isEnabled() ? "on" : "off", m_CatchUp->elapsedSeconds());
    }

    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    SDL_assert(!SDL_WasInit(SDL_INIT_AUDIO));
}

void* SdlAudioRenderer::getAudioBuffer(int*)
{
    return m_AudioBuffer;
}

// Keeps a bad connection from filling the log
bool SdlAudioRenderer::shouldLogEvent()
{
    return m_LoggedEvents++ < 200;
}

void SdlAudioRenderer::logDiscardedPackets()
{
    if (m_DiscardedInARow > 0 && shouldLogEvent()) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Discarded %d audio packets in a row (%d ms): too much was waiting",
                    m_DiscardedInARow, m_DiscardedInARow * (int)m_FrameDurationMs);
    }
    m_DiscardedInARow = 0;
}

// Returns how many frames to leave out of the next packet
int SdlAudioRenderer::updateCatchUp()
{
    double queuedMs = SDL_GetQueuedAudioSize(m_AudioDevice) * (double)m_FrameDurationMs / m_DeviceFrameSize;

    // SDL doesn't tell when it ran out of audio, and an empty queue can just mean that the device
    // took the last of it a moment ago. It takes at most a buffer ahead of time, so it did run out
    // if more time than that has passed since there was audio.
    double sinceLastSubmitMs =
        (SDL_GetPerformanceCounter() - m_LastSubmitTime) * 1000.0 / SDL_GetPerformanceFrequency();
    bool dropout = m_LastSubmitTime != 0 && queuedMs == 0 &&
            sinceLastSubmitMs > m_QueuedAfterLastSubmitMs + m_DeviceBufferMs &&
            sinceLastSubmitMs < AudioCatchUp::PAUSE_MS;

    queuedMs += LiGetPendingAudioDuration();

    int dropoutsBefore = m_CatchUp->dropouts();
    double remainingBeforeMs = m_CatchUp->remainingMs();
    int framesToRemove = m_CatchUp->onPacket(queuedMs, dropout);

    if (m_CatchUp->dropouts() != dropoutsBefore && shouldLogEvent()) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Audio dropout: %.1f ms since the last packet, with %.1f ms queued then; reserve %d ms, "
                    "last catch-up %.1f s ago%s",
                    sinceLastSubmitMs, m_QueuedAfterLastSubmitMs, m_CatchUp->reserveMs(),
                    m_CatchUp->sinceCatchUpMs() / 1000,
                    m_CatchUp->sinceCatchUpMs() < 0 ? " (none yet)" : remainingBeforeMs > 0 ? " (still running)" : "");
    }
    else if (remainingBeforeMs == 0 && m_CatchUp->remainingMs() > 0 && shouldLogEvent()) {
        SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                    "Audio catch-up: removing %.1f ms; low point %.1f ms, reserve %d ms",
                    m_CatchUp->remainingMs(), m_CatchUp->lastLowMs(), m_CatchUp->reserveMs());
    }

    return framesToRemove;
}

// Whether the device chosen has gone, or is back, so the audio belongs on another one
bool SdlAudioRenderer::deviceChanged()
{
    if (m_Device.isEmpty() || !SDL_TICKS_PASSED(SDL_GetTicks(), m_LastDeviceCheck + DEVICE_CHECK_INTERVAL_MS)) {
        return false;
    }

    m_LastDeviceCheck = SDL_GetTicks();
    if (AudioOutput::findDevice(m_Device).isEmpty() == m_DeviceMissing) {
        return false;
    }

    SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION,
                "Audio device: %s %s",
                qPrintable(m_Device), m_DeviceMissing ? "is back" : "has gone");
    return true;
}

bool SdlAudioRenderer::submitAudio(int bytesWritten)
{
    if (deviceChanged()) {
        return false;
    }

    if (bytesWritten == 0) {
        // Nothing to do
        return true;
    }

    int framesToRemove = updateCatchUp();

    // Don't queue if there's already more than 30 ms of audio data waiting
    // in Moonlight's audio queue.
    if (LiGetPendingAudioDuration() > 30) {
        m_CatchUp->onPacketDiscarded();
        m_DiscardedInARow++;
        return true;
    }
    logDiscardedPackets();

    // Provide backpressure on the queue to ensure too many frames don't build up
    // in SDL's audio queue, but don't wait forever to avoid a deadlock if the
    // audio device fails.
    for (int i = 0; i < 100; i++) {
        // Our device may enter a permanent error status upon removal, so we need
        // to recreate the audio device to pick up the new default audio device.
        if (SDL_GetAudioDeviceStatus(m_AudioDevice) == SDL_AUDIO_STOPPED) {
            return false;
        }

        // Only queue more samples where there is 50 ms or less in SDL's queue
        if (SDL_GetQueuedAudioSize(m_AudioDevice) / m_DeviceFrameSize * m_FrameDurationMs <= 50) {
            break;
        }

        SDL_Delay(1);
    }

    void* audio = m_AudioBuffer;
    int channelSize = m_ChannelCount * getAudioBufferSampleSize();
    if (framesToRemove > 0 && bytesWritten / channelSize > framesToRemove) {
        bytesWritten = channelSize * AudioCatchUp::shorten((const float*)m_AudioBuffer, bytesWritten / channelSize,
                                                           m_ChannelCount, framesToRemove,
                                                           (float*)m_ShortenedAudioBuffer);
        audio = m_ShortenedAudioBuffer;
    }

    if (m_Mixer.isNeeded()) {
        int frames = bytesWritten / channelSize;
        m_Mixer.process((const float*)audio, frames, (float*)m_MixedAudioBuffer);
        audio = m_MixedAudioBuffer;
        bytesWritten = frames * m_Mixer.outputChannels() * getAudioBufferSampleSize();
    }

    if (SDL_QueueAudio(m_AudioDevice, audio, bytesWritten) < 0) {
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION,
                     "Failed to queue audio sample: %s",
                     SDL_GetError());
    }

    m_QueuedAfterLastSubmitMs = SDL_GetQueuedAudioSize(m_AudioDevice) * (double)m_FrameDurationMs / m_DeviceFrameSize;
    m_LastSubmitTime = SDL_GetPerformanceCounter();

    return true;
}

void SdlAudioRenderer::setVolume(int percent)
{
    m_Mixer.setVolume(percent);
}

IAudioRenderer::AudioFormat SdlAudioRenderer::getAudioBufferFormat()
{
    return AudioFormat::Float32NE;
}
