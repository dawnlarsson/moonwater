/*
        The advance routine's check and timing (font_advance in src/font/font.c, in one translation unit with lib.util.c): the assembly on
        x86-64 (ELF) against font_advance_reference, the C it replaced, in one translation unit. On every other target
        font_advance is the C itself and the check compares the C with itself. Freestanding, with the host's printf and
        clock only.

        Checks, all compared bit for bit:
          - real faces: every glyph id each of four faces has (Inter Regular, Inter Bold, IBM Plex Mono Regular and
            Bold), the ids up to 64 past the count, and random 32-bit ids; each at a fixed list of sizes (none, tiny, the
            text's 13 and 17 points at the scales it uses, 16 and 64 px, the engine's largest size and past it, the top
            of the 32-bit range and the negative ones), and at random 32-bit sizes;
          - the same faces with the fields the file's own values seldom reach replaced: units by every value 1..65535
            and random 32-bit values, metrics by 0, 1, the glyph count and random values, hmtx by random 64-bit values,
            and size by random values not past the file's end (so every read stays in the bytes, and the bounds check
            decides which reads happen).
        Timing: the same random pairs of ASCII glyphs and UI sizes through both routines, for Inter Regular (units 2048,
        a power of two) and IBM Plex Mono Regular (units 1000), each called through a volatile function pointer so that
        neither is inlined into the loop; best of 25 runs, each run alternating the two.

        Build and run (test/font_advance_check.sh does both, from the repo root):
            clang -std=gnu11 -O2 -ffreestanding -fno-builtin -nostdlibinc -fno-stack-protector -I fonts/inter -I fonts/ibm-plex-mono \
                  test/font_advance_check.c -o out/font/font_advance_check
            out/font/font_advance_check
*/
#include "../src/lib.util.c"
#include "../src/canvas/font.c"
#define ADV_CLOCK 1          /* CLOCK_MONOTONIC on Linux */
#ifdef __APPLE__
#define ADV_RODATA "\t.const_data\n"
#define ADV_SYM(name) "_" #name
#else
#define ADV_RODATA ".section .rodata\n"
#define ADV_SYM(name) #name
#endif
__asm__(ADV_RODATA
        ".balign 16\n"
        ".globl " ADV_SYM(adv_inter) "\n"
        ADV_SYM(adv_inter) ":\n"
        ".incbin \"Inter-Regular.ttf\"\n"
        ".globl " ADV_SYM(adv_inter_end) "\n"
        ADV_SYM(adv_inter_end) ":\n"
        ".balign 16\n"
        ".globl " ADV_SYM(adv_inter_bold) "\n"
        ADV_SYM(adv_inter_bold) ":\n"
        ".incbin \"Inter-Bold.ttf\"\n"
        ".globl " ADV_SYM(adv_inter_bold_end) "\n"
        ADV_SYM(adv_inter_bold_end) ":\n"
        ".balign 16\n"
        ".globl " ADV_SYM(adv_plex) "\n"
        ADV_SYM(adv_plex) ":\n"
        ".incbin \"IBMPlexMono-Regular.ttf\"\n"
        ".globl " ADV_SYM(adv_plex_end) "\n"
        ADV_SYM(adv_plex_end) ":\n"
        ".balign 16\n"
        ".globl " ADV_SYM(adv_plex_bold) "\n"
        ADV_SYM(adv_plex_bold) ":\n"
        ".incbin \"IBMPlexMono-Bold.ttf\"\n"
        ".globl " ADV_SYM(adv_plex_bold_end) "\n"
        ADV_SYM(adv_plex_bold_end) ":\n"
        ".text\n");
extern const unsigned char adv_inter[], adv_inter_end[], adv_inter_bold[], adv_inter_bold_end[], adv_plex[], adv_plex_end[],
        adv_plex_bold[], adv_plex_bold_end[];

#if defined(FONT_ADVANCE_X64)
#define ADV_ROUTINE "x86-64 assembly"
#else
#define ADV_ROUTINE "C (this target has no assembly; the check compares the C with itself)"
#endif
#define ADV_FACES 4
static font_face adv_faces[ADV_FACES];
static positive adv_length[ADV_FACES];
static const char *const adv_names[ADV_FACES] = {"Inter Regular", "Inter Bold", "IBM Plex Mono Regular", "IBM Plex Mono Bold"};
static unsigned long long adv_state = 0x9e3779b97f4a7c15ull;
static unsigned long long adv_checked, adv_nonzero, adv_mismatch;

static unsigned long long adv_next(void)
{
        adv_state ^= adv_state >> 12;
        adv_state ^= adv_state << 25;
        adv_state ^= adv_state >> 27;
        return adv_state * 2685821657736338717ull;
}

static void adv_check(const font_face *face, p32 glyph, p32 size)
{
        b32 got = font_advance(face, glyph, size);
        b32 want = font_advance_reference(face, glyph, size);

        adv_checked++;
        adv_nonzero += want != 0;
        if (got != want) {
                if (adv_mismatch < 10)
                        printf("  mismatch: units %u metrics %u glyph %u size %u: routine %d, reference %d\n",
                               face->units, face->metrics, glyph, size, got, want);
                adv_mismatch++;
        }
}

/* The sizes the text engine is asked for: 26.6 pixels per em. 13 and 17 points at scales 75 to 250, 16 and 64 px, the
   largest size drawn (FONT_SIZE_LIMIT) and past it, and the edges of the 32-bit range, negative as unsigned ones too. */
static const p32 adv_sizes[] = {
        0, 1, 2, 3, 31, 32, 33, 63, 64, 65, 127, 128, 1023, 1024, 1025,
        624, 816, 832, 1088, 1248, 1632, 1664, 2176, 3264, 4096,
        (1u << 20) - 1, 1u << 20, (1u << 20) + 1, 0x00ffffffu, 0x7fffffffu, 0x80000000u, 0xfffffffeu, 0xffffffffu,
};

/* Every glyph each face has, and up to 64 past its count; the sizes above; then random glyph ids and random sizes. */
static void adv_real_faces(void)
{
        for (int f = 0; f < ADV_FACES; f++) {
                const font_face *face = &adv_faces[f];
                p32 glyphs = face->glyphs;

                for (p32 g = 0; g < glyphs + 64; g++)
                        for (unsigned s = 0; s < sizeof adv_sizes / sizeof adv_sizes[0]; s++)
                                adv_check(face, g, adv_sizes[s]);
                for (int n = 0; n < 64; n++) {
                        p32 g = (p32)(adv_next() >> 32);

                        for (int k = 0; k < 4096; k++)
                                adv_check(face, (k & 1) ? g : (p32)(adv_next() >> 40) % (glyphs + 1), (p32)(adv_next() >> 32));
                }
        }
}

/* The fields the file's own values seldom reach, one at a time, on a copy of each real face. The data stays the file's,
   and size never goes past the file's end, so every read the C makes is one the assembly must make too. */
static void adv_synthetic(void)
{
        static font_face synth;

        for (int f = 0; f < ADV_FACES; f++) {
                const font_face *real = &adv_faces[f];
                p32 glyphs = real->glyphs;

                /* every units value, 0 excepted (font_load refuses it, and the C divides by it) */
                for (p32 u = 1; u <= 65535; u++) {
                        synth = *real;
                        synth.units = u;
                        for (int k = 0; k < 4; k++)
                                adv_check(&synth, (p32)(adv_next() >> 32) % (glyphs + 8), (p32)(adv_next() >> 32) % (1u << 22));
                        adv_check(&synth, (p32)(adv_next() >> 32) % (glyphs + 8), adv_sizes[u % (sizeof adv_sizes / sizeof adv_sizes[0])]);
                }
                /* random 32-bit units, and metrics at its edges and at random */
                for (int n = 0; n < 20000; n++) {
                        synth = *real;
                        synth.units = (p32)(adv_next() >> 32) | 1;
                        adv_check(&synth, (p32)(adv_next() >> 32) % (glyphs + 8), (p32)(adv_next() >> 32));
                }
                for (int m = 0; m < 6; m++) {
                        static const p32 edges[5] = {0, 1, 2, 0xffffffffu, 0x80000000u};

                        for (int n = 0; n < 20000; n++) {
                                synth = *real;
                                synth.metrics = m < 5 ? edges[m] : (m == 5 ? glyphs : (p32)(adv_next() >> 32));
                                synth.units = (p32)(adv_next() % 16384) + 16;
                                adv_check(&synth, (p32)(adv_next() >> 32) % (glyphs + 8), (p32)(adv_next() >> 40) % (1u << 20));
                        }
                }
                /* hmtx anywhere in 64 bits, with the size a random length within the file: the wraps and the bounds */
                for (int n = 0; n < 200000; n++) {
                        synth = *real;
                        synth.hmtx = (n & 1) ? (positive)adv_next() : (positive)(adv_next() % 4096);
                        synth.size = (positive)(adv_next() % (adv_length[f] + 1));
                        synth.units = (p32)(adv_next() % 4096) + 16;
                        adv_check(&synth, (p32)(adv_next() >> 32) % (glyphs + 8), (p32)(adv_next() >> 32));
                }
        }
}

/* The whole 16-bit range of advances, which the files' own tables seldom reach: a buffer of random bytes is the hmtx, so
   every advance from 0 to 65535 comes up, with units 1000 and 2048 (and random ones), and sizes across the 32-bit range
   and at its top, where the numerator is nearest 2^58, the bound the multiply-high for 1000 is exact up to. */
static p8 adv_bytes[4 * 65536 + 4];

static void adv_full_range(void)
{
        static font_face synth;
        static const p32 units[] = {1000, 2048, 1000, 2048, 999, 1001, 1024, 16384};

        for (positive i = 0; i < sizeof adv_bytes; i++)
                adv_bytes[i] = (p8)adv_next();
        synth = adv_faces[0];
        synth.data = adv_bytes;
        synth.size = sizeof adv_bytes;
        synth.hmtx = 0;
        synth.metrics = 65536;
        for (unsigned u = 0; u < sizeof units / sizeof units[0]; u++) {
                synth.units = units[u];
                for (int n = 0; n < 500000; n++) {
                        p32 size = (n & 1) ? (p32)(0xffffffffu - (p32)(adv_next() % 65536)) : (p32)(adv_next() >> 32);

                        adv_check(&synth, (p32)(adv_next() % 65536), size);
                }
        }
}

#define ADV_PAIRS 4096
#define ADV_REPEAT 512
#define ADV_RUNS 25

typedef b32 (*adv_fn)(const font_face *face, p32 glyph, p32 size);

static p32 adv_glyph[ADV_PAIRS], adv_pixels[ADV_PAIRS];
static adv_fn volatile adv_which;
static volatile unsigned long long adv_sink;

static unsigned long long adv_now(void)
{
        timespec ts;

        clock_gettime(ADV_CLOCK, &ts);
        return (unsigned long long)ts.tv_sec * 1000000000ull + (unsigned long long)ts.tv_nsec;
}

/* Nanoseconds per call of the routine adv_which names, over the pairs above, against the face. */
static double adv_time(const font_face *face)
{
        adv_fn fn = adv_which;
        unsigned long long t0, t1, sink = 0;

        t0 = adv_now();
        for (int rep = 0; rep < ADV_REPEAT; rep++)
                for (int j = 0; j < ADV_PAIRS; j++)
                        sink += (unsigned long long)fn(face, adv_glyph[j], adv_pixels[j]);
        t1 = adv_now();
        adv_sink += sink;
        return (double)(t1 - t0) / (double)((unsigned long long)ADV_PAIRS * ADV_REPEAT);
}

/* The loop's floor: the same call through the same pointer, to a routine that returns its glyph and does nothing else. */
static __attribute__((noinline)) b32 adv_empty(const font_face *face, p32 glyph, p32 size)
{
        (void)face;
        (void)size;
        return (b32)glyph;
}

static void adv_timing(int f, const char *label)
{
        const font_face *face = &adv_faces[f];
        static const char ascii[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 .,;:'\"-_()[]{}!?";
        static const p32 ui[] = {832, 1088, 1024, 624, 816, 1248, 1632, 1664, 2176};
        double best_ref = 1e30, best_asm = 1e30, best_floor = 1e30;
        int alphabet = (int)sizeof ascii - 1;

        for (int j = 0; j < ADV_PAIRS; j++) {
                adv_glyph[j] = font_glyph(face, (p32)(unsigned char)ascii[adv_next() % (unsigned long long)alphabet]);
                adv_pixels[j] = ui[adv_next() % (sizeof ui / sizeof ui[0])];
        }
        for (int run = 0; run < ADV_RUNS; run++) {
                double t;

                adv_which = font_advance_reference;
                t = adv_time(face);
                if (t < best_ref)
                        best_ref = t;
                adv_which = font_advance;
                t = adv_time(face);
                if (t < best_asm)
                        best_asm = t;
                adv_which = adv_empty;
                t = adv_time(face);
                if (t < best_floor)
                        best_floor = t;
        }
        printf("timing, %s (units %u), %d random pairs of ASCII glyphs and UI sizes, best of %d runs:\n", label,
               face->units, ADV_PAIRS, ADV_RUNS);
        printf("  C reference (clang -O2)   %8.2f ns/call\n", best_ref);
        printf("  assembly                  %8.2f ns/call\n", best_asm);
        printf("  assembly / reference      %8.3f\n", best_asm / best_ref);
        printf("  empty routine (loop floor)%8.2f ns/call\n", best_floor);
}

int main(void)
{
        const unsigned char *bytes[ADV_FACES][2] = {
                {adv_inter, adv_inter_end},
                {adv_inter_bold, adv_inter_bold_end},
                {adv_plex, adv_plex_end},
                {adv_plex_bold, adv_plex_bold_end},
        };

        printf("routine: %s\n", ADV_ROUTINE);
        for (int f = 0; f < ADV_FACES; f++) {
                if (font_load(&adv_faces[f], bytes[f][0], (positive)(bytes[f][1] - bytes[f][0]), 0) != 0) {
                        printf("font_load failed: %s\n", adv_names[f]);
                        return 2;
                }
                adv_length[f] = (positive)(bytes[f][1] - bytes[f][0]);
                printf("face %-22s %5u glyphs, units %5u, metrics %5u\n", adv_names[f], adv_faces[f].glyphs, adv_faces[f].units,
                       adv_faces[f].metrics);
        }

        adv_real_faces();
        printf("real faces: %llu calls, %llu of them nonzero\n", adv_checked, adv_nonzero);
        adv_synthetic();
        printf("synthetic faces: %llu calls in all, %llu of them nonzero\n", adv_checked, adv_nonzero);
        adv_full_range();
        printf("full 16-bit advances: %llu calls in all, %llu of them nonzero\n", adv_checked, adv_nonzero);
        printf("checked %llu calls in all: %llu mismatches\n", adv_checked, adv_mismatch);
        if (adv_mismatch) {
                printf("RESULT FAIL\n");
                return 1;
        }
        printf("RESULT PASS\n");

        adv_timing(0, "Inter Regular");
        adv_timing(2, "IBM Plex Mono Regular");
        printf("(checksum %llu)\n", adv_sink & 0xffff);
        return 0;
}
