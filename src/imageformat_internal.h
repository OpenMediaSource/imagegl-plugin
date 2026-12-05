#ifndef IMAGEGL_FORMAT_INTERNAL_H
#define IMAGEGL_FORMAT_INTERNAL_H

// ============================================================================
// Layout attributes for ImageGL::PixelFormat.
//
// PixelFormat itself is published by image-plugin-sdk (imagegl/pixelformat.h)
// because every ImageGL stage signature names it and third-party consumers need
// the vocabulary; this header only adds what the GPU pipeline needs to turn a
// layout into plane sizes - divisors, bit depth, bytes per channel - and stays
// internal to the plugin.
//
// The enum deliberately does NOT reuse ImageViewer's Format::ImgFormat. That
// enum is the application's dictionary (file formats, every YUV sub-sampling,
// Bayer patterns, packed RGB variants); the GPU path only ever handles a handful
// of layouts, and any other format is converted on the application side before
// the pixels are handed over. Keeping a separate enum means adding a format to
// ImageViewer never requires touching this plugin, and anything unsupported is
// rejected with a clear error instead of being silently mis-rendered.
// ============================================================================

#include <imagegl/pixelformat.h>

#include <cstddef>

namespace ImageGL
{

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
