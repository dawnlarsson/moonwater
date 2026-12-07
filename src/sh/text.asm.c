/*
        The assembly of src/sh/text.c, kept out of it: text_blank_field, the
        blank-separated field scan that join, sort, uniq and cut -w share.

        One body each for x86-64 (sixteen bytes at a time in SSE2), arm64
        (the same in NEON, with eight bytes in general registers first) and
        riscv64 (byte by byte), with no C in any of them. The declaration and
        the account of the routine stay in text.c, which includes this file
        where the assembly used to be. Define SH_TEXT_ASM_IMPLEMENTATION in
        the one translation unit that is to emit the routine.
*/

#ifdef SH_TEXT_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(text_blank_field)
    "movdqa .Ltext_blank_x64_space(%rip), %xmm5\n"
    "movdqa .Ltext_blank_x64_tab(%rip), %xmm6\n"
    "movzbl %cl, %r11d\n   movd %r11d, %xmm7\n   punpcklbw %xmm7, %xmm7\n"
    "pshuflw $0, %xmm7, %xmm7\n   pshufd $0, %xmm7, %xmm7\n"
    "mov %rdx, %rax\n"
    // The first byte that is not a blank.
    ".Ltext_blank_x64_skip:\n"
    "cmp %rsi, %rax\n   jae .Ltext_blank_x64_none\n"
    "lea (%rdi,%rax), %rcx\n   and $4095, %ecx\n   cmp $4080, %ecx\n   ja .Ltext_blank_x64_skip_byte\n"
    "movdqu (%rdi,%rax), %xmm0\n   movdqa %xmm0, %xmm1\n   movdqa %xmm0, %xmm2\n"
    "pcmpeqb %xmm5, %xmm1\n   pcmpeqb %xmm6, %xmm2\n   pcmpeqb %xmm7, %xmm0\n"
    "por %xmm2, %xmm1\n   por %xmm0, %xmm1\n   pmovmskb %xmm1, %r9d\n"
    "mov %r9d, %r8d\n   xor $0xffff, %r8d\n   jz .Ltext_blank_x64_skip16\n"
    "bsf %r8d, %ecx\n   lea (%rax,%rcx), %r10\n"
    // The blanks after it, from the same sixteen.
    "shr %cl, %r9d\n   test %r9d, %r9d\n   jz .Ltext_blank_x64_word\n"
    "bsf %r9d, %r9d\n   lea (%r10,%r9), %rdx\n"
    ".Ltext_blank_x64_clamp:\n"
    "mov %r10, %rax\n   cmp %rsi, %rax\n   cmova %rsi, %rax\n"
    "cmp %rsi, %rdx\n   cmova %rsi, %rdx\n"
    ASM_RET
    ".Ltext_blank_x64_skip16:\n   add $16, %rax\n   jmp .Ltext_blank_x64_skip\n"
    ".Ltext_blank_x64_skip_byte:\n"
    "movzbl (%rdi,%rax), %ecx\n   cmp $32, %ecx\n   je 1f\n   cmp $9, %ecx\n   je 1f\n"
    "cmp %r11d, %ecx\n   jne 2f\n"
    "1:  inc %rax\n   jmp .Ltext_blank_x64_skip\n"
    "2:  mov %rax, %r10\n   lea 1(%rax), %rdx\n   jmp .Ltext_blank_x64_word_loop\n"
    ".Ltext_blank_x64_none:\n   mov %rsi, %rax\n   mov %rsi, %rdx\n"
    ASM_RET
    // The word runs past the sixteen: on to its first blank.
    ".Ltext_blank_x64_word:\n   lea 16(%rax), %rdx\n"
    ".p2align 4\n"
    ".Ltext_blank_x64_word_loop:\n"
    "cmp %rsi, %rdx\n   jae .Ltext_blank_x64_clamp\n"
    "lea (%rdi,%rdx), %rcx\n   and $4095, %ecx\n   cmp $4080, %ecx\n   ja .Ltext_blank_x64_word_byte\n"
    "movdqu (%rdi,%rdx), %xmm0\n   movdqa %xmm0, %xmm1\n   movdqa %xmm0, %xmm2\n"
    "pcmpeqb %xmm5, %xmm1\n   pcmpeqb %xmm6, %xmm2\n   pcmpeqb %xmm7, %xmm0\n"
    "por %xmm2, %xmm1\n   por %xmm0, %xmm1\n   pmovmskb %xmm1, %r9d\n"
    "test %r9d, %r9d\n   jz 3f\n   bsf %r9d, %r9d\n   add %r9, %rdx\n   jmp .Ltext_blank_x64_clamp\n"
    "3:  add $16, %rdx\n   jmp .Ltext_blank_x64_word_loop\n"
    ".Ltext_blank_x64_word_byte:\n"
    "movzbl (%rdi,%rdx), %ecx\n   cmp $32, %ecx\n   je .Ltext_blank_x64_clamp\n"
    "cmp $9, %ecx\n   je .Ltext_blank_x64_clamp\n   cmp %r11d, %ecx\n   je .Ltext_blank_x64_clamp\n"
    "inc %rdx\n   jmp .Ltext_blank_x64_word_loop\n"
    ".pushsection .rodata\n   .balign 16\n"
    ".Ltext_blank_x64_space:\n   .fill 16, 1, 32\n"
    ".Ltext_blank_x64_tab:\n   .fill 16, 1, 9\n"
    ".popsection\n"
    ASM_END(text_blank_field)
);
#elif ARM64
__asm__(
    ASM_FUNC(text_blank_field)
    "and w16, w3, #255\n   movi v1.16b, #32\n   movi v2.16b, #9\n   dup v3.16b, w16\n   mov x3, x2\n"
    // A field most often follows one blank: the byte at at, or the one
    // after it, starts it, and the vector is only for the word's end.
    "cmp x3, x1\n   b.hs .Ltext_blank_arm64_none\n   ldrb w4, [x0, x3]\n"
    "cmp w4, #32\n   ccmp w4, #9, #4, ne\n   ccmp w4, w16, #4, ne\n   b.ne .Ltext_blank_arm64_start\n"
    "add x3, x3, #1\n   cmp x3, x1\n   b.hs .Ltext_blank_arm64_none\n   ldrb w4, [x0, x3]\n"
    "cmp w4, #32\n   ccmp w4, #9, #4, ne\n   ccmp w4, w16, #4, ne\n   b.eq .Ltext_blank_arm64_skip\n"
    ".Ltext_blank_arm64_start:\n   mov x10, x3\n   add x11, x3, #1\n   b .Ltext_blank_arm64_word_loop\n"
    ".Ltext_blank_arm64_skip:\n"
    "cmp x3, x1\n   b.hs .Ltext_blank_arm64_none\n"
    "add x5, x0, x3\n   and x4, x5, #4095\n   cmp x4, #4080\n   b.hi .Ltext_blank_arm64_skip_byte\n"
    "ldr q0, [x5]\n   cmeq v4.16b, v0.16b, v1.16b\n   cmeq v5.16b, v0.16b, v2.16b\n"
    "cmeq v6.16b, v0.16b, v3.16b\n   orr v4.16b, v4.16b, v5.16b\n   orr v4.16b, v4.16b, v6.16b\n"
    "shrn v4.8b, v4.8h, #4\n   fmov x6, d4\n   mvn x7, x6\n"
    "cbz x7, .Ltext_blank_arm64_skip16\n"
    "rbit x8, x7\n   clz x8, x8\n   lsr x8, x8, #2\n   add x10, x3, x8\n"
    "lsl x11, x8, #2\n   lsr x12, x6, x11\n   cbz x12, .Ltext_blank_arm64_word\n"
    "rbit x12, x12\n   clz x12, x12\n   add x11, x10, x12, lsr #2\n"
    ".Ltext_blank_arm64_clamp:\n"
    "cmp x10, x1\n   csel x0, x1, x10, hi\n   cmp x11, x1\n   csel x1, x1, x11, hi\n"
    ASM_RET
    ".Ltext_blank_arm64_skip16:\n   add x3, x3, #16\n   b .Ltext_blank_arm64_skip\n"
    ".Ltext_blank_arm64_skip_byte:\n"
    "ldrb w4, [x0, x3]\n   cmp w4, #32\n   b.eq 1f\n   cmp w4, #9\n   b.eq 1f\n"
    "cmp w4, w16\n   b.ne 2f\n"
    "1:  add x3, x3, #1\n   b .Ltext_blank_arm64_skip\n"
    "2:  mov x10, x3\n   add x11, x3, #1\n   b .Ltext_blank_arm64_word_loop\n"
    ".Ltext_blank_arm64_none:\n   mov x0, x1\n"
    ASM_RET
    ".Ltext_blank_arm64_word:\n   add x11, x3, #16\n"
    ".p2align 4\n"
    ".Ltext_blank_arm64_word_loop:\n"
    "cmp x11, x1\n   b.hs .Ltext_blank_arm64_clamp\n"
    "add x5, x0, x11\n   and x4, x5, #4095\n   cmp x4, #4080\n   b.hi .Ltext_blank_arm64_word_byte\n"
    // Eight bytes in general registers first, which is where most words
    // end: each class's lowest zero byte is exact, so the lowest of the
    // three is the word's end.
    "ldr x6, [x5]\n   mov x13, #0x0101010101010101\n   mov x14, #0x8080808080808080\n"
    "mov x15, #0x2020202020202020\n   eor x7, x6, x15\n   sub x8, x7, x13\n   bic x8, x8, x7\n"
    "add x15, x13, x13, lsl #3\n   eor x7, x6, x15\n   sub x9, x7, x13\n   bic x9, x9, x7\n   orr x8, x8, x9\n"
    "mul x15, x16, x13\n   eor x7, x6, x15\n   sub x9, x7, x13\n   bic x9, x9, x7\n   orr x8, x8, x9\n"
    "ands x8, x8, x14\n   b.eq 4f\n   rbit x8, x8\n   clz x8, x8\n   add x11, x11, x8, lsr #3\n"
    "b .Ltext_blank_arm64_clamp\n"
    "4:  add x11, x11, #8\n   b .Ltext_blank_arm64_word_loop\n"
    ".Ltext_blank_arm64_word_byte:\n"
    "ldrb w4, [x0, x11]\n   cmp w4, #32\n   b.eq .Ltext_blank_arm64_clamp\n"
    "cmp w4, #9\n   b.eq .Ltext_blank_arm64_clamp\n   cmp w4, w16\n   b.eq .Ltext_blank_arm64_clamp\n"
    "add x11, x11, #1\n   b .Ltext_blank_arm64_word_loop\n"
    ASM_END(text_blank_field)
);
#elif RISCV64
__asm__(
    ASM_FUNC(text_blank_field)
    "mv t0, a2\n   li t3, 32\n   li t4, 9\n   andi t5, a3, 255\n"
    ".p2align 4\n1:  bgeu t0, a1, 4f\n   add t1, a0, t0\n   lbu t2, 0(t1)\n"
    "beq t2, t3, 2f\n   beq t2, t4, 2f\n   beq t2, t5, 2f\n   j 3f\n"
    "2:  addi t0, t0, 1\n   j 1b\n"
    "3:  addi t6, t0, 1\n"
    ".p2align 4\n5:  bgeu t6, a1, 6f\n   add t1, a0, t6\n   lbu t2, 0(t1)\n"
    "beq t2, t3, 7f\n   beq t2, t4, 7f\n   beq t2, t5, 7f\n   addi t6, t6, 1\n   j 5b\n"
    "6:  mv t6, a1\n"
    "7:  mv a0, t0\n   mv a1, t6\n"
    ASM_RET
    "4:  mv a0, a1\n"
    ASM_RET
    ASM_END(text_blank_field)
);
#endif

#endif /* SH_TEXT_ASM_IMPLEMENTATION */
