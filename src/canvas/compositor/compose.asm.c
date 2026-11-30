/*
        Client-picture pixel swizzle in assembly:
          - canvas_ext_abgr_to_argb : the red and blue of a 32-bit ABGR8888 or XBGR8888 word swapped into ARGB order
                                      in two instructions (bswap and ror on x86-64, rev and ror on arm64)

        x86-64 and arm64 only: the other architectures keep the shifts and masks that canvas_ext_pixel_argb has in C
        (compose.c), which is also where this is included, just above it.
*/
#ifndef MOONWATER_CANVAS_COMPOSE_ASM_H
#define MOONWATER_CANVAS_COMPOSE_ASM_H

#if defined(__x86_64__)
static inline INLINE CONST unsigned int canvas_ext_abgr_to_argb(unsigned int v)
{
        __asm__("bswap %0\n\tror $8, %0" : "+r"(v));
        return v;
}
#elif defined(__aarch64__)
static inline INLINE CONST unsigned int canvas_ext_abgr_to_argb(unsigned int v)
{
        __asm__("rev %w0, %w0\n\tror %w0, %w0, #8" : "+r"(v));
        return v;
}
#endif

#endif /* MOONWATER_CANVAS_COMPOSE_ASM_H */
