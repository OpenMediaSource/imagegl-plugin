#ifndef IMAGEGL_LICCHK_BRIDGE_H
#define IMAGEGL_LICCHK_BRIDGE_H

#ifdef __cplusplus
extern "C" {
#endif

// Thin C shim over the vendored licchk single-header library. Returns 1 when the
// license verifies, 0 otherwise; on success the trailing signature is stripped
// from the buffer in place, leaving the signed payload as a C string.
int ImageGlLicchkVerify(char* license);

#ifdef __cplusplus
}
#endif

#endif // IMAGEGL_LICCHK_BRIDGE_H
