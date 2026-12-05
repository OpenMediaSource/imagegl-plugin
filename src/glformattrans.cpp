#include <imagegl/glformattrans.h>
#include <imagegl/glbackend.h>
#include <imagegl/glheadless.h>
#include "glrender.h"
#include "gputimer.h"
#include "shaderloader.h"
#include "shaders_string.h"
#include <glad/glad.h>
#include "color_matrix.h"
#include "imageformat_internal.h"
#include "gl_debug.h"
#include <algorithm>
#include <cassert>
#include <cstdio>
#include <iostream>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace ImageGL
{

static void dbg_check_gl_error(const char* where) {
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        GlLog("GL_ERROR at %s: 0x%X\n", where, err);
    }
}

namespace {

// ============================================================================
// Internal GPU converter. The public surface is GlFormatConvert() below.
// ============================================================================
enum class OutputLayout { Rgba, Rgb24, Y8, Uv8, Y16, Uv16, Yuy2 };

class GLFormatConverter {
public:
    bool Convert(const unsigned char* data, PixelFormat format, int width,
                 int height, size_t srcStride, unsigned char* out,
                 PixelFormat dstFormat, size_t dstStride);
    const std::string& LastError() const { return lastError_; }

private:
    unsigned int UploadTexture8(const void* data, int w, int h, int channels,
                                size_t stride);
    unsigned int UploadTexture16(const void* data, int w, int h, int channels,
                                 size_t stride);
    unsigned int UploadTextureUI8(const void* data, int w, int h, int channels,
                                  size_t stride);
    unsigned int UploadTextureUI16(const void* data, int w, int h, int channels,
                                   size_t stride);

    void DeleteTextures();
    bool GenerateFBO(int width, int height, OutputLayout layout);
    bool GenerateQuad();
    bool RenderPass(const char* fragShader,
                    int targetWidth, int targetHeight, OutputLayout layout,
                    GLenum readFormat, GLenum readType, void* readOut,
                    int readRowBytes, const char* passName);
    bool EncodeRgbToYuv(int width, int height, unsigned char* out,
                        PixelFormat dstFormat, size_t dstStride);

    GlFramebuffer fbo_;
    GlFullscreenQuad quad_;
    std::vector<GlTexture> textures_;
    std::string lastError_;
};

// ============================================================================
// Plane descriptor for multi-texture formats
//
// Derived from the plugin's own attribute table instead of a per-format switch,
// so a format is described in exactly one place (imageformat_internal.cpp).
// ============================================================================
struct PlaneDesc {
    int count;
    struct {
        size_t offset;   // byte offset in source data
        int width;       // texture width in pixels
        int height;      // texture height in pixels
        int bpp;         // bytes per pixel (1 or 2)
        int channels;    // 1 = single-channel, 2 = dual-channel interleaved
        int stride;      // bytes per row (== width*bpp when tightly packed)
    } planes[4];
};

static PlaneDesc getPlaneDesc(PixelFormat format, int w, int h,
                              size_t srcStride) {
    PlaneDesc pd = {};
    const FormatAttrs* attrs = Describe(format);
    if (attrs == nullptr || attrs->planeCount <= 1)
        return pd;   // single-texture path

    size_t offset = 0;
    for (int i = 0; i < attrs->planeCount && i < 4; i++) {
        const PlaneAttrs& pa = attrs->planes[i];
        const int pw = std::max(1, w / pa.widthDiv);
        const int ph = std::max(1, h / pa.heightDiv);
        const int bpp = pa.channels * pa.bytesPerChannel;
        // A padded stride can only describe plane 0; chroma planes are always
        // addressed tightly behind it (multi-plane + padding is rejected by
        // Convert() before we get here).
        const int stride = (i == 0 && srcStride != 0)
            ? static_cast<int>(srcStride) : pw * bpp;
        pd.planes[i] = { offset, pw, ph, pa.bytesPerChannel, pa.channels, stride };
        offset += static_cast<size_t>(stride) * static_cast<size_t>(ph);
    }
    pd.count = attrs->planeCount;
    return pd;
}

// ============================================================================
// Resource helpers
// ============================================================================

void GLFormatConverter::DeleteTextures() {
    textures_.clear();
}

// ============================================================================
// Texture upload helpers
//
// `stride` is the byte distance between source rows. glTexImage2D has no
// per-call stride, so a padded source is described through
// GL_UNPACK_ROW_LENGTH (in texels) for the duration of the upload - that keeps
// the "no intermediate copy" property for non-tightly-packed images.
// ============================================================================

static int UnpackRowLength(size_t stride, int bytesPerTexel)
{
    if (stride == 0 || bytesPerTexel <= 0)
        return 0;   // tightly packed
    return static_cast<int>(stride / static_cast<size_t>(bytesPerTexel));
}

unsigned int GLFormatConverter::UploadTexture8(const void* data, int w, int h, int channels, size_t stride) {
    GLint internalFormat;
    GLenum format;
    switch (channels) {
    case 1: internalFormat = GL_R8;    format = GL_RED; break;
    case 2: internalFormat = GL_RG8;   format = GL_RG;  break;
    case 3: internalFormat = GL_RGB8;  format = GL_RGB; break;
    case 4: internalFormat = GL_RGBA8; format = GL_RGBA; break;
    default: return 0;
    }
    GlTexture texture;
    std::string error;
    if (!texture.Create(w, h, internalFormat, format, GL_UNSIGNED_BYTE,
                        data, false, &error, UnpackRowLength(stride, channels))) {
        GlLog("GLFormatConverter: texture upload failed: %s\n", error.c_str());
        return 0;
    }
    const unsigned int id = texture.id();
    textures_.push_back(std::move(texture));
    return id;
}

unsigned int GLFormatConverter::UploadTexture16(const void* data, int w, int h, int channels, size_t stride) {
    GLint internalFormat;
    GLenum format;
    switch (channels) {
    case 1: internalFormat = GL_R16;    format = GL_RED; break;
    case 2: internalFormat = GL_RG16;   format = GL_RG;  break;
    case 3: internalFormat = GL_RGB16;  format = GL_RGB; break;
    case 4: internalFormat = GL_RGBA16; format = GL_RGBA; break;
    default: return 0;
    }
    GlTexture texture;
    std::string error;
    if (!texture.Create(w, h, internalFormat, format, GL_UNSIGNED_SHORT,
                        data, false, &error, UnpackRowLength(stride, channels * 2))) {
        GlLog("GLFormatConverter: texture upload failed: %s\n", error.c_str());
        return 0;
    }
    const unsigned int id = texture.id();
    textures_.push_back(std::move(texture));
    return id;
}

unsigned int GLFormatConverter::UploadTextureUI8(const void* data, int w, int h, int channels, size_t stride) {
    GLint internalFormat = (channels == 2) ? GL_RG8UI : GL_RGBA8UI;
    GLenum format = (channels == 2) ? GL_RG_INTEGER : GL_RGBA_INTEGER;
    GlTexture texture;
    std::string error;
    if (!texture.Create(w, h, internalFormat, format, GL_UNSIGNED_BYTE,
                        data, true, &error, UnpackRowLength(stride, channels))) {
        GlLog("GLFormatConverter: texture upload failed: %s\n", error.c_str());
        return 0;
    }
    const unsigned int id = texture.id();
    textures_.push_back(std::move(texture));
    return id;
}

unsigned int GLFormatConverter::UploadTextureUI16(const void* data, int w, int h, int channels, size_t stride) {
    GLint internalFormat = (channels == 2) ? GL_RG16UI : GL_RGBA16UI;
    GLenum format = (channels == 2) ? GL_RG_INTEGER : GL_RGBA_INTEGER;
    GlTexture texture;
    std::string error;
    if (!texture.Create(w, h, internalFormat, format, GL_UNSIGNED_SHORT,
                        data, true, &error, UnpackRowLength(stride, channels * 2))) {
        GlLog("GLFormatConverter: texture upload failed: %s\n", error.c_str());
        return 0;
    }
    const unsigned int id = texture.id();
    textures_.push_back(std::move(texture));
    return id;
}

// ============================================================================
// FBO management
// ============================================================================

bool GLFormatConverter::GenerateFBO(int width, int height,
                                    OutputLayout layout) {
    std::string error;
    GLint internalFormat = GL_RGBA8;
    GLenum format = GL_RGBA;
    GLenum type = GL_UNSIGNED_BYTE;
    switch (layout) {
    case OutputLayout::Rgb24:
        internalFormat = GL_RGB8;
        format = GL_RGB;
        break;
    case OutputLayout::Y16:
    case OutputLayout::Uv16:
        internalFormat = GL_RGBA16;
        type = GL_UNSIGNED_SHORT;
        break;
    default:
        break;
    }
    if (!fbo_.EnsureColor(width, height, internalFormat, format, type,
                          &error)) {
        GlLog("GLFormatConverter: FBO setup failed: %s\n", error.c_str());
        return false;
    }
    return true;
}

// ============================================================================
// Color matrix coefficients
//
// Every conv shader resolves limited-range YUV to RGB (or encodes RGB to
// YUV) through vec3 uniforms; the values are injected per draw from the
// matrix selected by GetYuvColorMatrix() (environment variable /
// imageConfig.txt, default BT.601). BT.601 values are identical to the
// constants that used to be hardcoded in the shader sources, so the default
// output is bit-identical to previous releases. Missing uniforms (RGB
// passthrough, Bayer, etc.) are ignored by ShaderLoader::SetVec3.
// ============================================================================

struct YuvMatrixUniforms {
    float kr[3], kg[3], kb[3]; // YUV -> RGB: dot(vec3(Y,U,V), k*)
    float yc[3], uc[3], vc[3]; // RGB -> YUV encode weights
};

static const YuvMatrixUniforms g_yuvMatrixUniforms[YUV_MATRIX_MAX] = {
    // BT.601 (Kr=0.299 Kb=0.114)
    { {1.0f, 0.0f, 1.402f}, {1.0f, -0.344f, -0.714f}, {1.0f, 1.772f, 0.0f},
      {0.299f, 0.587f, 0.114f},
      {-0.168736f, -0.331264f, 0.5f}, {0.5f, -0.418688f, -0.081312f} },
    // BT.709 (Kr=0.2126 Kb=0.0722)
    { {1.0f, 0.0f, 1.5748f}, {1.0f, -0.1873f, -0.4681f}, {1.0f, 1.8556f, 0.0f},
      {0.2126f, 0.7152f, 0.0722f},
      {-0.114574f, -0.385426f, 0.5f}, {0.5f, -0.454202f, -0.045846f} },
    // BT.2020 (Kr=0.2627 Kb=0.0593)
    { {1.0f, 0.0f, 1.4746f}, {1.0f, -0.1646f, -0.5714f}, {1.0f, 1.8814f, 0.0f},
      {0.2627f, 0.6780f, 0.0593f},
      {-0.139634f, -0.360353f, 0.5f}, {0.5f, -0.459733f, -0.040214f} },
};

static void SetColorMatrixUniforms(const ShaderLoader& shader) {
    const YuvMatrixUniforms& m =
        g_yuvMatrixUniforms[GetYuvColorMatrix()];
    shader.SetVec3("uYuvKr", m.kr[0], m.kr[1], m.kr[2]);
    shader.SetVec3("uYuvKg", m.kg[0], m.kg[1], m.kg[2]);
    shader.SetVec3("uYuvKb", m.kb[0], m.kb[1], m.kb[2]);
    shader.SetVec3("uYuvYc", m.yc[0], m.yc[1], m.yc[2]);
    shader.SetVec3("uYuvUc", m.uc[0], m.uc[1], m.uc[2]);
    shader.SetVec3("uYuvVc", m.vc[0], m.vc[1], m.vc[2]);
}

// Bytes per texel of the readback format/type pair, needed to turn a padded
// destination stride into GL_PACK_ROW_LENGTH.
static int ReadbackTexelBytes(GLenum format, GLenum type)
{
    int channels = 0;
    switch (format) {
    case GL_RED:  channels = 1; break;
    case GL_RG:   channels = 2; break;
    case GL_RGB:  channels = 3; break;
    case GL_RGBA: channels = 4; break;
    default:      return 0;
    }
    const int sampleBytes = (type == GL_UNSIGNED_SHORT) ? 2 : 1;
    return channels * sampleBytes;
}

bool GLFormatConverter::RenderPass(const char* fragShader,
                                   int targetWidth, int targetHeight,
                                   OutputLayout layout,
                                   GLenum readFormat, GLenum readType,
                                   void* readOut, int readRowBytes,
                                   const char* passName) {
    if (textures_.empty()) {
        lastError_ = std::string("no source texture for ") + passName;
        return false;
    }

    if (!GenerateFBO(targetWidth, targetHeight, layout)) {
        lastError_ = std::string("failed to create GPU framebuffer for ")
            + passName;
        return false;
    }

    ShaderLoader shader(default_content, fragShader);
    if (!shader.IsValid()) {
        lastError_ = std::string("failed to compile ") + passName + " shader";
        GlLog("GLFormatConverter: shader compile/link failed for %s\n",
              passName);
        return false;
    }

    if (!GenerateQuad()) {
        lastError_ = "failed to create fullscreen quad";
        return false;
    }

    fbo_.Bind();
    glViewport(0, 0, targetWidth, targetHeight);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    shader.Use();
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, textures_[0].id());
    shader.SetInt("display", 0);
    SetColorMatrixUniforms(shader);

    quad_.Draw();
    dbg_check_gl_error("after draw for YUV output pass");

    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    const int texelBytes = ReadbackTexelBytes(readFormat, readType);
    const int packRowLength = (readRowBytes != 0 && texelBytes > 0)
        ? readRowBytes / texelBytes : 0;
    glPixelStorei(GL_PACK_ROW_LENGTH, packRowLength);
    glReadPixels(0, 0, targetWidth, targetHeight, readFormat, readType,
                 readOut);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    dbg_check_gl_error("after glReadPixels() for YUV output");
    return true;
}

bool GLFormatConverter::EncodeRgbToYuv(int width, int height,
                                       unsigned char* out, PixelFormat dstFormat,
                                       size_t dstStride) {
    // Plane offsets follow the format table, so a padded destination row only
    // shifts where the chroma plane starts.
    const size_t yBytes = PlaneBytes(dstFormat, 0, width, height, dstStride);
    const int rowBytes = dstStride != 0 ? static_cast<int>(dstStride) : 0;

    switch (dstFormat) {
    case PixelFormat::NV12:
        if (!RenderPass(conv_rgb_to_nv12_y_content,
                        width, height, OutputLayout::Y8,
                        GL_RED, GL_UNSIGNED_BYTE, out, rowBytes, "NV12 Y")) {
            return false;
        }
        return RenderPass(conv_rgb_to_nv12_uv_content,
                          width / 2, height / 2, OutputLayout::Uv8,
                          GL_RG, GL_UNSIGNED_BYTE,
                          out + yBytes,
                          rowBytes != 0 ? rowBytes / 2 : 0,
                          "NV12 UV");
    case PixelFormat::P010:
        if (!RenderPass(conv_rgb_to_p010_y_content,
                        width, height, OutputLayout::Y16,
                        GL_RED, GL_UNSIGNED_SHORT, out, rowBytes, "P010 Y")) {
            return false;
        }
        return RenderPass(conv_rgb_to_p010_uv_content,
                          width / 2, height / 2, OutputLayout::Uv16,
                          GL_RG, GL_UNSIGNED_SHORT,
                          out + yBytes,
                          rowBytes != 0 ? rowBytes / 2 : 0,
                          "P010 UV");
    case PixelFormat::YUY2:
        return RenderPass(conv_rgb_to_yuy2_content,
                          width / 2, height, OutputLayout::Yuy2,
                          GL_RGBA, GL_UNSIGNED_BYTE, out, rowBytes, "YUY2");
    default:
        lastError_ = std::string("unsupported YUV destination format: ")
            + FormatName(dstFormat);
        return false;
    }
}

// ============================================================================
// Full-screen quad rendering
// ============================================================================

bool GLFormatConverter::GenerateQuad() {
    std::string error;
    if (!quad_.Create(&error)) {
        GlLog("GLFormatConverter: quad setup failed: %s\n", error.c_str());
        return false;
    }
    return true;
}

// ============================================================================
// Shader selection
//
// Every conv/*_to_rgba.frag shader resolves a source format to RGB in
// frag_col.rgb. Both destinations (RGBA8 / RGB8) reuse the same shader set; only
// the framebuffer format and the glReadPixels format change with the requested
// destination.
//
// The table is limited to the formats the host can actually hand us. Anything
// else is converted on the application side before it crosses the process
// boundary, so no shader is dead weight here.
// ============================================================================

static const char* selectShaderName(PixelFormat format) {
    switch (format) {
    // --- RGB passthrough (uploaded as GL_RGB8 / GL_RGBA8) ---
    case PixelFormat::RGB8:
    case PixelFormat::RGBA8:
        return conv_rgb24_to_rgba_content;

    // --- RGB channel swizzle (single texture, sampler2D) ---
    case PixelFormat::BGRA8: return conv_bgra_to_rgba_content;
    case PixelFormat::BGR8:  return conv_bgr24_to_rgba_content;

    // --- Grayscale ---
    case PixelFormat::GRAY8:  return conv_y8_to_rgba_content;
    case PixelFormat::GRAY16: return conv_y16_to_rgba_content;

    // --- Packed YUV (usampler2D) ---
    case PixelFormat::YUY2: return conv_yuy2_to_rgba_content;

    // --- Multi-texture YUV ---
    case PixelFormat::NV12: return conv_nv12_to_rgba_content;
    case PixelFormat::NV21: return conv_nv21_to_rgba_content;
    case PixelFormat::I420: return conv_i420_to_rgba_content;
    case PixelFormat::P010: return conv_p010_to_rgba_content;

    default:
        return NULL;
    }
}

// ============================================================================
// Main convert entry point
// ============================================================================

bool GLFormatConverter::Convert(const unsigned char* data, PixelFormat format,
                                int width, int height, size_t srcStride,
                                unsigned char* out, PixelFormat dstFormat,
                                size_t dstStride) {
    lastError_.clear();
    if (!data || !out || width <= 0 || height <= 0) {
        lastError_ = "invalid format conversion arguments";
        return false;
    }

    const FormatAttrs* srcAttrs = Describe(format);
    if (srcAttrs == nullptr) {
        lastError_ = std::string("unsupported source format: ")
            + FormatName(format);
        GlLog("GLFormatConverter: %s\n", lastError_.c_str());
        return false;
    }

    // A padded stride is only meaningful for a single plane: for planar data the
    // chroma planes sit directly behind the luma plane, so an arbitrary row pad
    // would change every plane offset. Reject it instead of guessing.
    if (srcStride != 0 && srcAttrs->planeCount > 1) {
        lastError_ = std::string("padded source stride is not supported for ")
            + FormatName(format) + " (planar formats require packed rows)";
        GlLog("GLFormatConverter: %s\n", lastError_.c_str());
        return false;
    }
    if (dstStride != 0 && Describe(dstFormat) != nullptr &&
        Describe(dstFormat)->planeCount > 1) {
        lastError_ = std::string("padded destination stride is not supported for ")
            + FormatName(dstFormat) + " (planar formats require packed rows)";
        GlLog("GLFormatConverter: %s\n", lastError_.c_str());
        return false;
    }

    // Map the requested destination format onto a render-target layout. YUV
    // destinations use dedicated RGB->YUV encoder shaders; the remaining
    // destinations keep the existing source->RGBA shader path.
    OutputLayout layout = OutputLayout::Rgba;
    bool yuvDestination = false;
    switch (dstFormat) {
    case PixelFormat::RGBA8:
        layout = OutputLayout::Rgba;
        break;
    case PixelFormat::RGB8:
        layout = OutputLayout::Rgb24;
        break;
    case PixelFormat::NV12:
    case PixelFormat::P010:
    case PixelFormat::YUY2:
        yuvDestination = true;
        break;
    default:
        lastError_ = std::string("unsupported destination format: ")
            + FormatName(dstFormat);
        GlLog("GLFormatConverter: %s\n", lastError_.c_str());
        return false;
    }

    if (yuvDestination) {
        if (format != PixelFormat::RGBA8 && format != PixelFormat::RGB8) {
            lastError_ = std::string("source format ")
                + FormatName(format)
                + " is not supported for YUV encoding "
                  "(only rgba8/rgb8 are implemented)";
            GlLog("GLFormatConverter: %s\n", lastError_.c_str());
            return false;
        }
        const bool yuy2 = (dstFormat == PixelFormat::YUY2);
        const bool badWidth = (width % 2) != 0;
        const bool badHeight = !yuy2 && (height % 2) != 0;
        if (badWidth || badHeight) {
            lastError_ = std::string("invalid dimensions for ")
                + FormatName(dstFormat) + ": width"
                + (badHeight ? " and height" : "") + " must be even";
            GlLog("GLFormatConverter: %s\n", lastError_.c_str());
            return false;
        }
    }

    GlHeadlessScope context;
    if (!context.IsValid()) {
        lastError_ = "failed to initialize headless OpenGL context";
        GlLog("GLFormatConverter: no headless GL context\n");
        return false;
    }
    GlStateGuard state(4);

    // Perf instrumentation: sequential GPU segments (only one TIME_ELAPSED
    // query may be active at a time).
    GlGpuTimer perfUpload, perfRender, perfRead;

    // === DEBUG: check source data ===
    {
        GlLog("=== GLFormatConverter::Convert() entry ===\n");
        GlLog("  format=%s (%d) size=%dx%d stride=%zu\n", FormatName(format),
              static_cast<int>(format), width, height, srcStride);
        GlLog("  src[0..15]: %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x %02x\n",
            (unsigned)data[0], (unsigned)data[1], (unsigned)data[2], (unsigned)data[3],
            (unsigned)data[4], (unsigned)data[5], (unsigned)data[6], (unsigned)data[7],
            (unsigned)data[8], (unsigned)data[9], (unsigned)data[10], (unsigned)data[11],
            (unsigned)data[12], (unsigned)data[13], (unsigned)data[14], (unsigned)data[15]);
        // Bound the scans by the actual source buffer size: not every format
        // carries a chroma plane (gray8/bayer8 are w*h bytes), so reading a UV
        // region unconditionally would over-read the caller's buffer.
        const size_t srcBytes = TotalBytes(format, width, height);
        // Check if Y plane is all zeros
        bool yAllZero = true;
        for (size_t i = 0; i < srcBytes && yAllZero; i++)
            if (data[i] != 0) yAllZero = false;
        GlLog("  Y plane all-zero: %s\n", yAllZero ? "YES" : "NO");
        // Check if UV plane is all zeros (only when the buffer really holds one)
        const size_t uvOff = static_cast<size_t>(width) * static_cast<size_t>(height);
        const size_t uvSize = static_cast<size_t>(width / 2) * static_cast<size_t>(height / 2) * 2;
        const bool hasUV = (uvOff + uvSize <= srcBytes);
        bool uvAllZero = true;
        if (hasUV)
            for (size_t i = 0; i < uvSize && uvAllZero; i++)
                if (data[uvOff + i] != 0) uvAllZero = false;
        GlLog("  UV plane all-zero: %s\n", hasUV ? (uvAllZero ? "YES" : "NO") : "N/A");
        int major = 0, minor = 0;
        glGetIntegerv(GL_MAJOR_VERSION, &major);
        glGetIntegerv(GL_MINOR_VERSION, &minor);
        GlLog("  GL version: %d.%d\n", major, minor);
    }
    // Force a clean fixed-function state for the full-screen quad pass so the
    // conversion result doesn't depend on whatever the caller had enabled.
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(GL_FRAMEBUFFER_SRGB);
    glDisable(GL_DITHER);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);

    DeleteTextures();

    // Determine if this is a multi-texture format
    PlaneDesc pd = getPlaneDesc(format, width, height, srcStride);

    perfUpload.Begin();
    if (pd.count > 0) {
        // --- Multi-texture path ---
        for (int i = 0; i < pd.count; i++) {
            auto& p = pd.planes[i];
            const void* planeData = data + p.offset;
            const unsigned int textureId =
                (p.bpp == 1)
                    ? UploadTexture8(planeData, p.width, p.height, p.channels,
                                     static_cast<size_t>(p.stride))
                    : UploadTexture16(planeData, p.width, p.height, p.channels,
                                      static_cast<size_t>(p.stride));
            if (textureId == 0) {
                lastError_ = "failed to upload source plane";
                return false;
            }
        }
    }
    else {
        // --- Single-texture path: channel count and sample size come straight
        // from the format table, so adding a packed format never needs a new
        // branch here.
        const PlaneAttrs& p0 = srcAttrs->planes[0];
        const int texWidth = std::max(1, width / p0.widthDiv);
        const int texHeight = std::max(1, height / p0.heightDiv);
        unsigned int textureId = 0;
        if (srcAttrs->integerSampling) {
            textureId = (p0.bytesPerChannel == 2)
                ? UploadTextureUI16(data, texWidth, texHeight, p0.channels, srcStride)
                : UploadTextureUI8(data, texWidth, texHeight, p0.channels, srcStride);
        }
        else {
            textureId = (p0.bytesPerChannel == 2)
                ? UploadTexture16(data, texWidth, texHeight, p0.channels, srcStride)
                : UploadTexture8(data, texWidth, texHeight, p0.channels, srcStride);
        }
        if (textureId == 0) {
            lastError_ = "failed to upload source texture";
            return false;
        }
    }
    perfUpload.End();

    if (yuvDestination) {
        perfRender.Begin();
        const bool ok = EncodeRgbToYuv(width, height, out, dstFormat, dstStride);
        perfRender.End();
        ReportGpuTimer("gl.upload", perfUpload);
        ReportGpuTimer("gl.render", perfRender);
        DeleteTextures();
        return ok;
    }

    // Select shader
    const char* fragShader = selectShaderName(format);
    if (!fragShader) {
        lastError_ = std::string("no conversion shader for source format: ")
            + FormatName(format);
        GlLog("GLFormatConverter: %s\n", lastError_.c_str());
        return false;
    }

    perfRender.Begin();
    // Ensure FBO
    if (!GenerateFBO(width, height, layout)) {
        lastError_ = "failed to create GPU framebuffer";
        return false;
    }
    
    ShaderLoader shader(default_content, fragShader);
    if (!shader.IsValid()) {
        lastError_ = "failed to compile format conversion shader";
        GlLog("GLFormatConverter: shader compile/link failed for format %d\n",
              format);
        return false;
    }

    // Draw
    if (!GenerateQuad()) {
        lastError_ = "failed to create fullscreen quad";
        return false;
    }
    // Render to FBO
    fbo_.Bind();
    dbg_check_gl_error("after BindFramebuffer(FBO)");
    glViewport(0, 0, width, height);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);

    shader.Use();
    // Bind textures_ and set uniforms
    if (pd.count > 0) {
        // Multi-texture: bind each plane to a separate texture unit
        for (int i = 0; i < pd.count && i < (int)textures_.size(); i++) {
            glActiveTexture(GL_TEXTURE0 + i);
            glBindTexture(GL_TEXTURE_2D, textures_[i].id());
        }
        // Set sampler uniforms based on format
        switch (format) {
        case PixelFormat::NV12:
        case PixelFormat::NV21:
        case PixelFormat::P010:
            shader.SetInt("uYtex", 0);
            shader.SetInt("uUVtex", 1);
            break;
        case PixelFormat::I420:
            shader.SetInt("uYtex", 0);
            shader.SetInt("uUtex", 1);
            shader.SetInt("uVtex", 2);
            break;
        default:
            break;
        }
    }
    else if (!textures_.empty()) {
        // Single texture: bind to unit 0
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, textures_[0].id());
        shader.SetInt("display", 0);
    }

    // Set resolution uniform (used by some shaders)
    shader.SetVec2("res", (float)width, (float)height);
    SetColorMatrixUniforms(shader);

    quad_.Draw();
    perfRender.End();

    // Read back FBO result. Force tightly-packed rows unless the caller asked
    // for a padded stride, so non-multiple-of-4 widths work for both RGBA
    // (4 B/px) and RGB8 (3 B/px) targets.
    perfRead.Begin();
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    const int packTexelBytes = (layout == OutputLayout::Rgb24) ? 3 : 4;
    const int packRowLength = (dstStride != 0)
        ? static_cast<int>(dstStride) / packTexelBytes : 0;
    glPixelStorei(GL_PACK_ROW_LENGTH, packRowLength);
    glReadPixels(0, 0, width, height,
                 (layout == OutputLayout::Rgb24) ? GL_RGB : GL_RGBA,
                 GL_UNSIGNED_BYTE, out);
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    dbg_check_gl_error("after glReadPixels()");
    perfRead.End();

    // glReadPixels is synchronous: all segment queries are resolvable now.
    ReportGpuTimer("gl.upload", perfUpload);
    ReportGpuTimer("gl.render", perfRender);
    ReportGpuTimer("gl.readback", perfRead);

    // Free input plane textures so repeated calls don't accumulate GPU memory.
    DeleteTextures();
    return true;
}

} // namespace

namespace {

thread_local std::string g_formatLastError;

} // namespace

const char* GlFormatLastError(void)
{
    return g_formatLastError.c_str();
}

size_t GlFormatConvertOutputSize(PixelFormat dst, int width, int height,
                                 size_t dstStride)
{
    if (width <= 0 || height <= 0)
        return 0;

    size_t tight = 0;
    switch (dst) {
    case PixelFormat::RGBA8:
        tight = static_cast<size_t>(width) * 4;
        break;
    case PixelFormat::RGB8:
        tight = static_cast<size_t>(width) * 3;
        break;
    case PixelFormat::NV12:
    case PixelFormat::P010:
        if ((width % 2) != 0 || (height % 2) != 0)
            return 0;
        tight = 0;  // planar: computed from the format table below
        break;
    case PixelFormat::YUY2:
        if ((width % 2) != 0)
            return 0;
        tight = static_cast<size_t>(width) * 2;
        break;
    default:
        return 0;
    }

    if (dst == PixelFormat::NV12 || dst == PixelFormat::P010) {
        const size_t rowStride = dstStride != 0 ? dstStride : PlaneStride(dst, 0, width);
        const size_t rows = static_cast<size_t>(height) +
            static_cast<size_t>(height / 2);   // luma rows + chroma rows
        return rowStride * rows;
    }
    if (dstStride != 0)
        return dstStride * static_cast<size_t>(height);
    return tight * static_cast<size_t>(height);
}

bool GlFormatConvertSupported(PixelFormat src, PixelFormat dst)
{
    if (!GlGpuEnabled())
        return false;
    if (dst == PixelFormat::NV12 || dst == PixelFormat::P010 ||
        dst == PixelFormat::YUY2) {
        return src == PixelFormat::RGBA8 || src == PixelFormat::RGB8;
    }
    if (dst != PixelFormat::RGBA8 && dst != PixelFormat::RGB8)
        return false;
    return selectShaderName(src) != nullptr;
}

int GlFormatConvert(const unsigned char* src, PixelFormat srcFormat,
                    int width, int height, size_t srcStride,
                    unsigned char* dst, PixelFormat dstFormat,
                    size_t dstStride)
{
    if (!GlGpuEnabled()) {
        g_formatLastError = "GPU acceleration is disabled";
        return -1;
    }
    if (src == nullptr || dst == nullptr || width <= 0 || height <= 0) {
        g_formatLastError = "invalid format conversion arguments";
        return -1;
    }

    GLFormatConverter converter;
    if (!converter.Convert(src, srcFormat, width, height, srcStride,
                           dst, dstFormat, dstStride)) {
        g_formatLastError = converter.LastError();
        if (g_formatLastError.empty()) {
            char message[192];
            std::snprintf(message, sizeof(message),
                          "format conversion failed (src=%s, dst=%s, %dx%d)",
                          FormatName(srcFormat), FormatName(dstFormat),
                          width, height);
            g_formatLastError = message;
        }
        return -1;
    }

    g_formatLastError.clear();
    return 0;
}

} // namespace ImageGL
