/*
        Compositor row-bitset bit scan in assembly:
          - rows_ctz64 : index of the lowest set bit of a word (bsf on x86-64, rbit + clz on arm64, the compiler's
                         count of trailing zeros on the rest)

        Included by compositor.c in the place the body was written, among the row bitset's helpers (struct
        compositor_rows and what reads and sets its words).
*/
#ifndef MOONWATER_CANVAS_COMPOSITOR_ASM_H
#define MOONWATER_CANVAS_COMPOSITOR_ASM_H

static inline INLINE CONST unsigned int rows_ctz64(unsigned long long w)
{
#if defined(__x86_64__)
        unsigned long long r;
        __asm__("bsfq %1, %0" : "=r"(r) : "r"(w));
        return (unsigned int)r;
#elif defined(__aarch64__)
        unsigned long long r;
        __asm__("rbit %0, %1\n\tclz %0, %0" : "=r"(r) : "r"(w));
        return (unsigned int)r;
#else
        return (unsigned int)__builtin_ctzll(w);
#endif
}

#endif /* MOONWATER_CANVAS_COMPOSITOR_ASM_H */
