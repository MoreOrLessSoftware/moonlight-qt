#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

// The last step before a packet goes to the audio device, for a side of a split screen: sends
// it to some of the device's speakers, and sets its volume. Without either, the packet needs no
// mixing (see isNeeded()) and is played as it was decoded.
//
// Used from the audio decoder thread only.
class AudioMixer
{
public:
    // With speakers (channels of the output), everything in the input goes to each of them, and
    // the other channels are silent. Without, the output has the input's channels.
    void configure(int inputChannels, int outputChannels, const std::vector<int>& speakers)
    {
        m_InputChannels = inputChannels;
        m_OutputChannels = speakers.empty() ? inputChannels : outputChannels;
        m_Speakers = speakers;

        // The average of the channels, so it can't be louder than the loudest a channel can be.
        // Up to two speakers together are as loud as a stereo mix's middle on two, and more get
        // less each, to stay that loud.
        m_SpeakerGain = speakers.empty() ? 1.0f :
                    std::min(1.0f, std::sqrt(2.0f / speakers.size())) / inputChannels;
    }

    // Hearing is closer to logarithmic: squared, the slider's steps sound about even
    static float gainFor(int percent)
    {
        float level = std::clamp(percent, 0, 100) / 100.0f;
        return level * level;
    }

    int outputChannels() const { return m_OutputChannels; }

    // In percent. The first one applies at once, and a change over the next packet, so it
    // doesn't click.
    void setVolume(int percent)
    {
        m_TargetGain = gainFor(percent);
        if (m_Gain < 0) {
            m_Gain = m_TargetGain;
        }
    }

    bool isNeeded() const
    {
        return !m_Speakers.empty() || m_Gain != 1.0f || m_TargetGain != 1.0f;
    }

    void process(const float* input, int frames, float* output)
    {
        const float from = m_Gain;
        const float step = frames > 0 ? (m_TargetGain - from) / frames : 0;

        for (int i = 0; i < frames; i++) {
            const float gain = from + step * (i + 1);
            const float* in = &input[i * m_InputChannels];
            float* out = &output[i * m_OutputChannels];

            if (m_Speakers.empty()) {
                for (int c = 0; c < m_OutputChannels; c++) {
                    out[c] = in[c] * gain;
                }
                continue;
            }

            float sum = 0;
            for (int c = 0; c < m_InputChannels; c++) {
                sum += in[c];
            }
            std::fill(out, out + m_OutputChannels, 0.0f);
            for (int speaker : m_Speakers) {
                out[speaker] = sum * m_SpeakerGain * gain;
            }
        }

        // Exactly there, whatever the steps added up to
        m_Gain = m_TargetGain;
    }

private:
    int m_InputChannels = 2;
    int m_OutputChannels = 2;
    std::vector<int> m_Speakers;
    float m_SpeakerGain = 1.0f;
    float m_Gain = -1;          // none yet
    float m_TargetGain = 1.0f;
};
