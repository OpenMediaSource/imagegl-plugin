#include "imageformat_internal.h"

#include <algorithm>

namespace ImageGL
{

namespace
{

// Plane layout of every format the GPU path implements. Keeping this as one
// table (instead of a switch per call site) is what lets the converter derive
// plane sizes, strides and offsets generically.
const FormatAttrs kFormats[] = {
    // RGBA8
    { 8, 1, true, true, false, { { 1, 1, 4, 1 } } },
    // RGB8
    { 8, 1, true, false, false, { { 1, 1, 3, 1 } } },
    // BGRA8
    { 8, 1, true, true, false, { { 1, 1, 4, 1 } } },
    // BGR8
    { 8, 1, true, false, false, { { 1, 1, 3, 1 } } },
    // GRAY8
    { 8, 1, true, false, false, { { 1, 1, 1, 1 } } },
    // GRAY16
    { 16, 1, true, false, false, { { 1, 1, 1, 2 } } },
    // NV12
    { 8, 2, false, false, false, { { 1, 1, 1, 1 }, { 2, 2, 2, 1 } } },
    // NV21
    { 8, 2, false, false, false, { { 1, 1, 1, 1 }, { 2, 2, 2, 1 } } },
    // I420
    { 8, 3, false, false, false, { { 1, 1, 1, 1 }, { 2, 2, 1, 1 }, { 2, 2, 1, 1 } } },
    // YUY2: two pixels per four bytes, so the row is (w/2) * 4 channels
    { 8, 1, false, false, true, { { 2, 1, 4, 1 } } },
    // P010
    { 10, 2, false, false, false, { { 1, 1, 1, 2 }, { 2, 2, 2, 2 } } },
    // RGB10LE: 3 x 16-bit containers in one row
    { 10, 1, true, false, true, { { 1, 1, 3, 2 } } },
};

// Table order matches the enum's declaration order.
const PixelFormat kOrder[] = {
    PixelFormat::RGBA8, PixelFormat::RGB8, PixelFormat::BGRA8, PixelFormat::BGR8,
    PixelFormat::GRAY8, PixelFormat::GRAY16,
    PixelFormat::NV12, PixelFormat::NV21, PixelFormat::I420, PixelFormat::YUY2,
    PixelFormat::P010, PixelFormat::RGB10LE,
};

const FormatAttrs* Lookup(PixelFormat format)
{
    for (size_t i = 0; i < sizeof(kOrder) / sizeof(kOrder[0]); ++i)
    {
        if (kOrder[i] == format)
            return &kFormats[i];
    }
    return nullptr;
}

int PlaneWidth(const PlaneAttrs& plane, int width)
{
    return std::max(1, width / plane.widthDiv);
}

int PlaneHeight(const PlaneAttrs& plane, int height)
{
    return std::max(1, height / plane.heightDiv);
}

} // namespace

const FormatAttrs* Describe(PixelFormat format)
{
    return Lookup(format);
}

size_t PlaneStride(PixelFormat format, int plane, int width)
{
    const FormatAttrs* attrs = Lookup(format);
    if (attrs == nullptr || plane < 0 || plane >= attrs->planeCount || width <= 0)
        return 0;
    const PlaneAttrs& p = attrs->planes[plane];
    return static_cast<size_t>(PlaneWidth(p, width)) *
        static_cast<size_t>(p.channels) * static_cast<size_t>(p.bytesPerChannel);
}

size_t PlaneBytes(PixelFormat format, int plane, int width, int height,
                  size_t stride)
{
    const FormatAttrs* attrs = Lookup(format);
    if (attrs == nullptr || plane < 0 || plane >= attrs->planeCount ||
        width <= 0 || height <= 0)
        return 0;

    const PlaneAttrs& p = attrs->planes[plane];
    const size_t tight = PlaneStride(format, plane, width);
    const size_t rowStride = stride != 0 ? stride : tight;
    if (rowStride < tight)
        return 0;   // a stride narrower than the row cannot be right
    return rowStride * static_cast<size_t>(PlaneHeight(p, height));
}

size_t TotalBytes(PixelFormat format, int width, int height)
{
    const FormatAttrs* attrs = Lookup(format);
    if (attrs == nullptr || width <= 0 || height <= 0)
        return 0;
    size_t total = 0;
    for (int i = 0; i < attrs->planeCount; ++i)
        total += PlaneBytes(format, i, width, height);
    return total;
}

const char* FormatName(PixelFormat format)
{
    switch (format)
    {
    case PixelFormat::RGBA8:   return "rgba8";
    case PixelFormat::RGB8:    return "rgb8";
    case PixelFormat::BGRA8:   return "bgra8";
    case PixelFormat::BGR8:    return "bgr8";
    case PixelFormat::GRAY8:   return "gray8";
    case PixelFormat::GRAY16:  return "gray16";
    case PixelFormat::NV12:    return "nv12";
    case PixelFormat::NV21:    return "nv21";
    case PixelFormat::I420:    return "i420";
    case PixelFormat::YUY2:    return "yuy2";
    case PixelFormat::P010:    return "p010";
    case PixelFormat::RGB10LE: return "rgb10le";
    default:                   return "unknown";
    }
}

} // namespace ImageGL
