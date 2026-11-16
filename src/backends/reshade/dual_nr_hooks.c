#include "dual_nr_hook_symbols.h"
// Compile the existing pinned source with private symbols, not another DLL.
#include "../../../third_party/reshade/deps/minhook/src/buffer.c"
#include "../../../third_party/reshade/deps/minhook/src/hook.c"
#include "../../../third_party/reshade/deps/minhook/src/trampoline.c"
#include "../../../third_party/reshade/deps/minhook/src/hde/hde64.c"
