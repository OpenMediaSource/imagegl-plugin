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
// What the module verifies, in order:
//   1. the signature (licchk / 4096-bit RSA);
//   2. the payload carries exactly "product=imagegl-plugin";
//   3. the payload carries "type=perpetual" (no expires= allowed) or
//      "type=term" (a valid "expires=YYYY-MM-DD" is then required and must
//      not have passed). Anything else - missing, unknown or malformed -
//      is rejected outright, never downgraded to perpetual.
//
// The result is cached per process and re-verified when the local date rolls
// over, so a long-running host cannot outlive an expiry. Every INVOKE consults
// it. Build with -DIMAGEGL_LICENSE_ENFORCE=OFF to compile the gate out
// (development builds), in which case both functions report a valid license.
// ============================================================================

namespace ImageGL
{

/// True when a valid license has been found and verified.
bool LicenseIsValid(void);

/// Why the last license check failed; empty when it succeeded.
const char* LicenseLastError(void);

} // namespace ImageGL

#endif // IMAGEGL_LICENSE_CHECK_H
