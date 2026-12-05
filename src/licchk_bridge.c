// The only translation unit that compiles the licchk header.
//
// It is deliberately C, not C++. licchk is upstream C code written for GCC (it
// spells "static __inline__" and relies on C's implicit void* conversions); the
// plugin itself is C++17, so pulling the header into a .cpp would force edits to
// third_party/. Compiling it as C leaves the submodule untouched - MSVC only
// needs __inline__ aliased to inline, which CMake passes as a command-line
// define for this one file (see CMakeLists.txt).
//
// The header resolved here is the generated one under the build tree: upstream
// licchk.h with license/licchk_key.inc spliced in, so the plugin's license magic
// and public key stay out of the submodule.

#include "licchk.h"

#include "licchk_bridge.h"

int ImageGlLicchkVerify(char* license)
{
    return licchk(license);
}
