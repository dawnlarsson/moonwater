/*
        Pure 3-ISA assembly hot canvas/GPU/Wayland kernels (ARM64 NEON, X86-64 SSE2, RISCV64 RV64IM).
        Zero C function bodies, zero allocations, zero syscalls, zero .data/.rodata tables,
        freestanding (-nostdinc) safe, Mach-O / ELF / Windows x64 COFF compatible.

        Functions:
          1. gpu_radii                        : box corner-radii proportional scaling (gpu.c)
          2. gpu_record_holds                 : scene record full-cell occlusion & 64x64 tile bounds (gpu.c)
          3. wayland_pack_event               : Wayland wire event packing with 0..4 word fast paths (wayland.c)
          4. wl_damage_clip_box               : Wayland damage-rect array clip & bounding-box union (wayland_host.c)
          5. canvas_cover_broadcast_u32       : 8-bit cover -> u32 0x01010101 broadcast (16 px/iter SIMD) (compose.c)
          6. canvas_cover_tint_u32            : 8-bit cover -> exact /255 premul ARGB tint (8 px/iter SIMD) (compose.c)
          7. canvas_pack_2101010_over_u32_row : fused ABGR2101010 unpack + premul src-over row (4 px/iter SIMD) (compose.c)

        Include normally (or compile standalone) to emit declarations + assembly routines.
        Define CANVAS_HOT2_DECLARATIONS_ONLY before including to emit prototypes only.
*/
#ifndef LIB_CANVAS_HOT2_H
#define LIB_CANVAS_HOT2_H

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


void gpu_radii(unsigned int *r);
int  gpu_record_holds(const unsigned int *r, unsigned int dx0, unsigned int dy0,
                      unsigned int dx1, unsigned int dy1, unsigned int *cells);
int  wayland_pack_event(unsigned char *out, unsigned long cap, unsigned long *len,
                        unsigned int object, unsigned int opcode,
                        const unsigned int *words, long count);
int  wl_damage_clip_box(const long *rects, long count, long ox, long oy,
                        long width, long height, int out_box[4]);
void canvas_cover_broadcast_u32(unsigned int *dst, const unsigned char *cov, unsigned long n);
void canvas_cover_tint_u32(unsigned int *dst, const unsigned char *cov, unsigned long n,
                           unsigned int premul_argb);
void canvas_pack_2101010_over_u32_row(unsigned int *dst, const unsigned int *src, unsigned long n);

#endif /* LIB_CANVAS_HOT2_H */

#if !defined(CANVAS_HOT2_DECLARATIONS_ONLY) && !defined(CANVAS_HOT2_ASM_NO_IMPL) && !defined(CANVAS_HOT2_EMITTED)
#define CANVAS_HOT2_EMITTED 1

/* ========================================================================== */
/*                              ARM64 (NEON)                                  */
/* ========================================================================== */
#if ARM64

__asm__(
        TEXT

        /* 1. void gpu_radii(unsigned int *r)
           x0 = r
           w = (long long)((int)r[3] - (int)r[1])
           h = (long long)((int)r[4] - (int)r[2])
        */
        FUNC(gpu_radii)
        BTI_C
        "ldp w1, w2, [x0, #4]\n"       /* w1 = r[1], w2 = r[2] */
        "ldp w3, w4, [x0, #12]\n"      /* w3 = r[3], w4 = r[4] */
        "sub w3, w3, w1\n"             /* (int)r[3] - (int)r[1] */
        "sub w4, w4, w2\n"             /* (int)r[4] - (int)r[2] */
        "sxtw x3, w3\n"                /* x3 = w */
        "sxtw x4, w4\n"                /* x4 = h */
        "cmp x3, #0\n"
        "b.le 99f\n"
        "cmp x4, #0\n"
        "b.le 99f\n"
        "ldp w5, w6, [x0, #24]\n"      /* w5 = r[6] (rx), w6 = r[7] (ry) */
        "sxtw x5, w5\n"
        "sxtw x6, w6\n"
        "mov x7, #65536\n"             /* f = 65536 */
        "cmp x5, #0\n"
        "b.le 91f\n"
        "lsl x8, x5, #1\n"             /* 2 * rx */
        "cmp x8, x3\n"
        "b.le 91f\n"
        "lsl x9, x3, #16\n"            /* w << 16 */
        "udiv x7, x9, x8\n"            /* f = (w << 16) / (2 * rx) */
        "91:\n"
        "cmp x6, #0\n"
        "b.le 92f\n"
        "lsl x8, x6, #1\n"             /* 2 * ry */
        "cmp x8, x4\n"
        "b.le 92f\n"
        "lsl x9, x4, #16\n"            /* h << 16 */
        "udiv x10, x9, x8\n"           /* fy = (h << 16) / (2 * ry) */
        "cmp x10, x7\n"
        "csel x7, x10, x7, lt\n"       /* if (fy < f) f = fy */
        "92:\n"
        "cmp x7, #65536\n"
        "b.ge 99f\n"
        "mul x5, x5, x7\n"
        "mul x6, x6, x7\n"
        "asr x5, x5, #16\n"
        "asr x6, x6, #16\n"
        "stp w5, w6, [x0, #24]\n"
        "99:\n"
        "ret\n"
        END(gpu_radii)

        /* 2. int gpu_record_holds(const unsigned int *r, u32 dx0, u32 dy0, u32 dx1, u32 dy1, u32 *cells)
           x0=r, w1=dx0, w2=dy0, w3=dx1, w4=dy1, x5=cells
        */
        FUNC(gpu_record_holds)
        BTI_C
        "mov w1, w1\n"                 /* zero-extend dx0..dy1 to 64-bit */
        "mov w2, w2\n"
        "mov w3, w3\n"
        "mov w4, w4\n"
        "ldr w6, [x0]\n"               /* op = r[0] */
        "cbz w6, 91f\n"
        "bic w7, w6, #0xe0\n"
        "cmp w7, #4\n"
        "b.eq 91f\n"
        /* Box case: r[0] == 2 && r[5] >> 24 == 255 && (int)r[7] >= 0 && (int)r[6] >= 0 */
        "cmp w6, #2\n"
        "b.ne 98f\n"
        "ldr w7, [x0, #20]\n"          /* r[5] */
        "lsr w7, w7, #24\n"
        "cmp w7, #255\n"
        "b.ne 98f\n"
        "ldp w8, w9, [x0, #24]\n"      /* w8 = r[6] (rx), w9 = r[7] (ry) */
        "tbnz w8, #31, 98f\n"
        "tst w9, #0x80000000\n"
        "b.ne 98f\n"
        "sxtw x9, w9\n"                /* x9 = ry (>= 0) */
        "ldp w10, w11, [x0, #4]\n"     /* r[1], r[2] */
        "ldp w12, w13, [x0, #12]\n"    /* r[3], r[4] */
        "sxtw x10, w10\n"
        "sxtw x11, w11\n"
        "sxtw x12, w12\n"
        "sxtw x13, w13\n"
        "add x10, x10, #255\n"
        "asr x10, x10, #8\n"           /* x0 = (r[1] + 255) >> 8 */
        "asr x12, x12, #8\n"           /* x1 = r[3] >> 8 */
        "add x11, x11, x9\n"
        "add x11, x11, #255\n"
        "asr x11, x11, #8\n"           /* y0 = (r[2] + ry + 255) >> 8 */
        "sub x13, x13, x9\n"
        "asr x13, x13, #8\n"           /* y1 = (r[4] - ry) >> 8 */
        "b 92f\n"
        "91:\n"
        "ldp w10, w11, [x0, #4]\n"
        "ldp w12, w13, [x0, #12]\n"
        "sxtw x10, w10\n"              /* x0 */
        "sxtw x11, w11\n"              /* y0 */
        "sxtw x12, w12\n"              /* x1 */
        "sxtw x13, w13\n"              /* y1 */
        "92:\n"
        /* x0 = x0 <= dx0 ? dx0 : (x0 + 63) & ~63 */
        "add x14, x10, #63\n"
        "and x14, x14, #-64\n"
        "cmp x10, x1\n"
        "csel x10, x1, x14, le\n"
        /* y0 = y0 <= dy0 ? dy0 : (y0 + 63) & ~63 */
        "add x14, x11, #63\n"
        "and x14, x14, #-64\n"
        "cmp x11, x2\n"
        "csel x11, x2, x14, le\n"
        /* x1 = x1 >= dx1 ? dx1 : x1 & ~63 */
        "and x14, x12, #-64\n"
        "cmp x12, x3\n"
        "csel x12, x3, x14, ge\n"
        /* y1 = y1 >= dy1 ? dy1 : y1 & ~63 */
        "and x14, x13, #-64\n"
        "cmp x13, x4\n"
        "csel x13, x4, x14, ge\n"
        /* if (x0 >= x1 || y0 >= y1) return 0 */
        "cmp x10, x12\n"
        "b.ge 98f\n"
        "cmp x11, x13\n"
        "b.ge 98f\n"
        "sub x12, x12, #1\n"
        "sub x13, x13, #1\n"
        "lsr x10, x10, #6\n"
        "lsr x11, x11, #6\n"
        "lsr x12, x12, #6\n"
        "lsr x13, x13, #6\n"
        "stp w10, w11, [x5]\n"
        "stp w12, w13, [x5, #8]\n"
        "mov w0, #1\n"
        "ret\n"
        "98:\n"
        "mov w0, #0\n"
        "ret\n"
        END(gpu_record_holds)

        /* 3. int wayland_pack_event(u8 *out, ulong cap, ulong *len, u32 object, u32 opcode, const u32 *words, long count)
           x0=out, x1=cap, x2=len, w3=object, w4=opcode, x5=words, x6=count
        */
        FUNC(wayland_pack_event)
        BTI_C
        "cmp x6, #0\n"
        "b.lt 98f\n"
        "ldr x7, [x2]\n"               /* x7 = cur = *len */
        "cmp x7, x1\n"
        "b.hi 98f\n"
        "sub x8, x1, x7\n"             /* rem = cap - cur */
        "cmp x8, #8\n"
        "b.lo 98f\n"
        "sub x8, x8, #8\n"
        "lsr x8, x8, #2\n"             /* max_words = (rem - 8) >> 2 */
        "cmp x6, x8\n"
        "b.hi 98f\n"
        "lsl x9, x6, #2\n"
        "add x9, x9, #8\n"             /* x9 = bytes = 8 + count * 4 */
        "add x10, x0, x7\n"            /* x10 = dst = out + cur */
        "and w4, w4, #0xffff\n"
        "orr w4, w4, w9, lsl #16\n"    /* header word1 = (bytes << 16) | (opcode & 0xffff) */
        "stp w3, w4, [x10]\n"          /* write object + header */
        "add x7, x7, x9\n"             /* new_len = cur + bytes */
        "str x7, [x2]\n"               /* *len = new_len */
        "cbz x6, 97f\n"                /* count == 0 fast path */
        "add x10, x10, #8\n"           /* payload dst */
        "cmp x6, #4\n"
        "b.hi 95f\n"
        "cmp x6, #2\n"
        "b.lo 91f\n"                   /* count == 1 */
        "b.eq 92f\n"                   /* count == 2 */
        "cmp x6, #3\n"
        "b.eq 93f\n"                   /* count == 3 */
        /* count == 4 */
        "ldr q0, [x5]\n"
        "str q0, [x10]\n"
        "mov w0, #1\n"
        "ret\n"
        "93:\n"
        "ldr x11, [x5]\n"
        "ldr w12, [x5, #8]\n"
        "str x11, [x10]\n"
        "str w12, [x10, #8]\n"
        "mov w0, #1\n"
        "ret\n"
        "92:\n"
        "ldr x11, [x5]\n"
        "str x11, [x10]\n"
        "mov w0, #1\n"
        "ret\n"
        "91:\n"
        "ldr w11, [x5]\n"
        "str w11, [x10]\n"
        ".p2align 4\n"
        "97:\n"
        "mov w0, #1\n"
        "ret\n"
        ".p2align 4\n"
        "95:\n"                        /* general loop: count > 4 */
        "ldr q0, [x5], #16\n"
        "str q0, [x10], #16\n"
        "sub x6, x6, #4\n"
        "cmp x6, #4\n"
        "b.hs 95b\n"
        "cbz x6, 97b\n"
        ".p2align 4\n"
        "96:\n"
        "ldr w11, [x5], #4\n"
        "str w11, [x10], #4\n"
        "subs x6, x6, #1\n"
        "b.ne 96b\n"
        "mov w0, #1\n"
        "ret\n"
        "98:\n"
        "mov w0, #0\n"
        "ret\n"
        END(wayland_pack_event)

        /* 4. int wl_damage_clip_box(const long *rects, long count, long ox, long oy, long width, long height, int out_box[4])
           x0=rects, x1=count, x2=ox, x3=oy, x4=width, x5=height, x6=out_box
        */
        FUNC(wl_damage_clip_box)
        BTI_C
        "cmp x1, #0\n"
        "b.le 98f\n"
        "cmp x4, #0\n"
        "b.le 98f\n"
        "cmp x5, #0\n"
        "b.le 98f\n"
        "mov x7, x4\n"                 /* bx0 = width */
        "mov x8, x5\n"                 /* by0 = height */
        "mov x9, #0\n"                 /* bx1 = 0 */
        "mov x10, #0\n"                /* by1 = 0 */
        ".p2align 4\n"
        "91:\n"
        "ldp x11, x12, [x0]\n"         /* rx, ry */
        "ldp x13, x14, [x0, #16]\n"    /* rw, rh */
        "add x0, x0, #32\n"
        "add x11, x11, x2\n"           /* x0 = rx + ox */
        "add x12, x12, x3\n"           /* y0 = ry + oy */
        "add x13, x11, x13\n"          /* x1 = x0 + rw */
        "add x14, x12, x14\n"          /* y1 = y0 + rh */
        "cmp x11, #0\n"
        "csel x11, xzr, x11, lt\n"
        "cmp x12, #0\n"
        "csel x12, xzr, x12, lt\n"
        "cmp x13, x4\n"
        "csel x13, x4, x13, gt\n"
        "cmp x14, x5\n"
        "csel x14, x5, x14, gt\n"
        "cmp x13, x11\n"
        "b.le 92f\n"
        "cmp x14, x12\n"
        "b.le 92f\n"
        "cmp x11, x7\n"
        "csel x7, x11, x7, lt\n"
        "cmp x12, x8\n"
        "csel x8, x12, x8, lt\n"
        "cmp x13, x9\n"
        "csel x9, x13, x9, gt\n"
        "cmp x14, x10\n"
        "csel x10, x14, x10, gt\n"
        "92:\n"
        "subs x1, x1, #1\n"
        "b.ne 91b\n"
        "cmp x9, #0\n"
        "b.le 98f\n"
        "stp w7, w8, [x6]\n"
        "stp w9, w10, [x6, #8]\n"
        "mov w0, #1\n"
        "ret\n"
        "98:\n"
        "mov w0, #0\n"
        "ret\n"
        END(wl_damage_clip_box)

        /* 5. void canvas_cover_broadcast_u32(u32 *dst, const u8 *cov, ulong n)
           x0=dst, x1=cov, x2=n
           16 px/iter NEON zip1/zip2 + 4 px/iter tail + 1 px scalar tail.
        */
        FUNC(canvas_cover_broadcast_u32)
        BTI_C
        "cmp x2, #16\n"
        "b.lo 92f\n"
        ".p2align 4\n"
        "91:\n"
        "ldr q0, [x1], #16\n"
        "zip1 v1.16b, v0.16b, v0.16b\n"
        "zip2 v2.16b, v0.16b, v0.16b\n"
        "zip1 v3.8h, v1.8h, v1.8h\n"
        "zip2 v4.8h, v1.8h, v1.8h\n"
        "zip1 v5.8h, v2.8h, v2.8h\n"
        "zip2 v6.8h, v2.8h, v2.8h\n"
        "stp q3, q4, [x0], #32\n"
        "stp q5, q6, [x0], #32\n"
        "sub x2, x2, #16\n"
        "cmp x2, #16\n"
        "b.hs 91b\n"
        "92:\n"
        "cmp x2, #4\n"
        "b.lo 94f\n"
        ".p2align 4\n"
        "93:\n"
        "ldr s0, [x1], #4\n"
        "zip1 v0.8b, v0.8b, v0.8b\n"
        "zip1 v0.8h, v0.8h, v0.8h\n"
        "str q0, [x0], #16\n"
        "sub x2, x2, #4\n"
        "cmp x2, #4\n"
        "b.hs 93b\n"
        "94:\n"
        "cbz x2, 99f\n"
        "mov w4, #0x0101\n"
        "movk w4, #0x0101, lsl #16\n"
        ".p2align 4\n"
        "95:\n"
        "ldrb w3, [x1], #1\n"
        "mul w3, w3, w4\n"
        "str w3, [x0], #4\n"
        "subs x2, x2, #1\n"
        "b.ne 95b\n"
        "99:\n"
        "ret\n"
        END(canvas_cover_broadcast_u32)

        /* 6. void canvas_cover_tint_u32(u32 *dst, const u8 *cov, ulong n, u32 premul_argb)
           x0=dst, x1=cov, x2=n, w3=premul_argb
           8 px/iter NEON (usra + shrn/shrn2) + 1 px scalar SWAR tail.
        */
        FUNC(canvas_cover_tint_u32)
        BTI_C
        "cbz x2, 99f\n"
        "cmp x2, #8\n"
        "b.lo 94f\n"
        "dup v0.4s, w3\n"
        "uxtl v0.8h, v0.8b\n"          /* v0 = [cb,cg,cr,ca, cb,cg,cr,ca] */
        "movi v1.8h, #128\n"           /* v1 = 128 x 8 */
        ".p2align 4\n"
        "91:\n"
        "ldr d2, [x1], #8\n"
        "uxtl v2.8h, v2.8b\n"          /* [a0..a7] */
        "zip1 v3.8h, v2.8h, v2.8h\n"   /* [a0,a0, a1,a1, a2,a2, a3,a3] */
        "zip2 v4.8h, v2.8h, v2.8h\n"   /* [a4,a4, a5,a5, a6,a6, a7,a7] */
        "zip1 v5.4s, v3.4s, v3.4s\n"   /* [a0x4, a1x4] */
        "zip2 v6.4s, v3.4s, v3.4s\n"   /* [a2x4, a3x4] */
        "zip1 v7.4s, v4.4s, v4.4s\n"   /* [a4x4, a5x4] */
        "zip2 v16.4s, v4.4s, v4.4s\n"  /* [a6x4, a7x4] */
        "mul v5.8h, v5.8h, v0.8h\n"
        "mul v6.8h, v6.8h, v0.8h\n"
        "mul v7.8h, v7.8h, v0.8h\n"
        "mul v16.8h, v16.8h, v0.8h\n"
        "add v5.8h, v5.8h, v1.8h\n"
        "add v6.8h, v6.8h, v1.8h\n"
        "add v7.8h, v7.8h, v1.8h\n"
        "add v16.8h, v16.8h, v1.8h\n"
        "usra v5.8h, v5.8h, #8\n"
        "usra v6.8h, v6.8h, #8\n"
        "usra v7.8h, v7.8h, #8\n"
        "usra v16.8h, v16.8h, #8\n"
        "shrn v5.8b, v5.8h, #8\n"
        "shrn2 v5.16b, v6.8h, #8\n"
        "shrn v7.8b, v7.8h, #8\n"
        "shrn2 v7.16b, v16.8h, #8\n"
        "stp q5, q7, [x0], #32\n"
        "sub x2, x2, #8\n"
        "cmp x2, #8\n"
        "b.hs 91b\n"
        "cbz x2, 99f\n"
        "94:\n"
        "and w4, w3, #0x00ff00ff\n"    /* rb */
        "lsr w5, w3, #8\n"
        "and w5, w5, #0x00ff00ff\n"    /* ga */
        "mov w6, #0x0080\n"
        "movk w6, #0x0080, lsl #16\n"
        "mov w7, #0x00ff\n"
        "movk w7, #0x00ff, lsl #16\n"
        ".p2align 4\n"
        "95:\n"
        "ldrb w8, [x1], #1\n"
        "madd w9, w4, w8, w6\n"        /* trb = rb * a + 0x00800080 */
        "madd w10, w5, w8, w6\n"       /* tga = ga * a + 0x00800080 */
        "and w11, w7, w9, lsr #8\n"
        "add w9, w9, w11\n"
        "and w9, w7, w9, lsr #8\n"     /* out_rb */
        "and w11, w7, w10, lsr #8\n"
        "add w10, w10, w11\n"
        "bic w10, w10, w7\n"           /* out_ga in [31:24] and [15:8] */
        "orr w9, w9, w10\n"
        "str w9, [x0], #4\n"
        "subs x2, x2, #1\n"
        "b.ne 95b\n"
        "99:\n"
        "ret\n"
        END(canvas_cover_tint_u32)

        /* 7. void canvas_pack_2101010_over_u32_row(u32 *dst, const u32 *src, ulong n)
           x0=dst, x1=src, x2=n
           Fused ABGR2101010 unpack + premul source-over, 4 px/iter NEON + 1 px tail.
        */
        FUNC(canvas_pack_2101010_over_u32_row)
        BTI_C
        "cbz x2, 99f\n"
        "cmp x2, #4\n"
        "b.lo 94f\n"
        "movi v16.4s, #0xff, lsl #16\n" /* 0x00ff0000 */
        "movi v17.4s, #0xff, lsl #8\n"  /* 0x0000ff00 */
        "movi v18.4s, #0xff\n"          /* 0x000000ff */
        "movi v19.8h, #128\n"           /* 0x0080 x 8 */
        "movi v20.8h, #255\n"           /* 0x00ff x 8 */
        ".p2align 4\n"
        "91:\n"
        "ldr q0, [x1], #16\n"
        "shl v1.4s, v0.4s, #14\n"
        "and v1.16b, v1.16b, v16.16b\n"
        "ushr v2.4s, v0.4s, #4\n"
        "and v2.16b, v2.16b, v17.16b\n"
        "orr v1.16b, v1.16b, v2.16b\n"
        "ushr v2.4s, v0.4s, #22\n"
        "and v2.16b, v2.16b, v18.16b\n"
        "orr v1.16b, v1.16b, v2.16b\n"
        "ushr v0.4s, v0.4s, #30\n"
        "shl v2.4s, v0.4s, #2\n"
        "orr v0.16b, v0.16b, v2.16b\n"
        "shl v2.4s, v0.4s, #4\n"
        "orr v0.16b, v0.16b, v2.16b\n"
        "shl v2.4s, v0.4s, #24\n"
        "orr v1.16b, v1.16b, v2.16b\n"  /* v1 = unpacked ARGB8888 */
        "trn1 v0.8h, v0.8h, v0.8h\n"    /* [sa0,sa0, sa1,sa1, sa2,sa2, sa3,sa3] */
        "sub v0.8h, v20.8h, v0.8h\n"    /* [inv0,inv0, inv1,inv1, inv2,inv2, inv3,inv3] */
        "zip1 v2.4s, v0.4s, v0.4s\n"    /* [inv0x4, inv1x4] */
        "zip2 v3.4s, v0.4s, v0.4s\n"    /* [inv2x4, inv3x4] */
        "ldr q4, [x0]\n"
        "uxtl v5.8h, v4.8b\n"
        "uxtl2 v6.8h, v4.16b\n"
        "mul v5.8h, v5.8h, v2.8h\n"
        "mul v6.8h, v6.8h, v3.8h\n"
        "add v5.8h, v5.8h, v19.8h\n"
        "add v6.8h, v6.8h, v19.8h\n"
        "usra v5.8h, v5.8h, #8\n"
        "usra v6.8h, v6.8h, #8\n"
        "shrn v5.8b, v5.8h, #8\n"
        "shrn2 v5.16b, v6.8h, #8\n"
        "uqadd v1.16b, v1.16b, v5.16b\n"
        "str q1, [x0], #16\n"
        "sub x2, x2, #4\n"
        "cmp x2, #4\n"
        "b.hs 91b\n"
        "cbz x2, 99f\n"
        "94:\n"
        "movi v19.8h, #128\n"
        ".p2align 4\n"
        "95:\n"
        "ldr w3, [x1], #4\n"
        "ubfx w4, w3, #2, #8\n"         /* r */
        "ubfx w5, w3, #12, #8\n"        /* g */
        "ubfx w6, w3, #22, #8\n"        /* b */
        "lsr w7, w3, #30\n"
        "add w7, w7, w7, lsl #2\n"      /* a2 * 5 */
        "add w7, w7, w7, lsl #4\n"      /* sa = a2 * 85 */
        "orr w6, w6, w5, lsl #8\n"
        "orr w6, w6, w4, lsl #16\n"
        "orr w6, w6, w7, lsl #24\n"     /* s = ARGB8888 */
        "mov w8, #255\n"
        "sub w8, w8, w7\n"              /* inv = 255 - sa */
        "fmov s1, w6\n"
        "ldr s4, [x0]\n"
        "dup v2.4h, w8\n"
        "uxtl v5.8h, v4.8b\n"
        "mul v5.8h, v5.8h, v2.8h\n"
        "add v5.8h, v5.8h, v19.8h\n"
        "usra v5.8h, v5.8h, #8\n"
        "shrn v5.8b, v5.8h, #8\n"
        "uqadd v1.8b, v1.8b, v5.8b\n"
        "str s1, [x0], #4\n"
        "subs x2, x2, #1\n"
        "b.ne 95b\n"
        "99:\n"
        "ret\n"
        END(canvas_pack_2101010_over_u32_row)
);

/* ========================================================================== */
/*                              X86-64 (SSE2)                                 */
/* ========================================================================== */
#elif X64

__asm__(
        TEXT
        INTEL

        /* 1. void gpu_radii(unsigned int *r) */
        FUNC(gpu_radii)
        SEH_PROC(gpu_radii)
        "push rbx\n"
        SEH_PUSHREG(rbx)
        SEH_ENDPROLOGUE
#if COFF
        "mov r8, rcx\n"                /* r8 = r */
#else
        "mov r8, rdi\n"                /* r8 = r */
#endif
        "mov eax, dword ptr [r8 + 12]\n"
        "sub eax, dword ptr [r8 + 4]\n"
        "movsxd r9, eax\n"             /* r9 = w */
        "test r9, r9\n"
        "jle 99f\n"
        "mov eax, dword ptr [r8 + 16]\n"
        "sub eax, dword ptr [r8 + 8]\n"
        "movsxd r10, eax\n"            /* r10 = h */
        "test r10, r10\n"
        "jle 99f\n"
        "movsxd r11, dword ptr [r8 + 24]\n" /* r11 = rx */
        "movsxd rcx, dword ptr [r8 + 28]\n" /* rcx = ry */
        "mov ebx, 65536\n"             /* rbx = f = 65536 */
        "test r11, r11\n"
        "jle 91f\n"
        "lea rax, [r11 + r11]\n"       /* 2 * rx */
        "cmp rax, r9\n"
        "jle 91f\n"
        "mov rax, r9\n"
        "shl rax, 16\n"                /* w << 16 */
        "lea r9, [r11 + r11]\n"        /* 2 * rx (r9 dead after w << 16) */
        "xor edx, edx\n"
        "div r9\n"
        "mov rbx, rax\n"
        "91:\n"
        "test rcx, rcx\n"
        "jle 92f\n"
        "lea r9, [rcx + rcx]\n"        /* 2 * ry */
        "cmp r9, r10\n"
        "jle 92f\n"
        "mov rax, r10\n"
        "shl rax, 16\n"                /* h << 16 */
        "xor edx, edx\n"
        "div r9\n"
        "cmp rax, rbx\n"
        "cmovl rbx, rax\n"
        "92:\n"
        "cmp rbx, 65536\n"
        "jge 99f\n"
        "imul r11, rbx\n"
        "sar r11, 16\n"
        "mov dword ptr [r8 + 24], r11d\n"
        "imul rcx, rbx\n"
        "sar rcx, 16\n"
        "mov dword ptr [r8 + 28], ecx\n"
        "99:\n"
        "pop rbx\n"
        "ret\n"
        SEH_ENDPROC
        END(gpu_radii)

        /* 2. int gpu_record_holds(const u32 *r, u32 dx0, u32 dy0, u32 dx1, u32 dy1, u32 *cells) */
        FUNC(gpu_record_holds)
        SEH_PROC(gpu_record_holds)
        "push rbx\n"
        SEH_PUSHREG(rbx)
#if COFF
        "push rsi\n"
        SEH_PUSHREG(rsi)
        "push rdi\n"
        SEH_PUSHREG(rdi)
        SEH_ENDPROLOGUE
        "mov rdi, rcx\n"                       /* r */
        "mov esi, edx\n"                       /* dx0 (zero-ext) */
        "mov edx, r8d\n"                       /* dy0 (zero-ext) */
        "mov ecx, r9d\n"                       /* dx1 (zero-ext) */
        "mov r8d, dword ptr [rsp + 64]\n"      /* dy1 (zero-ext) */
        "mov r9, qword ptr [rsp + 72]\n"       /* cells */
#else
        SEH_ENDPROLOGUE
        "mov esi, esi\n"                       /* zero-ext dx0..dy1 */
        "mov edx, edx\n"
        "mov ecx, ecx\n"
        "mov r8d, r8d\n"
#endif
        "mov eax, dword ptr [rdi]\n"           /* op = r[0] */
        "test eax, eax\n"
        "jz 91f\n"
        "mov r10d, eax\n"
        "and r10d, -225\n"                     /* op & ~0xe0 */
        "cmp r10d, 4\n"
        "je 91f\n"
        "cmp eax, 2\n"
        "jne 98f\n"
        "mov eax, dword ptr [rdi + 20]\n"      /* r[5] */
        "shr eax, 24\n"
        "cmp eax, 255\n"
        "jne 98f\n"
        "mov eax, dword ptr [rdi + 24]\n"      /* r[6] (rx) */
        "test eax, eax\n"
        "js 98f\n"
        "movsxd rbx, dword ptr [rdi + 28]\n"   /* rbx = ry */
        "test rbx, rbx\n"
        "js 98f\n"
        "movsxd r10, dword ptr [rdi + 4]\n"
        "add r10, 255\n"
        "sar r10, 8\n"                         /* x0 = (r[1] + 255) >> 8 */
        "movsxd r11, dword ptr [rdi + 12]\n"
        "sar r11, 8\n"                         /* x1 = r[3] >> 8 */
        "movsxd rax, dword ptr [rdi + 8]\n"
        "add rax, rbx\n"
        "add rax, 255\n"
        "sar rax, 8\n"                         /* y0 = (r[2] + ry + 255) >> 8 */
        "movsxd rdi, dword ptr [rdi + 16]\n"
        "sub rdi, rbx\n"
        "sar rdi, 8\n"                         /* y1 = (r[4] - ry) >> 8 */
        "mov rbx, rdi\n"                       /* rbx = y1 */
        "jmp 92f\n"
        "91:\n"
        "movsxd r10, dword ptr [rdi + 4]\n"    /* x0 */
        "movsxd rax, dword ptr [rdi + 8]\n"    /* y0 */
        "movsxd r11, dword ptr [rdi + 12]\n"   /* x1 */
        "movsxd rbx, dword ptr [rdi + 16]\n"   /* y1 */
        "92:\n"
        /* rdi is now free temp; r10=x0, rax=y0, r11=x1, rbx=y1 */
        "lea rdi, [r10 + 63]\n"
        "and rdi, -64\n"
        "cmp r10, rsi\n"
        "cmovle rdi, rsi\n"
        "mov r10, rdi\n"
        "lea rdi, [rax + 63]\n"
        "and rdi, -64\n"
        "cmp rax, rdx\n"
        "cmovle rdi, rdx\n"
        "mov rax, rdi\n"
        "mov rdi, r11\n"
        "and rdi, -64\n"
        "cmp r11, rcx\n"
        "cmovge rdi, rcx\n"
        "mov r11, rdi\n"
        "mov rdi, rbx\n"
        "and rdi, -64\n"
        "cmp rbx, r8\n"
        "cmovge rdi, r8\n"
        "mov rbx, rdi\n"
        "cmp r10, r11\n"
        "jge 98f\n"
        "cmp rax, rbx\n"
        "jge 98f\n"
        "dec r11\n"
        "dec rbx\n"
        "shr r10, 6\n"
        "shr rax, 6\n"
        "shr r11, 6\n"
        "shr rbx, 6\n"
        "mov dword ptr [r9], r10d\n"
        "mov dword ptr [r9 + 4], eax\n"
        "mov dword ptr [r9 + 8], r11d\n"
        "mov dword ptr [r9 + 12], ebx\n"
        "mov eax, 1\n"
#if COFF
        "pop rdi\n"
        "pop rsi\n"
#endif
        "pop rbx\n"
        "ret\n"
        "98:\n"
        "xor eax, eax\n"
#if COFF
        "pop rdi\n"
        "pop rsi\n"
#endif
        "pop rbx\n"
        "ret\n"
        SEH_ENDPROC
        END(gpu_record_holds)

        /* 3. int wayland_pack_event(u8 *out, ulong cap, ulong *len, u32 object, u32 opcode, const u32 *words, long count) */
        FUNC(wayland_pack_event)
        SEH_PROC(wayland_pack_event)
#if COFF
        "push rsi\n"
        SEH_PUSHREG(rsi)
        "push rdi\n"
        SEH_PUSHREG(rdi)
        SEH_ENDPROLOGUE
        "mov rdi, rcx\n"                       /* out */
        "mov rsi, rdx\n"                       /* cap */
        "mov rdx, r8\n"                        /* len */
        "mov ecx, r9d\n"                       /* object */
        "mov r8d, dword ptr [rsp + 56]\n"      /* opcode */
        "mov r9, qword ptr [rsp + 64]\n"       /* words */
        "mov r10, qword ptr [rsp + 72]\n"      /* count */
#else
        SEH_ENDPROLOGUE
        "mov r10, qword ptr [rsp + 8]\n"       /* count */
#endif
        "test r10, r10\n"
        "js 98f\n"
        "mov r11, qword ptr [rdx]\n"           /* cur = *len */
        "cmp r11, rsi\n"
        "ja 98f\n"
        "sub rsi, r11\n"                       /* rem = cap - cur */
        "cmp rsi, 8\n"
        "jb 98f\n"
        "sub rsi, 8\n"
        "shr rsi, 2\n"                         /* max_words */
        "cmp r10, rsi\n"
        "ja 98f\n"
        "lea rax, [r10 * 4 + 8]\n"             /* bytes = 8 + count * 4 */
        "add rdi, r11\n"                       /* dst = out + cur */
        "add r11, rax\n"
        "mov qword ptr [rdx], r11\n"           /* *len = cur + bytes */
        "mov dword ptr [rdi], ecx\n"           /* object */
        "shl eax, 16\n"
        "and r8d, 0xffff\n"
        "or eax, r8d\n"
        "mov dword ptr [rdi + 4], eax\n"       /* (bytes << 16) | (opcode & 0xffff) */
        "test r10, r10\n"
        "jz 97f\n"
        "add rdi, 8\n"
        "cmp r10, 4\n"
        "ja 95f\n"
        "cmp r10, 2\n"
        "jb 91f\n"
        "je 92f\n"
        "cmp r10, 3\n"
        "je 93f\n"
        /* count == 4 */
        "movdqu xmm0, xmmword ptr [r9]\n"
        "movdqu xmmword ptr [rdi], xmm0\n"
        "jmp 97f\n"
        "93:\n"
        "mov rax, qword ptr [r9]\n"
        "mov qword ptr [rdi], rax\n"
        "mov eax, dword ptr [r9 + 8]\n"
        "mov dword ptr [rdi + 8], eax\n"
        "jmp 97f\n"
        "92:\n"
        "mov rax, qword ptr [r9]\n"
        "mov qword ptr [rdi], rax\n"
        "jmp 97f\n"
        "91:\n"
        "mov eax, dword ptr [r9]\n"
        "mov dword ptr [rdi], eax\n"
        "jmp 97f\n"
        ".p2align 4\n"
        "95:\n"
        "movdqu xmm0, xmmword ptr [r9]\n"
        "movdqu xmmword ptr [rdi], xmm0\n"
        "add r9, 16\n"
        "add rdi, 16\n"
        "sub r10, 4\n"
        "cmp r10, 4\n"
        "jae 95b\n"
        "test r10, r10\n"
        "jz 97f\n"
        ".p2align 4\n"
        "96:\n"
        "mov eax, dword ptr [r9]\n"
        "mov dword ptr [rdi], eax\n"
        "add r9, 4\n"
        "add rdi, 4\n"
        "dec r10\n"
        "jnz 96b\n"
        "97:\n"
        "mov eax, 1\n"
#if COFF
        "pop rdi\n"
        "pop rsi\n"
#endif
        "ret\n"
        "98:\n"
        "xor eax, eax\n"
#if COFF
        "pop rdi\n"
        "pop rsi\n"
#endif
        "ret\n"
        SEH_ENDPROC
        END(wayland_pack_event)

        /* 4. int wl_damage_clip_box(const long *rects, long count, long ox, long oy, long width, long height, int out_box[4]) */
        FUNC(wl_damage_clip_box)
        SEH_PROC(wl_damage_clip_box)
        "push rbx\n"
        SEH_PUSHREG(rbx)
        "push rbp\n"
        SEH_PUSHREG(rbp)
#if COFF
        "push rsi\n"
        SEH_PUSHREG(rsi)
        "push rdi\n"
        SEH_PUSHREG(rdi)
#endif
        "push r12\n"
        SEH_PUSHREG(r12)
        "push r13\n"
        SEH_PUSHREG(r13)
        "push r14\n"
        SEH_PUSHREG(r14)
        "push r15\n"
        SEH_PUSHREG(r15)
        SEH_ENDPROLOGUE
#if COFF
        "mov rdi, rcx\n"                       /* rects */
        "mov rsi, rdx\n"                       /* count */
        "mov rdx, r8\n"                        /* ox */
        "mov rcx, r9\n"                        /* oy */
        "mov r8, qword ptr [rsp + 104]\n"      /* width */
        "mov r9, qword ptr [rsp + 112]\n"      /* height */
        "mov r15, qword ptr [rsp + 120]\n"     /* out_box */
#else
        "mov r15, qword ptr [rsp + 56]\n"      /* out_box */
#endif
        "test rsi, rsi\n"
        "jle 98f\n"
        "test r8, r8\n"
        "jle 98f\n"
        "test r9, r9\n"
        "jle 98f\n"
        "mov rbx, r8\n"                        /* bx0 = width */
        "mov r12, r9\n"                        /* by0 = height */
        "xor r13d, r13d\n"                     /* bx1 = 0 */
        "xor r14d, r14d\n"                     /* by1 = 0 */
        ".p2align 4\n"
        "91:\n"
        "mov rax, qword ptr [rdi]\n"           /* rx */
        "add rax, rdx\n"                       /* x0 = rx + ox */
        "mov r11, qword ptr [rdi + 16]\n"      /* rw */
        "add r11, rax\n"                       /* x1 = x0 + rw */
        "xor ebp, ebp\n"
        "test rax, rax\n"
        "cmovs rax, rbp\n"                     /* x0 = max(x0, 0) */
        "cmp r11, r8\n"
        "cmovg r11, r8\n"                      /* x1 = min(x1, width) */
        "cmp r11, rax\n"
        "jle 92f\n"
        "mov r10, qword ptr [rdi + 8]\n"       /* ry */
        "add r10, rcx\n"                       /* y0 = ry + oy */
        "mov rbp, qword ptr [rdi + 24]\n"      /* rh */
        "add rbp, r10\n"                       /* y1 = y0 + rh */
        "test r10, r10\n"
        "jns 93f\n"
        "xor r10d, r10d\n"                     /* y0 = max(y0, 0) */
        "93:\n"
        "cmp rbp, r9\n"
        "cmovg rbp, r9\n"                      /* y1 = min(y1, height) */
        "cmp rbp, r10\n"
        "jle 92f\n"
        "cmp rax, rbx\n"
        "cmovl rbx, rax\n"                     /* bx0 = min(bx0, x0) */
        "cmp r10, r12\n"
        "cmovl r12, r10\n"                     /* by0 = min(by0, y0) */
        "cmp r11, r13\n"
        "cmovg r13, r11\n"                     /* bx1 = max(bx1, x1) */
        "cmp rbp, r14\n"
        "cmovg r14, rbp\n"                     /* by1 = max(by1, y1) */
        "92:\n"
        "add rdi, 32\n"
        "dec rsi\n"
        "jnz 91b\n"
        "test r13, r13\n"
        "jle 98f\n"
        "mov dword ptr [r15], ebx\n"
        "mov dword ptr [r15 + 4], r12d\n"
        "mov dword ptr [r15 + 8], r13d\n"
        "mov dword ptr [r15 + 12], r14d\n"
        "mov eax, 1\n"
        "jmp 99f\n"
        "98:\n"
        "xor eax, eax\n"
        "99:\n"
        "pop r15\n"
        "pop r14\n"
        "pop r13\n"
        "pop r12\n"
#if COFF
        "pop rdi\n"
        "pop rsi\n"
#endif
        "pop rbp\n"
        "pop rbx\n"
        "ret\n"
        SEH_ENDPROC
        END(wl_damage_clip_box)

        /* 5. void canvas_cover_broadcast_u32(u32 *dst, const u8 *cov, ulong n)
           16 px/iter SSE2 + 4 px/iter SSE2 + 1 px scalar tail.
        */
        FUNC(canvas_cover_broadcast_u32)
        SEH_PROC(canvas_cover_broadcast_u32)
        SEH_ENDPROLOGUE
        "cmp " X64_ARG2 ", 16\n"
        "jb 92f\n"
        "91:\n"
        "movdqu xmm0, xmmword ptr [" X64_ARG1 "]\n"
        "movdqa xmm1, xmm0\n"
        "punpcklbw xmm0, xmm0\n"
        "punpckhbw xmm1, xmm1\n"
        "movdqa xmm2, xmm0\n"
        "punpcklwd xmm0, xmm0\n"
        "punpckhwd xmm2, xmm2\n"
        "movdqa xmm3, xmm1\n"
        "punpcklwd xmm1, xmm1\n"
        "punpckhwd xmm3, xmm3\n"
        "movdqu xmmword ptr [" X64_ARG0 "], xmm0\n"
        "movdqu xmmword ptr [" X64_ARG0 " + 16], xmm2\n"
        "movdqu xmmword ptr [" X64_ARG0 " + 32], xmm1\n"
        "movdqu xmmword ptr [" X64_ARG0 " + 48], xmm3\n"
        "add " X64_ARG1 ", 16\n"
        "add " X64_ARG0 ", 64\n"
        "sub " X64_ARG2 ", 16\n"
        "cmp " X64_ARG2 ", 16\n"
        "jae 91b\n"
        "92:\n"
        "cmp " X64_ARG2 ", 4\n"
        "jb 94f\n"
        "93:\n"
        "movd xmm0, dword ptr [" X64_ARG1 "]\n"
        "punpcklbw xmm0, xmm0\n"
        "punpcklwd xmm0, xmm0\n"
        "movdqu xmmword ptr [" X64_ARG0 "], xmm0\n"
        "add " X64_ARG1 ", 4\n"
        "add " X64_ARG0 ", 16\n"
        "sub " X64_ARG2 ", 4\n"
        "cmp " X64_ARG2 ", 4\n"
        "jae 93b\n"
        "94:\n"
        "test " X64_ARG2 ", " X64_ARG2 "\n"
        "jz 99f\n"
        "95:\n"
        "movzx eax, byte ptr [" X64_ARG1 "]\n"
        "imul eax, eax, 0x01010101\n"
        "mov dword ptr [" X64_ARG0 "], eax\n"
        "inc " X64_ARG1 "\n"
        "add " X64_ARG0 ", 4\n"
        "dec " X64_ARG2 "\n"
        "jnz 95b\n"
        "99:\n"
        "ret\n"
        SEH_ENDPROC
        END(canvas_cover_broadcast_u32)

        /* 6. void canvas_cover_tint_u32(u32 *dst, const u8 *cov, ulong n, u32 premul_argb)
           8 px/iter SSE2 (pmullw + paddw + pmulhuw 257 + packuswb) + 1 px scalar SWAR tail.
        */
        FUNC(canvas_cover_tint_u32)
        SEH_PROC(canvas_cover_tint_u32)
#if COFF
        "sub rsp, 40\n"
        SEH_STACKALLOC(40)
        "movaps xmmword ptr [rsp], xmm6\n"
        SEH_SAVEXMM(xmm6, 0)
        "movaps xmmword ptr [rsp + 16], xmm7\n"
        SEH_SAVEXMM(xmm7, 16)
#endif
        SEH_ENDPROLOGUE
        "test " X64_ARG2 ", " X64_ARG2 "\n"
        "jz 99f\n"
        "cmp " X64_ARG2 ", 8\n"
        "jb 94f\n"
        "pxor xmm7, xmm7\n"
        "movd xmm4, " X64_ARG3D "\n"
        "punpcklbw xmm4, xmm7\n"
        "punpcklqdq xmm4, xmm4\n"              /* xmm4 = [cb,cg,cr,ca, cb,cg,cr,ca] */
        "mov eax, 0x00800080\n"
        "movd xmm5, eax\n"
        "pshufd xmm5, xmm5, 0\n"               /* xmm5 = 128 x 8 */
        "mov eax, 0x01010101\n"
        "movd xmm6, eax\n"
        "pshufd xmm6, xmm6, 0\n"               /* xmm6 = 257 x 8 */
        "91:\n"
        "movq xmm0, qword ptr [" X64_ARG1 "]\n"
        "punpcklbw xmm0, xmm7\n"               /* [a0..a7] */
        "movdqa xmm1, xmm0\n"
        "punpcklwd xmm0, xmm0\n"               /* [a0,a0, a1,a1, a2,a2, a3,a3] */
        "punpckhwd xmm1, xmm1\n"               /* [a4,a4, a5,a5, a6,a6, a7,a7] */
        "movdqa xmm2, xmm0\n"
        "punpckldq xmm0, xmm0\n"               /* [a0x4, a1x4] */
        "punpckhdq xmm2, xmm2\n"               /* [a2x4, a3x4] */
        "pmullw xmm0, xmm4\n"
        "pmullw xmm2, xmm4\n"
        "paddw xmm0, xmm5\n"
        "paddw xmm2, xmm5\n"
        "pmulhuw xmm0, xmm6\n"
        "pmulhuw xmm2, xmm6\n"
        "packuswb xmm0, xmm2\n"
        "movdqu xmmword ptr [" X64_ARG0 "], xmm0\n"
        "movdqa xmm3, xmm1\n"
        "punpckldq xmm1, xmm1\n"               /* [a4x4, a5x4] */
        "punpckhdq xmm3, xmm3\n"               /* [a6x4, a7x4] */
        "pmullw xmm1, xmm4\n"
        "pmullw xmm3, xmm4\n"
        "paddw xmm1, xmm5\n"
        "paddw xmm3, xmm5\n"
        "pmulhuw xmm1, xmm6\n"
        "pmulhuw xmm3, xmm6\n"
        "packuswb xmm1, xmm3\n"
        "movdqu xmmword ptr [" X64_ARG0 " + 16], xmm1\n"
        "add " X64_ARG1 ", 8\n"
        "add " X64_ARG0 ", 32\n"
        "sub " X64_ARG2 ", 8\n"
        "cmp " X64_ARG2 ", 8\n"
        "jae 91b\n"
        "test " X64_ARG2 ", " X64_ARG2 "\n"
        "jz 99f\n"
        "94:\n"
        /* Scalar SWAR tail: use r10=rb, r11=ga, eax/r8d or scratch */
        "mov r10d, " X64_ARG3D "\n"
        "and r10d, 0x00ff00ff\n"               /* r10d = rb */
        "mov r11d, " X64_ARG3D "\n"
        "shr r11d, 8\n"
        "and r11d, 0x00ff00ff\n"               /* r11d = ga */
        "95:\n"
        "movzx eax, byte ptr [" X64_ARG1 "]\n"
        "mov " X64_ARG3D ", r10d\n"
        "imul " X64_ARG3D ", eax\n"
        "add " X64_ARG3D ", 0x00800080\n"
        "imul eax, r11d\n"
        "add eax, 0x00800080\n"
        /* Finish rb in X64_ARG3D, ga in eax (need 1 temp? shift into X64_ARG3 via stack-free trick: use xmm0?) */
        /* Actually use xmm0 to hold rb while computing ga, or simpler: we have eax and X64_ARG3D, need 1 temp -> use movd xmm0! */
        "movd xmm0, eax\n"                     /* save tga */
        "mov eax, " X64_ARG3D "\n"
        "shr eax, 8\n"
        "and eax, 0x00ff00ff\n"
        "add " X64_ARG3D ", eax\n"
        "shr " X64_ARG3D ", 8\n"
        "and " X64_ARG3D ", 0x00ff00ff\n"      /* out_rb */
        "movd eax, xmm0\n"                     /* restore tga */
        "movd xmm0, " X64_ARG3D "\n"           /* save out_rb */
        "mov " X64_ARG3D ", eax\n"
        "shr " X64_ARG3D ", 8\n"
        "and " X64_ARG3D ", 0x00ff00ff\n"
        "add eax, " X64_ARG3D "\n"
        "and eax, 0xff00ff00\n"                /* out_ga */
        "movd " X64_ARG3D ", xmm0\n"
        "or eax, " X64_ARG3D "\n"
        "mov dword ptr [" X64_ARG0 "], eax\n"
        "inc " X64_ARG1 "\n"
        "add " X64_ARG0 ", 4\n"
        "dec " X64_ARG2 "\n"
        "jnz 95b\n"
        "99:\n"
#if COFF
        "movaps xmm6, xmmword ptr [rsp]\n"
        "movaps xmm7, xmmword ptr [rsp + 16]\n"
        "add rsp, 40\n"
#endif
        "ret\n"
        SEH_ENDPROC
        END(canvas_cover_tint_u32)

        /* 7. void canvas_pack_2101010_over_u32_row(u32 *dst, const u32 *src, ulong n)
           Fused ABGR2101010 unpack + premul source-over, 4 px/iter SSE2 + 1 px SSE2 tail.
        */
        FUNC(canvas_pack_2101010_over_u32_row)
        SEH_PROC(canvas_pack_2101010_over_u32_row)
#if COFF
        "sub rsp, 104\n"
        SEH_STACKALLOC(104)
        "movaps xmmword ptr [rsp], xmm6\n"
        SEH_SAVEXMM(xmm6, 0)
        "movaps xmmword ptr [rsp + 16], xmm7\n"
        SEH_SAVEXMM(xmm7, 16)
        "movaps xmmword ptr [rsp + 32], xmm8\n"
        SEH_SAVEXMM(xmm8, 32)
        "movaps xmmword ptr [rsp + 48], xmm9\n"
        SEH_SAVEXMM(xmm9, 48)
        "movaps xmmword ptr [rsp + 64], xmm10\n"
        SEH_SAVEXMM(xmm10, 64)
        "movaps xmmword ptr [rsp + 80], xmm11\n"
        SEH_SAVEXMM(xmm11, 80)
#endif
        SEH_ENDPROLOGUE
        "test " X64_ARG2 ", " X64_ARG2 "\n"
        "jz 99f\n"
        "mov eax, 0x00ff0000\n"
        "movd xmm5, eax\n"
        "pshufd xmm5, xmm5, 0\n"               /* xmm5 = 0x00ff0000 x 4 */
        "mov eax, 0x0000ff00\n"
        "movd xmm6, eax\n"
        "pshufd xmm6, xmm6, 0\n"               /* xmm6 = 0x0000ff00 x 4 */
        "mov eax, 0x000000ff\n"
        "movd xmm7, eax\n"
        "pshufd xmm7, xmm7, 0\n"               /* xmm7 = 0x000000ff x 4 */
        "mov eax, 0x00ff00ff\n"
        "movd xmm8, eax\n"
        "pshufd xmm8, xmm8, 0\n"               /* xmm8 = 255 x 8 */
        "mov eax, 0x00800080\n"
        "movd xmm9, eax\n"
        "pshufd xmm9, xmm9, 0\n"               /* xmm9 = 128 x 8 */
        "mov eax, 0x01010101\n"
        "movd xmm10, eax\n"
        "pshufd xmm10, xmm10, 0\n"             /* xmm10 = 257 x 8 */
        "pxor xmm11, xmm11\n"                  /* xmm11 = 0 */
        "cmp " X64_ARG2 ", 4\n"
        "jb 94f\n"
        "91:\n"
        "movdqu xmm0, xmmword ptr [" X64_ARG1 "]\n"
        "movdqa xmm1, xmm0\n"
        "pslld xmm1, 14\n"
        "pand xmm1, xmm5\n"                    /* R << 16 */
        "movdqa xmm2, xmm0\n"
        "psrld xmm2, 4\n"
        "pand xmm2, xmm6\n"                    /* G << 8 */
        "por xmm1, xmm2\n"
        "movdqa xmm2, xmm0\n"
        "psrld xmm2, 22\n"
        "pand xmm2, xmm7\n"                    /* B */
        "por xmm1, xmm2\n"
        "psrld xmm0, 30\n"                     /* a2 in 0..3 */
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 2\n"
        "por xmm0, xmm2\n"                     /* a2 * 5 */
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 4\n"
        "por xmm0, xmm2\n"                     /* sa = a2 * 85 */
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 24\n"
        "por xmm1, xmm2\n"                     /* xmm1 = unpacked ARGB8888 */
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 16\n"
        "por xmm0, xmm2\n"                     /* [sa0,sa0, sa1,sa1, sa2,sa2, sa3,sa3] */
        "movdqa xmm2, xmm8\n"
        "psubw xmm2, xmm0\n"                   /* [inv0,inv0, inv1,inv1, inv2,inv2, inv3,inv3] */
        "movdqa xmm0, xmm2\n"
        "punpckldq xmm0, xmm0\n"               /* [inv0x4, inv1x4] */
        "punpckhdq xmm2, xmm2\n"               /* [inv2x4, inv3x4] */
        "movdqu xmm3, xmmword ptr [" X64_ARG0 "]\n"
        "movdqa xmm4, xmm3\n"
        "punpcklbw xmm3, xmm11\n"
        "punpckhbw xmm4, xmm11\n"
        "pmullw xmm3, xmm0\n"
        "pmullw xmm4, xmm2\n"
        "paddw xmm3, xmm9\n"
        "paddw xmm4, xmm9\n"
        "pmulhuw xmm3, xmm10\n"
        "pmulhuw xmm4, xmm10\n"
        "packuswb xmm3, xmm4\n"
        "paddusb xmm1, xmm3\n"
        "movdqu xmmword ptr [" X64_ARG0 "], xmm1\n"
        "add " X64_ARG1 ", 16\n"
        "add " X64_ARG0 ", 16\n"
        "sub " X64_ARG2 ", 4\n"
        "cmp " X64_ARG2 ", 4\n"
        "jae 91b\n"
        "test " X64_ARG2 ", " X64_ARG2 "\n"
        "jz 99f\n"
        "94:\n"
        "movd xmm0, dword ptr [" X64_ARG1 "]\n"
        "movdqa xmm1, xmm0\n"
        "pslld xmm1, 14\n"
        "pand xmm1, xmm5\n"
        "movdqa xmm2, xmm0\n"
        "psrld xmm2, 4\n"
        "pand xmm2, xmm6\n"
        "por xmm1, xmm2\n"
        "movdqa xmm2, xmm0\n"
        "psrld xmm2, 22\n"
        "pand xmm2, xmm7\n"
        "por xmm1, xmm2\n"
        "psrld xmm0, 30\n"
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 2\n"
        "por xmm0, xmm2\n"
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 4\n"
        "por xmm0, xmm2\n"
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 24\n"
        "por xmm1, xmm2\n"
        "movdqa xmm2, xmm0\n"
        "pslld xmm2, 16\n"
        "por xmm0, xmm2\n"
        "movdqa xmm2, xmm8\n"
        "psubw xmm2, xmm0\n"
        "punpckldq xmm2, xmm2\n"
        "movd xmm3, dword ptr [" X64_ARG0 "]\n"
        "punpcklbw xmm3, xmm11\n"
        "pmullw xmm3, xmm2\n"
        "paddw xmm3, xmm9\n"
        "pmulhuw xmm3, xmm10\n"
        "packuswb xmm3, xmm11\n"
        "paddusb xmm1, xmm3\n"
        "movd dword ptr [" X64_ARG0 "], xmm1\n"
        "add " X64_ARG1 ", 4\n"
        "add " X64_ARG0 ", 4\n"
        "dec " X64_ARG2 "\n"
        "jnz 94b\n"
        "99:\n"
#if COFF
        "movaps xmm6, xmmword ptr [rsp]\n"
        "movaps xmm7, xmmword ptr [rsp + 16]\n"
        "movaps xmm8, xmmword ptr [rsp + 32]\n"
        "movaps xmm9, xmmword ptr [rsp + 48]\n"
        "movaps xmm10, xmmword ptr [rsp + 64]\n"
        "movaps xmm11, xmmword ptr [rsp + 80]\n"
        "add rsp, 104\n"
#endif
        "ret\n"
        SEH_ENDPROC
        END(canvas_pack_2101010_over_u32_row)

        ATT
);

/* ========================================================================== */
/*                             RISCV64 (RV64IM)                               */
/* ========================================================================== */
#elif RISCV64

__asm__(
        TEXT

        /* 1. void gpu_radii(unsigned int *r)
           a0 = r
        */
        FUNC(gpu_radii)
        "lw t0, 4(a0)\n"               /* r[1] */
        "lw t1, 8(a0)\n"               /* r[2] */
        "lw t2, 12(a0)\n"              /* r[3] */
        "lw t3, 16(a0)\n"              /* r[4] */
        "subw t2, t2, t0\n"            /* w = (long long)((int)r[3] - (int)r[1]) */
        "subw t3, t3, t1\n"            /* h = (long long)((int)r[4] - (int)r[2]) */
        "blez t2, 99f\n"
        "blez t3, 99f\n"
        "lw t4, 24(a0)\n"              /* rx */
        "lw t5, 28(a0)\n"              /* ry */
        "li t6, 65536\n"               /* f = 65536 */
        "blez t4, 91f\n"
        "slli a1, t4, 1\n"             /* 2 * rx */
        "ble a1, t2, 91f\n"
        "slli a2, t2, 16\n"            /* w << 16 */
        "divu t6, a2, a1\n"
        "91:\n"
        "blez t5, 92f\n"
        "slli a1, t5, 1\n"             /* 2 * ry */
        "ble a1, t3, 92f\n"
        "slli a2, t3, 16\n"            /* h << 16 */
        "divu a3, a2, a1\n"            /* fy */
        "bge a3, t6, 92f\n"
        "mv t6, a3\n"
        "92:\n"
        "li a1, 65536\n"
        "bge t6, a1, 99f\n"
        "mul t4, t4, t6\n"
        "mul t5, t5, t6\n"
        "srai t4, t4, 16\n"
        "srai t5, t5, 16\n"
        "sw t4, 24(a0)\n"
        "sw t5, 28(a0)\n"
        "99:\n"
        "ret\n"
        END(gpu_radii)

        /* 2. int gpu_record_holds(const u32 *r, u32 dx0, u32 dy0, u32 dx1, u32 dy1, u32 *cells)
           a0=r, a1=dx0, a2=dy0, a3=dx1, a4=dy1, a5=cells
        */
        FUNC(gpu_record_holds)
        "slli a1, a1, 32\n"
        "srli a1, a1, 32\n"            /* zero-extend dx0 */
        "slli a2, a2, 32\n"
        "srli a2, a2, 32\n"            /* zero-extend dy0 */
        "slli a3, a3, 32\n"
        "srli a3, a3, 32\n"            /* zero-extend dx1 */
        "slli a4, a4, 32\n"
        "srli a4, a4, 32\n"            /* zero-extend dy1 */
        "lwu t0, 0(a0)\n"              /* op = r[0] */
        "beqz t0, 91f\n"
        "andi t1, t0, -225\n"          /* op & ~0xe0 */
        "li t2, 4\n"
        "beq t1, t2, 91f\n"
        "li t2, 2\n"
        "bne t0, t2, 98f\n"
        "lwu t1, 20(a0)\n"             /* r[5] */
        "srli t1, t1, 24\n"
        "li t2, 255\n"
        "bne t1, t2, 98f\n"
        "lw t6, 24(a0)\n"              /* rx */
        "bltz t6, 98f\n"
        "lw t6, 28(a0)\n"              /* ry */
        "bltz t6, 98f\n"
        "lw t0, 4(a0)\n"
        "addi t0, t0, 255\n"
        "srai t0, t0, 8\n"             /* x0 */
        "lw t2, 12(a0)\n"
        "srai t2, t2, 8\n"             /* x1 */
        "lw t1, 8(a0)\n"
        "add t1, t1, t6\n"
        "addi t1, t1, 255\n"
        "srai t1, t1, 8\n"             /* y0 */
        "lw t3, 16(a0)\n"
        "sub t3, t3, t6\n"
        "srai t3, t3, 8\n"             /* y1 */
        "j 92f\n"
        "91:\n"
        "lw t0, 4(a0)\n"               /* x0 */
        "lw t1, 8(a0)\n"               /* y0 */
        "lw t2, 12(a0)\n"              /* x1 */
        "lw t3, 16(a0)\n"              /* y1 */
        "92:\n"
        "ble t0, a1, 93f\n"
        "addi t0, t0, 63\n"
        "andi t0, t0, -64\n"
        "j 94f\n"
        "93:\n"
        "mv t0, a1\n"
        "94:\n"
        "ble t1, a2, 95f\n"
        "addi t1, t1, 63\n"
        "andi t1, t1, -64\n"
        "j 96f\n"
        "95:\n"
        "mv t1, a2\n"
        "96:\n"
        "bge t2, a3, 97f\n"
        "andi t2, t2, -64\n"
        "j 81f\n"
        "97:\n"
        "mv t2, a3\n"
        "81:\n"
        "bge t3, a4, 82f\n"
        "andi t3, t3, -64\n"
        "j 83f\n"
        "82:\n"
        "mv t3, a4\n"
        "83:\n"
        "bge t0, t2, 98f\n"
        "bge t1, t3, 98f\n"
        "addi t2, t2, -1\n"
        "addi t3, t3, -1\n"
        "srli t0, t0, 6\n"
        "srli t1, t1, 6\n"
        "srli t2, t2, 6\n"
        "srli t3, t3, 6\n"
        "sw t0, 0(a5)\n"
        "sw t1, 4(a5)\n"
        "sw t2, 8(a5)\n"
        "sw t3, 12(a5)\n"
        "li a0, 1\n"
        "ret\n"
        "98:\n"
        "li a0, 0\n"
        "ret\n"
        END(gpu_record_holds)

        /* 3. int wayland_pack_event(u8 *out, ulong cap, ulong *len, u32 object, u32 opcode, const u32 *words, long count)
           a0=out, a1=cap, a2=len, a3=object, a4=opcode, a5=words, a6=count
        */
        FUNC(wayland_pack_event)
        "bltz a6, 98f\n"
        "ld t0, 0(a2)\n"               /* cur = *len */
        "bgtu t0, a1, 98f\n"
        "sub t1, a1, t0\n"             /* rem = cap - cur */
        "li t2, 8\n"
        "bltu t1, t2, 98f\n"
        "addi t1, t1, -8\n"
        "srli t1, t1, 2\n"             /* max_words */
        "bgtu a6, t1, 98f\n"
        "slli t2, a6, 2\n"
        "addi t2, t2, 8\n"             /* bytes = 8 + count * 4 */
        "add t3, a0, t0\n"             /* dst = out + cur */
        "add t0, t0, t2\n"
        "sd t0, 0(a2)\n"               /* *len = cur + bytes */
        "sw a3, 0(t3)\n"               /* object */
        "slli a4, a4, 48\n"
        "srli a4, a4, 48\n"            /* opcode & 0xffff */
        "slliw t2, t2, 16\n"
        "or t2, t2, a4\n"
        "sw t2, 4(t3)\n"               /* header */
        "beqz a6, 97f\n"
        "addi t3, t3, 8\n"
        "91:\n"
        "lw t4, 0(a5)\n"
        "sw t4, 0(t3)\n"
        "addi a5, a5, 4\n"
        "addi t3, t3, 4\n"
        "addi a6, a6, -1\n"
        "bnez a6, 91b\n"
        "97:\n"
        "li a0, 1\n"
        "ret\n"
        "98:\n"
        "li a0, 0\n"
        "ret\n"
        END(wayland_pack_event)

        /* 4. int wl_damage_clip_box(const long *rects, long count, long ox, long oy, long width, long height, int out_box[4])
           a0=rects, a1=count, a2=ox, a3=oy, a4=width, a5=height, a6=out_box
        */
        FUNC(wl_damage_clip_box)
        "blez a1, 98f\n"
        "blez a4, 98f\n"
        "blez a5, 98f\n"
        "mv t0, a4\n"                  /* bx0 = width */
        "mv t1, a5\n"                  /* by0 = height */
        "li t2, 0\n"                   /* bx1 = 0 */
        "li t3, 0\n"                   /* by1 = 0 */
        "91:\n"
        "ld t4, 0(a0)\n"               /* rx */
        "add t4, t4, a2\n"             /* x0 */
        "ld t5, 16(a0)\n"              /* rw */
        "add t5, t5, t4\n"             /* x1 */
        "bgez t4, 81f\n"
        "li t4, 0\n"
        "81:\n"
        "ble t5, a4, 82f\n"
        "mv t5, a4\n"
        "82:\n"
        "ble t5, t4, 92f\n"
        "ld t6, 8(a0)\n"               /* ry */
        "add t6, t6, a3\n"             /* y0 */
        "ld a7, 24(a0)\n"              /* rh */
        "add a7, a7, t6\n"             /* y1 */
        "bgez t6, 83f\n"
        "li t6, 0\n"
        "83:\n"
        "ble a7, a5, 84f\n"
        "mv a7, a5\n"
        "84:\n"
        "ble a7, t6, 92f\n"
        "bge t4, t0, 85f\n"
        "mv t0, t4\n"
        "85:\n"
        "bge t6, t1, 86f\n"
        "mv t1, t6\n"
        "86:\n"
        "ble t5, t2, 87f\n"
        "mv t2, t5\n"
        "87:\n"
        "ble a7, t3, 92f\n"
        "mv t3, a7\n"
        "92:\n"
        "addi a0, a0, 32\n"
        "addi a1, a1, -1\n"
        "bnez a1, 91b\n"
        "blez t2, 98f\n"
        "sw t0, 0(a6)\n"
        "sw t1, 4(a6)\n"
        "sw t2, 8(a6)\n"
        "sw t3, 12(a6)\n"
        "li a0, 1\n"
        "ret\n"
        "98:\n"
        "li a0, 0\n"
        "ret\n"
        END(wl_damage_clip_box)

        /* 5. void canvas_cover_broadcast_u32(u32 *dst, const u8 *cov, ulong n)
           a0=dst, a1=cov, a2=n; 4x unrolled + 1x tail.
        */
        FUNC(canvas_cover_broadcast_u32)
        "li t0, 0x01010101\n"
        "li t1, 4\n"
        "bltu a2, t1, 92f\n"
        "91:\n"
        "lbu t2, 0(a1)\n"
        "lbu t3, 1(a1)\n"
        "lbu t4, 2(a1)\n"
        "lbu t5, 3(a1)\n"
        "mulw t2, t2, t0\n"
        "mulw t3, t3, t0\n"
        "mulw t4, t4, t0\n"
        "mulw t5, t5, t0\n"
        "sw t2, 0(a0)\n"
        "sw t3, 4(a0)\n"
        "sw t4, 8(a0)\n"
        "sw t5, 12(a0)\n"
        "addi a1, a1, 4\n"
        "addi a0, a0, 16\n"
        "addi a2, a2, -4\n"
        "bgeu a2, t1, 91b\n"
        "92:\n"
        "beqz a2, 99f\n"
        "93:\n"
        "lbu t2, 0(a1)\n"
        "mulw t2, t2, t0\n"
        "sw t2, 0(a0)\n"
        "addi a1, a1, 1\n"
        "addi a0, a0, 4\n"
        "addi a2, a2, -1\n"
        "bnez a2, 93b\n"
        "99:\n"
        "ret\n"
        END(canvas_cover_broadcast_u32)

        /* 6. void canvas_cover_tint_u32(u32 *dst, const u8 *cov, ulong n, u32 premul_argb)
           a0=dst, a1=cov, a2=n, a3=premul_argb
        */
        FUNC(canvas_cover_tint_u32)
        "beqz a2, 99f\n"
        "li t0, 0x00ff00ff\n"
        "li t1, 0x00800080\n"
        "and t2, a3, t0\n"             /* rb */
        "srliw t3, a3, 8\n"
        "and t3, t3, t0\n"             /* ga */
        "91:\n"
        "lbu t4, 0(a1)\n"
        "mulw t5, t2, t4\n"
        "addw t5, t5, t1\n"            /* trb */
        "srliw t6, t5, 8\n"
        "and t6, t6, t0\n"
        "addw t5, t5, t6\n"
        "srliw t5, t5, 8\n"
        "and t5, t5, t0\n"             /* out_rb */
        "mulw t6, t3, t4\n"
        "addw t6, t6, t1\n"            /* tga */
        "srliw a4, t6, 8\n"
        "and a4, a4, t0\n"
        "addw t6, t6, a4\n"
        "not a4, t0\n"
        "and t6, t6, a4\n"             /* out_ga */
        "or t5, t5, t6\n"
        "sw t5, 0(a0)\n"
        "addi a1, a1, 1\n"
        "addi a0, a0, 4\n"
        "addi a2, a2, -1\n"
        "bnez a2, 91b\n"
        "99:\n"
        "ret\n"
        END(canvas_cover_tint_u32)

        /* 7. void canvas_pack_2101010_over_u32_row(u32 *dst, const u32 *src, ulong n)
           a0=dst, a1=src, a2=n
        */
        FUNC(canvas_pack_2101010_over_u32_row)
        "beqz a2, 99f\n"
        "li a3, 0x00ff00ff\n"
        "li a4, 0x00800080\n"
        "li a5, 255\n"
        "91:\n"
        "lwu t0, 0(a1)\n"              /* p = ABGR2101010 */
        "srliw t1, t0, 2\n"
        "andi t1, t1, 255\n"           /* r */
        "srliw t2, t0, 12\n"
        "andi t2, t2, 255\n"           /* g */
        "srliw t3, t0, 22\n"
        "andi t3, t3, 255\n"           /* b */
        "srliw t4, t0, 30\n"           /* a2 in 0..3 */
        "li t5, 85\n"
        "mulw t4, t4, t5\n"            /* sa = a2 * 85 */
        "subw t5, a5, t4\n"            /* inv = 255 - sa */
        "lwu t6, 0(a0)\n"              /* d = *dst */
        "and a6, t6, a3\n"             /* drb */
        "mulw a6, a6, t5\n"
        "addw a6, a6, a4\n"
        "srliw a7, a6, 8\n"
        "and a7, a7, a3\n"
        "addw a6, a6, a7\n"
        "srliw a6, a6, 8\n"
        "and a6, a6, a3\n"             /* scaled drb */
        "srliw t6, t6, 8\n"
        "and t6, t6, a3\n"             /* dga */
        "mulw t6, t6, t5\n"
        "addw t6, t6, a4\n"
        "srliw a7, t6, 8\n"
        "and a7, a7, a3\n"
        "addw t6, t6, a7\n"
        "srliw t6, t6, 8\n"
        "and t6, t6, a3\n"             /* scaled dga */
        /* Saturating add B, R, G, A */
        "andi a7, a6, 255\n"
        "addw t3, t3, a7\n"            /* ob */
        "ble t3, a5, 81f\n"
        "mv t3, a5\n"
        "81:\n"
        "srliw a6, a6, 16\n"
        "addw t1, t1, a6\n"            /* or */
        "ble t1, a5, 82f\n"
        "mv t1, a5\n"
        "82:\n"
        "andi a7, t6, 255\n"
        "addw t2, t2, a7\n"            /* og */
        "ble t2, a5, 83f\n"
        "mv t2, a5\n"
        "83:\n"
        "srliw t6, t6, 16\n"
        "addw t4, t4, t6\n"            /* oa */
        "ble t4, a5, 84f\n"
        "mv t4, a5\n"
        "84:\n"
        "slliw t2, t2, 8\n"
        "slliw t1, t1, 16\n"
        "slliw t4, t4, 24\n"
        "or t3, t3, t2\n"
        "or t3, t3, t1\n"
        "or t3, t3, t4\n"
        "sw t3, 0(a0)\n"
        "addi a1, a1, 4\n"
        "addi a0, a0, 4\n"
        "addi a2, a2, -1\n"
        "bnez a2, 91b\n"
        "99:\n"
        "ret\n"
        END(canvas_pack_2101010_over_u32_row)
);

#else
#error "canvas_hot2.c: requires arm64, x86-64, or riscv64"
#endif

#endif /* !CANVAS_HOT2_DECLARATIONS_ONLY && !CANVAS_HOT2_EMITTED */
