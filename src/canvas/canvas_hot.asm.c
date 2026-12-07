/*
        Moonwater pure-assembly 3-ISA hardware-floor hot kernels for Chrome (Wayland
        video/WebGL/popups/input) and Steam/Proton (Vulkan/DXVK swapchains, GPU scaling,
        audio mixing):

          1.  wl_gather_lut_u32               : DDA 2-division Wayland scaling LUT
          2.  wl_gather_row_u32               : AVX2 vpgatherdd / 4x unrolled pixel gather
          3.  gpu_scale_lut_u32               : SIMD 24.40 fixed-point scaling LUT
          4.  canvas_over_weighted_u32_row    : premultiplied masked source-over (exact /255)
          5.  canvas_swizzle_over_u32_row     : fused RB-swizzle + premultiplied source-over
          6.  canvas_swizzle_copy_out_u32_row : streaming RB-swizzle copy-out (movntdq / stnp)
          7.  wl_rect_sub                     : Wayland damage rect subtraction (0..4 strips)
          8.  wl_surface_hits_rects           : Wayland input region hit-test
          9.  gpu_va_range_find               : GPU virtual address range lookup
          10. audio_gain_ramp_f32             : SIMD gain ramp + peak meter + mix/write
          11. audio_mono_mix_f32              : SIMD stereo-to-mono downmix + [-1, 1] clamp

        Pure ARM64 NEON, X86-64 SSE2/AVX2 (SysV ELF / Mach-O / Windows x64 COFF), and
        RISCV64 (RV64IMAFD) assembly. Zero C function bodies, freestanding (-nostdinc) safe.

        Multi-TU usage:
          - Default (no macro): declares prototypes AND emits assembly once per TU.
          - Define CANVAS_HOT_ASM_NO_IMPL before including to get declarations only.
          - Define CANVAS_HOT_ASM_IMPLEMENTATION in one TU to force emitting assembly even
            if CANVAS_HOT_ASM_NO_IMPL was previously defined.
*/
#ifndef CANVAS_HOT_H
#define CANVAS_HOT_H

#ifndef STANDARD_MODERN_C
#include <stdint.h>
#include <stddef.h>
#endif

void wl_gather_lut_u32(unsigned int *dst, long ox, long sw, long tw, long max_idx, long n);
void wl_gather_row_u32(unsigned int *dst, const unsigned int *src, const unsigned int *cols, long n);
void gpu_scale_lut_u32(unsigned int *dst, unsigned long fx, unsigned long step, unsigned int count, unsigned int max_idx, unsigned int lead);
void canvas_over_weighted_u32_row(unsigned int *dst, const unsigned int *src, const unsigned char *mask, unsigned long n);
void canvas_swizzle_over_u32_row(unsigned int *dst, const unsigned int *src, unsigned long n);
void canvas_swizzle_copy_out_u32_row(unsigned int *dst, const unsigned int *src, unsigned long n);
long wl_rect_sub(const long b[4], const long sub[4], long out[16]);
int  wl_surface_hits_rects(const long *rects, long count, long px, long py);
long gpu_va_range_find(const unsigned long *va, const unsigned long *bytes, unsigned long count, unsigned long target);
void audio_gain_ramp_f32(float *dst, const float *x, long n, float *now, float target, float slope, float *peak, int add);
void audio_mono_mix_f32(float *dst, const float *left, const float *right, unsigned long frames);

#endif /* CANVAS_HOT_H */

#if (!defined(CANVAS_HOT_ASM_NO_IMPL) || defined(CANVAS_HOT_ASM_IMPLEMENTATION)) && !defined(CANVAS_HOT_ASM_EMITTED)
#define CANVAS_HOT_ASM_EMITTED 1

/*
        Shared assembly vocabulary for /lib modules (x86-64, arm64, and riscv64; zero C function bodies).

        Matches lib/platform.c's exact macros (Mach-O arm64, ELF x86-64/arm64/riscv64, COFF x86-64/arm64) so /lib
        modules can be compiled standalone or included in the same translation unit as lib/platform.c.
*/
#ifndef LIB_ASM_H
#define LIB_ASM_H

#ifndef STRING_OF
#define STRING_OF_(x) #x
#define STRING_OF(x) STRING_OF_(x)
#endif

#if !defined(ARM64) && !defined(X64) && !defined(RISCV64)
#if defined(__aarch64__) || defined(_M_ARM64)
#define ARM64 1
#elif defined(__x86_64__) || defined(_M_X64)
#define X64 1
#elif defined(__riscv) && (__riscv_xlen == 64)
#define RISCV64 1
#else
#error "lib/asm.h: x86-64, arm64, and riscv64 only"
#endif
#endif

#if !defined(MACHO) && !defined(COFF) && !defined(ELF)
#if defined(__APPLE__)
#define MACHO 1
#elif defined(_WIN32)
#define COFF 1
#else
#define ELF 1
#endif
#endif

#ifndef SYM
#if MACHO
#define SYM(name) "_" #name
#define PRIVATE(name) "l_" #name
#else
#define SYM(name) #name
#define PRIVATE(name) ".L" #name
#endif
#endif

#ifndef FUNC
#if MACHO
#define TEXT ".text\n"
#define CONSTANTS ".section __TEXT,__const\n"
#define DATA ".data\n"
#define BSS ".section __DATA,__bss\n"
#define FUNC(name) ".globl " SYM(name) "\n.p2align 4\n" SYM(name) ":\n"
#define LOCAL(name) ".p2align 4\n" SYM(name) ":\n"
#define END(name) ""
#elif COFF
#define TEXT ".text\n"
#define CONSTANTS ".section .rdata,\"dr\"\n"
#define DATA ".data\n"
#define BSS ".bss\n"
#define ROUTINE(name) ".section .text,\"xr\",discard," SYM(name) "\n"
#define FUNC(name) ROUTINE(name) ".globl " SYM(name) "\n.def " SYM(name) "\n.scl 2\n.type 32\n.endef\n.p2align 4\n" SYM(name) ":\n"
#define LOCAL(name) ROUTINE(name) ".def " SYM(name) "\n.scl 3\n.type 32\n.endef\n.p2align 4\n" SYM(name) ":\n"
#define END(name) ""
#else
#if ARM64
#define FUNCTION_TYPE "%function"
#else
#define FUNCTION_TYPE "@function"
#endif
#define TEXT ".text\n"
#define CONSTANTS ".section .rodata\n"
#define DATA ".data\n"
#define BSS ".bss\n"
#define ROUTINE(name) ".section .text." SYM(name) ",\"ax\"\n"
#define FUNC(name) ROUTINE(name) ".globl " SYM(name) "\n.type " SYM(name) ", " FUNCTION_TYPE "\n.p2align 4\n" SYM(name) ":\n"
#define LOCAL(name) ROUTINE(name) ".type " SYM(name) ", " FUNCTION_TYPE "\n.p2align 4\n" SYM(name) ":\n"
#define END(name) ".size " SYM(name) ", .-" SYM(name) "\n"
#endif
#endif

#ifndef LABEL
#define LABEL(symbol) symbol ":\n"
#endif

#if X64 && !defined(INTEL)
#define INTEL ".intel_syntax noprefix\n"
#define ATT ".att_syntax prefix\n"
#define CALL(name) "call " SYM(name) "\n"
#define ADDRESS(reg, symbol) "lea " reg ", [rip + " symbol "]\n"
#endif

#if ARM64 && !defined(CALL)
#define CALL(name) "bl " SYM(name) "\n"
#if MACHO
#define ADDRESS(reg, symbol) "adrp " reg ", " symbol "@PAGE\nadd " reg ", " reg ", " symbol "@PAGEOFF\n"
#else
#define ADDRESS(reg, symbol) "adrp " reg ", " symbol "\nadd " reg ", " reg ", :lo12:" symbol "\n"
#endif
#endif

#if RISCV64 && !defined(CALL)
#define CALL(name) "call " SYM(name) "\n"
#endif

/* Unified x86-64 <=4-arg ABI register aliases (Win64 COFF vs SysV ELF/Mach-O) */
#if X64 && !defined(X64_ARG0)
#if COFF
#define X64_ARG0  "rcx"
#define X64_ARG1  "rdx"
#define X64_ARG2  "r8"
#define X64_ARG3  "r9"
#define X64_ARG0D "ecx"
#define X64_ARG1D "edx"
#define X64_ARG2D "r8d"
#define X64_ARG3D "r9d"
#else
#define X64_ARG0  "rdi"
#define X64_ARG1  "rsi"
#define X64_ARG2  "rdx"
#define X64_ARG3  "rcx"
#define X64_ARG0D "edi"
#define X64_ARG1D "esi"
#define X64_ARG2D "edx"
#define X64_ARG3D "ecx"
#endif
#endif

/* Zero-.rodata inline 32-bit float constant loaders (Intel syntax on X64; expands macro args) */
#if ARM64 && !defined(ARM64_F32)
#define ARM64_F32(sreg, wtmp, hi16, lo16) \
        "movz " STRING_OF(wtmp) ", #" STRING_OF(lo16) "\n movk " STRING_OF(wtmp) ", #" STRING_OF(hi16) ", lsl #16\n fmov " STRING_OF(sreg) ", " STRING_OF(wtmp) "\n "
#endif
#if X64 && !defined(X64_F32)
#define X64_F32(xreg, r32, imm32) \
        "mov " STRING_OF(r32) ", " STRING_OF(imm32) "\n movd " STRING_OF(xreg) ", " STRING_OF(r32) "\n "
#endif

/* ARM64 Linux ELF Branch Target Identification landing pad (NOP on pre-BTI cores) */
#if ARM64 && ELF
#define BTI_C "hint #34\n "
#else
#define BTI_C ""
#endif

/* Win64 COFF Structured Exception Handling (.pdata/.xdata) unwind directives */
#if COFF
#define SEH_PROC(name)          ".seh_proc " SYM(name) "\n"
#define SEH_ENDPROC             ".seh_endproc\n"
#define SEH_ENDPROLOGUE         ".seh_endprologue\n"
#define SEH_STACKALLOC(n)       ".seh_stackalloc " STRING_OF(n) "\n"
#if X64
#define SEH_PUSHREG(r)          ".seh_pushreg " STRING_OF(r) "\n"
#define SEH_SAVEREG(r, off)     ".seh_savereg " STRING_OF(r) ", " STRING_OF(off) "\n"   /* mov [rsp+off], r (no push) */
#define SEH_SAVEXMM(r, off)     ".seh_savexmm " STRING_OF(r) ", " STRING_OF(off) "\n"   /* movaps [rsp+off], xmm6..15 */
#define SEH_SETFRAME(r, off)    ".seh_setframe " STRING_OF(r) ", " STRING_OF(off) "\n"  /* lea r, [rsp+off] */
#elif ARM64
#define SEH_SAVE_REGP(r, off)   ".seh_save_regp " STRING_OF(r) ", " STRING_OF(off) "\n"
#define SEH_SAVE_REGP_X(r, off) ".seh_save_regp_x " STRING_OF(r) ", " STRING_OF(off) "\n"
#define SEH_SAVE_REG(r, off)    ".seh_save_reg " STRING_OF(r) ", " STRING_OF(off) "\n"     /* str x19..x30 */
#define SEH_SAVE_FREGP(r, off)  ".seh_save_fregp " STRING_OF(r) ", " STRING_OF(off) "\n"   /* stp d8..d15 */
#define SEH_SAVE_FPLR(off)      ".seh_save_fplr " STRING_OF(off) "\n"                      /* stp x29, x30, [sp, #off] */
#define SEH_SAVE_FPLR_X(off)    ".seh_save_fplr_x " STRING_OF(off) "\n"                    /* stp x29, x30, [sp, #-off]! */
#define SEH_EPILOG_START        ".seh_startepilogue\n"
#define SEH_EPILOG_END          ".seh_endepilogue\n"
#endif
#else
#define SEH_PROC(name)          ""
#define SEH_ENDPROC             ""
#define SEH_ENDPROLOGUE         ""
#define SEH_STACKALLOC(n)       ""
#define SEH_PUSHREG(r)          ""
#define SEH_SAVEREG(r, off)     ""
#define SEH_SAVEXMM(r, off)     ""
#define SEH_SETFRAME(r, off)    ""
#define SEH_SAVE_REGP(r, off)   ""
#define SEH_SAVE_REGP_X(r, off) ""
#define SEH_SAVE_REG(r, off)    ""
#define SEH_SAVE_FREGP(r, off)  ""
#define SEH_SAVE_FPLR(off)      ""
#define SEH_SAVE_FPLR_X(off)    ""
#define SEH_EPILOG_START        ""
#define SEH_EPILOG_END          ""
#endif

#endif /* LIB_ASM_H */


/* ============================================================================
   ARM64 NEON IMPLEMENTATION
   ============================================================================ */
#if ARM64

__asm__(
        TEXT

        /* ---- 1. wl_gather_lut_u32(x0=dst, x1=ox, x2=sw, x3=tw, x4=max_idx, x5=n) ---- */
        FUNC(wl_gather_lut_u32)
        BTI_C
        "cmp x5, #0\n b.le 99f\n"
        "cmp x3, #0\n b.le 99f\n"
        "lsl x6, x3, #1\n"              /* x6 = den = 2 * tw (> 0) */
        "lsl x7, x1, #1\n"
        "add x7, x7, #1\n"
        "mul x7, x7, x2\n"              /* x7 = num = (ox * 2 + 1) * sw */
        "lsl x8, x2, #1\n"              /* x8 = step_num = 2 * sw */
        "cmp x2, #0\n b.lt 90f\n"
        "cmp x7, #0\n b.lt 90f\n"
        /* Fast DDA path: num >= 0 && sw >= 0 && den > 0 (2 divisions total) */
        "udiv x9, x7, x6\n"             /* x9 = q = num / den */
        "msub x10, x9, x6, x7\n"        /* x10 = r = num % den */
        "udiv x11, x8, x6\n"            /* x11 = step_q = (2*sw) / den */
        "msub x12, x11, x6, x8\n"       /* x12 = step_r = (2*sw) % den */
        /* 8-wide NEON SIMD DDA fast path when guaranteed 32-bit safe */
        "cmp x5, #8\n b.lt 10f\n"
        "lsr x13, x6, #30\n cbnz x13, 10f\n"
        "lsr x13, x4, #31\n cbnz x13, 10f\n"
        "lsr x13, x5, #30\n cbnz x13, 10f\n"
        "lsr x13, x11, #30\n cbnz x13, 10f\n"
        "add x13, x11, #1\n madd x13, x5, x13, x9\n lsr x13, x13, #31\n cbnz x13, 10f\n"
        /* Double (step_q, step_r) 3x -> (step8_q=x13, step8_r=x14) with 0 extra divisions */
        "lsl x13, x11, #1\n lsl x14, x12, #1\n subs x15, x14, x6\n csel x14, x15, x14, hs\n cinc x13, x13, hs\n"
        "lsl x13, x13, #1\n lsl x14, x14, #1\n subs x15, x14, x6\n csel x14, x15, x14, hs\n cinc x13, x13, hs\n"
        "lsl x13, x13, #1\n lsl x14, x14, #1\n subs x15, x14, x6\n csel x14, x15, x14, hs\n cinc x13, x13, hs\n"
        /* Seed 8 parallel DDA lanes: v0/v2 = q[0..7], v1/v3 = r[0..7] */
        "ins v0.s[0], w9\n ins v1.s[0], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v0.s[1], w9\n ins v1.s[1], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v0.s[2], w9\n ins v1.s[2], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v0.s[3], w9\n ins v1.s[3], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v2.s[0], w9\n ins v3.s[0], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v2.s[1], w9\n ins v3.s[1], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v2.s[2], w9\n ins v3.s[2], w10\n"
        "add x9, x9, x11\n add x10, x10, x12\n subs x15, x10, x6\n csel x10, x15, x10, hs\n cinc x9, x9, hs\n"
        "ins v2.s[3], w9\n ins v3.s[3], w10\n"
        "dup v4.4s, w13\n"              /* step8_q */
        "dup v5.4s, w14\n"              /* step8_r */
        "dup v6.4s, w6\n"               /* den */
        "dup v7.4s, w4\n"               /* max_idx */
        ".p2align 4\n"
        "20:\n"
        "umin v16.4s, v0.4s, v7.4s\n"
        "umin v17.4s, v2.4s, v7.4s\n"
        "stp q16, q17, [x0], #32\n"
        "add v1.4s, v1.4s, v5.4s\n"
        "add v3.4s, v3.4s, v5.4s\n"
        "cmhs v18.4s, v1.4s, v6.4s\n"
        "cmhs v19.4s, v3.4s, v6.4s\n"
        "add v0.4s, v0.4s, v4.4s\n"
        "add v2.4s, v2.4s, v4.4s\n"
        "and v20.16b, v18.16b, v6.16b\n"
        "and v21.16b, v19.16b, v6.16b\n"
        "sub v0.4s, v0.4s, v18.4s\n"
        "sub v2.4s, v2.4s, v19.4s\n"
        "sub v1.4s, v1.4s, v20.4s\n"
        "sub v3.4s, v3.4s, v21.4s\n"
        "sub x5, x5, #8\n"
        "cmp x5, #8\n b.ge 20b\n"
        "cbz x5, 99f\n"
        "umov w9, v0.s[0]\n"
        "umov w10, v1.s[0]\n"
        /* Scalar DDA loop (tail or >30-bit den/q) */
        ".p2align 4\n"
        "10:\n"
        "cmp x9, x4\n"
        "csel x13, x4, x9, gt\n"        /* v = min(q, max_idx) (q >= 0) */
        "str w13, [x0], #4\n"
        "add x9, x9, x11\n"             /* q += step_q */
        "add x10, x10, x12\n"           /* r += step_r */
        "subs x14, x10, x6\n"           /* t = r - den */
        "csel x10, x14, x10, hs\n"      /* if (r >= den) r = t */
        "cinc x9, x9, hs\n"             /* if (r >= den) q++ */
        "subs x5, x5, #1\n b.ne 10b\n"
        "ret\n"
        /* Slow path: exact signed truncating division per step */
        ".p2align 4\n"
        "90:\n"
        "sdiv x9, x7, x6\n"
        "cmp x9, #0\n"
        "csel x9, xzr, x9, lt\n"
        "cmp x9, x4\n"
        "csel x9, x4, x9, gt\n"
        "str w9, [x0], #4\n"
        "add x7, x7, x8\n"
        "subs x5, x5, #1\n b.ne 90b\n"
        "99: ret\n"
        END(wl_gather_lut_u32)

        /* ---- 2. wl_gather_row_u32(x0=dst, x1=src, x2=cols, x3=n) ---- */
        FUNC(wl_gather_row_u32)
        BTI_C
        "cmp x3, #0\n b.le 99f\n"
        "cmp x3, #4\n b.lt 20f\n"
        ".p2align 4\n"
        "10:\n"
        "ldp w4, w5, [x2]\n"
        "ldp w6, w7, [x2, #8]\n"
        "add x2, x2, #16\n"
        "ldr w8, [x1, x4, lsl #2]\n"
        "ldr w9, [x1, x5, lsl #2]\n"
        "ldr w10, [x1, x6, lsl #2]\n"
        "ldr w11, [x1, x7, lsl #2]\n"
        "bfi x8, x9, #32, #32\n"
        "bfi x10, x11, #32, #32\n"
        "stp x8, x10, [x0], #16\n"
        "sub x3, x3, #4\n"
        "cmp x3, #4\n b.ge 10b\n"
        "20:\n"
        "cbz x3, 99f\n"
        ".p2align 4\n"
        "21:\n"
        "ldr w4, [x2], #4\n"
        "ldr w8, [x1, x4, lsl #2]\n"
        "str w8, [x0], #4\n"
        "subs x3, x3, #1\n b.ne 21b\n"
        "99: ret\n"
        END(wl_gather_row_u32)

        /* ---- 3. gpu_scale_lut_u32(x0=dst, x1=fx, x2=step, w3=count, w4=max_idx, w5=lead) ---- */
        FUNC(gpu_scale_lut_u32)
        BTI_C
        "mov w3, w3\n"                  /* zero-extend count */
        "cbz x3, 99f\n"
        "mov w4, w4\n"                  /* zero-extend max_idx */
        "mov w5, w5\n"                  /* zero-extend lead */
        "madd x1, x5, x2, x1\n"         /* x1 = acc0 = fx + lead * step */
        "cmp x3, #4\n b.lo 20f\n"
        "add x6, x1, x2\n"              /* acc1 */
        "add x7, x6, x2\n"              /* acc2 */
        "add x8, x7, x2\n"              /* acc3 */
        "lsl x9, x2, #2\n"              /* step4 = 4 * step */
        "fmov d0, x1\n ins v0.d[1], x6\n"
        "fmov d1, x7\n ins v1.d[1], x8\n"
        "dup v2.2d, x9\n"
        "dup v3.4s, w4\n"
        ".p2align 4\n"
        "10:\n"
        "ushr v4.2d, v0.2d, #24\n"
        "ushr v5.2d, v1.2d, #24\n"
        "uqxtn v4.2s, v4.2d\n"
        "uqxtn2 v4.4s, v5.2d\n"
        "umin v4.4s, v4.4s, v3.4s\n"
        "str q4, [x0], #16\n"
        "add v0.2d, v0.2d, v2.2d\n"
        "add v1.2d, v1.2d, v2.2d\n"
        "sub x3, x3, #4\n"
        "cmp x3, #4\n b.hs 10b\n"
        "umov x1, v0.d[0]\n"
        "20:\n"
        "cbz x3, 99f\n"
        ".p2align 4\n"
        "21:\n"
        "lsr x6, x1, #24\n"
        "cmp x6, x4\n"
        "csel x6, x4, x6, hi\n"
        "str w6, [x0], #4\n"
        "add x1, x1, x2\n"
        "subs x3, x3, #1\n b.ne 21b\n"
        "99: ret\n"
        END(gpu_scale_lut_u32)

        /* ---- 4. canvas_over_weighted_u32_row(x0=dst, x1=src, x2=mask, x3=n) ---- */
        FUNC(canvas_over_weighted_u32_row)
        BTI_C
        "cbz x3, 99f\n"
        "cmp x3, #4\n b.lo 20f\n"
        /* Build constants in registers (zero .rodata):
           v20 = {3,3,3,3, 7,7,7,7, 11,11,11,11, 15,15,15,15}
           v21.16b = 0xFF, v22.8h = 128 */
        "movz x8, #0x0303\n movk x8, #0x0303, lsl #16\n movk x8, #0x0707, lsl #32\n movk x8, #0x0707, lsl #48\n"
        "movz x9, #0x0b0b\n movk x9, #0x0b0b, lsl #16\n movk x9, #0x0f0f, lsl #32\n movk x9, #0x0f0f, lsl #48\n"
        "fmov d20, x8\n ins v20.d[1], x9\n"
        "movi v21.16b, #0xff\n"
        "movi v22.8h, #128\n"
        "10:\n"
        "ldr w4, [x2], #4\n"
        "cbz w4, 15f\n"
        "ldr q0, [x1], #16\n"           /* src 4 px */
        "ldr q1, [x0]\n"                /* dst 4 px */
        "fmov s4, w4\n"
        "uxtl v4.8h, v4.8b\n"           /* [m0, m1, m2, m3, ...] */
        "zip1 v5.8h, v4.8h, v4.8h\n"    /* [m0,m0, m1,m1, m2,m2, m3,m3] */
        "zip1 v6.8h, v5.8h, v5.8h\n"    /* [m0*4, m1*4] */
        "zip2 v7.8h, v5.8h, v5.8h\n"    /* [m2*4, m3*4] */
        /* Scale src by mask */
        "uxtl v2.8h, v0.8b\n"
        "uxtl2 v3.8h, v0.16b\n"
        "mul v2.8h, v2.8h, v6.8h\n"
        "mul v3.8h, v3.8h, v7.8h\n"
        "add v2.8h, v2.8h, v22.8h\n"
        "add v3.8h, v3.8h, v22.8h\n"
        "ushr v4.8h, v2.8h, #8\n"
        "ushr v5.8h, v3.8h, #8\n"
        "add v2.8h, v2.8h, v4.8h\n"
        "add v3.8h, v3.8h, v5.8h\n"
        "shrn v16.8b, v2.8h, #8\n"
        "shrn2 v16.16b, v3.8h, #8\n"    /* v16 = scaled src (4 px) */
        /* Extract inv = 255 - sa per pixel */
        "tbl v17.16b, {v16.16b}, v20.16b\n"
        "sub v17.16b, v21.16b, v17.16b\n"
        /* Scale dst by inv */
        "umull v2.8h, v1.8b, v17.8b\n"
        "umull2 v3.8h, v1.16b, v17.16b\n"
        "add v2.8h, v2.8h, v22.8h\n"
        "add v3.8h, v3.8h, v22.8h\n"
        "ushr v4.8h, v2.8h, #8\n"
        "ushr v5.8h, v3.8h, #8\n"
        "add v2.8h, v2.8h, v4.8h\n"
        "add v3.8h, v3.8h, v5.8h\n"
        "shrn v18.8b, v2.8h, #8\n"
        "shrn2 v18.16b, v3.8h, #8\n"
        "uqadd v18.16b, v18.16b, v16.16b\n"
        "str q18, [x0], #16\n"
        "b 16f\n"
        "15:\n"
        "add x0, x0, #16\n"
        "add x1, x1, #16\n"
        "16:\n"
        "sub x3, x3, #4\n"
        "cmp x3, #4\n b.hs 10b\n"
        /* Scalar tail */
        "20:\n"
        "cbz x3, 99f\n"
        "mov w14, #255\n"
        "21:\n"
        "ldrb w4, [x2], #1\n"
        "cbz w4, 25f\n"
        "ldr w5, [x1]\n"                /* src */
        "ldr w6, [x0]\n"                /* dst */
        /* Scale each byte of src by w4 */
        "and w7, w5, #0xff\n mul w7, w7, w4\n add w7, w7, #128\n add w7, w7, w7, lsr #8\n lsr w7, w7, #8\n"
        "ubfx w8, w5, #8, #8\n mul w8, w8, w4\n add w8, w8, #128\n add w8, w8, w8, lsr #8\n lsr w8, w8, #8\n"
        "ubfx w9, w5, #16, #8\n mul w9, w9, w4\n add w9, w9, #128\n add w9, w9, w9, lsr #8\n lsr w9, w9, #8\n"
        "lsr w10, w5, #24\n mul w10, w10, w4\n add w10, w10, #128\n add w10, w10, w10, lsr #8\n lsr w10, w10, #8\n"
        "sub w11, w14, w10\n"           /* inv = 255 - sa */
        /* Scale dst by inv and saturating add */
        "and w12, w6, #0xff\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w7, w7, w12, lsr #8\n cmp w7, #255\n csel w7, w14, w7, hi\n"
        "ubfx w12, w6, #8, #8\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w8, w8, w12, lsr #8\n cmp w8, #255\n csel w8, w14, w8, hi\n"
        "ubfx w12, w6, #16, #8\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w9, w9, w12, lsr #8\n cmp w9, #255\n csel w9, w14, w9, hi\n"
        "lsr w12, w6, #24\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w10, w10, w12, lsr #8\n cmp w10, #255\n csel w10, w14, w10, hi\n"
        "orr w7, w7, w8, lsl #8\n"
        "orr w7, w7, w9, lsl #16\n"
        "orr w7, w7, w10, lsl #24\n"
        "str w7, [x0]\n"
        "25:\n"
        "add x0, x0, #4\n"
        "add x1, x1, #4\n"
        "subs x3, x3, #1\n b.ne 21b\n"
        "99: ret\n"
        END(canvas_over_weighted_u32_row)

        /* ---- 5. canvas_swizzle_over_u32_row(x0=dst, x1=src, x2=n) ---- */
        FUNC(canvas_swizzle_over_u32_row)
        BTI_C
        "cbz x2, 99f\n"
        "cmp x2, #4\n b.lo 20f\n"
        /* v19 = swizzle RB {2,1,0,3, 6,5,4,7, 10,9,8,11, 14,13,12,15}
           v20 = alpha idx  {3,3,3,3, 7,7,7,7, 11,11,11,11, 15,15,15,15} */
        "movz x8, #0x0102\n movk x8, #0x0300, lsl #16\n movk x8, #0x0506, lsl #32\n movk x8, #0x0704, lsl #48\n"
        "movz x9, #0x090a\n movk x9, #0x0b08, lsl #16\n movk x9, #0x0d0e, lsl #32\n movk x9, #0x0f0c, lsl #48\n"
        "fmov d19, x8\n ins v19.d[1], x9\n"
        "movz x8, #0x0303\n movk x8, #0x0303, lsl #16\n movk x8, #0x0707, lsl #32\n movk x8, #0x0707, lsl #48\n"
        "movz x9, #0x0b0b\n movk x9, #0x0b0b, lsl #16\n movk x9, #0x0f0f, lsl #32\n movk x9, #0x0f0f, lsl #48\n"
        "fmov d20, x8\n ins v20.d[1], x9\n"
        "movi v21.16b, #0xff\n"
        "movi v22.8h, #128\n"
        ".p2align 4\n"
        "10:\n"
        "ldr q0, [x1], #16\n"
        "ldr q1, [x0]\n"
        "tbl v2.16b, {v0.16b}, v19.16b\n"
        "tbl v3.16b, {v0.16b}, v20.16b\n"
        "sub v3.16b, v21.16b, v3.16b\n"
        "umull v4.8h, v1.8b, v3.8b\n"
        "umull2 v5.8h, v1.16b, v3.16b\n"
        "add v4.8h, v4.8h, v22.8h\n"
        "add v5.8h, v5.8h, v22.8h\n"
        "ushr v6.8h, v4.8h, #8\n"
        "ushr v7.8h, v5.8h, #8\n"
        "add v4.8h, v4.8h, v6.8h\n"
        "add v5.8h, v5.8h, v7.8h\n"
        "shrn v4.8b, v4.8h, #8\n"
        "shrn2 v4.16b, v5.8h, #8\n"
        "uqadd v4.16b, v4.16b, v2.16b\n"
        "str q4, [x0], #16\n"
        "sub x2, x2, #4\n"
        "cmp x2, #4\n b.hs 10b\n"
        "20:\n"
        "cbz x2, 99f\n"
        "mov w14, #255\n"
        "21:\n"
        "ldr w5, [x1], #4\n"
        "ldr w6, [x0]\n"
        /* Swizzled src channels: c0=byte2(R), c1=byte1(G), c2=byte0(B), c3=byte3(A) */
        "ubfx w7, w5, #16, #8\n"
        "ubfx w8, w5, #8, #8\n"
        "and w9, w5, #0xff\n"
        "lsr w10, w5, #24\n"
        "sub w11, w14, w10\n"
        "and w12, w6, #0xff\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w7, w7, w12, lsr #8\n cmp w7, #255\n csel w7, w14, w7, hi\n"
        "ubfx w12, w6, #8, #8\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w8, w8, w12, lsr #8\n cmp w8, #255\n csel w8, w14, w8, hi\n"
        "ubfx w12, w6, #16, #8\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w9, w9, w12, lsr #8\n cmp w9, #255\n csel w9, w14, w9, hi\n"
        "lsr w12, w6, #24\n mul w12, w12, w11\n add w12, w12, #128\n add w12, w12, w12, lsr #8\n add w10, w10, w12, lsr #8\n cmp w10, #255\n csel w10, w14, w10, hi\n"
        "orr w7, w7, w8, lsl #8\n"
        "orr w7, w7, w9, lsl #16\n"
        "orr w7, w7, w10, lsl #24\n"
        "str w7, [x0], #4\n"
        "subs x2, x2, #1\n b.ne 21b\n"
        "99: ret\n"
        END(canvas_swizzle_over_u32_row)

        /* ---- 6. canvas_swizzle_copy_out_u32_row(x0=dst, x1=src, x2=n) ---- */
        FUNC(canvas_swizzle_copy_out_u32_row)
        BTI_C
        "cbz x2, 99f\n"
        "cmp x2, #4\n b.lo 20f\n"
        "movz x8, #0x0102\n movk x8, #0x0300, lsl #16\n movk x8, #0x0506, lsl #32\n movk x8, #0x0704, lsl #48\n"
        "movz x9, #0x090a\n movk x9, #0x0b08, lsl #16\n movk x9, #0x0d0e, lsl #32\n movk x9, #0x0f0c, lsl #48\n"
        "fmov d19, x8\n ins v19.d[1], x9\n"
        "cmp x2, #8\n b.lo 15f\n"
        ".p2align 4\n"
        "10:\n"
        "ldp q0, q1, [x1], #32\n"
        "tbl v0.16b, {v0.16b}, v19.16b\n"
        "tbl v1.16b, {v1.16b}, v19.16b\n"
        "stnp q0, q1, [x0]\n"
        "add x0, x0, #32\n"
        "sub x2, x2, #8\n"
        "cmp x2, #8\n b.hs 10b\n"
        "15:\n"
        "cmp x2, #4\n b.lo 20f\n"
        "ldr q0, [x1], #16\n"
        "tbl v0.16b, {v0.16b}, v19.16b\n"
        "str q0, [x0], #16\n"
        "sub x2, x2, #4\n"
        "20:\n"
        "cbz x2, 99f\n"
        ".p2align 4\n"
        "21:\n"
        "ldr w4, [x1], #4\n"
        "and w5, w4, #0xff00ff00\n"
        "ubfx w6, w4, #16, #8\n"
        "orr w5, w5, w6\n"
        "and w6, w4, #0xff\n"
        "orr w5, w5, w6, lsl #16\n"
        "str w5, [x0], #4\n"
        "subs x2, x2, #1\n b.ne 21b\n"
        "99: ret\n"
        END(canvas_swizzle_copy_out_u32_row)

        /* ---- 7. wl_rect_sub(x0=b, x1=sub, x2=out) ---- */
        FUNC(wl_rect_sub)
        BTI_C
        "ldp x3, x4, [x0]\n"            /* bx, by */
        "ldp x5, x6, [x0, #16]\n"       /* bw, bh */
        "cmp x5, #0\n b.le 98f\n"
        "cmp x6, #0\n b.le 98f\n"
        "ldp x7, x8, [x1]\n"            /* sx, sy */
        "ldp x9, x10, [x1, #16]\n"      /* sw, sh */
        "add x11, x3, x5\n"             /* bx2 = bx + bw */
        "add x12, x4, x6\n"             /* by2 = by + bh */
        "add x9, x7, x9\n"              /* sx2 = sx + sw */
        "add x10, x8, x10\n"            /* sy2 = sy + sh */
        "cmp x3, x7\n csel x7, x3, x7, ge\n"    /* x1 = max(bx, sx) */
        "cmp x4, x8\n csel x8, x4, x8, ge\n"    /* y1 = max(by, sy) */
        "cmp x11, x9\n csel x9, x11, x9, le\n"  /* x2 = min(bx2, sx2) */
        "cmp x12, x10\n csel x10, x12, x10, le\n" /* y2 = min(by2, sy2) */
        "cmp x9, x7\n b.le 90f\n"
        "cmp x10, x8\n b.le 90f\n"
        "mov x0, #0\n"                  /* cnt = 0 */
        /* 1. Top: if y1 > by */
        "cmp x8, x4\n b.le 11f\n"
        "sub x13, x8, x4\n"
        "stp x3, x4, [x2]\n"
        "stp x5, x13, [x2, #16]\n"
        "add x2, x2, #32\n"
        "add x0, x0, #1\n"
        "11:\n"
        /* 2. Bottom: if y2 < by2 */
        "cmp x10, x12\n b.ge 12f\n"
        "sub x13, x12, x10\n"
        "stp x3, x10, [x2]\n"
        "stp x5, x13, [x2, #16]\n"
        "add x2, x2, #32\n"
        "add x0, x0, #1\n"
        "12:\n"
        /* 3. Left: if x1 > bx */
        "sub x14, x10, x8\n"            /* y2 - y1 */
        "cmp x7, x3\n b.le 13f\n"
        "sub x13, x7, x3\n"
        "stp x3, x8, [x2]\n"
        "stp x13, x14, [x2, #16]\n"
        "add x2, x2, #32\n"
        "add x0, x0, #1\n"
        "13:\n"
        /* 4. Right: if x2 < bx2 */
        "cmp x9, x11\n b.ge 99f\n"
        "sub x13, x11, x9\n"
        "stp x9, x8, [x2]\n"
        "stp x13, x14, [x2, #16]\n"
        "add x0, x0, #1\n"
        "ret\n"
        "90:\n"
        "stp x3, x4, [x2]\n"
        "stp x5, x6, [x2, #16]\n"
        "mov x0, #1\n"
        "99: ret\n"
        "98: mov x0, #0\n ret\n"
        END(wl_rect_sub)

        /* ---- 8. wl_surface_hits_rects(x0=rects, x1=count, x2=px, x3=py) ---- */
        FUNC(wl_surface_hits_rects)
        BTI_C
        "cmp x1, #0\n b.le 90f\n"
        ".p2align 4\n"
        "10:\n"
        "ldp x4, x5, [x0]\n"            /* x, y */
        "ldp x6, x7, [x0, #16]\n"       /* w, h */
        "add x0, x0, #32\n"
        "cmp x2, x4\n b.lt 11f\n"
        "add x4, x4, x6\n"
        "cmp x2, x4\n b.ge 11f\n"
        "cmp x3, x5\n b.lt 11f\n"
        "add x5, x5, x7\n"
        "cmp x3, x5\n b.lt 91f\n"
        "11:\n"
        "subs x1, x1, #1\n b.ne 10b\n"
        "90: mov w0, #0\n ret\n"
        "91: mov w0, #1\n ret\n"
        END(wl_surface_hits_rects)

        /* ---- 9. gpu_va_range_find(x0=va, x1=bytes, x2=count, x3=target) ---- */
        FUNC(gpu_va_range_find)
        BTI_C
        "cbz x2, 90f\n"
        "mov x4, #0\n"
        ".p2align 4\n"
        "10:\n"
        "ldr x5, [x0, x4, lsl #3]\n"
        "cbz x5, 11f\n"
        "subs x6, x3, x5\n"             /* d = target - va[i], C=1 iff target >= va[i] */
        "b.lo 11f\n"
        "ldr x7, [x1, x4, lsl #3]\n"
        "cmp x6, x7\n"
        "b.lo 91f\n"
        "11:\n"
        "add x4, x4, #1\n"
        "cmp x4, x2\n b.lo 10b\n"
        "90: mov x0, #-1\n ret\n"
        "91: mov x0, x4\n ret\n"
        END(gpu_va_range_find)

        /* ---- 10. audio_gain_ramp_f32(x0=dst, x1=x, x2=n, x3=now, s0=target, s1=slope, x4=peak, w5=add) ---- */
        FUNC(audio_gain_ramp_f32)
        BTI_C
        "cmp x2, #0\n b.le 99f\n"
        "ldr s2, [x3]\n"                /* s2 = g = *now */
        "ldr s3, [x4]\n"                /* s3 = pk = *peak */
        "fcmp s1, #0.0\n"
        "b.eq 40f\n"                    /* slope == 0 -> steady state with g */
        "b.gt 10f\n"
        /* slope < 0 */
        "fcmp s2, s0\n"
        "b.le 39f\n"                    /* already <= target -> g = target, steady state */
        /* Active negative ramp */
        "cmp x2, #4\n b.lt 25f\n"
        "dup v4.4s, v3.s[0]\n"          /* v4 = v_pk */
        ".p2align 4\n"
        "20:\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, lt\n ins v5.s[0], v2.s[0]\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, lt\n ins v5.s[1], v2.s[0]\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, lt\n ins v5.s[2], v2.s[0]\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, lt\n ins v5.s[3], v2.s[0]\n"
        "ldr q6, [x1], #16\n"
        "fmul v6.4s, v6.4s, v5.4s\n"
        "fabs v7.4s, v6.4s\n"
        "fmax v4.4s, v4.4s, v7.4s\n"
        "cbz w5, 21f\n"
        "ldr q7, [x0]\n"
        "fadd v6.4s, v6.4s, v7.4s\n"
        "21:\n"
        "str q6, [x0], #16\n"
        "sub x2, x2, #4\n"
        "fcmp s2, s0\n b.le 38f\n"      /* reached target -> switch to steady state! */
        "cmp x2, #4\n b.ge 20b\n"
        "fmaxv s3, v4.4s\n"
        "25:\n"
        "cbz x2, 95f\n"
        ".p2align 4\n"
        "26:\n"
        "fadd s2, s2, s1\n"
        "fcmp s2, s0\n fcsel s2, s0, s2, lt\n"
        "ldr s6, [x1], #4\n"
        "fmul s6, s6, s2\n"
        "fabs s7, s6\n"
        "fcmp s7, s3\n fcsel s3, s7, s3, gt\n"
        "cbz w5, 27f\n"
        "ldr s7, [x0]\n fadd s6, s6, s7\n"
        "27:\n"
        "str s6, [x0], #4\n"
        "subs x2, x2, #1\n b.ne 26b\n"
        "b 95f\n"

        /* slope > 0 */
        "10:\n"
        "fcmp s2, s0\n"
        "b.ge 39f\n"                    /* already >= target -> g = target, steady state */
        "cmp x2, #4\n b.lt 15f\n"
        "dup v4.4s, v3.s[0]\n"          /* v4 = v_pk */
        ".p2align 4\n"
        "11:\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, gt\n ins v5.s[0], v2.s[0]\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, gt\n ins v5.s[1], v2.s[0]\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, gt\n ins v5.s[2], v2.s[0]\n"
        "fadd s2, s2, s1\n fcmp s2, s0\n fcsel s2, s0, s2, gt\n ins v5.s[3], v2.s[0]\n"
        "ldr q6, [x1], #16\n"
        "fmul v6.4s, v6.4s, v5.4s\n"
        "fabs v7.4s, v6.4s\n"
        "fmax v4.4s, v4.4s, v7.4s\n"
        "cbz w5, 12f\n"
        "ldr q7, [x0]\n"
        "fadd v6.4s, v6.4s, v7.4s\n"
        "12:\n"
        "str q6, [x0], #16\n"
        "sub x2, x2, #4\n"
        "fcmp s2, s0\n b.ge 38f\n"      /* reached target -> switch to steady state! */
        "cmp x2, #4\n b.ge 11b\n"
        "fmaxv s3, v4.4s\n"
        "15:\n"
        "cbz x2, 95f\n"
        ".p2align 4\n"
        "16:\n"
        "fadd s2, s2, s1\n"
        "fcmp s2, s0\n fcsel s2, s0, s2, gt\n"
        "ldr s6, [x1], #4\n"
        "fmul s6, s6, s2\n"
        "fabs s7, s6\n"
        "fcmp s7, s3\n fcsel s3, s7, s3, gt\n"
        "cbz w5, 17f\n"
        "ldr s7, [x0]\n fadd s6, s6, s7\n"
        "17:\n"
        "str s6, [x0], #4\n"
        "subs x2, x2, #1\n b.ne 16b\n"
        "b 95f\n"

        /* Steady state entry from ramp (v4 already holds v_pk) */
        "38:\n"
        "fmaxv s3, v4.4s\n"
        "39:\n"
        "fmov s2, s0\n"                 /* g = target */
        /* Steady state with constant gain s2 */
        "40:\n"
        "cmp x2, #4\n b.lt 45f\n"
        "dup v5.4s, v2.s[0]\n"
        "dup v4.4s, v3.s[0]\n"
        "cbz w5, 42f\n"
        ".p2align 4\n"
        "41:\n"
        "ldr q6, [x1], #16\n"
        "ldr q7, [x0]\n"
        "fmul v6.4s, v6.4s, v5.4s\n"
        "fabs v16.4s, v6.4s\n"
        "fmax v4.4s, v4.4s, v16.4s\n"
        "fadd v6.4s, v6.4s, v7.4s\n"
        "str q6, [x0], #16\n"
        "sub x2, x2, #4\n"
        "cmp x2, #4\n b.ge 41b\n"
        "b 44f\n"
        ".p2align 4\n"
        "42:\n"
        "ldr q6, [x1], #16\n"
        "fmul v6.4s, v6.4s, v5.4s\n"
        "fabs v16.4s, v6.4s\n"
        "fmax v4.4s, v4.4s, v16.4s\n"
        "str q6, [x0], #16\n"
        "sub x2, x2, #4\n"
        "cmp x2, #4\n b.ge 42b\n"
        "44:\n"
        "fmaxv s3, v4.4s\n"
        "45:\n"
        "cbz x2, 95f\n"
        ".p2align 4\n"
        "46:\n"
        "ldr s6, [x1], #4\n"
        "fmul s6, s6, s2\n"
        "fabs s7, s6\n"
        "fcmp s7, s3\n fcsel s3, s7, s3, gt\n"
        "cbz w5, 47f\n"
        "ldr s7, [x0]\n fadd s6, s6, s7\n"
        "47:\n"
        "str s6, [x0], #4\n"
        "subs x2, x2, #1\n b.ne 46b\n"
        "95:\n"
        "str s2, [x3]\n"
        "str s3, [x4]\n"
        "99: ret\n"
        END(audio_gain_ramp_f32)

        /* ---- 11. audio_mono_mix_f32(x0=dst, x1=left, x2=right, x3=frames) ---- */
        FUNC(audio_mono_mix_f32)
        BTI_C
        "cbz x3, 99f\n"
        "fmov v5.4s, #0.5\n"
        "fmov v6.4s, #-1.0\n"
        "fmov v7.4s, #1.0\n"
        "cmp x3, #8\n b.lo 15f\n"
        ".p2align 4\n"
        "10:\n"
        "ldp q0, q1, [x1], #32\n"
        "ldp q2, q3, [x2], #32\n"
        "fadd v0.4s, v0.4s, v2.4s\n"
        "fadd v1.4s, v1.4s, v3.4s\n"
        "fmul v0.4s, v0.4s, v5.4s\n"
        "fmul v1.4s, v1.4s, v5.4s\n"
        "fmax v0.4s, v0.4s, v6.4s\n"
        "fmax v1.4s, v1.4s, v6.4s\n"
        "fmin v0.4s, v0.4s, v7.4s\n"
        "fmin v1.4s, v1.4s, v7.4s\n"
        "stp q0, q1, [x0], #32\n"
        "sub x3, x3, #8\n"
        "cmp x3, #8\n b.hs 10b\n"
        "15:\n"
        "cmp x3, #4\n b.lo 20f\n"
        "ldr q0, [x1], #16\n"
        "ldr q2, [x2], #16\n"
        "fadd v0.4s, v0.4s, v2.4s\n"
        "fmul v0.4s, v0.4s, v5.4s\n"
        "fmax v0.4s, v0.4s, v6.4s\n"
        "fmin v0.4s, v0.4s, v7.4s\n"
        "str q0, [x0], #16\n"
        "sub x3, x3, #4\n"
        "20:\n"
        "cbz x3, 99f\n"
        ".p2align 4\n"
        "21:\n"
        "ldr s0, [x1], #4\n"
        "ldr s2, [x2], #4\n"
        "fadd s0, s0, s2\n"
        "fmul s0, s0, s5\n"
        "fmax s0, s0, s6\n"
        "fmin s0, s0, s7\n"
        "str s0, [x0], #4\n"
        "subs x3, x3, #1\n b.ne 21b\n"
        "99: ret\n"
        END(audio_mono_mix_f32)
);

/* ============================================================================
   X86-64 SSE2 / AVX2 IMPLEMENTATION (SysV AMD64 + Windows x64 COFF)
   ============================================================================ */
#elif X64

__asm__(
        INTEL
        TEXT

        /* Runtime CPUID + XGETBV probe: caches 1 (SSE2) or 2 (AVX2) in PRIVATE(chot_x64_feat) */
        LOCAL(chot_probe_feat)
        "push rax\n push rbx\n push rcx\n push rdx\n"
        "xor eax, eax\n xor ecx, ecx\n cpuid\n cmp eax, 7\n jb 91f\n"
        "mov eax, 1\n xor ecx, ecx\n cpuid\n and ecx, 0x18000000\n cmp ecx, 0x18000000\n jne 91f\n"
        "xor ecx, ecx\n xgetbv\n and eax, 0x06\n cmp eax, 0x06\n jne 91f\n"
        "mov eax, 7\n xor ecx, ecx\n cpuid\n test ebx, 0x20\n jz 91f\n"
        "mov byte ptr [rip + " PRIVATE(chot_x64_feat) "], 2\n jmp 92f\n"
        "91: mov byte ptr [rip + " PRIVATE(chot_x64_feat) "], 1\n"
        "92: pop rdx\n pop rcx\n pop rbx\n pop rax\n ret\n"
        END(chot_probe_feat)

        /* ---- 1. wl_gather_lut_u32(dst, ox, sw, tw, max_idx, n) ---- */
        FUNC(wl_gather_lut_u32)
#if COFF
        "push rbx\n push rsi\n push rdi\n push r12\n push r13\n"
        "sub rsp, 80\n"
        "movdqu [rsp], xmm6\n movdqu [rsp + 16], xmm7\n movdqu [rsp + 32], xmm8\n"
        "movdqu [rsp + 48], xmm9\n movdqu [rsp + 64], xmm10\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* ox */
        "mov r10, r8\n"                 /* sw */
        "mov rcx, r9\n"                 /* tw */
        "mov r8, [rsp + 160]\n"         /* max_idx */
        "mov r9, [rsp + 168]\n"         /* n */
#else
        "push rbx\n push r12\n push r13\n"
        "mov r10, rdx\n"                /* sw */
#endif
        "test r9, r9\n jle 99f\n"
        "test rcx, rcx\n jle 99f\n"
        "lea r11, [rcx + rcx]\n"        /* r11 = den = 2 * tw (> 0) */
        "lea rax, [rsi + rsi + 1]\n"
        "imul rax, r10\n"               /* rax = num = (ox * 2 + 1) * sw */
        "test r10, r10\n js 90f\n"
        "test rax, rax\n js 90f\n"
        /* Fast DDA path: 2 divisions total */
        "xor edx, edx\n"
        "div r11\n"
        "mov rbx, rax\n"                /* rbx = q */
        "mov rsi, rdx\n"                /* rsi = r */
        "lea rax, [r10 + r10]\n"
        "xor edx, edx\n"
        "div r11\n"
        "mov r12, rax\n"                /* r12 = step_q */
        "mov r13, rdx\n"                /* r13 = step_r */
        /* 8-wide AVX2 / 2x4-wide SSE2 SIMD DDA fast path when guaranteed 32-bit safe */
        "cmp r9, 8\n jl 10f\n"
        "mov rax, r11\n shr rax, 30\n jnz 10f\n"
        "mov rax, r8\n shr rax, 31\n jnz 10f\n"
        "mov rax, r9\n shr rax, 30\n jnz 10f\n"
        "mov rax, r12\n shr rax, 30\n jnz 10f\n"
        "lea rax, [r12 + 1]\n imul rax, r9\n add rax, rbx\n shr rax, 31\n jnz 10f\n"
        /* Double (step_q, step_r) 3x -> (rcx=step8_q, r10=step8_r) */
        "lea rcx, [r12 + r12]\n lea r10, [r13 + r13]\n mov rdx, r10\n sub rdx, r11\n cmovae r10, rdx\n cmc\n adc rcx, 0\n"
        "add rcx, rcx\n add r10, r10\n mov rdx, r10\n sub rdx, r11\n cmovae r10, rdx\n cmc\n adc rcx, 0\n"
        "add rcx, rcx\n add r10, r10\n mov rdx, r10\n sub rdx, r11\n cmovae r10, rdx\n cmc\n adc rcx, 0\n"
        /* Seed 8 initial DDA lanes on stack [rsp+0..31]=q, [rsp+32..63]=r */
        "sub rsp, 64\n"
        "mov dword ptr [rsp], ebx\n mov dword ptr [rsp + 32], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 4], ebx\n mov dword ptr [rsp + 36], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 8], ebx\n mov dword ptr [rsp + 40], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 12], ebx\n mov dword ptr [rsp + 44], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 16], ebx\n mov dword ptr [rsp + 48], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 20], ebx\n mov dword ptr [rsp + 52], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 24], ebx\n mov dword ptr [rsp + 56], esi\n"
        "add rbx, r12\n add rsi, r13\n mov rdx, rsi\n sub rdx, r11\n cmovae rsi, rdx\n cmc\n adc rbx, 0\n"
        "mov dword ptr [rsp + 28], ebx\n mov dword ptr [rsp + 60], esi\n"
        /* Runtime AVX2 check */
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 21f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "21:\n"
        "cmp eax, 2\n jb 24f\n"
        /* AVX2 8-wide DDA: 1 instruction/pixel */
        "vmovdqu ymm0, [rsp]\n"
        "vmovdqu ymm1, [rsp + 32]\n"
        "add rsp, 64\n"
        "vmovd xmm2, ecx\n vpbroadcastd ymm2, xmm2\n"       /* step8_q */
        "vmovd xmm3, r10d\n vpbroadcastd ymm3, xmm3\n"      /* step8_r */
        "vmovd xmm4, r11d\n vpbroadcastd ymm4, xmm4\n"      /* den */
        "lea eax, [r11 - 1]\n vmovd xmm5, eax\n vpbroadcastd ymm5, xmm5\n" /* den - 1 */
        "vmovd xmm6, r8d\n vpbroadcastd ymm6, xmm6\n"       /* max_idx */
        ".p2align 4\n"
        "22:\n"
        "vpminsd ymm7, ymm0, ymm6\n"
        "vmovdqu [rdi], ymm7\n"
        "add rdi, 32\n"
        "vpaddd ymm1, ymm1, ymm3\n"
        "vpcmpgtd ymm7, ymm1, ymm5\n"
        "vpaddd ymm0, ymm0, ymm2\n"
        "vpsubd ymm0, ymm0, ymm7\n"
        "vpand ymm7, ymm7, ymm4\n"
        "vpsubd ymm1, ymm1, ymm7\n"
        "sub r9, 8\n"
        "cmp r9, 8\n jge 22b\n"
        "vmovd ebx, xmm0\n"
        "vmovd esi, xmm1\n"
        "vzeroupper\n"
        "test r9, r9\n jz 99f\n"
        "jmp 10f\n"
        /* SSE2 2x4-wide (8 pixels/iter) DDA */
        "24:\n"
        "movdqu xmm0, [rsp]\n"
        "movdqu xmm2, [rsp + 16]\n"
        "movdqu xmm1, [rsp + 32]\n"
        "movdqu xmm3, [rsp + 48]\n"
        "add rsp, 64\n"
        "movd xmm4, ecx\n pshufd xmm4, xmm4, 0\n"           /* step8_q */
        "movd xmm5, r10d\n pshufd xmm5, xmm5, 0\n"          /* step8_r */
        "movd xmm6, r11d\n pshufd xmm6, xmm6, 0\n"          /* den */
        "lea eax, [r11 - 1]\n movd xmm7, eax\n pshufd xmm7, xmm7, 0\n" /* den - 1 */
        "movd xmm8, r8d\n pshufd xmm8, xmm8, 0\n"           /* max_idx */
        ".p2align 4\n"
        "25:\n"
        "movdqa xmm9, xmm0\n pcmpgtd xmm9, xmm8\n"
        "movdqa xmm10, xmm9\n pand xmm10, xmm8\n pandn xmm9, xmm0\n por xmm10, xmm9\n"
        "movdqu [rdi], xmm10\n"
        "movdqa xmm9, xmm2\n pcmpgtd xmm9, xmm8\n"
        "movdqa xmm10, xmm9\n pand xmm10, xmm8\n pandn xmm9, xmm2\n por xmm10, xmm9\n"
        "movdqu [rdi + 16], xmm10\n"
        "add rdi, 32\n"
        "paddd xmm1, xmm5\n paddd xmm3, xmm5\n"
        "movdqa xmm9, xmm1\n pcmpgtd xmm9, xmm7\n"
        "movdqa xmm10, xmm3\n pcmpgtd xmm10, xmm7\n"
        "paddd xmm0, xmm4\n paddd xmm2, xmm4\n"
        "psubd xmm0, xmm9\n psubd xmm2, xmm10\n"
        "pand xmm9, xmm6\n pand xmm10, xmm6\n"
        "psubd xmm1, xmm9\n psubd xmm3, xmm10\n"
        "sub r9, 8\n"
        "cmp r9, 8\n jge 25b\n"
        "movd ebx, xmm0\n"
        "movd esi, xmm1\n"
        "test r9, r9\n jz 99f\n"
        /* Scalar DDA loop (tail or >30-bit den/q) */
        ".p2align 4\n"
        "10:\n"
        "mov rax, rbx\n"
        "cmp rax, r8\n cmovg rax, r8\n"
        "mov dword ptr [rdi], eax\n"
        "add rdi, 4\n"
        "add rbx, r12\n"
        "add rsi, r13\n"
        "mov rdx, rsi\n"
        "sub rdx, r11\n"                /* CF=0 if r >= den */
        "cmovae rsi, rdx\n"
        "cmc\n"                         /* CF=1 if r >= den */
        "adc rbx, 0\n"
        "dec r9\n jnz 10b\n"
        "jmp 99f\n"
        /* Slow path: exact signed truncating division per step */
        "90:\n"
        "mov rbx, rax\n"                /* num */
        "lea r12, [r10 + r10]\n"        /* 2 * sw */
        "xor r13d, r13d\n"
        ".p2align 4\n"
        "91:\n"
        "mov rax, rbx\n"
        "cqo\n"
        "idiv r11\n"
        "test rax, rax\n cmovs rax, r13\n"
        "cmp rax, r8\n cmovg rax, r8\n"
        "mov dword ptr [rdi], eax\n"
        "add rdi, 4\n"
        "add rbx, r12\n"
        "dec r9\n jnz 91b\n"
        "99:\n"
#if COFF
        "movdqu xmm6, [rsp]\n movdqu xmm7, [rsp + 16]\n movdqu xmm8, [rsp + 32]\n"
        "movdqu xmm9, [rsp + 48]\n movdqu xmm10, [rsp + 64]\n add rsp, 80\n"
        "pop r13\n pop r12\n pop rdi\n pop rsi\n pop rbx\n ret\n"
#else
        "pop r13\n pop r12\n pop rbx\n ret\n"
#endif
        END(wl_gather_lut_u32)

        /* ---- 2. wl_gather_row_u32(dst, src, cols, n) ---- */
        FUNC(wl_gather_row_u32)
#if COFF
        "push rsi\n push rdi\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* src */
        "mov rdx, r8\n"                 /* cols */
        "mov rcx, r9\n"                 /* n */
#endif
        "test rcx, rcx\n jle 99f\n"
        "cmp rcx, 8\n jl 20f\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 11f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "11:\n"
        "cmp eax, 2\n jb 20f\n"
        /* AVX2 vpgatherdd: 8 pixels/iter */
        ".p2align 4\n"
        "12:\n"
        "vmovdqu ymm1, [rdx]\n"
        "vpcmpeqd ymm2, ymm2, ymm2\n"
        "vpgatherdd ymm0, [rsi + ymm1 * 4], ymm2\n"
        "vmovdqu [rdi], ymm0\n"
        "add rdx, 32\n"
        "add rdi, 32\n"
        "sub rcx, 8\n"
        "cmp rcx, 8\n jge 12b\n"
        "vzeroupper\n"
        /* 4x unrolled scalar fallback / tail */
        "20:\n"
        "cmp rcx, 4\n jl 30f\n"
        ".p2align 4\n"
        "21:\n"
        "mov eax, [rdx]\n"
        "mov r8d, [rdx + 4]\n"
        "mov r9d, [rdx + 8]\n"
        "mov r10d, [rdx + 12]\n"
        "mov eax, [rsi + rax * 4]\n"
        "mov r8d, [rsi + r8 * 4]\n"
        "mov r9d, [rsi + r9 * 4]\n"
        "mov r10d, [rsi + r10 * 4]\n"
        "mov [rdi], eax\n"
        "mov [rdi + 4], r8d\n"
        "mov [rdi + 8], r9d\n"
        "mov [rdi + 12], r10d\n"
        "add rdx, 16\n"
        "add rdi, 16\n"
        "sub rcx, 4\n"
        "cmp rcx, 4\n jge 21b\n"
        "30:\n"
        "test rcx, rcx\n jz 99f\n"
        ".p2align 4\n"
        "31:\n"
        "mov eax, [rdx]\n"
        "mov eax, [rsi + rax * 4]\n"
        "mov [rdi], eax\n"
        "add rdx, 4\n"
        "add rdi, 4\n"
        "dec rcx\n jnz 31b\n"
        "99:\n"
#if COFF
        "pop rdi\n pop rsi\n ret\n"
#else
        "ret\n"
#endif
        END(wl_gather_row_u32)

        /* ---- 3. gpu_scale_lut_u32(dst, fx, step, count, max_idx, lead) ---- */
        FUNC(gpu_scale_lut_u32)
#if COFF
        "push rbx\n push rsi\n push rdi\n"
        "sub rsp, 16\n"
        "movdqu [rsp], xmm6\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* fx */
        "mov rdx, r8\n"                 /* step */
        "mov ecx, r9d\n"                /* count (zero-extended) */
        "mov r8d, dword ptr [rsp + 80]\n" /* max_idx */
        "mov r9d, dword ptr [rsp + 88]\n" /* lead */
#else
        "push rbx\n"
        "mov ecx, ecx\n"
        "mov r8d, r8d\n"
        "mov r9d, r9d\n"
#endif
        "test rcx, rcx\n jz 99f\n"
        "imul r9, rdx\n"
        "add rsi, r9\n"                 /* rsi = acc0 = fx + lead * step */
        "cmp rcx, 8\n jb 20f\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 11f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "11:\n"
        "cmp eax, 2\n jb 20f\n"
        /* AVX2 8-wide DDA with 32-byte burst stores */
        "lea rax, [rsi + rdx]\n"        /* acc1 */
        "lea r9, [rax + rdx]\n"         /* acc2 */
        "lea r10, [r9 + rdx]\n"         /* acc3 */
        "vmovq xmm0, rsi\n vpinsrq xmm0, xmm0, rax, 1\n"
        "vmovq xmm4, r9\n vpinsrq xmm4, xmm4, r10, 1\n"
        "vinserti128 ymm0, ymm0, xmm4, 1\n" /* ymm0 = [acc0, acc1, acc2, acc3] */
        "lea r11, [rdx * 4]\n"          /* 4 * step */
        "vmovq xmm2, r11\n vpbroadcastq ymm2, xmm2\n"
        "vpaddq ymm1, ymm0, ymm2\n"     /* ymm1 = [acc4, acc5, acc6, acc7] */
        "vpaddq ymm2, ymm2, ymm2\n"     /* ymm2 = 8 * step */
        "vmovq xmm3, r8\n vpbroadcastq ymm3, xmm3\n" /* ymm3 = (u64)max_idx */
        ".p2align 4\n"
        "12:\n"
        "vpsrlq ymm4, ymm0, 24\n"
        "vpsrlq ymm5, ymm1, 24\n"
        "vpcmpgtq ymm6, ymm4, ymm3\n"
        "vblendvpd ymm4, ymm4, ymm3, ymm6\n"
        "vpcmpgtq ymm6, ymm5, ymm3\n"
        "vblendvpd ymm5, ymm5, ymm3, ymm6\n"
        "vpshufd ymm4, ymm4, 0x08\n"
        "vpshufd ymm5, ymm5, 0x80\n"
        "vpblendd ymm4, ymm4, ymm5, 0xCC\n"
        "vpermq ymm4, ymm4, 0xD8\n"
        "vmovdqu [rdi], ymm4\n"
        "add rdi, 32\n"
        "vpaddq ymm0, ymm0, ymm2\n"
        "vpaddq ymm1, ymm1, ymm2\n"
        "sub rcx, 8\n"
        "cmp rcx, 8\n jae 12b\n"
        "vmovq rsi, xmm0\n"
        "vzeroupper\n"
        /* SSE2 4-wide burst-store fallback / tail */
        "20:\n"
        "cmp rcx, 4\n jb 30f\n"
        ".p2align 4\n"
        "21:\n"
        "mov rax, rsi\n shr rax, 24\n cmp rax, r8\n cmova rax, r8\n add rsi, rdx\n"
        "mov r9, rsi\n shr r9, 24\n cmp r9, r8\n cmova r9, r8\n add rsi, rdx\n"
        "shl r9, 32\n or rax, r9\n"
        "mov r10, rsi\n shr r10, 24\n cmp r10, r8\n cmova r10, r8\n add rsi, rdx\n"
        "mov r11, rsi\n shr r11, 24\n cmp r11, r8\n cmova r11, r8\n add rsi, rdx\n"
        "shl r11, 32\n or r10, r11\n"
        "movq xmm0, rax\n movq xmm1, r10\n punpcklqdq xmm0, xmm1\n"
        "movdqu [rdi], xmm0\n"
        "add rdi, 16\n"
        "sub rcx, 4\n"
        "cmp rcx, 4\n jae 21b\n"
        "30:\n"
        "test rcx, rcx\n jz 99f\n"
        ".p2align 4\n"
        "31:\n"
        "mov rax, rsi\n shr rax, 24\n cmp rax, r8\n cmova rax, r8\n"
        "mov dword ptr [rdi], eax\n"
        "add rdi, 4\n"
        "add rsi, rdx\n"
        "dec rcx\n jnz 31b\n"
        "99:\n"
#if COFF
        "movdqu xmm6, [rsp]\n add rsp, 16\n"
        "pop rdi\n pop rsi\n pop rbx\n ret\n"
#else
        "pop rbx\n ret\n"
#endif
        END(gpu_scale_lut_u32)

        /* ---- 4. canvas_over_weighted_u32_row(dst, src, mask, n) ---- */
        FUNC(canvas_over_weighted_u32_row)
#if COFF
        "push rsi\n push rdi\n"
        "sub rsp, 80\n"
        "movdqu [rsp], xmm6\n movdqu [rsp + 16], xmm7\n movdqu [rsp + 32], xmm8\n"
        "movdqu [rsp + 48], xmm9\n movdqu [rsp + 64], xmm10\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* src */
        "mov rdx, r8\n"                 /* mask */
        "mov rcx, r9\n"                 /* n */
#endif
        "test rcx, rcx\n jz 99f\n"
        "cmp rcx, 8\n jb 20f\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 11f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "11:\n"
        "cmp eax, 2\n jb 20f\n"
        /* AVX2 8 pixels/iter */
        "vmovdqu ymm8, [rip + " PRIVATE(chot_mshuf32) "]\n"
        "mov eax, 0x00800080\n vmovd xmm9, eax\n vpbroadcastd ymm9, xmm9\n"     /* 128 (u16) */
        "mov eax, 0x00ff00ff\n vmovd xmm10, eax\n vpbroadcastd ymm10, xmm10\n"  /* 255 (u16) */
        "12:\n"
        "mov rax, [rdx]\n"
        "test rax, rax\n jz 13f\n"
        /* Expand mask[0..3] -> ymm2, mask[4..7] -> ymm3 */
        "vpbroadcastd ymm2, dword ptr [rdx]\n"
        "vpshufb ymm2, ymm2, ymm8\n"
        "vpbroadcastd ymm3, dword ptr [rdx + 4]\n"
        "vpshufb ymm3, ymm3, ymm8\n"
        /* Load & scale src 0..3 and 4..7 */
        "vpmovzxbw ymm0, [rsi]\n"
        "vpmovzxbw ymm1, [rsi + 16]\n"
        "vpmullw ymm0, ymm0, ymm2\n"
        "vpmullw ymm1, ymm1, ymm3\n"
        "vpaddw ymm0, ymm0, ymm9\n"
        "vpaddw ymm1, ymm1, ymm9\n"
        "vpsrlw ymm4, ymm0, 8\n"
        "vpsrlw ymm5, ymm1, 8\n"
        "vpaddw ymm0, ymm0, ymm4\n"
        "vpaddw ymm1, ymm1, ymm5\n"
        "vpsrlw ymm0, ymm0, 8\n"        /* ymm0 = scaled src px 0..3 (u16) */
        "vpsrlw ymm1, ymm1, 8\n"        /* ymm1 = scaled src px 4..7 (u16) */
        /* Extract inv = 255 - sa per pixel */
        "vpshuflw ymm2, ymm0, 0xFF\n vpshufhw ymm2, ymm2, 0xFF\n vpsubw ymm2, ymm10, ymm2\n"
        "vpshuflw ymm3, ymm1, 0xFF\n vpshufhw ymm3, ymm3, 0xFF\n vpsubw ymm3, ymm10, ymm3\n"
        /* Load & scale dst */
        "vpmovzxbw ymm4, [rdi]\n"
        "vpmovzxbw ymm5, [rdi + 16]\n"
        "vpmullw ymm4, ymm4, ymm2\n"
        "vpmullw ymm5, ymm5, ymm3\n"
        "vpaddw ymm4, ymm4, ymm9\n"
        "vpaddw ymm5, ymm5, ymm9\n"
        "vpsrlw ymm6, ymm4, 8\n"
        "vpsrlw ymm7, ymm5, 8\n"
        "vpaddw ymm4, ymm4, ymm6\n"
        "vpaddw ymm5, ymm5, ymm7\n"
        "vpsrlw ymm4, ymm4, 8\n"
        "vpsrlw ymm5, ymm5, 8\n"
        /* Add & pack with unsigned 8-bit saturation */
        "vpaddw ymm4, ymm4, ymm0\n"
        "vpaddw ymm5, ymm5, ymm1\n"
        "vpackuswb ymm4, ymm4, ymm5\n"
        "vpermq ymm4, ymm4, 0xD8\n"
        "vmovdqu [rdi], ymm4\n"
        "13:\n"
        "add rdi, 32\n"
        "add rsi, 32\n"
        "add rdx, 8\n"
        "sub rcx, 8\n"
        "cmp rcx, 8\n jae 12b\n"
        "vzeroupper\n"
        /* SSE2 4 pixels/iter fallback / tail */
        "20:\n"
        "cmp rcx, 4\n jb 30f\n"
        "pxor xmm8, xmm8\n"
        "mov eax, 0x00800080\n movd xmm9, eax\n pshufd xmm9, xmm9, 0\n"
        "mov eax, 0x00ff00ff\n movd xmm10, eax\n pshufd xmm10, xmm10, 0\n"
        ".p2align 4\n"
        "21:\n"
        "mov eax, [rdx]\n"
        "test eax, eax\n jz 22f\n"
        "movd xmm2, eax\n"
        "punpcklbw xmm2, xmm8\n"        /* [m0, m1, m2, m3, 0,0,0,0] */
        "punpcklwd xmm2, xmm2\n"        /* [m0,m0, m1,m1, m2,m2, m3,m3] */
        "pshufd xmm3, xmm2, 0xFA\n"     /* [m2*4, m3*4] */
        "pshufd xmm2, xmm2, 0x50\n"     /* [m0*4, m1*4] */
        "movdqu xmm0, [rsi]\n"
        "movdqa xmm1, xmm0\n"
        "punpcklbw xmm0, xmm8\n"
        "punpckhbw xmm1, xmm8\n"
        "pmullw xmm0, xmm2\n pmullw xmm1, xmm3\n"
        "paddw xmm0, xmm9\n paddw xmm1, xmm9\n"
        "movdqa xmm4, xmm0\n psrlw xmm4, 8\n paddw xmm0, xmm4\n psrlw xmm0, 8\n"
        "movdqa xmm5, xmm1\n psrlw xmm5, 8\n paddw xmm1, xmm5\n psrlw xmm1, 8\n"
        "pshuflw xmm2, xmm0, 0xFF\n pshufhw xmm2, xmm2, 0xFF\n movdqa xmm4, xmm10\n psubw xmm4, xmm2\n"
        "pshuflw xmm3, xmm1, 0xFF\n pshufhw xmm3, xmm3, 0xFF\n movdqa xmm5, xmm10\n psubw xmm5, xmm3\n"
        "movdqu xmm6, [rdi]\n"
        "movdqa xmm7, xmm6\n"
        "punpcklbw xmm6, xmm8\n"
        "punpckhbw xmm7, xmm8\n"
        "pmullw xmm6, xmm4\n pmullw xmm7, xmm5\n"
        "paddw xmm6, xmm9\n paddw xmm7, xmm9\n"
        "movdqa xmm2, xmm6\n psrlw xmm2, 8\n paddw xmm6, xmm2\n psrlw xmm6, 8\n"
        "movdqa xmm3, xmm7\n psrlw xmm3, 8\n paddw xmm7, xmm3\n psrlw xmm7, 8\n"
        "paddw xmm6, xmm0\n paddw xmm7, xmm1\n"
        "packuswb xmm6, xmm7\n"
        "movdqu [rdi], xmm6\n"
        "22:\n"
        "add rdi, 16\n"
        "add rsi, 16\n"
        "add rdx, 4\n"
        "sub rcx, 4\n"
        "cmp rcx, 4\n jae 21b\n"
        /* Scalar tail (1 pixel at a time via SSE2 1-px path: zero scalar channel sprawl) */
        "30:\n"
        "test rcx, rcx\n jz 99f\n"
        "pxor xmm8, xmm8\n"
        "mov eax, 0x00800080\n movd xmm9, eax\n pshufd xmm9, xmm9, 0\n"
        "mov eax, 0x00ff00ff\n movd xmm10, eax\n pshufd xmm10, xmm10, 0\n"
        ".p2align 4\n"
        "31:\n"
        "movzx eax, byte ptr [rdx]\n"
        "test eax, eax\n jz 32f\n"
        "movd xmm2, eax\n pshuflw xmm2, xmm2, 0\n"
        "movd xmm0, dword ptr [rsi]\n punpcklbw xmm0, xmm8\n"
        "pmullw xmm0, xmm2\n paddw xmm0, xmm9\n movdqa xmm4, xmm0\n psrlw xmm4, 8\n paddw xmm0, xmm4\n psrlw xmm0, 8\n"
        "pshuflw xmm2, xmm0, 0xFF\n movdqa xmm4, xmm10\n psubw xmm4, xmm2\n"
        "movd xmm6, dword ptr [rdi]\n punpcklbw xmm6, xmm8\n"
        "pmullw xmm6, xmm4\n paddw xmm6, xmm9\n movdqa xmm2, xmm6\n psrlw xmm2, 8\n paddw xmm6, xmm2\n psrlw xmm6, 8\n"
        "paddw xmm6, xmm0\n packuswb xmm6, xmm6\n"
        "movd dword ptr [rdi], xmm6\n"
        "32:\n"
        "add rdi, 4\n"
        "add rsi, 4\n"
        "inc rdx\n"
        "dec rcx\n jnz 31b\n"
        "99:\n"
#if COFF
        "movdqu xmm6, [rsp]\n movdqu xmm7, [rsp + 16]\n movdqu xmm8, [rsp + 32]\n"
        "movdqu xmm9, [rsp + 48]\n movdqu xmm10, [rsp + 64]\n add rsp, 80\n"
        "pop rdi\n pop rsi\n ret\n"
#else
        "ret\n"
#endif
        END(canvas_over_weighted_u32_row)

        /* ---- 5. canvas_swizzle_over_u32_row(dst, src, n) ---- */
        FUNC(canvas_swizzle_over_u32_row)
#if COFF
        "push rsi\n push rdi\n"
        "sub rsp, 64\n"
        "movdqu [rsp], xmm6\n movdqu [rsp + 16], xmm7\n"
        "movdqu [rsp + 32], xmm8\n movdqu [rsp + 48], xmm9\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* src */
        "mov rdx, r8\n"                 /* n */
#endif
        "test rdx, rdx\n jz 99f\n"
        "cmp rdx, 8\n jb 20f\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 11f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "11:\n"
        "cmp eax, 2\n jb 20f\n"
        /* AVX2 8 pixels/iter: fused vpshufb + vpmullw + vpaddusb */
        "vmovdqu ymm7, [rip + " PRIVATE(chot_swiz32) "]\n"
        "vmovdqu ymm8, [rip + " PRIVATE(chot_aidx32) "]\n"
        "mov eax, 0x00800080\n vmovd xmm9, eax\n vpbroadcastd ymm9, xmm9\n"
        "vpxor ymm6, ymm6, ymm6\n"
        ".p2align 4\n"
        "12:\n"
        "vmovdqu ymm0, [rsi]\n"
        "vpshufb ymm0, ymm0, ymm7\n"    /* swizzled src */
        "vpshufb ymm1, ymm0, ymm8\n"    /* alpha broadcast */
        "vpcmpeqb ymm2, ymm2, ymm2\n"   /* 0xFF */
        "vpsubb ymm1, ymm2, ymm1\n"     /* inv = 255 - sa */
        "vmovdqu ymm2, [rdi]\n"         /* dst */
        "vpunpcklbw ymm3, ymm2, ymm6\n"
        "vpunpckhbw ymm4, ymm2, ymm6\n"
        "vpunpcklbw ymm5, ymm1, ymm6\n"
        "vpunpckhbw ymm1, ymm1, ymm6\n"
        "vpmullw ymm3, ymm3, ymm5\n"
        "vpmullw ymm4, ymm4, ymm1\n"
        "vpaddw ymm3, ymm3, ymm9\n"
        "vpaddw ymm4, ymm4, ymm9\n"
        "vpsrlw ymm5, ymm3, 8\n"
        "vpsrlw ymm1, ymm4, 8\n"
        "vpaddw ymm3, ymm3, ymm5\n"
        "vpaddw ymm4, ymm4, ymm1\n"
        "vpsrlw ymm3, ymm3, 8\n"
        "vpsrlw ymm4, ymm4, 8\n"
        "vpackuswb ymm3, ymm3, ymm4\n"
        "vpaddusb ymm3, ymm3, ymm0\n"
        "vmovdqu [rdi], ymm3\n"
        "add rdi, 32\n"
        "add rsi, 32\n"
        "sub rdx, 8\n"
        "cmp rdx, 8\n jae 12b\n"
        "vzeroupper\n"
        /* SSE2 4 pixels/iter */
        "20:\n"
        "cmp rdx, 4\n jb 30f\n"
        "pxor xmm6, xmm6\n"
        "mov eax, 0x00800080\n movd xmm7, eax\n pshufd xmm7, xmm7, 0\n"
        "mov eax, 0x00ff00ff\n movd xmm8, eax\n pshufd xmm8, xmm8, 0\n"
        "mov eax, 0xff00ff00\n movd xmm9, eax\n pshufd xmm9, xmm9, 0\n"
        "21:\n"
        "movdqu xmm0, [rsi]\n"
        /* Pure SSE2 RB swizzle: AG kept via xmm9, B->R, R->B */
        "movdqa xmm1, xmm0\n pand xmm1, xmm9\n"
        "movdqa xmm2, xmm0\n pand xmm2, xmm8\n movdqa xmm3, xmm2\n"
        "pslld xmm2, 16\n psrld xmm3, 16\n"
        "por xmm1, xmm2\n por xmm1, xmm3\n" /* xmm1 = swizzled src (4 px) */
        /* Extract inv = 255 - sa into u16 lanes for lo (xmm2) & hi (xmm3) */
        "movdqa xmm0, xmm1\n punpcklbw xmm0, xmm6\n"
        "pshuflw xmm0, xmm0, 0xFF\n pshufhw xmm0, xmm0, 0xFF\n"
        "movdqa xmm2, xmm8\n psubw xmm2, xmm0\n"
        "movdqa xmm0, xmm1\n punpckhbw xmm0, xmm6\n"
        "pshuflw xmm0, xmm0, 0xFF\n pshufhw xmm0, xmm0, 0xFF\n"
        "movdqa xmm3, xmm8\n psubw xmm3, xmm0\n"
        /* Scale dst by inv */
        "movdqu xmm4, [rdi]\n movdqa xmm5, xmm4\n"
        "punpcklbw xmm4, xmm6\n punpckhbw xmm5, xmm6\n"
        "pmullw xmm4, xmm2\n pmullw xmm5, xmm3\n"
        "paddw xmm4, xmm7\n paddw xmm5, xmm7\n"
        "movdqa xmm2, xmm4\n psrlw xmm2, 8\n paddw xmm4, xmm2\n psrlw xmm4, 8\n"
        "movdqa xmm3, xmm5\n psrlw xmm3, 8\n paddw xmm5, xmm3\n psrlw xmm5, 8\n"
        "packuswb xmm4, xmm5\n"
        "paddusb xmm4, xmm1\n"
        "movdqu [rdi], xmm4\n"
        "add rdi, 16\n"
        "add rsi, 16\n"
        "sub rdx, 4\n"
        "cmp rdx, 4\n jae 21b\n"
        /* Scalar tail */
        "30:\n"
        "test rdx, rdx\n jz 99f\n"
        "pxor xmm6, xmm6\n"
        "mov eax, 0x00800080\n movd xmm7, eax\n pshufd xmm7, xmm7, 0\n"
        "mov eax, 0x00ff00ff\n movd xmm8, eax\n pshufd xmm8, xmm8, 0\n"
        ".p2align 4\n"
        "31:\n"
        "mov eax, [rsi]\n"
        "mov ecx, eax\n and ecx, 0xff00ff00\n"
        "mov r8d, eax\n shr r8d, 16\n and r8d, 0xff\n or ecx, r8d\n"
        "and eax, 0xff\n shl eax, 16\n or ecx, eax\n" /* ecx = swizzled src */
        "movd xmm1, ecx\n"
        "mov eax, ecx\n shr eax, 24\n mov r8d, 255\n sub r8d, eax\n"
        "movd xmm2, r8d\n pshuflw xmm2, xmm2, 0\n"
        "movd xmm4, dword ptr [rdi]\n punpcklbw xmm4, xmm6\n"
        "pmullw xmm4, xmm2\n paddw xmm4, xmm7\n movdqa xmm2, xmm4\n psrlw xmm2, 8\n paddw xmm4, xmm2\n psrlw xmm4, 8\n"
        "packuswb xmm4, xmm4\n paddusb xmm4, xmm1\n"
        "movd dword ptr [rdi], xmm4\n"
        "add rdi, 4\n"
        "add rsi, 4\n"
        "dec rdx\n jnz 31b\n"
        "99:\n"
#if COFF
        "movdqu xmm6, [rsp]\n movdqu xmm7, [rsp + 16]\n"
        "movdqu xmm8, [rsp + 32]\n movdqu xmm9, [rsp + 48]\n add rsp, 64\n"
        "pop rdi\n pop rsi\n ret\n"
#else
        "ret\n"
#endif
        END(canvas_swizzle_over_u32_row)

        /* ---- 6. canvas_swizzle_copy_out_u32_row(dst, src, n) ---- */
        FUNC(canvas_swizzle_copy_out_u32_row)
#if COFF
        "push rsi\n push rdi\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* src */
        "mov rdx, r8\n"                 /* n */
#endif
        "test rdx, rdx\n jz 99f\n"
        "cmp rdx, 8\n jb 20f\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 11f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "11:\n"
        "cmp eax, 2\n jb 20f\n"
        /* AVX2 path */
        "vmovdqu ymm1, [rip + " PRIVATE(chot_swiz32) "]\n"
        "test rdi, 3\n jnz 15f\n"       /* misaligned < 4B -> unaligned vmovdqu */
        /* Align dst to 32 bytes for vmovntdq */
        ".p2align 4\n"
        "12:\n"
        "test rdi, 31\n jz 13f\n"
        "test rdx, rdx\n jz 18f\n"
        "mov eax, [rsi]\n mov ecx, eax\n and ecx, 0xff00ff00\n"
        "mov r8d, eax\n shr r8d, 16\n and r8d, 0xff\n or ecx, r8d\n"
        "and eax, 0xff\n shl eax, 16\n or ecx, eax\n"
        "mov [rdi], ecx\n"
        "add rdi, 4\n add rsi, 4\n dec rdx\n jmp 12b\n"
        "13:\n"
        "cmp rdx, 8\n jb 18f\n"
        ".p2align 4\n"
        "14:\n"
        "vmovdqu ymm0, [rsi]\n"
        "vpshufb ymm0, ymm0, ymm1\n"
        "vmovntdq [rdi], ymm0\n"
        "add rdi, 32\n add rsi, 32\n"
        "sub rdx, 8\n cmp rdx, 8\n jae 14b\n"
        "sfence\n"
        "jmp 18f\n"
        /* Unaligned AVX2 fallback (only if dst not 4-byte aligned) */
        ".p2align 4\n"
        "15:\n"
        "vmovdqu ymm0, [rsi]\n"
        "vpshufb ymm0, ymm0, ymm1\n"
        "vmovdqu [rdi], ymm0\n"
        "add rdi, 32\n add rsi, 32\n"
        "sub rdx, 8\n cmp rdx, 8\n jae 15b\n"
        "18:\n"
        "vzeroupper\n"
        "jmp 30f\n"
        /* SSE2 streaming path */
        "20:\n"
        "cmp rdx, 4\n jb 30f\n"
        "mov eax, 0xff00ff00\n movd xmm4, eax\n pshufd xmm4, xmm4, 0\n"
        "mov eax, 0x00ff00ff\n movd xmm5, eax\n pshufd xmm5, xmm5, 0\n"
        "test rdi, 3\n jnz 25f\n"
        ".p2align 4\n"
        "22:\n"
        "test rdi, 15\n jz 23f\n"
        "test rdx, rdx\n jz 99f\n"
        "mov eax, [rsi]\n mov ecx, eax\n and ecx, 0xff00ff00\n"
        "mov r8d, eax\n shr r8d, 16\n and r8d, 0xff\n or ecx, r8d\n"
        "and eax, 0xff\n shl eax, 16\n or ecx, eax\n"
        "mov [rdi], ecx\n"
        "add rdi, 4\n add rsi, 4\n dec rdx\n jmp 22b\n"
        "23:\n"
        "cmp rdx, 4\n jb 30f\n"
        ".p2align 4\n"
        "24:\n"
        "movdqu xmm0, [rsi]\n"
        "movdqa xmm1, xmm0\n pand xmm1, xmm4\n"
        "movdqa xmm2, xmm0\n pand xmm2, xmm5\n movdqa xmm3, xmm2\n"
        "pslld xmm2, 16\n psrld xmm3, 16\n"
        "por xmm1, xmm2\n por xmm1, xmm3\n"
        "movntdq [rdi], xmm1\n"
        "add rdi, 16\n add rsi, 16\n"
        "sub rdx, 4\n cmp rdx, 4\n jae 24b\n"
        "sfence\n"
        "jmp 30f\n"
        ".p2align 4\n"
        "25:\n"
        "movdqu xmm0, [rsi]\n"
        "movdqa xmm1, xmm0\n pand xmm1, xmm4\n"
        "movdqa xmm2, xmm0\n pand xmm2, xmm5\n movdqa xmm3, xmm2\n"
        "pslld xmm2, 16\n psrld xmm3, 16\n"
        "por xmm1, xmm2\n por xmm1, xmm3\n"
        "movdqu [rdi], xmm1\n"
        "add rdi, 16\n add rsi, 16\n"
        "sub rdx, 4\n cmp rdx, 4\n jae 25b\n"
        /* Scalar tail */
        "30:\n"
        "test rdx, rdx\n jz 99f\n"
        ".p2align 4\n"
        "31:\n"
        "mov eax, [rsi]\n"
        "mov ecx, eax\n and ecx, 0xff00ff00\n"
        "mov r8d, eax\n shr r8d, 16\n and r8d, 0xff\n or ecx, r8d\n"
        "and eax, 0xff\n shl eax, 16\n or ecx, eax\n"
        "mov [rdi], ecx\n"
        "add rdi, 4\n add rsi, 4\n"
        "dec rdx\n jnz 31b\n"
        "99:\n"
#if COFF
        "pop rdi\n pop rsi\n ret\n"
#else
        "ret\n"
#endif
        END(canvas_swizzle_copy_out_u32_row)

        /* ---- 7. wl_rect_sub(b, sub, out) ---- */
        FUNC(wl_rect_sub)
#if COFF
        "push rbx\n push rsi\n push rdi\n push r12\n push r13\n push r14\n"
        "mov rdi, rcx\n"                /* b */
        "mov rsi, rdx\n"                /* sub */
        "mov rdx, r8\n"                 /* out */
#else
        "push rbx\n push r12\n push r13\n push r14\n"
#endif
        "mov r8, [rdi]\n"               /* bx */
        "mov r9, [rdi + 8]\n"           /* by */
        "mov r10, [rdi + 16]\n"         /* bw */
        "mov r11, [rdi + 24]\n"         /* bh */
        "test r10, r10\n jle 98f\n"
        "test r11, r11\n jle 98f\n"
        "lea r12, [r8 + r10]\n"         /* bx2 */
        "lea r13, [r9 + r11]\n"         /* by2 */
        "mov rcx, [rsi]\n"              /* sx */
        "mov rbx, [rsi + 8]\n"          /* sy */
        "mov rax, [rsi + 16]\n add rax, rcx\n" /* sx2 */
        "mov r14, [rsi + 24]\n add r14, rbx\n" /* sy2 */
        "cmp r8, rcx\n cmovg rcx, r8\n"        /* rcx = x1 = max(bx, sx) */
        "cmp r9, rbx\n cmovg rbx, r9\n"        /* rbx = y1 = max(by, sy) */
        "cmp r12, rax\n cmovl rax, r12\n"      /* rax = x2 = min(bx2, sx2) */
        "cmp r13, r14\n cmovl r14, r13\n"      /* r14 = y2 = min(by2, sy2) */
        "cmp rax, rcx\n jle 90f\n"
        "cmp r14, rbx\n jle 90f\n"
        "mov rsi, rax\n"                /* rsi = x2 */
        "xor eax, eax\n"                /* cnt = 0 */
        /* 1. Top: if y1 > by */
        "cmp rbx, r9\n jle 11f\n"
        "mov rdi, rbx\n sub rdi, r9\n"
        "mov [rdx], r8\n mov [rdx + 8], r9\n mov [rdx + 16], r10\n mov [rdx + 24], rdi\n"
        "add rdx, 32\n inc rax\n"
        "11:\n"
        /* 2. Bottom: if y2 < by2 */
        "cmp r14, r13\n jge 12f\n"
        "mov rdi, r13\n sub rdi, r14\n"
        "mov [rdx], r8\n mov [rdx + 8], r14\n mov [rdx + 16], r10\n mov [rdx + 24], rdi\n"
        "add rdx, 32\n inc rax\n"
        "12:\n"
        /* 3. Left: if x1 > bx */
        "sub r14, rbx\n"                /* r14 = y2 - y1 */
        "cmp rcx, r8\n jle 13f\n"
        "mov rdi, rcx\n sub rdi, r8\n"
        "mov [rdx], r8\n mov [rdx + 8], rbx\n mov [rdx + 16], rdi\n mov [rdx + 24], r14\n"
        "add rdx, 32\n inc rax\n"
        "13:\n"
        /* 4. Right: if x2 < bx2 */
        "cmp rsi, r12\n jge 99f\n"
        "mov rdi, r12\n sub rdi, rsi\n"
        "mov [rdx], rsi\n mov [rdx + 8], rbx\n mov [rdx + 16], rdi\n mov [rdx + 24], r14\n"
        "inc rax\n jmp 99f\n"
        "90:\n"
        "mov [rdx], r8\n mov [rdx + 8], r9\n mov [rdx + 16], r10\n mov [rdx + 24], r11\n"
        "mov eax, 1\n"
        "jmp 99f\n"
        "98:\n"
        "xor eax, eax\n"
        "99:\n"
#if COFF
        "pop r14\n pop r13\n pop r12\n pop rdi\n pop rsi\n pop rbx\n ret\n"
#else
        "pop r14\n pop r13\n pop r12\n pop rbx\n ret\n"
#endif
        END(wl_rect_sub)

        /* ---- 8. wl_surface_hits_rects(rects, count, px, py) ---- */
        FUNC(wl_surface_hits_rects)
        "test " X64_ARG1 ", " X64_ARG1 "\n jle 90f\n"
        "10:\n"
        "mov r10, [" X64_ARG0 "]\n"     /* x */
        "cmp " X64_ARG2 ", r10\n jl 11f\n"
        "add r10, [" X64_ARG0 " + 16]\n" /* x + w */
        "cmp " X64_ARG2 ", r10\n jge 11f\n"
        "mov r11, [" X64_ARG0 " + 8]\n" /* y */
        "cmp " X64_ARG3 ", r11\n jl 11f\n"
        "add r11, [" X64_ARG0 " + 24]\n" /* y + h */
        "cmp " X64_ARG3 ", r11\n jl 91f\n"
        "11:\n"
        "add " X64_ARG0 ", 32\n"
        "dec " X64_ARG1 "\n jnz 10b\n"
        "90: xor eax, eax\n ret\n"
        "91: mov eax, 1\n ret\n"
        END(wl_surface_hits_rects)

        /* ---- 9. gpu_va_range_find(va, bytes, count, target) ---- */
        FUNC(gpu_va_range_find)
        "test " X64_ARG2 ", " X64_ARG2 "\n jz 90f\n"
        "xor eax, eax\n"
        "10:\n"
        "mov r10, [" X64_ARG0 " + rax * 8]\n"
        "test r10, r10\n jz 11f\n"
        "mov r11, " X64_ARG3 "\n"
        "sub r11, r10\n"                /* d = target - va[i], CF=1 iff target < va[i] */
        "jb 11f\n"
        "cmp r11, [" X64_ARG1 " + rax * 8]\n"
        "jb 99f\n"
        "11:\n"
        "inc rax\n"
        "cmp rax, " X64_ARG2 "\n jb 10b\n"
        "90: mov rax, -1\n"
        "99: ret\n"
        END(gpu_va_range_find)

        /* ---- 10. audio_gain_ramp_f32(dst, x, n, now, target, slope, peak, add) ---- */
        FUNC(audio_gain_ramp_f32)
#if COFF
        "push rsi\n push rdi\n sub rsp, 24\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* x */
        "mov rdx, r8\n"                 /* n */
        "mov rcx, r9\n"                 /* now */
        "movss xmm0, dword ptr [rsp + 80]\n" /* target */
        "movss xmm1, dword ptr [rsp + 88]\n" /* slope */
        "mov r8, [rsp + 96]\n"          /* peak */
        "mov r9d, dword ptr [rsp + 104]\n" /* add */
#else
        "sub rsp, 24\n"
#endif
        "test rdx, rdx\n jle 99f\n"
        "movss xmm2, dword ptr [rcx]\n" /* g = *now */
        "movss xmm3, dword ptr [r8]\n"  /* pk = *peak */
        "mov eax, 0x7fffffff\n movd xmm5, eax\n pshufd xmm5, xmm5, 0\n"
        "xorps xmm4, xmm4\n"
        "ucomiss xmm1, xmm4\n"
        "je 40f\n"                      /* slope == 0 -> steady state with g */
        "ja 10f\n"                      /* slope > 0 */
        /* slope < 0 */
        "ucomiss xmm2, xmm0\n"
        "jbe 39f\n"
        "cmp rdx, 4\n jl 25f\n"
        "shufps xmm3, xmm3, 0\n"
        ".p2align 4\n"
        "20:\n"
        "addss xmm2, xmm1\n maxss xmm2, xmm0\n movss dword ptr [rsp], xmm2\n"
        "addss xmm2, xmm1\n maxss xmm2, xmm0\n movss dword ptr [rsp + 4], xmm2\n"
        "addss xmm2, xmm1\n maxss xmm2, xmm0\n movss dword ptr [rsp + 8], xmm2\n"
        "addss xmm2, xmm1\n maxss xmm2, xmm0\n movss dword ptr [rsp + 12], xmm2\n"
        "movups xmm4, [rsi]\n mulps xmm4, [rsp]\n"
        "test r9d, r9d\n jz 21f\n"
        "movups [rsp], xmm4\n"
        "andps xmm4, xmm5\n maxps xmm4, xmm3\n movaps xmm3, xmm4\n"
        "movups xmm4, [rdi]\n addps xmm4, [rsp]\n movups [rdi], xmm4\n"
        "jmp 22f\n"
        "21:\n"
        "movups [rdi], xmm4\n"
        "andps xmm4, xmm5\n maxps xmm4, xmm3\n movaps xmm3, xmm4\n"
        "22:\n"
        "add rsi, 16\n add rdi, 16\n sub rdx, 4\n"
        "ucomiss xmm2, xmm0\n jbe 38f\n"
        "cmp rdx, 4\n jge 20b\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0x4E\n maxps xmm3, xmm4\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0xB1\n maxss xmm3, xmm4\n"
        "25:\n"
        "test rdx, rdx\n jz 95f\n"
        ".p2align 4\n"
        "26:\n"
        "addss xmm2, xmm1\n maxss xmm2, xmm0\n"
        "movss xmm4, dword ptr [rsi]\n mulss xmm4, xmm2\n"
        "movss dword ptr [rsp], xmm4\n"
        "andps xmm4, xmm5\n maxss xmm4, xmm3\n movss xmm3, xmm4\n"
        "movss xmm4, dword ptr [rsp]\n"
        "test r9d, r9d\n jz 27f\n addss xmm4, dword ptr [rdi]\n"
        "27:\n"
        "movss dword ptr [rdi], xmm4\n"
        "add rsi, 4\n add rdi, 4\n dec rdx\n jnz 26b\n"
        "jmp 95f\n"

        /* slope > 0 */
        "10:\n"
        "ucomiss xmm2, xmm0\n"
        "jae 39f\n"
        "cmp rdx, 4\n jl 15f\n"
        "shufps xmm3, xmm3, 0\n"
        ".p2align 4\n"
        "11:\n"
        "addss xmm2, xmm1\n minss xmm2, xmm0\n movss dword ptr [rsp], xmm2\n"
        "addss xmm2, xmm1\n minss xmm2, xmm0\n movss dword ptr [rsp + 4], xmm2\n"
        "addss xmm2, xmm1\n minss xmm2, xmm0\n movss dword ptr [rsp + 8], xmm2\n"
        "addss xmm2, xmm1\n minss xmm2, xmm0\n movss dword ptr [rsp + 12], xmm2\n"
        "movups xmm4, [rsi]\n mulps xmm4, [rsp]\n"
        "test r9d, r9d\n jz 12f\n"
        "movups [rsp], xmm4\n"
        "andps xmm4, xmm5\n maxps xmm4, xmm3\n movaps xmm3, xmm4\n"
        "movups xmm4, [rdi]\n addps xmm4, [rsp]\n movups [rdi], xmm4\n"
        "jmp 13f\n"
        "12:\n"
        "movups [rdi], xmm4\n"
        "andps xmm4, xmm5\n maxps xmm4, xmm3\n movaps xmm3, xmm4\n"
        "13:\n"
        "add rsi, 16\n add rdi, 16\n sub rdx, 4\n"
        "ucomiss xmm2, xmm0\n jae 38f\n"
        "cmp rdx, 4\n jge 11b\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0x4E\n maxps xmm3, xmm4\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0xB1\n maxss xmm3, xmm4\n"
        "15:\n"
        "test rdx, rdx\n jz 95f\n"
        ".p2align 4\n"
        "16:\n"
        "addss xmm2, xmm1\n minss xmm2, xmm0\n"
        "movss xmm4, dword ptr [rsi]\n mulss xmm4, xmm2\n"
        "movss dword ptr [rsp], xmm4\n"
        "andps xmm4, xmm5\n maxss xmm4, xmm3\n movss xmm3, xmm4\n"
        "movss xmm4, dword ptr [rsp]\n"
        "test r9d, r9d\n jz 17f\n addss xmm4, dword ptr [rdi]\n"
        "17:\n"
        "movss dword ptr [rdi], xmm4\n"
        "add rsi, 4\n add rdi, 4\n dec rdx\n jnz 16b\n"
        "jmp 95f\n"

        /* Steady state */
        "38:\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0x4E\n maxps xmm3, xmm4\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0xB1\n maxss xmm3, xmm4\n"
        "39:\n"
        "movss xmm2, xmm0\n"
        "40:\n"
        "cmp rdx, 4\n jl 45f\n"
        "shufps xmm2, xmm2, 0\n"
        "shufps xmm3, xmm3, 0\n"
        "test r9d, r9d\n jz 42f\n"
        ".p2align 4\n"
        "41:\n"
        "movups xmm4, [rsi]\n mulps xmm4, xmm2\n"
        "movups [rsp], xmm4\n"
        "andps xmm4, xmm5\n maxps xmm4, xmm3\n movaps xmm3, xmm4\n"
        "movups xmm4, [rdi]\n addps xmm4, [rsp]\n movups [rdi], xmm4\n"
        "add rsi, 16\n add rdi, 16\n sub rdx, 4\n cmp rdx, 4\n jge 41b\n"
        "jmp 44f\n"
        ".p2align 4\n"
        "42:\n"
        "movups xmm4, [rsi]\n mulps xmm4, xmm2\n"
        "movups [rdi], xmm4\n"
        "andps xmm4, xmm5\n maxps xmm4, xmm3\n movaps xmm3, xmm4\n"
        "add rsi, 16\n add rdi, 16\n sub rdx, 4\n cmp rdx, 4\n jge 42b\n"
        "44:\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0x4E\n maxps xmm3, xmm4\n"
        "movaps xmm4, xmm3\n shufps xmm4, xmm4, 0xB1\n maxss xmm3, xmm4\n"
        "45:\n"
        "test rdx, rdx\n jz 95f\n"
        ".p2align 4\n"
        "46:\n"
        "movss xmm4, dword ptr [rsi]\n mulss xmm4, xmm2\n"
        "movss dword ptr [rsp], xmm4\n"
        "andps xmm4, xmm5\n maxss xmm4, xmm3\n movss xmm3, xmm4\n"
        "movss xmm4, dword ptr [rsp]\n"
        "test r9d, r9d\n jz 47f\n addss xmm4, dword ptr [rdi]\n"
        "47:\n"
        "movss dword ptr [rdi], xmm4\n"
        "add rsi, 4\n add rdi, 4\n dec rdx\n jnz 46b\n"
        "95:\n"
        "movss dword ptr [rcx], xmm2\n"
        "movss dword ptr [r8], xmm3\n"
        "99:\n"
#if COFF
        "add rsp, 24\n pop rdi\n pop rsi\n ret\n"
#else
        "add rsp, 24\n ret\n"
#endif
        END(audio_gain_ramp_f32)

        /* ---- 11. audio_mono_mix_f32(dst, left, right, frames) ---- */
        FUNC(audio_mono_mix_f32)
#if COFF
        "push rsi\n push rdi\n"
        "mov rdi, rcx\n"                /* dst */
        "mov rsi, rdx\n"                /* left */
        "mov rdx, r8\n"                 /* right */
        "mov rcx, r9\n"                 /* frames */
#endif
        "test rcx, rcx\n jz 99f\n"
        "cmp rcx, 8\n jb 20f\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "test eax, eax\n jnz 11f\n"
        "call " SYM(chot_probe_feat) "\n"
        "movzx eax, byte ptr [rip + " PRIVATE(chot_x64_feat) "]\n"
        "11:\n"
        "cmp eax, 2\n jb 20f\n"
        /* AVX2 8 floats/iter */
        "mov eax, 0x3f000000\n vmovd xmm2, eax\n vbroadcastss ymm2, xmm2\n" /* 0.5f */
        "mov eax, 0xbf800000\n vmovd xmm3, eax\n vbroadcastss ymm3, xmm3\n" /* -1.0f */
        "mov eax, 0x3f800000\n vmovd xmm4, eax\n vbroadcastss ymm4, xmm4\n" /* 1.0f */
        ".p2align 4\n"
        "12:\n"
        "vmovups ymm0, [rsi]\n"
        "vaddps ymm0, ymm0, [rdx]\n"
        "vmulps ymm0, ymm0, ymm2\n"
        "vmaxps ymm0, ymm0, ymm3\n"
        "vminps ymm0, ymm0, ymm4\n"
        "vmovups [rdi], ymm0\n"
        "add rdi, 32\n add rsi, 32\n add rdx, 32\n"
        "sub rcx, 8\n cmp rcx, 8\n jae 12b\n"
        "vzeroupper\n"
        /* SSE2 4 floats/iter */
        "20:\n"
        "mov eax, 0x3f000000\n movd xmm2, eax\n shufps xmm2, xmm2, 0\n"
        "mov eax, 0xbf800000\n movd xmm3, eax\n shufps xmm3, xmm3, 0\n"
        "mov eax, 0x3f800000\n movd xmm4, eax\n shufps xmm4, xmm4, 0\n"
        "cmp rcx, 4\n jb 30f\n"
        ".p2align 4\n"
        "21:\n"
        "movups xmm0, [rsi]\n"
        "movups xmm1, [rdx]\n"
        "addps xmm0, xmm1\n"
        "mulps xmm0, xmm2\n"
        "maxps xmm0, xmm3\n"
        "minps xmm0, xmm4\n"
        "movups [rdi], xmm0\n"
        "add rdi, 16\n add rsi, 16\n add rdx, 16\n"
        "sub rcx, 4\n cmp rcx, 4\n jae 21b\n"
        /* Scalar tail */
        "30:\n"
        "test rcx, rcx\n jz 99f\n"
        ".p2align 4\n"
        "31:\n"
        "movss xmm0, dword ptr [rsi]\n"
        "addss xmm0, dword ptr [rdx]\n"
        "mulss xmm0, xmm2\n"
        "maxss xmm0, xmm3\n"
        "minss xmm0, xmm4\n"
        "movss dword ptr [rdi], xmm0\n"
        "add rdi, 4\n add rsi, 4\n add rdx, 4\n"
        "dec rcx\n jnz 31b\n"
        "99:\n"
#if COFF
        "pop rdi\n pop rsi\n ret\n"
#else
        "ret\n"
#endif
        END(audio_mono_mix_f32)

        CONSTANTS
        ".p2align 5\n"
        LABEL(PRIVATE(chot_swiz32))
        ".byte 2,1,0,3, 6,5,4,7, 10,9,8,11, 14,13,12,15\n"
        ".byte 2,1,0,3, 6,5,4,7, 10,9,8,11, 14,13,12,15\n"
        LABEL(PRIVATE(chot_aidx32))
        ".byte 3,3,3,3, 7,7,7,7, 11,11,11,11, 15,15,15,15\n"
        ".byte 3,3,3,3, 7,7,7,7, 11,11,11,11, 15,15,15,15\n"
        LABEL(PRIVATE(chot_mshuf32))
        ".byte 0,0x80,0,0x80,0,0x80,0,0x80, 1,0x80,1,0x80,1,0x80,1,0x80\n"
        ".byte 2,0x80,2,0x80,2,0x80,2,0x80, 3,0x80,3,0x80,3,0x80,3,0x80\n"

        BSS
        ".p2align 2\n"
        LABEL(PRIVATE(chot_x64_feat))
        ".space 4\n"

        TEXT
        ATT
);

/* ============================================================================
   RISCV64 (RV64IMAFD) IMPLEMENTATION
   ============================================================================ */
#elif RISCV64

__asm__(
        TEXT

        /* ---- 1. wl_gather_lut_u32(a0=dst, a1=ox, a2=sw, a3=tw, a4=max_idx, a5=n) ---- */
        FUNC(wl_gather_lut_u32)
        "blez a5, 99f\n"
        "blez a3, 99f\n"
        "slli t0, a3, 1\n"              /* t0 = den = 2 * tw (> 0) */
        "slli t1, a1, 1\n"
        "addi t1, t1, 1\n"
        "mul t1, t1, a2\n"              /* t1 = num = (ox * 2 + 1) * sw */
        "slli t2, a2, 1\n"              /* t2 = step_num = 2 * sw */
        "bltz a2, 90f\n"
        "bltz t1, 90f\n"
        /* Fast DDA path: 2 divisions total */
        "divu t3, t1, t0\n"             /* t3 = q */
        "remu t4, t1, t0\n"             /* t4 = r */
        "divu t5, t2, t0\n"             /* t5 = step_q */
        "remu t6, t2, t0\n"             /* t6 = step_r */
        "10:\n"
        "mv a6, t3\n"
        "ble a6, a4, 11f\n"
        "mv a6, a4\n"
        "11:\n"
        "sw a6, 0(a0)\n"
        "addi a0, a0, 4\n"
        "add t3, t3, t5\n"
        "add t4, t4, t6\n"
        "sltu a7, t4, t0\n"             /* 1 if r < den, 0 if r >= den */
        "xori a7, a7, 1\n"              /* 1 if r >= den */
        "add t3, t3, a7\n"
        "neg a7, a7\n"
        "and a7, a7, t0\n"
        "sub t4, t4, a7\n"
        "addi a5, a5, -1\n"
        "bnez a5, 10b\n"
        "ret\n"
        /* Slow path: exact signed truncating division per step */
        "90:\n"
        "div t3, t1, t0\n"
        "bgez t3, 91f\n"
        "li t3, 0\n"
        "91:\n"
        "ble t3, a4, 92f\n"
        "mv t3, a4\n"
        "92:\n"
        "sw t3, 0(a0)\n"
        "addi a0, a0, 4\n"
        "add t1, t1, t2\n"
        "addi a5, a5, -1\n"
        "bnez a5, 90b\n"
        "99: ret\n"
        END(wl_gather_lut_u32)

        /* ---- 2. wl_gather_row_u32(a0=dst, a1=src, a2=cols, a3=n) ---- */
        FUNC(wl_gather_row_u32)
        "blez a3, 99f\n"
        "li t6, 4\n"
        "blt a3, t6, 20f\n"
        "10:\n"
        "lwu t0, 0(a2)\n lwu t1, 4(a2)\n lwu t2, 8(a2)\n lwu t3, 12(a2)\n"
        "slli t0, t0, 2\n slli t1, t1, 2\n slli t2, t2, 2\n slli t3, t3, 2\n"
        "add t0, a1, t0\n add t1, a1, t1\n add t2, a1, t2\n add t3, a1, t3\n"
        "lw t0, 0(t0)\n lw t1, 0(t1)\n lw t2, 0(t2)\n lw t3, 0(t3)\n"
        "sw t0, 0(a0)\n sw t1, 4(a0)\n sw t2, 8(a0)\n sw t3, 12(a0)\n"
        "addi a2, a2, 16\n addi a0, a0, 16\n addi a3, a3, -4\n"
        "bge a3, t6, 10b\n"
        "20:\n"
        "beqz a3, 99f\n"
        "21:\n"
        "lwu t0, 0(a2)\n slli t0, t0, 2\n add t0, a1, t0\n lw t0, 0(t0)\n"
        "sw t0, 0(a0)\n"
        "addi a2, a2, 4\n addi a0, a0, 4\n addi a3, a3, -1\n"
        "bnez a3, 21b\n"
        "99: ret\n"
        END(wl_gather_row_u32)

        /* ---- 3. gpu_scale_lut_u32(a0=dst, a1=fx, a2=step, a3=count, a4=max_idx, a5=lead) ---- */
        FUNC(gpu_scale_lut_u32)
        "slli a3, a3, 32\n srli a3, a3, 32\n"
        "beqz a3, 99f\n"
        "slli a4, a4, 32\n srli a4, a4, 32\n"
        "slli a5, a5, 32\n srli a5, a5, 32\n"
        "mul t0, a5, a2\n add a1, a1, t0\n"
        "10:\n"
        "srli t0, a1, 24\n"
        "bleu t0, a4, 11f\n"
        "mv t0, a4\n"
        "11:\n"
        "sw t0, 0(a0)\n"
        "addi a0, a0, 4\n"
        "add a1, a1, a2\n"
        "addi a3, a3, -1\n"
        "bnez a3, 10b\n"
        "99: ret\n"
        END(gpu_scale_lut_u32)

        /* ---- 4. canvas_over_weighted_u32_row(a0=dst, a1=src, a2=mask, a3=n) ---- */
        FUNC(canvas_over_weighted_u32_row)
        "beqz a3, 99f\n"
        "li a7, 255\n"
        "10:\n"
        "lbu t0, 0(a2)\n"
        "beqz t0, 19f\n"
        "lwu t1, 0(a1)\n"               /* src */
        "lwu t2, 0(a0)\n"               /* dst */
        /* Scale src channels */
        "andi t3, t1, 255\n mul t3, t3, t0\n addi t3, t3, 128\n srli t4, t3, 8\n add t3, t3, t4\n srli t3, t3, 8\n"
        "srli t4, t1, 8\n andi t4, t4, 255\n mul t4, t4, t0\n addi t4, t4, 128\n srli t5, t4, 8\n add t4, t4, t5\n srli t4, t4, 8\n"
        "srli t5, t1, 16\n andi t5, t5, 255\n mul t5, t5, t0\n addi t5, t5, 128\n srli t6, t5, 8\n add t5, t5, t6\n srli t5, t5, 8\n"
        "srli t6, t1, 24\n mul t6, t6, t0\n addi t6, t6, 128\n srli a4, t6, 8\n add t6, t6, a4\n srli t6, t6, 8\n"
        "sub a4, a7, t6\n"              /* a4 = inv = 255 - sa */
        /* Scale dst channels + saturating add */
        "andi a5, t2, 255\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t3, t3, a5\n bleu t3, a7, 11f\n mv t3, a7\n 11:\n"
        "srli a5, t2, 8\n andi a5, a5, 255\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t4, t4, a5\n bleu t4, a7, 12f\n mv t4, a7\n 12:\n"
        "srli a5, t2, 16\n andi a5, a5, 255\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t5, t5, a5\n bleu t5, a7, 13f\n mv t5, a7\n 13:\n"
        "srli a5, t2, 24\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t6, t6, a5\n bleu t6, a7, 14f\n mv t6, a7\n 14:\n"
        "slli t4, t4, 8\n slli t5, t5, 16\n slli t6, t6, 24\n"
        "or t3, t3, t4\n or t3, t3, t5\n or t3, t3, t6\n"
        "sw t3, 0(a0)\n"
        "19:\n"
        "addi a0, a0, 4\n addi a1, a1, 4\n addi a2, a2, 1\n addi a3, a3, -1\n"
        "bnez a3, 10b\n"
        "99: ret\n"
        END(canvas_over_weighted_u32_row)

        /* ---- 5. canvas_swizzle_over_u32_row(a0=dst, a1=src, a2=n) ---- */
        FUNC(canvas_swizzle_over_u32_row)
        "beqz a2, 99f\n"
        "li a7, 255\n"
        "10:\n"
        "lwu t1, 0(a1)\n"
        "lwu t2, 0(a0)\n"
        "srli t3, t1, 16\n andi t3, t3, 255\n"  /* c0 = R */
        "srli t4, t1, 8\n andi t4, t4, 255\n"   /* c1 = G */
        "andi t5, t1, 255\n"                    /* c2 = B */
        "srli t6, t1, 24\n"                     /* c3 = A */
        "sub a4, a7, t6\n"                      /* inv = 255 - sa */
        "andi a5, t2, 255\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t3, t3, a5\n bleu t3, a7, 11f\n mv t3, a7\n 11:\n"
        "srli a5, t2, 8\n andi a5, a5, 255\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t4, t4, a5\n bleu t4, a7, 12f\n mv t4, a7\n 12:\n"
        "srli a5, t2, 16\n andi a5, a5, 255\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t5, t5, a5\n bleu t5, a7, 13f\n mv t5, a7\n 13:\n"
        "srli a5, t2, 24\n mul a5, a5, a4\n addi a5, a5, 128\n srli a6, a5, 8\n add a5, a5, a6\n srli a5, a5, 8\n add t6, t6, a5\n bleu t6, a7, 14f\n mv t6, a7\n 14:\n"
        "slli t4, t4, 8\n slli t5, t5, 16\n slli t6, t6, 24\n"
        "or t3, t3, t4\n or t3, t3, t5\n or t3, t3, t6\n"
        "sw t3, 0(a0)\n"
        "addi a0, a0, 4\n addi a1, a1, 4\n addi a2, a2, -1\n"
        "bnez a2, 10b\n"
        "99: ret\n"
        END(canvas_swizzle_over_u32_row)

        /* ---- 6. canvas_swizzle_copy_out_u32_row(a0=dst, a1=src, a2=n) ---- */
        FUNC(canvas_swizzle_copy_out_u32_row)
        "beqz a2, 99f\n"
        "li t5, 0xff00ff00\n"
        "10:\n"
        "lwu t0, 0(a1)\n"
        "and t1, t0, t5\n"
        "srli t2, t0, 16\n andi t2, t2, 255\n or t1, t1, t2\n"
        "andi t2, t0, 255\n slli t2, t2, 16\n or t1, t1, t2\n"
        "sw t1, 0(a0)\n"
        "addi a0, a0, 4\n addi a1, a1, 4\n addi a2, a2, -1\n"
        "bnez a2, 10b\n"
        "99: ret\n"
        END(canvas_swizzle_copy_out_u32_row)

        /* ---- 7. wl_rect_sub(a0=b, a1=sub, a2=out) ---- */
        FUNC(wl_rect_sub)
        "ld t0, 0(a0)\n ld t1, 8(a0)\n ld t2, 16(a0)\n ld t3, 24(a0)\n"
        "blez t2, 98f\n blez t3, 98f\n"
        "add t4, t0, t2\n"              /* bx2 */
        "add t5, t1, t3\n"              /* by2 */
        "ld a3, 0(a1)\n ld a4, 8(a1)\n ld a5, 16(a1)\n ld a6, 24(a1)\n"
        "add a5, a3, a5\n"              /* sx2 */
        "add a6, a4, a6\n"              /* sy2 */
        "bge a3, t0, 11f\n mv a3, t0\n 11:\n"   /* a3 = x1 */
        "bge a4, t1, 12f\n mv a4, t1\n 12:\n"   /* a4 = y1 */
        "ble a5, t4, 13f\n mv a5, t4\n 13:\n"   /* a5 = x2 */
        "ble a6, t5, 14f\n mv a6, t5\n 14:\n"   /* a6 = y2 */
        "ble a5, a3, 90f\n"
        "ble a6, a4, 90f\n"
        "li a0, 0\n"                    /* cnt = 0 */
        /* 1. Top */
        "ble a4, t1, 21f\n"
        "sub t6, a4, t1\n"
        "sd t0, 0(a2)\n sd t1, 8(a2)\n sd t2, 16(a2)\n sd t6, 24(a2)\n"
        "addi a2, a2, 32\n addi a0, a0, 1\n"
        "21:\n"
        /* 2. Bottom */
        "bge a6, t5, 22f\n"
        "sub t6, t5, a6\n"
        "sd t0, 0(a2)\n sd a6, 8(a2)\n sd t2, 16(a2)\n sd t6, 24(a2)\n"
        "addi a2, a2, 32\n addi a0, a0, 1\n"
        "22:\n"
        /* 3. Left */
        "sub a7, a6, a4\n"              /* y2 - y1 */
        "ble a3, t0, 23f\n"
        "sub t6, a3, t0\n"
        "sd t0, 0(a2)\n sd a4, 8(a2)\n sd t6, 16(a2)\n sd a7, 24(a2)\n"
        "addi a2, a2, 32\n addi a0, a0, 1\n"
        "23:\n"
        /* 4. Right */
        "bge a5, t4, 99f\n"
        "sub t6, t4, a5\n"
        "sd a5, 0(a2)\n sd a4, 8(a2)\n sd t6, 16(a2)\n sd a7, 24(a2)\n"
        "addi a0, a0, 1\n ret\n"
        "90:\n"
        "sd t0, 0(a2)\n sd t1, 8(a2)\n sd t2, 16(a2)\n sd t3, 24(a2)\n"
        "li a0, 1\n"
        "99: ret\n"
        "98: li a0, 0\n ret\n"
        END(wl_rect_sub)

        /* ---- 8. wl_surface_hits_rects(a0=rects, a1=count, a2=px, a3=py) ---- */
        FUNC(wl_surface_hits_rects)
        "blez a1, 90f\n"
        "10:\n"
        "ld t0, 0(a0)\n blt a2, t0, 11f\n"
        "ld t1, 16(a0)\n add t0, t0, t1\n bge a2, t0, 11f\n"
        "ld t2, 8(a0)\n blt a3, t2, 11f\n"
        "ld t3, 24(a0)\n add t2, t2, t3\n blt a3, t2, 91f\n"
        "11:\n"
        "addi a0, a0, 32\n addi a1, a1, -1\n bnez a1, 10b\n"
        "90: li a0, 0\n ret\n"
        "91: li a0, 1\n ret\n"
        END(wl_surface_hits_rects)

        /* ---- 9. gpu_va_range_find(a0=va, a1=bytes, a2=count, a3=target) ---- */
        FUNC(gpu_va_range_find)
        "beqz a2, 90f\n"
        "li t0, 0\n"
        "10:\n"
        "ld t1, 0(a0)\n"
        "beqz t1, 11f\n"
        "bltu a3, t1, 11f\n"
        "sub t2, a3, t1\n"
        "ld t3, 0(a1)\n"
        "bltu t2, t3, 91f\n"
        "11:\n"
        "addi a0, a0, 8\n addi a1, a1, 8\n addi t0, t0, 1\n"
        "bltu t0, a2, 10b\n"
        "90: li a0, -1\n ret\n"
        "91: mv a0, t0\n ret\n"
        END(gpu_va_range_find)

        /* ---- 10. audio_gain_ramp_f32(a0=dst, a1=x, a2=n, a3=now, fa0=target, fa1=slope, a4=peak, a5=add) ---- */
        FUNC(audio_gain_ramp_f32)
        "blez a2, 99f\n"
        "flw ft0, 0(a3)\n"              /* ft0 = g */
        "flw ft1, 0(a4)\n"              /* ft1 = pk */
        "fmv.w.x ft2, zero\n"           /* ft2 = 0.0f */
        "flt.s t0, ft2, fa1\n"          /* t0 = (slope > 0) */
        "flt.s t1, fa1, ft2\n"          /* t1 = (slope < 0) */
        "10:\n"
        "fadd.s ft0, ft0, fa1\n"
        "beqz t0, 11f\n"
        "flt.s t2, fa0, ft0\n beqz t2, 12f\n fmv.s ft0, fa0\n j 12f\n"
        "11:\n"
        "beqz t1, 12f\n"
        "flt.s t2, ft0, fa0\n beqz t2, 12f\n fmv.s ft0, fa0\n"
        "12:\n"
        "flw ft3, 0(a1)\n"
        "fmul.s ft3, ft3, ft0\n"
        "fabs.s ft4, ft3\n"
        "flt.s t2, ft1, ft4\n beqz t2, 13f\n fmv.s ft1, ft4\n"
        "13:\n"
        "beqz a5, 14f\n"
        "flw ft4, 0(a0)\n fadd.s ft3, ft3, ft4\n"
        "14:\n"
        "fsw ft3, 0(a0)\n"
        "addi a0, a0, 4\n addi a1, a1, 4\n addi a2, a2, -1\n"
        "bnez a2, 10b\n"
        "fsw ft0, 0(a3)\n"
        "fsw ft1, 0(a4)\n"
        "99: ret\n"
        END(audio_gain_ramp_f32)

        /* ---- 11. audio_mono_mix_f32(a0=dst, a1=left, a2=right, a3=frames) ---- */
        FUNC(audio_mono_mix_f32)
        "beqz a3, 99f\n"
        "li t0, 0x3f000000\n fmv.w.x ft0, t0\n" /* 0.5f */
        "li t0, 0xbf800000\n fmv.w.x ft1, t0\n" /* -1.0f */
        "li t0, 0x3f800000\n fmv.w.x ft2, t0\n" /* 1.0f */
        "10:\n"
        "flw ft3, 0(a1)\n"
        "flw ft4, 0(a2)\n"
        "fadd.s ft3, ft3, ft4\n"
        "fmul.s ft3, ft3, ft0\n"
        "fmax.s ft3, ft3, ft1\n"
        "fmin.s ft3, ft3, ft2\n"
        "fsw ft3, 0(a0)\n"
        "addi a0, a0, 4\n addi a1, a1, 4\n addi a2, a2, 4\n addi a3, a3, -1\n"
        "bnez a3, 10b\n"
        "99: ret\n"
        END(audio_mono_mix_f32)
);

#endif /* ARM64 / X64 / RISCV64 */

#endif /* CANVAS_HOT_ASM_IMPLEMENTATION */
