// The only translation unit that compiles the vendored licchk header.
//
// It is deliberately C, not C++. licchk is upstream C code written for GCC (it
// spells "static __inline__" and relies on C's implicit void* conversions); the
// plugin itself is C++17, so pulling the header into a .cpp would force edits to
// third_party/. Compiling it as C keeps third_party/licchk byte-identical to
// upstream - MSVC only needs __inline__ aliased to inline, which CMake passes as
// a command-line define for this one file (see CMakeLists.txt).

#include "licchk.h"

#include "licchk_bridge.h"

int ImageGlLicchkVerify(char* license)
{
    return licchk(license);
}
