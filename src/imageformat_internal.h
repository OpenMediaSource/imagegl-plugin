#ifndef IMAGEGL_FORMAT_INTERNAL_H
#define IMAGEGL_FORMAT_INTERNAL_H

// ============================================================================
// The plugin's own pixel-format vocabulary and attributes.
//
// This deliberately does NOT reuse ImageViewLib's Format::ImgFormat. That enum
// is the application's dictionary (file formats, every YUV sub-sampling, Bayer
// patterns, packed RGB variants); the GPU path only ever handles a handful of
// layouts, and any other format is converted on the application side before the
// pixels are handed over. Keeping our own enum here means:
//
//   * adding a format to ImageViewer never requires touching this plugin;
//   * the plugin declares exactly what it supports, and anything else is
//     rejected with a clear error instead of being silently mis-rendered.
//
// The numeric values mirror image-plugin-sdk's IVP_FORMAT_* constants so the
// wire mapping in imagegl_plugin_entry.cpp is a checked cast. The static
// asserts that keep the two in sync live there, where both headers exist -
// ImageGL itself must not depend on the plugin SDK.
// ============================================================================

#include <cstddef>

namespace ImageGL
{

enum class PixelFormat : int
{
    Unknown = 0,

    RGBA8 = 1,     // 4 components x 8 bit, packed
    RGB8 = 2,      // 3 components x 8 bit, packed
    BGRA8 = 3,
    BGR8 = 4,
    GRAY8 = 5,     // 1 x 8 bit
    GRAY16 = 6,    // 1 x 16 bit

    NV12 = 16,     // Y plane + interleaved UV, 4:2:0, 8 bit per sample
    NV21 = 17,     // same layout, V before U
    I420 = 18,     // Y / U / V planes, 4:2:0, 8 bit
    YUY2 = 19,     // packed 4:2:2: Y0 U Y1 V
    P010 = 20,     // 10 bit 4:2:0 stored in 16 bit containers
    RGB10LE = 21,  // packed 3 x 10 bit in 16 bit LE containers (HDR10 output)
};

// One plane of a format. Chroma planes are described by their divisors, so the
// converter can derive plane sizes without a per-format switch.
struct PlaneAttrs
{
    int widthDiv;         // 1 = full width, 2 = half width
    int heightDiv;        // 1 = full height, 2 = half height
    int channels;         // components interleaved inside this plane
    int bytesPerChannel;  // 1 or 2
};

struct FormatAttrs
{
    int bitDepth;         // bits per component (10 for P010 / RGB10LE)
    int planeCount;       // 1..3
    bool packed;          // true: one full-size interleaved plane
    bool hasAlpha;
    bool integerSampling; // true: upload as unsigned integer texture
    PlaneAttrs planes[3];
};

// nullptr for PixelFormat::Unknown and out-of-range values.
const FormatAttrs* Describe(PixelFormat format);

// Tight row stride of one plane in bytes (0 for an invalid plane).
size_t PlaneStride(PixelFormat format, int plane, int width);

// Bytes of one plane. `stride` 0 means "tight rows"; otherwise rows are
// `stride` bytes apart (only meaningful for a padded plane 0).
size_t PlaneBytes(PixelFormat format, int plane, int width, int height,
                  size_t stride = 0);

// Total bytes of a tightly packed image.
size_t TotalBytes(PixelFormat format, int width, int height);

// Short lowercase name for logs and error text ("rgba8", "nv12", ...).
const char* FormatName(PixelFormat format);

} // namespace ImageGL

#endif // IMAGEGL_FORMAT_INTERNAL_H
