#pragma once

#include <functional>
#include <QQueue>
#include <set>

#include "../bandwidth.h"
#include "decoder.h"
#include "ffmpeg-renderers/renderer.h"
#include "ffmpeg-renderers/pacer/pacer.h"
#include "ffmpeg-renderers/pacer/gputimer.h"

extern "C" {
#include <libavcodec/avcodec.h>
}

class PyrowaveDecoder;

class FFmpegVideoDecoder : public IVideoDecoder {
public:
    FFmpegVideoDecoder(bool testOnly);
    virtual ~FFmpegVideoDecoder() override;
    virtual bool initialize(PDECODER_PARAMETERS params) override;
    virtual bool isHardwareAccelerated() override;
    virtual bool isAlwaysFullScreen() override;
    virtual bool isHdrSupported() override;
    virtual int getDecoderCapabilities() override;
    virtual int getDecoderColorspace() override;
    virtual int getDecoderColorRange() override;
    virtual QSize getDecoderMaxResolution() override;
    virtual int submitDecodeUnit(PDECODE_UNIT du) override;
    virtual void renderFrameOnMainThread() override;
    virtual void requestRedraw() override;
    virtual void setPacingArrivalPercentile(int percentile) override;
    virtual void setPyrowaveLateFrames(int lateFrames) override;
    virtual void setHdrMode(bool enabled) override;
    virtual bool notifyWindowChanged(PWINDOW_STATE_CHANGE_INFO info) override;

    virtual IFFmpegRenderer* getBackendRenderer();

private:
    enum class TestMode {
        // No test frame and prepare for rendering
        NoTesting,

        // Submit only the test frame and do not prepare for rendering
        TestFrameOnly,

        // Submit the test frame and prepare for rendering
        TestFrame
    };

    bool completeInitialization(const AVCodec* decoder,
                                enum AVPixelFormat requiredFormat,
                                PDECODER_PARAMETERS params,
                                TestMode testMode,
                                bool useAlternateFrontend);

    // In a StreamingPreferences::PerfOverlayMode layout (the session log has the detailed one)
    void stringifyVideoStats(VIDEO_STATS& stats, char* output, int length, int mode);

    void logVideoStats(VIDEO_STATS& stats, const char* title);

    void addVideoStats(VIDEO_STATS& src, VIDEO_STATS& dst);

    bool createFrontendRenderer(PDECODER_PARAMETERS params, bool useAlternateFrontend);

    static
    bool isDecoderMatchForParams(const AVCodec *decoder, PDECODER_PARAMETERS params);

    static
    bool isZeroCopyFormat(AVPixelFormat format);

    static
    int getAVCodecCapabilities(const AVCodec *codec);

    bool tryInitializeHwAccelDecoder(PDECODER_PARAMETERS params,
                                     int pass,
                                     QSet<const AVCodec*>& terminallyFailedHardwareDecoders);

    bool tryInitializeNonHwAccelDecoder(PDECODER_PARAMETERS params,
                                        bool requireZeroCopyFormat,
                                        QSet<const AVCodec*>& terminallyFailedHardwareDecoders);

    // AMD's own decoders (hevc_amf) with the D3D11 renderer, ahead of D3D11VA
    bool tryInitializeAmfDecoder(PDECODER_PARAMETERS params);

    bool tryInitializeRendererForUnknownDecoder(const AVCodec* decoder,
                                                PDECODER_PARAMETERS params,
                                                bool tryHwAccel);

    bool tryInitializeRenderer(const AVCodec* decoder,
                               enum AVPixelFormat requiredFormat,
                               PDECODER_PARAMETERS params,
                               const AVCodecHWConfig* hwConfig,
                               IFFmpegRenderer::InitFailureReason* failureReason,
                               std::function<IFFmpegRenderer*()> createRendererFunc);

    static IFFmpegRenderer* createHwAccelRenderer(const AVCodecHWConfig* hwDecodeCfg, PDECODER_PARAMETERS params, int pass);

    bool initializeRendererInternal(IFFmpegRenderer* renderer, PDECODER_PARAMETERS params);

    static bool isSeparateTestDecoderRequired(const AVCodec* decoder);

    void reset();

    void writeBuffer(PLENTRY entry, int& offset);

    static
    enum AVPixelFormat ffGetFormat(AVCodecContext* context,
                                   const enum AVPixelFormat* pixFmts);

    // Stats for a frame that came in from the host
    void recordReceivedFrame(PDECODE_UNIT du);

    // Timing and metadata for a decoded frame, then hands it to the pacer. du is the
    // frame it was decoded from, if known.
    void deliverDecodedFrame(AVFrame* frame, const DECODE_UNIT* du);

    // PyroWave decodes outside FFmpeg, straight into frames the D3D11 or Vulkan renderer draws
    bool initializePyrowave(PDECODER_PARAMETERS params);
    int submitPyrowaveDecodeUnit(PDECODE_UNIT du);
    void pyrowaveDecoderThreadProc();

    void decoderThreadProc();

    static int decoderThreadProcThunk(void* context);

    AVPacket* m_Pkt;
    AVCodecContext* m_VideoDecoderCtx;
    enum AVPixelFormat m_RequiredPixelFormat;
    QByteArray m_DecodeBuffer;
    const AVCodecHWConfig* m_HwDecodeCfg;
    IFFmpegRenderer* m_BackendRenderer;
    IFFmpegRenderer* m_FrontendRenderer;
    int m_ConsecutiveFailedDecodes;
    Pacer* m_Pacer;
    GpuTimer* m_DecodeTimer;
    BandwidthTracker m_BwTracker;

    // Everything received on the video socket (FEC, headers, frames later dropped),
    // from moonlight-common-c's running counters
    BandwidthTracker m_NetworkBwTracker;
    uint32_t m_LastNetworkBytes;
    uint32_t m_LastNetworkPackets;
    VIDEO_STATS m_ActiveWndVideoStats;
    VIDEO_STATS m_LastWndVideoStats;
    VIDEO_STATS m_GlobalVideoStats;
    std::set<IFFmpegRenderer::RendererType> m_FailedRenderers;

    int m_FramesIn;
    int m_FramesOut;

    int m_LastFrameNumber;
    int m_StreamFps;
    int m_OriginalVideoWidth;
    int m_OriginalVideoHeight;
    int m_VideoFormat;
    bool m_NeedsSpsFixup;
    bool m_TestOnly;
    TestMode m_CurrentTestMode;
    SDL_Thread* m_DecoderThread;
    SDL_atomic_t m_DecoderThreadShouldQuit;
    PyrowaveDecoder* m_Pyrowave;

    // Data buffers in the queued DU are not valid
    QQueue<DECODE_UNIT> m_FrameInfoQueue;
    bool takeFrameInfo(AVFrame* frame, PDECODE_UNIT du);

    // Split frames (see CAPABILITY_SPLIT_FRAMES): a decoder for each half, set up when the
    // first half arrives, and the decoded halves waiting for each other. Only the bottom
    // half counts in m_FramesIn and m_FrameInfoQueue. Decoder thread only.
    AVCodecContext* m_SplitDecoderCtx[2] = {};
    AVFrame* m_SplitFrame[2] = {};
    int m_SplitTopFrameNumber = -1;   // The last top half sent to its decoder
    int m_SplitTopBytes = 0;          // Its size, counted with its bottom half
    bool m_SplitDecodersFailed = false;
    bool initializeSplitDecoders();
    void freeSplitDecoders();
    int submitSplitDecodeUnit(PDECODE_UNIT du);
    int receiveSplitFrame(AVFrame* frame);
    int writeDecodeUnit(PDECODE_UNIT du);

    // ML_DECODE_CALL_LOG=1 logs every 5 s how long the decoder thread spends in each of
    // FFmpeg's calls, to find where the time between a frame's last packet and its
    // hand-over goes. Decoder thread only.
    struct DecodeCallStats {
        int sends;
        int64_t copyUs, copyMaxUs;          // Writing the frame's data into the packet
        int64_t sendUs, sendMaxUs;          // avcodec_send_packet()
        int sendBuckets[6];                 // Its times in 0.5 ms steps, the last 2.5 ms and over
        int frames;
        int64_t waitUs, waitMaxUs;          // From its send returning to the frame coming out
        int64_t receiveUs, receiveMaxUs;    // The avcodec_receive_frame() call that returned it
        int immediate;                      // Frames out at the first call after their send
        int polls;                          // avcodec_receive_frame() calls that returned nothing
        int sleeps;                         // 2 ms waits for input or output
        int64_t periodStartUs;
    };
    void countDecodeSend(int64_t startUs, int64_t sendStartUs, int64_t sendEndUs);
    void countDecodedFrame(int64_t receiveStartUs, int64_t receiveEndUs);
    bool m_DecodeCallLog;
    int cleanAv1ForAmf(uint8_t* data, int size);
    bool m_LoggedAv1RepeatedTile = false;
    bool m_CleanAv1ForAmf = false;
    void logSlowDecodeCall(const char* call, int64_t startUs, int64_t endUs);
    // The call the decoder thread is in, for a watchdog timer that reports one that
    // never returns
    void enterDecodeCall(const char* call);
    void leaveDecodeCall();
    static Uint32 decodeCallWatchdog(Uint32 interval, void* param);
    std::atomic<const char*> m_CurrentDecodeCall { nullptr };
    std::atomic<int64_t> m_CurrentDecodeCallStartUs { 0 };
    std::atomic<int64_t> m_CurrentDecodeCallReportedUs { 0 };
    SDL_TimerID m_DecodeCallWatchdog = 0;
    // ML_DUMP_VIDEO: every frame as it is handed to the decoder, appended to a file
    // (see dumpVideoPacket()), for replaying the stream through other decoders
    void dumpVideoPacket(const AVPacket* packet);
    FILE* m_VideoDump;
    bool m_VideoDumpTried;
    DecodeCallStats m_DecodeCalls;
    QQueue<int64_t> m_SendEndTimes;
    int m_PollsSinceFrame;

    static const uint8_t k_H264TestFrame[];
    static const uint8_t k_HEVCMainTestFrame[];
    static const uint8_t k_HEVCMain10TestFrame[];
    static const uint8_t k_AV1Main8TestFrame[];
    static const uint8_t k_AV1Main10TestFrame[];
    static const uint8_t k_h264High_444TestFrame[];
    static const uint8_t k_HEVCRExt8_444TestFrame[];
    static const uint8_t k_HEVCRExt10_444TestFrame[];
    static const uint8_t k_AV1High8_444TestFrame[];
    static const uint8_t k_AV1High10_444TestFrame[];

};
