#pragma once

#include "SDL_compat.h"

#include <array>

#include "streaming/video/decoder.h"
#include "streaming/video/overlaymanager.h"

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavutil/pixdesc.h>

#ifdef HAVE_DRM
#include <libavutil/hwcontext_drm.h>
#endif
}

#ifndef FOURCC_FMT
#define FOURCC_FMT "%c%c%c%c"
#endif

#ifndef FOURCC_FMT_ARGS
#define FOURCC_FMT_ARGS(f)      \
    (char)((f) & 0xFF),         \
    (char)(((f) >> 8) & 0xFF),  \
    (char)(((f) >> 16) & 0xFF), \
    (char)(((f) >> 24) & 0xFF)
#endif

#ifdef HAVE_EGL
#define MESA_EGL_NO_X11_HEADERS
#define EGL_NO_X11
#include <SDL_egl.h>

#ifndef EGL_VERSION_1_5
typedef intptr_t EGLAttrib;
typedef void *EGLImage;
typedef khronos_utime_nanoseconds_t EGLTime;

typedef void *EGLSync;
#define EGL_NO_SYNC                       ((EGLSync)0)
#define EGL_SYNC_FENCE                    0x30F9
#define EGL_FOREVER                       0xFFFFFFFFFFFFFFFFull
#define EGL_SYNC_FLUSH_COMMANDS_BIT       0x0001
#endif

#if !defined(EGL_VERSION_1_5) || !defined(EGL_EGL_PROTOTYPES)
typedef EGLSync (EGLAPIENTRYP PFNEGLCREATESYNCPROC) (EGLDisplay dpy, EGLenum type, const EGLAttrib *attrib_list);
typedef EGLBoolean (EGLAPIENTRYP PFNEGLDESTROYSYNCPROC) (EGLDisplay dpy, EGLSync sync);
typedef EGLint (EGLAPIENTRYP PFNEGLCLIENTWAITSYNCPROC) (EGLDisplay dpy, EGLSync sync, EGLint flags, EGLTime timeout);

typedef EGLImage (EGLAPIENTRYP PFNEGLCREATEIMAGEPROC) (EGLDisplay dpy, EGLContext ctx, EGLenum target, EGLClientBuffer buffer, const EGLAttrib *attrib_list);
typedef EGLBoolean (EGLAPIENTRYP PFNEGLDESTROYIMAGEPROC) (EGLDisplay dpy, EGLImage image);
typedef EGLDisplay (EGLAPIENTRYP PFNEGLGETPLATFORMDISPLAYPROC) (EGLenum platform, void *native_display, const EGLAttrib *attrib_list);
#endif

#ifndef EGL_KHR_stream
typedef uint64_t EGLuint64KHR;
#endif

#if !defined(EGL_KHR_image) || !defined(EGL_EGLEXT_PROTOTYPES)
// EGL_KHR_image technically uses EGLImageKHR instead of EGLImage, but they're compatible
// so we swap them here to avoid mixing them all over the place
typedef EGLImage (EGLAPIENTRYP PFNEGLCREATEIMAGEKHRPROC) (EGLDisplay dpy, EGLContext ctx, EGLenum target, EGLClientBuffer buffer, const EGLint *attrib_list);
typedef EGLBoolean (EGLAPIENTRYP PFNEGLDESTROYIMAGEKHRPROC) (EGLDisplay dpy, EGLImage image);
#endif

#if !defined(EGL_EXT_platform_base) || !defined(EGL_EGLEXT_PROTOTYPES)
typedef EGLDisplay (EGLAPIENTRYP PFNEGLGETPLATFORMDISPLAYEXTPROC) (EGLenum platform, void *native_display, const EGLint *attrib_list);
#endif

#if !defined(EGL_KHR_fence_sync) || !defined(EGL_EGLEXT_PROTOTYPES)
typedef EGLSyncKHR (EGLAPIENTRYP PFNEGLCREATESYNCKHRPROC) (EGLDisplay dpy, EGLenum type, const EGLint *attrib_list);
#endif

#ifndef EGL_EXT_image_dma_buf_import
#define EGL_LINUX_DMA_BUF_EXT             0x3270
#define EGL_LINUX_DRM_FOURCC_EXT          0x3271
#define EGL_DMA_BUF_PLANE0_FD_EXT         0x3272
#define EGL_DMA_BUF_PLANE0_OFFSET_EXT     0x3273
#define EGL_DMA_BUF_PLANE0_PITCH_EXT      0x3274
#define EGL_DMA_BUF_PLANE1_FD_EXT         0x3275
#define EGL_DMA_BUF_PLANE1_OFFSET_EXT     0x3276
#define EGL_DMA_BUF_PLANE1_PITCH_EXT      0x3277
#define EGL_DMA_BUF_PLANE2_FD_EXT         0x3278
#define EGL_DMA_BUF_PLANE2_OFFSET_EXT     0x3279
#define EGL_DMA_BUF_PLANE2_PITCH_EXT      0x327A
#define EGL_YUV_COLOR_SPACE_HINT_EXT      0x327B
#define EGL_SAMPLE_RANGE_HINT_EXT         0x327C
#define EGL_YUV_CHROMA_HORIZONTAL_SITING_HINT_EXT 0x327D
#define EGL_YUV_CHROMA_VERTICAL_SITING_HINT_EXT 0x327E
#define EGL_ITU_REC601_EXT                0x327F
#define EGL_ITU_REC709_EXT                0x3280
#define EGL_ITU_REC2020_EXT               0x3281
#define EGL_YUV_FULL_RANGE_EXT            0x3282
#define EGL_YUV_NARROW_RANGE_EXT          0x3283
#define EGL_YUV_CHROMA_SITING_0_EXT       0x3284
#define EGL_YUV_CHROMA_SITING_0_5_EXT     0x3285
#endif

#ifndef EGL_EXT_image_dma_buf_import_modifiers
#define EGL_DMA_BUF_PLANE3_FD_EXT         0x3440
#define EGL_DMA_BUF_PLANE3_OFFSET_EXT     0x3441
#define EGL_DMA_BUF_PLANE3_PITCH_EXT      0x3442
#define EGL_DMA_BUF_PLANE0_MODIFIER_LO_EXT 0x3443
#define EGL_DMA_BUF_PLANE0_MODIFIER_HI_EXT 0x3444
#define EGL_DMA_BUF_PLANE1_MODIFIER_LO_EXT 0x3445
#define EGL_DMA_BUF_PLANE1_MODIFIER_HI_EXT 0x3446
#define EGL_DMA_BUF_PLANE2_MODIFIER_LO_EXT 0x3447
#define EGL_DMA_BUF_PLANE2_MODIFIER_HI_EXT 0x3448
#define EGL_DMA_BUF_PLANE3_MODIFIER_LO_EXT 0x3449
#define EGL_DMA_BUF_PLANE3_MODIFIER_HI_EXT 0x344A
#endif

#if !defined(EGL_EXT_image_dma_buf_import_modifiers) || !defined(EGL_EGLEXT_PROTOTYPES)
typedef EGLBoolean (EGLAPIENTRYP PFNEGLQUERYDMABUFFORMATSEXTPROC) (EGLDisplay dpy, EGLint max_formats, EGLint *formats, EGLint *num_formats);
typedef EGLBoolean (EGLAPIENTRYP PFNEGLQUERYDMABUFMODIFIERSEXTPROC) (EGLDisplay dpy, EGLint format, EGLint max_modifiers, EGLuint64KHR *modifiers, EGLBoolean *external_only, EGLint *num_modifiers);
#endif

#define EGL_MAX_PLANES 4

class EGLExtensions {
public:
    EGLExtensions(EGLDisplay dpy);
    ~EGLExtensions() {}
    bool isSupported(const QString &extension) const;
private:
    const QStringList m_Extensions;
};

#endif

#define RENDERER_ATTRIBUTE_FULLSCREEN_ONLY 0x01
#define RENDERER_ATTRIBUTE_1080P_MAX 0x02
#define RENDERER_ATTRIBUTE_HDR_SUPPORT 0x04
#define RENDERER_ATTRIBUTE_NO_BUFFERING 0x08
#define RENDERER_ATTRIBUTE_FORCE_PACING 0x10

// The value captureDecodeBoundary() returned for a frame, carried on the frame from
// the decoder thread to the thread that renders. Zero when there is none.
#define ML_FRAME_DECODE_BOUNDARY(frame) ((frame)->best_effort_timestamp)

// How long before the decoder handed the frame over its first and last packets arrived,
// in microseconds, carried on the frame for the pacing trace. The first is in the high
// 32 bits and the last in the low 32. Zero when not known.
#define ML_FRAME_RECEIVE_TIMING(frame) ((frame)->duration)
#define ML_FRAME_FIRST_PACKET_US(frame) ((frame)->pkt_dts - (int64_t)((uint64_t)ML_FRAME_RECEIVE_TIMING(frame) >> 32))
#define ML_FRAME_LAST_PACKET_US(frame) ((frame)->pkt_dts - (int64_t)((uint64_t)ML_FRAME_RECEIVE_TIMING(frame) & 0xFFFFFFFF))

// Whether the frame was decoded from only part of its data (see CAPABILITY_PARTIAL_FRAMES),
// and roughly what percentage of its packets had arrived, carried on the frame for the
// pacing trace. Shares the field with ML_FRAME_HOST_LATENCY, in its low 16 bits.
#define ML_FRAME_PARTIAL_NONE 0
#define ML_FRAME_PARTIAL_LOST 1 // Packets were lost
#define ML_FRAME_PARTIAL_LATE 2 // Cut short at its deadline
#define ML_FRAME_SET_PARTIAL(frame, kind, percent) \
    ((frame)->opaque = (void*)(((uintptr_t)(frame)->opaque & ~(uintptr_t)0xFFFF) | (uintptr_t)(((kind) << 8) | (percent))))
#define ML_FRAME_PARTIAL_KIND(frame) ((int)(((uintptr_t)(frame)->opaque >> 8) & 0xFF))
#define ML_FRAME_PARTIAL_PERCENT(frame) ((int)((uintptr_t)(frame)->opaque & 0xFF))

// The host's capture-to-send time for the frame in 0.1 ms units, as the host sent it,
// carried on the frame for the capture-to-present statistic. Zero when the host gave
// none. Bits 16-31 of the field ML_FRAME_SET_PARTIAL() uses, so it fits a 32-bit pointer.
#define ML_FRAME_SET_HOST_LATENCY(frame, latency) \
    ((frame)->opaque = (void*)(((uintptr_t)(frame)->opaque & ~((uintptr_t)0xFFFF << 16)) | ((uintptr_t)(uint16_t)(latency) << 16)))
#define ML_FRAME_HOST_LATENCY(frame) ((uint16_t)(((uintptr_t)(frame)->opaque >> 16) & 0xFFFF))

// The frame's data size in bytes, as it arrived, carried on the frame for the pacing trace.
// The top 32 bits of the field ML_FRAME_SET_PARTIAL() uses, so only in 64-bit builds;
// zero in 32-bit ones.
#if UINTPTR_MAX > 0xFFFFFFFFu
#define ML_FRAME_SET_BYTES(frame, bytes)     ((frame)->opaque = (void*)(((uintptr_t)(frame)->opaque & 0xFFFFFFFFu) | ((uintptr_t)(uint32_t)(bytes) << 32)))
#define ML_FRAME_BYTES(frame) ((uint32_t)((uintptr_t)(frame)->opaque >> 32))
#else
#define ML_FRAME_SET_BYTES(frame, bytes) ((void)(frame), (void)(bytes))
#define ML_FRAME_BYTES(frame) ((void)(frame), 0u)
#endif

// A point in the GPU's work for a frame, such as the end of its decode, for GpuTimer to
// wait for. See markDecodeEnd() and markDrawEnd().
typedef struct _GPU_MARK {
    uint64_t sync;  // What to wait on, such as a semaphore, if the renderer has more than one
    uint64_t value; // The value it reaches when the GPU gets there
} GPU_MARK, *PGPU_MARK;

// What the display has done with presented frames. See getPresentFeedback().
typedef struct _PRESENT_FEEDBACK {
    uint32_t presentId;         // Present count after the frame just presented, 0 if unknown
    uint32_t displayedId;       // Present count of the latest frame the display has shown, 0 if unknown
    int64_t displayedUs;        // When that frame was shown, on the LiGetMicroseconds() clock
    uint32_t displayedRefresh;  // The display's refresh count when it was shown, 0 if unknown
    uint32_t syncRefresh;       // The display's refresh count at displayedUs, 0 if unknown
    int presentationMode;       // How it reached the screen: 0 composed, 1 hardware overlay, 2 none,
                                // 3 composition failure (DXGI_FRAME_PRESENTATION_MODE), -1 if unknown
} PRESENT_FEEDBACK, *PPRESENT_FEEDBACK;

class IFFmpegRenderer : public Overlay::IOverlayRenderer {
public:
    enum class RendererType {
        Unknown,
        Vulkan,
        CUDA,
        D3D11VA,
        DRM,
        DXVA2,
        EGL,
        MMAL,
        SDL,
        VAAPI,
        VDPAU,
        VTSampleLayer,
        VTMetal,
    };

    IFFmpegRenderer(RendererType type) : m_Type(type) {}

    virtual bool initialize(PDECODER_PARAMETERS params) = 0;
    virtual bool prepareDecoderContext(AVCodecContext* context, AVDictionary** options) = 0;
    virtual void renderFrame(AVFrame* frame) = 0;

    enum class InitFailureReason
    {
        Unknown,

        // Only return this reason code if the hardware physically lacks support for
        // the specified codec. If the FFmpeg decoder code sees this value, it will
        // assume trying additional hwaccel renderers will useless and give up.
        //
        // NB: This should only be used under very special circumstances for cases
        // where trying additional hwaccels may be undesirable since it could lead
        // to incorrectly skipping working hwaccels.
        NoHardwareSupport,

        // Only return this reason code if the software or driver does not support
        // the specified decoding/rendering API. If the FFmpeg decoder code sees
        // this value, it will assume trying the same renderer again for any other
        // codec will be useless and skip it. This should never be set if the error
        // could potentially be transient.
        NoSoftwareSupport,
    };

    virtual InitFailureReason getInitFailureReason() {
        return m_InitFailureReason;
    }

    // Called for threaded renderers to allow them to wait prior to us latching
    // the next frame for rendering (as opposed to waiting on buffer swap with
    // an older frame already queued for display).
    virtual void waitToRender() {
        // Don't wait by default
    }

    // Whether setPresentTearing() takes effect: presents can go straight to the
    // scanout instead of waiting for the display's next refresh.
    virtual bool supportsPresentTearing() {
        return false;
    }

    // Whether the pacer may follow the host's cadence with this renderer: it presents
    // without waiting for V-sync, and draws on the pacer's own thread. Tearing is not
    // needed for that; a renderer that can't tear is never asked to.
    virtual bool supportsCadencePacing() {
        return supportsPresentTearing();
    }

    // Chooses whether the next renderFrame() may tear. Only called from the thread
    // that renders, and only when supportsPresentTearing() is true.
    virtual void setPresentTearing(bool) {
        // Nothing
    }

    // Draws a frame without presenting it, for a caller that times the present
    // itself. Returns false when the renderer can only draw and present together,
    // in which case nothing was drawn and renderFrame() should be used instead.
    virtual bool prepareFrame(AVFrame*) {
        return false;
    }

    // Presents what prepareFrame() drew
    virtual void presentPreparedFrame() {
        // Nothing
    }

    // Turns a decoded frame into one this renderer can draw, in place. Called on the
    // decoder thread for each frame as it comes out of the decoder, before
    // captureDecodeBoundary(). Returns false to drop the frame.
    virtual bool mapDecodedFrame(AVFrame*) {
        return true;
    }

    // Joins the decoded top and bottom halves of a split frame (see CAPABILITY_SPLIT_FRAMES)
    // into one frame this renderer can draw, put in joined, which takes bottom's properties.
    // Called on the decoder thread in place of mapDecodedFrame(). Returns false to drop the
    // frame. Only renderers that set CAPABILITY_SPLIT_FRAMES need it.
    virtual bool joinSplitFrame(AVFrame*, AVFrame*, AVFrame*) {
        return false;
    }

    // Marks the GPU work that produced a frame. Called on the decoder thread as the
    // frame comes out of the decoder, before the next frame is decoded. Returns a value
    // for waitForDecode(), or 0 when there is nothing to wait for.
    virtual uint64_t captureDecodeBoundary(AVFrame*) {
        return 0;
    }

    // Blocks until the GPU has finished decoding a frame, such as the work
    // captureDecodeBoundary() marked, and returns whether that meant waiting. Called
    // from the thread that renders.
    virtual bool waitForDecode(AVFrame*) {
        return false;
    }

    // Marks the end of the GPU work that decodes a frame, so the decoding time can run to
    // when the GPU finishes it rather than to when the decoder hands the frame over. Called
    // on the decoder thread after captureDecodeBoundary(). Returns false when there is
    // nothing to wait for: the frame was decoded when it was handed over, or the renderer
    // can't tell when the GPU finishes it.
    virtual bool markDecodeEnd(AVFrame*, PGPU_MARK) {
        return false;
    }

    // Marks the end of the GPU work that drew the frame renderFrame() or prepareFrame() last
    // drew, so the frame's time can run to when the GPU finished drawing it rather than to
    // when Present() returned, which without frame pacing comes first. Called on the thread
    // that renders, once the frame is presented. Returns false when nothing was drawn, or
    // the renderer can't tell when the GPU finishes.
    virtual bool markDrawEnd(PGPU_MARK) {
        return false;
    }

    // Waits up to timeoutMs for the GPU to reach a mark markDecodeEnd() or markDrawEnd()
    // made. Returns 1 once it has, 0 if it hasn't yet, and -1 if waiting failed. A timeout
    // of 0 only checks. Called on GpuTimer's threads, and to check on the thread that
    // renders.
    virtual int waitForGpuMark(const GPU_MARK&, uint32_t) {
        return -1;
    }

    // Whether prepareFrame() can be called on a frame the GPU may still be decoding:
    // its drawing waits for the decode on the GPU, and prepareFrame() returns only once
    // the GPU has finished both. Asked before each frame, so a renderer can stop.
    virtual bool canPrepareBeforeDecode() {
        return false;
    }

    // Reads back what the display has done with presented frames: which frame
    // presentPreparedFrame() just presented, the latest frame the display has shown and
    // when, and how it reached the screen. Called from the thread that renders, right
    // after presentPreparedFrame(). Returns false when the renderer doesn't read these.
    virtual bool getPresentFeedback(PPRESENT_FEEDBACK) {
        return false;
    }

    // Called on the same thread as renderFrame() during destruction of the renderer
    virtual void cleanupRenderContext() {
        // Nothing
    }

    virtual bool testRenderFrame(AVFrame*) {
        // If the renderer doesn't provide an explicit test routine,
        // we will always assume that any returned AVFrame can be
        // rendered successfully.
        //
        // NB: The test frame passed to this callback may differ in
        // dimensions from the actual video stream.
        return true;
    }

    virtual int getDecoderCapabilities() {
        // No special capabilities by default
        return 0;
    }

    virtual int getRendererAttributes() {
        // No special attributes by default
        return 0;
    }

    virtual int getDecoderColorspace() {
        // Rec 601 is default
        return COLORSPACE_REC_601;
    }

    virtual int getDecoderColorRange() {
        // Full is the default
        return COLOR_RANGE_FULL;
    }

    virtual int getFrameColorspace(const AVFrame* frame) {
        // Prefer the colorspace field on the AVFrame itself
        switch (frame->colorspace) {
        case AVCOL_SPC_SMPTE170M:
        case AVCOL_SPC_BT470BG:
            return COLORSPACE_REC_601;
        case AVCOL_SPC_BT709:
            return COLORSPACE_REC_709;
        case AVCOL_SPC_BT2020_NCL:
        case AVCOL_SPC_BT2020_CL:
            return COLORSPACE_REC_2020;
        default:
            // If the colorspace is not populated, assume the encoder
            // is sending the colorspace that we requested.
            return getDecoderColorspace();
        }
    }

    virtual bool isFrameFullRange(const AVFrame* frame) {
        switch (frame->color_range) {
        case AVCOL_RANGE_JPEG:
            return true;
        case AVCOL_RANGE_MPEG:
            return false;
        default:
            // If the color range is not populated, assume the encoder
            // is sending the color range that we requested.
            return getDecoderColorRange() == COLOR_RANGE_FULL;
        }
    }

    virtual bool isRenderThreadSupported() {
        // Render thread is supported by default
        return true;
    }

    virtual bool isDirectRenderingSupported() {
        // The renderer can render directly to the display
        return true;
    }

    virtual AVPixelFormat getPreferredPixelFormat(int videoFormat) {
        if (videoFormat & VIDEO_FORMAT_MASK_10BIT) {
            return (videoFormat & VIDEO_FORMAT_MASK_YUV444) ?
                AV_PIX_FMT_YUV444P10 : // 10-bit 3-plane YUV 4:4:4
                AV_PIX_FMT_P010;       // 10-bit 2-plane YUV 4:2:0
        }
        else {
            return (videoFormat & VIDEO_FORMAT_MASK_YUV444) ?
                       AV_PIX_FMT_YUV444P : // 8-bit 3-plane YUV 4:4:4
                       AV_PIX_FMT_YUV420P;  // 8-bit 3-plane YUV 4:2:0
        }
    }

    virtual bool isPixelFormatSupported(int videoFormat, AVPixelFormat pixelFormat) {
        // By default, we only support the preferred pixel format
        return getPreferredPixelFormat(videoFormat) == pixelFormat;
    }

    virtual void setHdrMode(bool) {
        // Nothing
    }

    virtual bool prepareDecoderContextInGetFormat(AVCodecContext*, AVPixelFormat) {
        // Assume no further initialization is required
        return true;
    }

    virtual bool notifyWindowChanged(PWINDOW_STATE_CHANGE_INFO) {
        // Assume the renderer cannot handle window state changes
        return false;
    }

    virtual void prepareToRender() {
        // Allow renderers to perform any final preparations for
        // rendering after they have been selected to render. Such
        // preparations might include clearing the window.
    }

    RendererType getRendererType() {
        return m_Type;
    }

    const char *getRendererName() {
        switch (m_Type) {
        default:
        case RendererType::Unknown:
            return "Unknown";
        case RendererType::Vulkan:
            return "Vulkan (libplacebo)";
        case RendererType::CUDA:
            return "CUDA";
        case RendererType::D3D11VA:
            return "D3D11VA";
        case RendererType::DRM:
            return "DRM";
        case RendererType::DXVA2:
            return "DXVA2 (D3D9)";
        case RendererType::EGL:
            return "EGL/GLES";
        case RendererType::MMAL:
            return "MMAL";
        case RendererType::SDL:
            return "SDL";
        case RendererType::VAAPI:
            return "VAAPI";
        case RendererType::VDPAU:
            return "VDPAU";
        case RendererType::VTSampleLayer:
            return "VideoToolbox (AVSampleBufferDisplayLayer)";
        case RendererType::VTMetal:
            return "VideoToolbox (Metal)";
        }
    }

    AVPixelFormat getFrameSwPixelFormat(const AVFrame* frame) {
        // For hwaccel formats, we want to get the real underlying format
        if (frame->hw_frames_ctx) {
            return ((AVHWFramesContext*)frame->hw_frames_ctx->data)->sw_format;
        }
        else {
            return (AVPixelFormat)frame->format;
        }
    }

    int getFrameBitsPerChannel(const AVFrame* frame) {
        const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get(getFrameSwPixelFormat(frame));
        if (!formatDesc) {
            // This shouldn't be possible but handle it anyway
            SDL_assert(formatDesc);
            return 8;
        }

        // This assumes plane 0 is exclusively the Y component
        return formatDesc->comp[0].depth;
    }

    void getFramePremultipliedCscConstants(const AVFrame* frame, std::array<float, 9> &cscMatrix, std::array<float, 3> &offsets) {
        static const std::array<float, 9> k_CscMatrix_Bt601 = {
            1.0f, 1.0f, 1.0f,
            0.0f, -0.3441f, 1.7720f,
            1.4020f, -0.7141f, 0.0f,
        };
        static const std::array<float, 9> k_CscMatrix_Bt709 = {
            1.0f, 1.0f, 1.0f,
            0.0f, -0.1873f, 1.8556f,
            1.5748f, -0.4681f, 0.0f,
        };
        static const std::array<float, 9> k_CscMatrix_Bt2020 = {
            1.0f, 1.0f, 1.0f,
            0.0f, -0.1646f, 1.8814f,
            1.4746f, -0.5714f, 0.0f,
        };

        bool fullRange = isFrameFullRange(frame);
        int bitsPerChannel = getFrameBitsPerChannel(frame);
        int channelRange = (1 << bitsPerChannel);
        double yMin = (fullRange ? 0 : (16 << (bitsPerChannel - 8)));
        double yMax = (fullRange ? (channelRange - 1) : (235 << (bitsPerChannel - 8)));
        double yScale = (channelRange - 1) / (yMax - yMin);
        double uvMin = (fullRange ? 0 : (16 << (bitsPerChannel - 8)));
        double uvMax = (fullRange ? (channelRange - 1) : (240 << (bitsPerChannel - 8)));
        double uvScale = (channelRange - 1) / (uvMax - uvMin);

        // Calculate YUV offsets
        offsets[0] = yMin / (double)(channelRange - 1);
        offsets[1] = (channelRange / 2) / (double)(channelRange - 1);
        offsets[2] = (channelRange / 2) / (double)(channelRange - 1);

        // Start with the standard full range color matrix
        switch (getFrameColorspace(frame)) {
        default:
        case COLORSPACE_REC_601:
            cscMatrix = k_CscMatrix_Bt601;
            break;
        case COLORSPACE_REC_709:
            cscMatrix = k_CscMatrix_Bt709;
            break;
        case COLORSPACE_REC_2020:
            cscMatrix = k_CscMatrix_Bt2020;
            break;
        }

        // Scale the color matrix according to the color range
        for (int i = 0; i < 3; i++) {
            cscMatrix[i] *= yScale;
        }
        for (int i = 3; i < 9; i++) {
            cscMatrix[i] *= uvScale;
        }
    }

    void getFrameChromaCositingOffsets(const AVFrame* frame, std::array<float, 2> &chromaOffsets) {
        const AVPixFmtDescriptor* formatDesc = av_pix_fmt_desc_get(getFrameSwPixelFormat(frame));
        if (!formatDesc) {
            SDL_assert(formatDesc);
            chromaOffsets.fill(0);
            return;
        }

        SDL_assert(formatDesc->log2_chroma_w <= 1);
        SDL_assert(formatDesc->log2_chroma_h <= 1);

        switch (frame->chroma_location) {
        default:
        case AVCHROMA_LOC_LEFT:
            chromaOffsets[0] = 0.5;
            chromaOffsets[1] = 0;
            break;
        case AVCHROMA_LOC_CENTER:
            chromaOffsets[0] = 0;
            chromaOffsets[1] = 0;
            break;
        case AVCHROMA_LOC_TOPLEFT:
            chromaOffsets[0] = 0.5;
            chromaOffsets[1] = 0.5;
            break;
        case AVCHROMA_LOC_TOP:
            chromaOffsets[0] = 0;
            chromaOffsets[1] = 0.5;
            break;
        case AVCHROMA_LOC_BOTTOMLEFT:
            chromaOffsets[0] = 0.5;
            chromaOffsets[1] = -0.5;
            break;
        case AVCHROMA_LOC_BOTTOM:
            chromaOffsets[0] = 0;
            chromaOffsets[1] = -0.5;
            break;
        }

        // Force the offsets to 0 if chroma is not subsampled in that dimension
        if (formatDesc->log2_chroma_w == 0) {
            chromaOffsets[0] = 0;
        }
        if (formatDesc->log2_chroma_h == 0) {
            chromaOffsets[1] = 0;
        }
    }

    // Returns if the frame format has changed since the last call to this function
    bool hasFrameFormatChanged(const AVFrame* frame) {
        AVPixelFormat format = getFrameSwPixelFormat(frame);
        if (frame->width == m_LastFrameWidth &&
            frame->height == m_LastFrameHeight &&
            format == m_LastFramePixelFormat &&
            frame->color_range == m_LastColorRange &&
            frame->color_primaries == m_LastColorPrimaries &&
            frame->color_trc == m_LastColorTrc &&
            frame->colorspace == m_LastColorSpace &&
            frame->chroma_location == m_LastChromaLocation) {
            return false;
        }

        m_LastFrameWidth = frame->width;
        m_LastFrameHeight = frame->height;
        m_LastFramePixelFormat = format;
        m_LastColorRange = frame->color_range;
        m_LastColorPrimaries = frame->color_primaries;
        m_LastColorTrc = frame->color_trc;
        m_LastColorSpace = frame->colorspace;
        m_LastChromaLocation = frame->chroma_location;
        return true;
    }

    // IOverlayRenderer
    virtual void notifyOverlayUpdated(Overlay::OverlayType) override {
        // Nothing
    }

#ifdef HAVE_EGL
    // By default we can't do EGL
    virtual bool canExportEGL() {
        return false;
    }

    virtual AVPixelFormat getEGLImagePixelFormat() {
        return AV_PIX_FMT_NONE;
    }

    virtual bool initializeEGL(IFFmpegRenderer*,
                               EGLDisplay,
                               const EGLExtensions &) {
        return false;
    }

    virtual ssize_t exportEGLImages(AVFrame *,
                                    EGLDisplay,
                                    EGLImage[EGL_MAX_PLANES]) {
        return -1;
    }
#endif

#ifdef HAVE_DRM
    // By default we can't do DRM PRIME export
    virtual bool canExportDrmPrime() {
        return false;
    }

    virtual bool mapDrmPrimeFrame(AVFrame*, AVDRMFrameDescriptor*) {
        return false;
    }
#endif

protected:
    InitFailureReason m_InitFailureReason;

private:
    RendererType m_Type;

    // Properties watched by hasFrameFormatChanged()
    int m_LastFrameWidth = 0;
    int m_LastFrameHeight = 0;
    AVPixelFormat m_LastFramePixelFormat = AV_PIX_FMT_NONE;
    AVColorRange m_LastColorRange = AVCOL_RANGE_UNSPECIFIED;
    AVColorPrimaries m_LastColorPrimaries = AVCOL_PRI_UNSPECIFIED;
    AVColorTransferCharacteristic m_LastColorTrc = AVCOL_TRC_UNSPECIFIED;
    AVColorSpace m_LastColorSpace = AVCOL_SPC_UNSPECIFIED;
    AVChromaLocation m_LastChromaLocation = AVCHROMA_LOC_UNSPECIFIED;
};
