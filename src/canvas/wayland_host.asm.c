/*
        The direct pointer path's lock spin in assembly:
          - COMPOSITOR_WL_SPIN : one spin of a thread waiting on compositor_wl_direct.lock (pause on x86-64, yield
                                 on arm64, a bare compiler barrier on the rest)

        Included by wayland_host.c where the direct path's state begins, so the loop's hold and the reader's try
        (compositor_wl_direct_hold, compositor_wl_direct_try) spin with it.
*/
#ifndef MOONWATER_CANVAS_WAYLAND_HOST_ASM_H
#define MOONWATER_CANVAS_WAYLAND_HOST_ASM_H

#if defined(__x86_64__)
#define COMPOSITOR_WL_SPIN() __asm__ volatile("pause" ::: "memory")
#elif defined(__aarch64__)
#define COMPOSITOR_WL_SPIN() __asm__ volatile("yield" ::: "memory")
#else
#define COMPOSITOR_WL_SPIN() __asm__ volatile("" ::: "memory")
#endif

#endif /* MOONWATER_CANVAS_WAYLAND_HOST_ASM_H */
