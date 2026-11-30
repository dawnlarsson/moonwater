/*
        The cursor plane's lock spin in assembly:
          - compositor_cursor_yield : the arm64 yield hint a thread spins with while another holds the lock word of the
                                      cursor plane's state (compositor_cursor_async.lock)

        arm64 only: x86-64 spins with the compiler's pause (__builtin_ia32_pause) and the rest with nothing, both in
        compositor_cursor_lock_take (kms.c), which is where this is included, just above it.
*/
#ifndef MOONWATER_CANVAS_KMS_ASM_H
#define MOONWATER_CANVAS_KMS_ASM_H

#if defined(__aarch64__)
static inline INLINE void compositor_cursor_yield(void)
{
        __asm__ __volatile__("yield");
}
#endif

#endif /* MOONWATER_CANVAS_KMS_ASM_H */
