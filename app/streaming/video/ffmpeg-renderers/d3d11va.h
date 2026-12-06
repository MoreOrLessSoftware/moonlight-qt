#pragma once

#include "renderer.h"

#include <d3d11_4.h>
#include <dxgi1_6.h>

extern "C" {
#include <libavutil/hwcontext_d3d11va.h>
}

#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

class D3D11VARenderer : public IFFmpegRenderer
{
public:
    // With amfDecoder, frames come from one of FFmpeg's AMF decoders (hevc_amf) instead
    // of D3D11VA, decoding on our decode device. See mapDecodedFrame().
    D3D11VARenderer(int decoderSelectionPass, bool amfDecoder = false);
    virtual ~D3D11VARenderer() override;
    virtual bool initialize(PDECODER_PARAMETERS params) override;
    virtual bool prepareDecoderContext(AVCodecContext* context, AVDictionary**) override;
    virtual bool prepareDecoderContextInGetFormat(AVCodecContext* context, AVPixelFormat pixelFormat) override;
    virtual void renderFrame(AVFrame* frame) override;
    virtual void notifyOverlayUpdated(Overlay::OverlayType) override;
    virtual bool isOverlaySupported(Overlay::OverlayType) override { return true; }
    virtual bool notifyWindowChanged(PWINDOW_STATE_CHANGE_INFO stateInfo) override;
    virtual int getRendererAttributes() override;
    virtual int getDecoderCapabilities() override;
    virtual InitFailureReason getInitFailureReason() override;
    virtual bool supportsPresentTearing() override;
    virtual void setPresentTearing(bool tear) override;
    virtual bool prepareFrame(AVFrame* frame) override;
    virtual void presentPreparedFrame() override;
    virtual bool mapDecodedFrame(AVFrame* frame) override;
    virtual bool joinSplitFrame(AVFrame* top, AVFrame* bottom, AVFrame* joined) override;
    virtual uint64_t captureDecodeBoundary(AVFrame* frame) override;
    virtual bool waitForDecode(AVFrame* frame) override;
    virtual bool canPrepareBeforeDecode() override;
    virtual bool markDecodeEnd(AVFrame* frame, PGPU_MARK mark) override;
    virtual bool markDrawEnd(PGPU_MARK mark) override;
    virtual int waitForGpuMark(const GPU_MARK& mark, uint32_t timeoutMs) override;
    virtual bool getPresentFeedback(PPRESENT_FEEDBACK feedback) override;

    // For decoders outside FFmpeg (AMF): a pool of frames on the decode device that
    // renders like the hardware decoder's. The caller owns the returned reference.
    AVBufferRef* createFramesContext(AVPixelFormat swFormat, int width, int height, int poolSize, UINT bindFlags);

    // The decode device, its context, and the lock FFmpeg and the renderer share it with
    AVD3D11VADeviceContext* getDecodeDeviceContext();

    // For PyroWave: sets of Y, Cb and Cr plane textures on the decode device, which are
    // drawn directly. A frame from one has no hw_frames_ctx, a planar YUV format, and the
    // index of its set in data[1]. Called once, before any such frame is drawn.
    bool setPlaneSets(const std::vector<std::array<ID3D11Texture2D*, 3>>& planeSets);

    // Whether AMF decoding has produced frames this renderer can't draw, which turns it
    // off for the rest of the run
    static bool isAmfDecodingFailed();

    enum PixelShaders {
        GENERIC_YUV_420,
        GENERIC_AYUV,
        GENERIC_Y410,
        GENERIC_YUV_PLANAR,
        _COUNT
    };

private:
    void failAmfDecoding();
    bool getAmfFrameTexture(AVFrame* frame, ID3D11Texture2D** texture, UINT* slice, D3D11_BOX* picture);
    AVFrame* getAmfCopyFrame(AVBufferRef** framesContext, const D3D11_TEXTURE2D_DESC& textureDesc, UINT width, UINT height);

    static void lockContext(void* lock_ctx);
    static void unlockContext(void* lock_ctx);

    bool setupRenderingResources();
    std::vector<DXGI_FORMAT> getVideoTextureSRVFormats();
    bool setupFrameRenderingResources(AVHWFramesContext* framesContext);
    bool setupSwapchainDependentResources();
    bool setupVideoTexture(AVHWFramesContext* framesContext); // for !m_BindDecoderOutputTextures
    bool setupTexturePoolViews(AVHWFramesContext* framesContext); // for m_BindDecoderOutputTextures
    void renderOverlay(Overlay::OverlayType type);
    bool createOverlayVertexBuffer(Overlay::OverlayType type, int width, int height, Microsoft::WRL::ComPtr<ID3D11Buffer>& newVertexBuffer);
    void bindColorConversion(bool frameChanged, AVFrame* frame);
    void bindVideoVertexBuffer(bool frameChanged, AVFrame* frame);
    void renderVideo(AVFrame* frame);
    void renderVideoTexture(AVFrame* frame, bool frameChanged);
    bool checkDecoderSupport(IDXGIAdapter* adapter);
    bool createDeviceByAdapterIndex(int adapterIndex, bool* adapterNotFound = nullptr);
    bool setupSharedDevice(IDXGIAdapter1* adapter);
    bool createSharedFencePair(UINT64 initialValue,
                               ID3D11Device5* dev1, ID3D11Device5* dev2,
                               Microsoft::WRL::ComPtr<ID3D11Fence>& dev1Fence,
                               Microsoft::WRL::ComPtr<ID3D11Fence>& dev2Fence);

    int m_DecoderSelectionPass;
    int m_DevicesWithFL11Support;
    int m_DevicesWithCodecSupport;

    enum class SupportedFenceType {
        None,
        NonMonitored,
        Monitored,
    };

    bool m_DebugLayer;
    Microsoft::WRL::ComPtr<IDXGIFactory5> m_Factory;
    int m_AdapterIndex;
    Microsoft::WRL::ComPtr<ID3D11Device5> m_RenderDevice, m_DecodeDevice;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext4> m_RenderDeviceContext, m_DecodeDeviceContext;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_RenderSharedTextureArray;
    Microsoft::WRL::ComPtr<IDXGISwapChain4> m_SwapChain;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_RenderTargetView;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_VideoBlendState;
    Microsoft::WRL::ComPtr<ID3D11BlendState> m_OverlayBlendState;

    SupportedFenceType m_FenceType;
    Microsoft::WRL::ComPtr<ID3D11Fence> m_DecodeD2RFence, m_RenderD2RFence;
    UINT64 m_D2RFenceValue;
    Microsoft::WRL::ComPtr<ID3D11Fence> m_DecodeR2DFence, m_RenderR2DFence;
    UINT64 m_R2DFenceValue;
    SDL_mutex* m_ContextLock;
    bool m_BindDecoderOutputTextures;

    DECODER_PARAMETERS m_DecoderParams;
    DXGI_FORMAT m_TextureFormat;
    int m_DisplayWidth;
    int m_DisplayHeight;
    AVColorTransferCharacteristic m_LastColorTrc;

    bool m_AllowTearing;

    // Whether the next present uses DXGI_PRESENT_ALLOW_TEARING. Always with V-sync
    // off, and chosen per frame by frame pacing with it on.
    bool m_TearNextPresent;

    // Waiting for the GPU to finish a drawn frame before it is presented, with frame
    // pacing on. See prepareFrame().
    Microsoft::WRL::ComPtr<ID3D11Fence> m_GpuReadyFence;
    HANDLE m_GpuReadyEvent;
    HANDLE m_DecodeReadyEvent;
    UINT64 m_GpuReadyFenceValue;
    bool m_GpuReadyEnabled;

    // Timing when the GPU finishes decoding each frame. See markDecodeEnd().
    Microsoft::WRL::ComPtr<ID3D11Fence> m_DecodeEndFence;
    HANDLE m_DecodeEndEvent;
    UINT64 m_DecodeEndFenceValue;

    // Timing when the GPU finishes drawing each frame. See markDrawEnd().
    Microsoft::WRL::ComPtr<ID3D11Fence> m_DrawEndFence;
    HANDLE m_DrawEndEvent;
    UINT64 m_DrawEndFenceValue;
    UINT64 m_LastDrawEndValue;

    // Reading DXGI frame statistics after each present. See getPresentFeedback().
    Microsoft::WRL::ComPtr<IDXGISwapChainMedia> m_SwapChainMedia;
    LARGE_INTEGER m_QpcFrequency;
    bool m_FrameStatsEnabled;
    bool m_FrameStatsFailureLogged;
    int m_LastPresentationMode;
    int m_PresentationModeChanges;

    std::array<Microsoft::WRL::ComPtr<ID3D11PixelShader>, PixelShaders::_COUNT> m_VideoPixelShaders;
    Microsoft::WRL::ComPtr<ID3D11Buffer> m_VideoVertexBuffer;

    // Only valid if !m_BindDecoderOutputTextures
    Microsoft::WRL::ComPtr<ID3D11Texture2D> m_VideoTexture;

    // Only index 0 is valid if !m_BindDecoderOutputTextures
    std::vector<std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 2>> m_VideoTextureResourceViews;

    // Y, Cb and Cr views of each of PyroWave's plane sets. See setPlaneSets().
    std::vector<std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, 3>> m_PlaneSetResourceViews;

    SDL_SpinLock m_OverlayLock;
    std::array<Microsoft::WRL::ComPtr<ID3D11Buffer>, Overlay::OverlayMax> m_OverlayVertexBuffers;
    std::array<Microsoft::WRL::ComPtr<ID3D11Texture2D>, Overlay::OverlayMax> m_OverlayTextures;
    std::array<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>, Overlay::OverlayMax> m_OverlayTextureResourceViews;
    Microsoft::WRL::ComPtr<ID3D11PixelShader> m_OverlayPixelShader;

    AVBufferRef* m_HwDeviceContext;

    // AMF decoding. The device is derived from m_HwDeviceContext, so AMF decodes on our
    // decode device, and each frame is copied into a frame from m_AmfFramesContext,
    // which renders like a D3D11VA frame.
    bool m_AmfDecoder;
    AVBufferRef* m_AmfDeviceContext;
    AVBufferRef* m_AmfFramesContext;
    AVBufferRef* m_AmfSplitFramesContext; // Frames the halves of split frames are joined into, see joinSplitFrame()
    bool m_AmfMappingFailed;
    static SDL_atomic_t s_AmfDecodingFailed;
};

