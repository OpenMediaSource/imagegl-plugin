#include "license_check.h"

#ifndef IMAGEGL_LICENSE_ENFORCE
#define IMAGEGL_LICENSE_ENFORCE 1
#endif

#if IMAGEGL_LICENSE_ENFORCE

// The vendored licchk header is C and is compiled by licchk_bridge.c, so this
// file only sees the plain C entry point (no 95 KB of RSA code here).
#include "licchk_bridge.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ImageGL
{

namespace
{

    // The product tag a license has to carry. A license signed for something
    // else would verify cryptographically but must not unlock this plugin.
    const char* const kProductTag = "product=imagegl-plugin";
    const char* const kLicenseFileName = "imagegl_plugin.lic";

    std::mutex g_mutex;
    int g_state = -1; // -1 = not checked yet, 0 = invalid, 1 = valid
    std::string g_lastError;

    std::string ModuleDirectory(void)
    {
#ifdef _WIN32
        HMODULE module = nullptr;
        if (!GetModuleHandleExA(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCSTR>(&LicenseIsValid), &module))
            return std::string();

        char path[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameA(module, path, MAX_PATH);
        if (length == 0 || length == MAX_PATH)
            return std::string();
        std::string full(path, length);
        const size_t slash = full.find_last_of("\\/");
        return slash == std::string::npos ? full : full.substr(0, slash + 1);
#else
        return std::string();
#endif
    }

    bool ReadFile(const std::string& path, std::string& out)
    {
        FILE* file = std::fopen(path.c_str(), "rb");
        if (file == nullptr)
            return false;
        char buffer[4096];
        size_t read = 0;
        while ((read = std::fread(buffer, 1, sizeof(buffer), file)) > 0)
            out.append(buffer, read);
        std::fclose(file);
        return true;
    }

    // Where the license is expected: an explicit override first, otherwise next
    // to the DLL, so a portable package can simply carry the file alongside it.
    std::string LicensePath(void)
    {
        const char* override = std::getenv("IMAGEGL_LICENSE_FILE");
        if (override != nullptr && override[0] != '\0')
            return std::string(override);
        return ModuleDirectory() + kLicenseFileName;
    }

    bool Verify(void)
    {
        const std::string path = LicensePath();

        std::string text;
        if (path.empty() || !ReadFile(path, text))
        {
            g_lastError = "license file not found: " +
                (path.empty() ? std::string(kLicenseFileName) : path) +
                " (place it next to the plugin DLL or set IMAGEGL_LICENSE_FILE)";
            return false;
        }

        // ImageGlLicchkVerify() takes a mutable buffer, verifies the trailing
        // signature and strips it in place, leaving the payload as a C string.
        std::vector<char> buffer(text.begin(), text.end());
        buffer.push_back('\0');
        if (ImageGlLicchkVerify(buffer.data()) != 1)
        {
            g_lastError = "license signature is not valid: " + path;
            return false;
        }

        const std::string payload(buffer.data());
        if (payload.find(kProductTag) == std::string::npos)
        {
            g_lastError = std::string("license was not issued for ") +
                kProductTag + ": " + path;
            return false;
        }

        g_lastError.clear();
        return true;
    }

} // namespace

bool LicenseIsValid(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    if (g_state < 0)
    {
        g_state = Verify() ? 1 : 0;
        if (g_state == 0)
        {
            // Written once so a failed gate is visible even when the host does
            // not surface the per-call error text.
            std::fprintf(stderr, "imagegl_plugin: %s\n", g_lastError.c_str());
        }
    }
    return g_state == 1;
}

const char* LicenseLastError(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_lastError.c_str();
}

} // namespace ImageGL

#else // IMAGEGL_LICENSE_ENFORCE

namespace ImageGL
{

bool LicenseIsValid(void)
{
    return true;
}

const char* LicenseLastError(void)
{
    return "";
}

} // namespace ImageGL

#endif // IMAGEGL_LICENSE_ENFORCE
