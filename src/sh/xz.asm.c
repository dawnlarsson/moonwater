/*
        The assembly of src/sh/xz.c, which includes this file at the spot the
        lines below stood and keeps only C:
          - XZ_PIPE_PAUSE : the instruction a thread that waits on the other
                            side of the match finder's ring spends between two
                            loads of its counter (pause on x86-64, yield on
                            arm64, a compiler barrier on any other machine)
*/
#ifndef MOONWATER_SH_XZ_ASM_C
#define MOONWATER_SH_XZ_ASM_C

#if X64
#define XZ_PIPE_PAUSE() __asm__ volatile("pause" ::: "memory")
#elif ARM64
#define XZ_PIPE_PAUSE() __asm__ volatile("yield" ::: "memory")
#else
#define XZ_PIPE_PAUSE() __asm__ volatile("" ::: "memory")
#endif

#endif /* MOONWATER_SH_XZ_ASM_C */
