#ifndef IMAGEGL_LICENSE_CHECK_H
#define IMAGEGL_LICENSE_CHECK_H

// ============================================================================
// Runtime license gate for the imagegl plugin.
//
// The license is a small text file signed with licchk (see
// third_party/licchk): the plugin only carries the 4096-bit RSA *public* key,
// so it can verify a license but cannot mint one. The private key stays with
// whoever issues licenses and is deliberately not part of this repository.
//
// The check runs once per process and is cached; every INVOKE consults it.
// Build with -DIMAGEGL_LICENSE_ENFORCE=OFF to compile the gate out (development
// builds), in which case both functions report a valid license.
// ============================================================================

namespace ImageGL
{

/// True when a valid license has been found and verified.
bool LicenseIsValid(void);

/// Why the last license check failed; empty when it succeeded.
const char* LicenseLastError(void);

} // namespace ImageGL

#endif // IMAGEGL_LICENSE_CHECK_H
