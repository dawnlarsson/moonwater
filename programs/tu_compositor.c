#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC optimize("Os")
#endif
#include "tu_common.h"
#include "../src/moonwater/spark.c"
#define AUDIO_WIRE_ASM_NO_IMPL
#define CANVAS_ABI_ONLY
#include "../src/canvas/canvas.c"
#include "../src/canvas/window.c"
#include "../src/sh/registry.c"
#include "../src/audio/control.c"
#include "../src/canvas/font.c"
#include "../src/canvas/compositor.c"
#define UI_SHARED_ONLY
#include "../src/canvas/ui/ui.c"
#undef UI_SHARED_ONLY
#if MOONWATER_UI_ANY
#include "../src/canvas/ui/ui.c"
#endif
#include "../src/canvas/ui/taskbar.c"
#include "../src/canvas/ui/icons.c"
