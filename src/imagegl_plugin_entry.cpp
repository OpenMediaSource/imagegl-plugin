// ImageGL plugin entry point: implements imageplugin/plugin.h (ABI v1, SDK 1.2.0).
//
// The host loads this DLL through ivplugin-host. Every INVOKE maps an opcode +
// fixed C config (imageplugin/configs.h) + buffers to the existing ImageGL C++
// API. Buffer order is:
//   FORMAT_CONVERT : [0]=input  [1]=output
//   SCALE/RESTORE/DENOISE/DEBLUR/POSTPROCESS/WATERMARK : [0]=input [1]=output
//   SDR2HDR        : [0]=input  [1]=output (packed RGB10 LE)
//   HDR2SDR        : [0]=input  [1]=output (RGB24/RGBA8)
//   QUERY_PERF     : [0]=output (IVP_FORMAT_BYTES, IvpPerfHeader + records)

// imageformat_internal.h is the plugin's own format vocabulary; the SDK's
// IVP_FORMAT_* constants are matched against it by static_assert below.
#include <map>
#include <string>
#include <vector>

#include "imageplugin/configs.h"
#include "imageplugin/plugin.h"

#include <imagegl/glbackend.h>
#include <imagegl/gldeblur.h>
#include <imagegl/gldenoise.h>
#include <imagegl/glformattrans.h>
#include <imagegl/glhdr2sdr.h>
#include <imagegl/glpostprocess.h>
#include <imagegl/glrestore.h>
#include <imagegl/glscale.h>
#include <imagegl/glsdr2hdr.h>
#include <imagegl/glwatermark.h>
#include "imageformat_internal.h"
#include "license_check.h"
#include "perf_registry.h"

#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>

namespace
{
    // This translation unit is the only place that sees both the SDK's
    // IVP_FORMAT_* constants and the plugin's own format enum, so the mapping
    // is spelled out here with PixelFormat unqualified for readability.
    using ImageGL::PixelFormat;

    const IvpPluginInfo kInfo = {
        sizeof(IvpPluginInfo),
        IVP_PLUGIN_ABI_VERSION,
        IVP_CAP_FORMAT_CONVERT | IVP_CAP_SCALE | IVP_CAP_DENOISE |
            IVP_CAP_RESTORE | IVP_CAP_DEBLUR | IVP_CAP_POSTPROCESS |
            IVP_CAP_WATERMARK | IVP_CAP_SDR2HDR | IVP_CAP_HDR2SDR |
            IVP_CAP_QUERY_PERF,
        0,
        "imageviewer.gpu",
        "1.1.0"
    };

    // Timers live in the plugin on purpose: the host only measures the pipe.
    // One registry per process, because the sandbox hosts one plugin instance.
    ImageGL::PerfRegistry g_perf;

    void SetError(IvpInvokeResponse* response, const char* text)
    {
        if (response == nullptr)
            return;
        if (text == nullptr)
            text = "";
        std::strncpy(response->error_text, text, IVP_MAX_ERROR_TEXT - 1);
        response->error_text[IVP_MAX_ERROR_TEXT - 1] = '\0';
    }

    IvpStatus Fail(IvpInvokeResponse* response, IvpStatus status,
        const char* text)
    {
        if (response != nullptr)
            response->status = static_cast<uint32_t>(status);
        SetError(response, text);
        return status;
    }

    template <typename T>
    bool ReadConfig(const IvpInvokeRequest* request, T& out)
    {
        if (request->config.data == nullptr ||
            request->config.size < sizeof(T))
            return false;
        std::memcpy(&out, request->config.data, sizeof(T));
        return true;
    }

    bool GetBuffers(const IvpInvokeRequest* request, const IvpBuffer*& in,
        const IvpBuffer*& out)
    {
        if (request->buffer_count < 2 || request->buffers == nullptr)
            return false;
        in = &request->buffers[0];
        out = &request->buffers[1];
        return in->data != nullptr && out->data != nullptr;
    }

    // Wire format -> plugin pixel format. The plugin no longer shares the
    // application's Format::ImgFormat enum, so this is the single translation
    // point between the SDK's IVP_FORMAT_* vocabulary and our own PixelFormat.
    // The static asserts below pin the numeric identity the mapping relies on.
    static_assert(static_cast<int>(PixelFormat::RGBA8) == IVP_FORMAT_RGBA8, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::RGB8) == IVP_FORMAT_RGB8, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::BGRA8) == IVP_FORMAT_BGRA8, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::BGR8) == IVP_FORMAT_BGR8, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::GRAY8) == IVP_FORMAT_GRAY8, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::GRAY16) == IVP_FORMAT_GRAY16, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::NV12) == IVP_FORMAT_NV12, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::NV21) == IVP_FORMAT_NV21, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::I420) == IVP_FORMAT_I420, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::YUY2) == IVP_FORMAT_YUY2, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::P010) == IVP_FORMAT_P010, "wire mismatch");
    static_assert(static_cast<int>(PixelFormat::RGB10LE) == IVP_FORMAT_RGB10LE, "wire mismatch");

    PixelFormat ToPixelFormat(uint32_t format)
    {
        switch (format)
        {
        case IVP_FORMAT_RGBA8: return PixelFormat::RGBA8;
        case IVP_FORMAT_RGB8: return PixelFormat::RGB8;
        case IVP_FORMAT_BGRA8: return PixelFormat::BGRA8;
        case IVP_FORMAT_BGR8: return PixelFormat::BGR8;
        case IVP_FORMAT_GRAY8: return PixelFormat::GRAY8;
        case IVP_FORMAT_GRAY16: return PixelFormat::GRAY16;
        case IVP_FORMAT_NV12: return PixelFormat::NV12;
        case IVP_FORMAT_NV21: return PixelFormat::NV21;
        case IVP_FORMAT_I420: return PixelFormat::I420;
        case IVP_FORMAT_YUY2: return PixelFormat::YUY2;
        case IVP_FORMAT_P010: return PixelFormat::P010;
        case IVP_FORMAT_RGB10LE: return PixelFormat::RGB10LE;
        default: return PixelFormat::Unknown;
        }
    }

    // Every op except FORMAT_CONVERT uploads a plane as one tightly packed
    // texture, so a padded row pitch would shear the image. Reject it here -
    // once, at the opcode boundary - instead of letting each op mis-render.
    IvpStatus RequireTightRows(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        if (request->buffers == nullptr)
            return IVP_STATUS_OK;
        for (uint32_t i = 0; i < request->buffer_count; ++i)
        {
            const IvpBuffer& buffer = request->buffers[i];
            const size_t tight = ImageGL::PlaneStride(
                ToPixelFormat(buffer.desc.format), 0, buffer.desc.width);
            if (buffer.desc.stride == 0 || tight == 0 ||
                buffer.desc.stride == tight)
                continue;
            char message[160];
            std::snprintf(message, sizeof(message),
                "this op requires tightly packed rows "
                "(stride %llu, expected %llu)",
                static_cast<unsigned long long>(buffer.desc.stride),
                static_cast<unsigned long long>(tight));
            return Fail(response, IVP_STATUS_UNSUPPORTED, message);
        }
        return IVP_STATUS_OK;
    }

    const char* ScalePreset(int preset)
    {
        switch (preset)
        {
        case IVP_SCALE_PRESET_HQ_A: return "hq-a";
        case IVP_SCALE_PRESET_HQ_B: return "hq-b";
        case IVP_SCALE_PRESET_HQ_C: return "hq-c";
        case IVP_SCALE_PRESET_HQ_D: return "hq-d";
        case IVP_SCALE_PRESET_FAST_A: return "fast-a";
        case IVP_SCALE_PRESET_FAST_B: return "fast-b";
        case IVP_SCALE_PRESET_FAST_C: return "fast-c";
        case IVP_SCALE_PRESET_FAST_D: return "fast-d";
        default: return "off";
        }
    }

    template <typename T>
    const char* Chain(const T& config)
    {
        return config.chain[0] != '\0' ? config.chain : nullptr;
    }

    IvpStatus InvokeFormatConvert(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");
        const PixelFormat srcFormat = ToPixelFormat(in->desc.format);
        const PixelFormat dstFormat = ToPixelFormat(out->desc.format);
        if (srcFormat == PixelFormat::Unknown || dstFormat == PixelFormat::Unknown)
            return Fail(response, IVP_STATUS_UNSUPPORTED, "unsupported format");
        if (in->desc.width <= 0 || in->desc.height <= 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                "source buffer has no dimensions");
        if (out->desc.width != in->desc.width ||
            out->desc.height != in->desc.height)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                "buffer dimensions differ");

        // Size the destination before writing: the caller's buffer is the only
        // bound on the write, so a too-small buffer would otherwise be
        // overflowed in place (the sandbox cannot check it).
        const size_t need = ImageGL::GlFormatConvertOutputSize(dstFormat,
            in->desc.width, in->desc.height, 0);
        if (need == 0)
            return Fail(response, IVP_STATUS_UNSUPPORTED,
                "unsupported dimensions for the destination format");
        const size_t capacity = out->desc.size != 0 ? out->desc.size : need;
        if (capacity < need)
        {
            char message[160];
            std::snprintf(message, sizeof(message),
                "output buffer too small (need %llu bytes, got %llu)",
                static_cast<unsigned long long>(need),
                static_cast<unsigned long long>(capacity));
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, message);
        }

        if (ImageGL::GlFormatConvert(
                static_cast<const unsigned char*>(in->data), srcFormat,
                in->desc.width, in->desc.height, in->desc.stride,
                static_cast<unsigned char*>(out->data), dstFormat,
                out->desc.stride) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlFormatLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeScale(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpScaleConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlScaleConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.preset = ScalePreset(cfg.preset);
        config.chain = Chain(cfg);
        config.backend = static_cast<ImageGL::GlGpuBackend>(cfg.backend);
        config.allow_approximate = cfg.allow_approximate;
        config.max_texture_mb = cfg.max_texture_mb;
        config.debug_log = cfg.debug_log;
        if (ImageGL::GlScaleConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlScaleLastError());
        if (!ImageGL::GlScaleIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlScaleLastError());
        if (ImageGL::GlScale(
                static_cast<const unsigned char*>(in->data),
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data),
                out->desc.width, out->desc.height) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlScaleLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeRestore(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpRestoreConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlRestoreConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.mode = static_cast<ImageGL::GlRestoreMode>(cfg.mode);
        config.chain = Chain(cfg);
        config.backend = static_cast<ImageGL::GlGpuBackend>(cfg.backend);
        config.max_texture_mb = cfg.max_texture_mb;
        config.debug_log = cfg.debug_log;
        if (ImageGL::GlRestoreConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlRestoreLastError());
        if (!ImageGL::GlRestoreIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlRestoreLastError());
        if (ImageGL::GlRestore(
                static_cast<const unsigned char*>(in->data),
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data)) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlRestoreLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeDenoise(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpDenoiseConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlDenoiseConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.mode = static_cast<ImageGL::GlDenoiseMode>(cfg.mode);
        config.chain = Chain(cfg);
        config.backend = static_cast<ImageGL::GlGpuBackend>(cfg.backend);
        config.max_texture_mb = cfg.max_texture_mb;
        config.debug_log = cfg.debug_log;
        if (ImageGL::GlDenoiseConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlDenoiseLastError());
        if (!ImageGL::GlDenoiseIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlDenoiseLastError());
        if (ImageGL::GlDenoise(
                static_cast<const unsigned char*>(in->data),
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data)) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlDenoiseLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeDeblur(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpDeblurConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlDeblurConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.mode = static_cast<ImageGL::GlDeblurMode>(cfg.mode);
        config.chain = Chain(cfg);
        config.backend = static_cast<ImageGL::GlGpuBackend>(cfg.backend);
        config.max_texture_mb = cfg.max_texture_mb;
        config.debug_log = cfg.debug_log;
        if (ImageGL::GlDeblurConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlDeblurLastError());
        if (!ImageGL::GlDeblurIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlDeblurLastError());
        if (ImageGL::GlDeblur(
                static_cast<const unsigned char*>(in->data),
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data)) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlDeblurLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokePostProcess(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpVideoPostConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlVideoPostConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.denoise = static_cast<ImageGL::GlDenoiseMode>(cfg.denoise);
        config.sharpen = static_cast<ImageGL::GlSharpenMode>(cfg.sharpen);
        config.process = static_cast<ImageGL::GlProcessMode>(cfg.process);
        config.chain = Chain(cfg);
        config.backend = static_cast<ImageGL::GlGpuBackend>(cfg.backend);
        config.max_texture_mb = cfg.max_texture_mb;
        config.debug_log = cfg.debug_log;
        if (ImageGL::GlVideoPostProcessConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlVideoPostProcessLastError());
        if (!ImageGL::GlVideoPostProcessIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlVideoPostProcessLastError());
        if (ImageGL::GlVideoPostProcess(
                static_cast<const unsigned char*>(in->data),
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data)) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlVideoPostProcessLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeWatermark(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpWatermarkConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlWatermarkConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.text = cfg.text;
        config.font_pixel_height = cfg.font_pixel_height;
        config.color[0] = cfg.color[0];
        config.color[1] = cfg.color[1];
        config.color[2] = cfg.color[2];
        config.opacity = cfg.opacity;
        config.center_x = cfg.center_x;
        config.center_y = cfg.center_y;
        config.height = cfg.height;
        config.rotation_degrees = cfg.rotation_degrees;
        config.tile = cfg.tile;
        config.tile_spacing = cfg.tile_spacing;
        config.backend = static_cast<ImageGL::GlGpuBackend>(cfg.backend);
        config.max_texture_mb = cfg.max_texture_mb;
        config.debug_log = cfg.debug_log;
        if (ImageGL::GlWatermarkConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlWatermarkLastError());
        if (!ImageGL::GlWatermarkIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlWatermarkLastError());
        if (ImageGL::GlWatermark(
                static_cast<const unsigned char*>(in->data),
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data)) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlWatermarkLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeSdr2Hdr(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpSdr2HdrConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlSdr2HdrConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.sdr_white_nits = cfg.sdr_white_nits;
        config.diffuse_white_nits = cfg.diffuse_white_nits;
        config.peak_nits = cfg.peak_nits;
        config.highlight_knee = cfg.highlight_knee;
        config.highlight_gamma = cfg.highlight_gamma;
        if (ImageGL::GlSdr2HdrConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlSdr2HdrLastError());
        if (!ImageGL::GlSdr2HdrIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlSdr2HdrLastError());
        const PixelFormat srcFormat = ToPixelFormat(in->desc.format);
        if (srcFormat == PixelFormat::Unknown)
            return Fail(response, IVP_STATUS_UNSUPPORTED, "unsupported format");
        if (ImageGL::GlSdr2HdrConvert(
                static_cast<const unsigned char*>(in->data), srcFormat,
                in->desc.width, in->desc.height,
                static_cast<unsigned char*>(out->data)) != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlSdr2HdrLastError());
        return IVP_STATUS_OK;
    }

    IvpStatus InvokeHdr2Sdr(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpHdr2SdrConfig cfg{};
        if (!ReadConfig(request, cfg))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing config");
        const IvpBuffer* in = nullptr;
        const IvpBuffer* out = nullptr;
        if (!GetBuffers(request, in, out))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT, "missing buffers");

        ImageGL::GlHdr2SdrConfig config = {};
        config.struct_size = sizeof(config);
        config.enabled = cfg.enabled;
        config.op = static_cast<ImageGL::GlHdr2SdrOperator>(cfg.op);
        config.target_nits = cfg.target_nits;
        config.source_peak_nits = cfg.source_peak_nits;
        config.exposure = cfg.exposure;
        if (ImageGL::GlHdr2SdrConfigure(&config) != 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                ImageGL::GlHdr2SdrLastError());
        if (!ImageGL::GlHdr2SdrIsAvailable())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::GlHdr2SdrLastError());

        int rc = -1;
        if (cfg.variant == IVP_HDR2SDR_VARIANT_RADIANCE)
        {
            rc = ImageGL::GlToneMapRadiance2Sdr(
                static_cast<const float*>(in->data),
                in->desc.width, in->desc.height, in->desc.channels,
                static_cast<unsigned char*>(out->data), cfg.dst_channels);
        }
        else
        {
            rc = ImageGL::GlToneMapHdr2Sdr(
                static_cast<const uint16_t*>(in->data),
                in->desc.width, in->desc.height, in->desc.channels,
                in->desc.stride, cfg.bits_per_channel,
                cfg.bt2020_primaries != 0,
                static_cast<ImageGL::GlHdr2SdrTransfer>(cfg.transfer),
                static_cast<unsigned char*>(out->data), cfg.dst_channels);
        }
        if (rc != 0)
            return Fail(response, IVP_STATUS_BACKEND_ERROR,
                ImageGL::GlHdr2SdrLastError());
        return IVP_STATUS_OK;
    }

    const IvpPluginInfo* PluginInfo(void)
    {
        return &kInfo;
    }

    IvpStatus PluginCreate(void** outInstance)
    {
        if (outInstance == nullptr)
            return IVP_STATUS_INVALID_ARGUMENT;
        *outInstance = static_cast<void*>(const_cast<IvpPluginInfo*>(&kInfo));
        return IVP_STATUS_OK;
    }

    void PluginDestroy(void* instance)
    {
        (void)instance;
    }

    IvpStatus InvokeQueryPerf(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpQueryPerfConfig config{};
        if (request->config.data == nullptr ||
            request->config.kind != IVP_CONFIG_QUERY_PERF ||
            request->config.size < sizeof(config))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                "query perf requires IvpQueryPerfConfig");
        std::memcpy(&config, request->config.data, sizeof(config));
        if (config.struct_size < sizeof(config))
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                "IvpQueryPerfConfig.struct_size is too small");

        if (request->buffer_count < 1 || request->buffers == nullptr)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                "query perf requires one output buffer");
        IvpBuffer out = request->buffers[0];
        if (out.data == nullptr || out.desc.size == 0)
            return Fail(response, IVP_STATUS_INVALID_ARGUMENT,
                "query perf output buffer is empty");

        const size_t written = g_perf.Serialize(out.data,
            static_cast<size_t>(out.desc.size), config);
        if (written == 0)
            return Fail(response, IVP_STATUS_OUT_OF_MEMORY,
                "performance snapshot does not fit the output buffer");

        // Report what was written, not the capacity: the sandbox forwards this
        // size and the host reads exactly that many bytes.
        if (response->buffers != nullptr && response->buffer_count >= 1)
            response->buffers[0].desc.size = written;
        return IVP_STATUS_OK;
    }

    // Everything below the query branch: the license gate has already passed,
    // so this is where a real operation runs and where the timing goes.
    IvpStatus DispatchOp(const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        IvpStatus status = IVP_STATUS_UNSUPPORTED;
        if (request->opcode != IVP_OP_FORMAT_CONVERT)
        {
            status = RequireTightRows(request, response);
            if (status != IVP_STATUS_OK)
            {
                response->status = static_cast<uint32_t>(status);
                return status;
            }
        }
        switch (request->opcode)
        {
        case IVP_OP_FORMAT_CONVERT:
            status = InvokeFormatConvert(request, response);
            break;
        case IVP_OP_SCALE:
            status = InvokeScale(request, response);
            break;
        case IVP_OP_RESTORE:
            status = InvokeRestore(request, response);
            break;
        case IVP_OP_DENOISE:
            status = InvokeDenoise(request, response);
            break;
        case IVP_OP_DEBLUR:
            status = InvokeDeblur(request, response);
            break;
        case IVP_OP_POSTPROCESS:
            status = InvokePostProcess(request, response);
            break;
        case IVP_OP_WATERMARK:
            status = InvokeWatermark(request, response);
            break;
        case IVP_OP_SDR2HDR:
            status = InvokeSdr2Hdr(request, response);
            break;
        case IVP_OP_HDR2SDR:
            status = InvokeHdr2Sdr(request, response);
            break;
        default:
            return Fail(response, IVP_STATUS_UNSUPPORTED, "unknown opcode");
        }

        response->status = static_cast<uint32_t>(status);
        return status;
    }

    IvpStatus PluginInvoke(void* instance, const IvpInvokeRequest* request,
        IvpInvokeResponse* response)
    {
        (void)instance;
        if (request == nullptr || response == nullptr ||
            request->struct_size < sizeof(IvpInvokeRequest))
            return IVP_STATUS_INVALID_ARGUMENT;
        if (response->struct_size < sizeof(IvpInvokeResponse))
            return IVP_STATUS_INVALID_ARGUMENT;

        // License gate. Kept at INVOKE rather than create: the SDK has no
        // "not authorized" status and a failed create only surfaces to the host
        // as a generic load failure, so refusing here keeps the reason visible
        // in error_text and lets the app fall back per image instead of
        // dropping the plugin.
        if (!ImageGL::LicenseIsValid())
            return Fail(response, IVP_STATUS_NOT_AVAILABLE,
                ImageGL::LicenseLastError());

        // The query is not measured and not gated on row layout: its buffer is
        // an opaque byte blob, not an image.
        if (request->opcode == IVP_OP_QUERY_PERF)
        {
            const IvpStatus status = InvokeQueryPerf(request, response);
            response->status = static_cast<uint32_t>(status);
            return status;
        }

        const uint64_t startUs = g_perf.NowUs();
        const auto started = std::chrono::steady_clock::now();
        const IvpStatus status = DispatchOp(request, response);
        const uint64_t durationUs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::microseconds>(
                std::chrono::steady_clock::now() - started).count());
        // GPU time stays 0 in this build: the stage functions block on their own
        // readback, so wall clock already covers the GPU, and reporting a
        // wall-clock number as "GPU" would be a lie. A later build can wire
        // GlGpuTimer in here and set IVP_PERF_FLAG_GPU_TIMING.
        g_perf.Record(request->opcode, startUs, durationUs, 0,
            status == IVP_STATUS_OK);
        return status;
    }

    void PluginCancel(void* instance, uint32_t requestId)
    {
        (void)instance;
        (void)requestId;
        // ImageGL calls are not cancellable; the sandbox relies on timeouts.
    }

    const char* PluginLastError(void* instance)
    {
        (void)instance;
        return "";
    }

    const IvpPluginApi kApi = {
        sizeof(IvpPluginApi),
        IVP_PLUGIN_ABI_VERSION,
        PluginInfo,
        PluginCreate,
        PluginDestroy,
        PluginInvoke,
        PluginCancel,
        PluginLastError
    };
} // namespace

extern "C" IVP_PLUGIN_EXPORT const IvpPluginApi* ivPluginGetApiV1(
    uint32_t hostAbiVersion)
{
    if (hostAbiVersion < IVP_PLUGIN_ABI_VERSION)
        return nullptr;
    return &kApi;
}
