/*
        The assembly of src/sh/zstd.c, which includes this file at the spot the
        lines below stood and keeps only C:
          - ZSTD_PAUSE : the instruction the block writer spends between two
                         loads of the ring's head before it goes to sleep on
                         it (pause on x86-64, yield on arm64, a compiler
                         barrier on any other machine)
*/
#ifndef MOONWATER_SH_ZSTD_ASM_C
#define MOONWATER_SH_ZSTD_ASM_C

#if X64
#define ZSTD_PAUSE() __asm__ volatile("pause" ::: "memory")
#elif ARM64
#define ZSTD_PAUSE() __asm__ volatile("yield" ::: "memory")
#else
#define ZSTD_PAUSE() __asm__ volatile("" ::: "memory")
#endif

#endif /* MOONWATER_SH_ZSTD_ASM_C */
