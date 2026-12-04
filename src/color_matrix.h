#ifndef IMAGEGL_COLOR_MATRIX_H
#define IMAGEGL_COLOR_MATRIX_H

// ============================================================================
// YUV <-> RGB color matrix selection.
//
// The standard used by every YUV <-> RGB conversion (GPU shader uniforms) is
// resolved once per process from, in priority order:
//
//   1. Environment variable  IMAGE_YUV_COLOR_MATRIX   (bt601 | bt709 | bt2020)
//   2. Config file           imageConfig.txt          (yuvColorMatrix=bt709)
//   3. Default               BT.601 limited range
//
// This mirrors the behaviour the plugin inherited from ImageViewLib, so output
// stays bit-identical for existing users. It is transitional: once the host can
// carry per-request colour attributes, the matrix will come from the request
// and these global lookups go away (see doc/plugin-format-decoupling-plan.md).
// ============================================================================

#include <cctype>
#include <cstdlib>
#include <fstream>
#include <string>

namespace ImageGL
{

enum YuvColorMatrix
{
    YUV_MATRIX_BT601 = 0,
    YUV_MATRIX_BT709,
    YUV_MATRIX_BT2020,
    YUV_MATRIX_MAX
};

#define IMAGE_YUV_MATRIX_ENV "IMAGE_YUV_COLOR_MATRIX"
#define IMAGE_YUV_MATRIX_CONFIG_FILE "imageConfig.txt"
#define IMAGE_YUV_MATRIX_CONFIG_KEY "yuvcolormatrix"

/** @brief Parse "bt601"/"bt709"/"bt2020" (case-insensitive) or "0"/"1"/"2".
 *  @return matrix index, or -1 when the value is not recognized. */
inline int ParseYuvColorMatrix(const std::string& text)
{
    std::string v;
    for (size_t i = 0; i < text.size(); i++)
        v += static_cast<char>(std::tolower(static_cast<unsigned char>(text[i])));
    // trim surrounding whitespace
    const size_t b = v.find_first_not_of(" \t\r\n");
    const size_t e = v.find_last_not_of(" \t\r\n");
    v = (b == std::string::npos) ? "" : v.substr(b, e - b + 1);

    if (v == "bt601" || v == "0") return YUV_MATRIX_BT601;
    if (v == "bt709" || v == "1") return YUV_MATRIX_BT709;
    if (v == "bt2020" || v == "2") return YUV_MATRIX_BT2020;
    return -1;
}

/** @brief Resolve the colour matrix for YUV <-> RGB conversions (once). */
inline int GetYuvColorMatrix(void)
{
    static const int resolved = []() -> int {
        const char* env = std::getenv(IMAGE_YUV_MATRIX_ENV);
        if (env != nullptr)
        {
            const int m = ParseYuvColorMatrix(env);
            if (m >= 0)
                return m;
        }
        std::ifstream file(IMAGE_YUV_MATRIX_CONFIG_FILE);
        if (file.is_open())
        {
            std::string line;
            while (std::getline(file, line))
            {
                const size_t eq = line.find('=');
                if (eq == std::string::npos)
                    continue;
                std::string key = line.substr(0, eq);
                for (size_t i = 0; i < key.size(); i++)
                    key[i] = static_cast<char>(
                        std::tolower(static_cast<unsigned char>(key[i])));
                if (key == IMAGE_YUV_MATRIX_CONFIG_KEY)
                {
                    const int m = ParseYuvColorMatrix(line.substr(eq + 1));
                    if (m >= 0)
                        return m;
                }
            }
        }
        return YUV_MATRIX_BT601;
    }();
    return resolved;
}

} // namespace ImageGL

#endif // IMAGEGL_COLOR_MATRIX_H
