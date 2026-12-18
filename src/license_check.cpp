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
#include <ctime>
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
#elif defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#endif

namespace ImageGL
{

namespace
{

    // The product tag a license has to carry. A license signed for something
    // else would verify cryptographically but must not unlock this plugin.
    const char* const kProductTag = "imagegl-plugin";
    const char* const kLicenseFileName = "imagegl_plugin.lic";

    std::mutex g_mutex;
    int g_state = -1; // -1 = not checked yet, 0 = invalid, 1 = valid
    long long g_checkedDay = -1; // local day number of the verification above
    std::string g_lastError;

    std::string ModuleDirectory(void)
    {
#ifdef _WIN32
        HMODULE module = nullptr;
        if (!GetModuleHandleExA(
                GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                    GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                reinterpret_cast<LPCSTR>(&ModuleDirectory), &module))
            return std::string();

        char path[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameA(module, path, MAX_PATH);
        if (length == 0 || length == MAX_PATH)
            return std::string();
        std::string full(path, length);
        const size_t slash = full.find_last_of("\\/");
        return slash == std::string::npos ? full : full.substr(0, slash + 1);
#elif defined(__unix__) || defined(__APPLE__)
        // Linux sandboxes inherit an arbitrary working directory, so the
        // license lookup has to resolve the shared object's own location.
        Dl_info info = {};
        if (dladdr(static_cast<const void*>(&g_mutex), &info) == 0 ||
            info.dli_fname == nullptr || info.dli_fname[0] == '\0')
            return std::string();
        const std::string full(info.dli_fname);
        const size_t slash = full.find_last_of("/\\");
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
    // to the plugin shared library, so a portable package can simply carry the
    // file alongside it.
    std::string LicensePath(void)
    {
        const char* override = std::getenv("IMAGEGL_LICENSE_FILE");
        if (override != nullptr && override[0] != '\0')
            return std::string(override);
        return ModuleDirectory() + kLicenseFileName;
    }

    // The verified payload is the signed text with the magic header and the
    // signature already stripped: "key=value" lines, one per line.
    struct LicenseFields
    {
        bool hasProduct = false;
        bool hasType = false;
        bool hasExpires = false;
        std::string product;
        std::string type;
        std::string expires;
        std::string licensee;
    };

    std::string Trim(const std::string& text)
    {
        size_t begin = 0;
        size_t end = text.size();
        // '\r' is trimmed too: a license written with CRLF must parse the same
        // as one written with LF.
        while (begin < end &&
            (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r'))
            ++begin;
        while (end > begin &&
            (text[end - 1] == ' ' || text[end - 1] == '\t' ||
                text[end - 1] == '\r'))
            --end;
        return text.substr(begin, end - begin);
    }

    LicenseFields ParseFields(const char* payload)
    {
        LicenseFields fields;
        const std::string text = payload != nullptr ? payload : std::string();
        size_t position = 0;
        while (position <= text.size())
        {
            size_t newline = text.find('\n', position);
            if (newline == std::string::npos)
                newline = text.size();
            const std::string line = Trim(text.substr(position, newline - position));
            const size_t equals = line.find('=');
            if (equals != std::string::npos && equals > 0)
            {
                const std::string key = Trim(line.substr(0, equals));
                const std::string value = Trim(line.substr(equals + 1));
                if (key == "product")
                {
                    fields.hasProduct = true;
                    fields.product = value;
                }
                else if (key == "type")
                {
                    fields.hasType = true;
                    fields.type = value;
                }
                else if (key == "expires")
                {
                    fields.hasExpires = true;
                    fields.expires = value;
                }
                else if (key == "licensee")
                {
                    fields.licensee = value;
                }
            }
            if (newline == text.size())
                break;
            position = newline + 1;
        }
        return fields;
    }

    // Days since 1970-01-01 for a proleptic Gregorian date (Howard Hinnant's
    // days_from_civil), so expiry can be compared without dragging in <chrono>
    // calendar support that older MSVC toolchains lack.
    long long DaysFromCivil(int year, int month, int day)
    {
        year -= month <= 2 ? 1 : 0;
        const long long era = (year >= 0 ? year : year - 399) / 400;
        const unsigned yearOfEra = static_cast<unsigned>(year - era * 400);
        const unsigned dayOfYear =
            (153u * static_cast<unsigned>(month + (month > 2 ? -3 : 9)) + 2u) / 5u +
            static_cast<unsigned>(day) - 1u;
        const unsigned dayOfEra = yearOfEra * 365u + yearOfEra / 4u -
            yearOfEra / 100u + dayOfYear;
        return era * 146097 + static_cast<long long>(dayOfEra) - 719468;
    }

    bool ParseIsoDate(const std::string& text, long long& days)
    {
        int year = 0;
        int month = 0;
        int day = 0;
        char tail = 0;
        if (std::sscanf(text.c_str(), "%d-%d-%d%c", &year, &month, &day, &tail) != 3)
            return false;
        // Only the shape is validated, not month lengths: "2027-02-31" is a
        // typo worth rejecting, but 31 is the only bound needed to keep the
        // civil-date conversion in range.
        if (year < 1970 || year > 9999 || month < 1 || month > 12 ||
            day < 1 || day > 31)
            return false;
        days = DaysFromCivil(year, month, day);
        return true;
    }

    long long LocalToday(void)
    {
        const std::time_t now = std::time(nullptr);
        std::tm local = {};
#ifdef _WIN32
        localtime_s(&local, &now);
#else
        localtime_r(&now, &local);
#endif
        return DaysFromCivil(local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
    }

    bool Verify(void)
    {
        const std::string path = LicensePath();

        std::string text;
        if (path.empty() || !ReadFile(path, text))
        {
            g_lastError = "license file not found: " +
                (path.empty() ? std::string(kLicenseFileName) : path) +
                " (place it next to the plugin or set IMAGEGL_LICENSE_FILE)";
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

        const LicenseFields fields = ParseFields(buffer.data());
        if (!fields.hasProduct || fields.product != kProductTag)
        {
            g_lastError = std::string("license was not issued for product=") +
                kProductTag +
                (fields.hasProduct ? ": found product=" + fields.product
                                   : ": no product field") +
                " (" + path + ")";
            return false;
        }

        // The license type is explicit and signed, so a typo in the payload
        // can never silently turn a term license into a perpetual one.
        if (fields.type == "perpetual")
        {
            if (fields.hasExpires)
            {
                g_lastError = "perpetual license must not carry expires=: " + path;
                return false;
            }
        }
        else if (fields.type == "term")
        {
            if (!fields.hasExpires)
            {
                g_lastError = "term license requires expires=: " + path;
                return false;
            }
            long long expiry = 0;
            if (!ParseIsoDate(fields.expires, expiry))
            {
                // A garbled expiry must not silently become a perpetual one.
                g_lastError = "license has a malformed expires= value \"" +
                    fields.expires + "\": " + path;
                return false;
            }
            if (expiry < LocalToday())
            {
                g_lastError = "license expired on " + fields.expires + ": " + path;
                return false;
            }
        }
        else
        {
            g_lastError = "license type must be \"perpetual\" or \"term\"" +
                std::string(fields.hasType
                    ? ": found \"" + fields.type + "\""
                    : ": field missing") +
                ": " + path;
            return false;
        }

        g_lastError.clear();
        return true;
    }

} // namespace

bool LicenseIsValid(void)
{
    std::lock_guard<std::mutex> lock(g_mutex);
    const long long today = LocalToday();
    // A valid result is re-verified when the local date rolls over, so a
    // long-running host cannot keep using a license past its expiry day.
    if (g_state < 0 || (g_state == 1 && g_checkedDay != today))
    {
        g_state = Verify() ? 1 : 0;
        g_checkedDay = today;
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
