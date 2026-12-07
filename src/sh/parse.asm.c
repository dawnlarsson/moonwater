/*
        The assembly of src/sh/parse.c, kept out of it:
          - parse_keyword_of : which reserved word a token is, by one hashed
                               read of its first eight bytes, with the
                               32-slot table of the twenty it looks
                               the key up in
          - parse_word_kind  : whether a new word is NAME= or NAME+=, and
                               whether expansion leaves it as it is, in one
                               pass over its bytes

        One body each for x86-64, arm64 and riscv64, with no C in any of them.
        parse.c includes this file at the two places the assembly used to be,
        each time with the macro of the routine it asks for defined, so the
        declarations and the accounts of the routines stay beside the C that
        uses them: SH_PARSE_KEYWORD_OF_ASM_IMPLEMENTATION and
        SH_PARSE_WORD_KIND_ASM_IMPLEMENTATION. What parse_word_kind jumps to
        for a subscript, parse_word_kind_subscript, is C and stays in
        parse.c.
*/

#ifdef SH_PARSE_KEYWORD_OF_ASM_IMPLEMENTATION
#undef SH_PARSE_KEYWORD_OF_ASM_IMPLEMENTATION

/* Slot = (key * 0xd1ea041814d4954f) >> 59; each row is two slots, the
   little-endian word and its keyword. */
#define PARSE_KEYWORD_SLOTS \
    ".quad 0x6c69746e75, 3, 0x21, 19\n" \
    ".quad 0x0, 0, 0x0, 0\n" \
    ".quad 0x6e656874, 10, 0x0, 0\n" \
    ".quad 0x65736163, 5, 0x7463656c6573, 6\n" \
    ".quad 0x5d5d, 20, 0x0, 0\n" \
    ".quad 0x6669, 1, 0x656d6974, 7\n" \
    ".quad 0x636f72706f63, 8, 0x0, 0\n" \
    ".quad 0x6f64, 14, 0x7d, 17\n" \
    ".quad 0x0, 0, 0x0, 0\n" \
    ".quad 0x0, 0, 0x6966, 13\n" \
    ".quad 0x6e69, 18, 0x0, 0\n" \
    ".quad 0x656c696877, 2, 0x656e6f64, 15\n" \
    ".quad 0x0, 0, 0x63617365, 16\n" \
    ".quad 0x66696c65, 12, 0x7b, 9\n" \
    ".quad 0x65736c65, 11, 0x726f66, 4\n" \
    ".quad 0x0, 0, 0x0, 0\n"

#if X64
__asm__(
    ASM_FUNC(parse_keyword_of)
    "cmpl $1, (%rdi)\n   jne 3f\n"
    "mov 16(%rdi), %rsi\n   mov 24(%rdi), %r8\n   lea .Lparse_keyword_x64_slots(%rip), %r10\n"
    // An empty word may point anywhere, so it reads the slots instead.
    "test %r8, %r8\n   cmovz %r10, %rsi\n"
    "mov %esi, %eax\n   and $4095, %eax\n   cmp $4088, %eax\n   ja 4f\n"
    "mov (%rsi), %rdx\n"
    // The key: the word's bytes, the rest cut away.
    "1:  lea (,%r8,8), %ecx\n   mov $-1, %rax\n   shl %cl, %rax\n   not %rax\n   and %rax, %rdx\n"
    "movabs $0xd1ea041814d4954f, %rax\n   imul %rdx, %rax\n   shr $59, %rax\n   shl $4, %eax\n"
    "mov %r10, %rcx\n   xor %r9d, %r9d\n"
    "cmp (%rcx,%rax), %rdx\n   mov 8(%rcx,%rax), %eax\n   cmovne %r9d, %eax\n"
    "cmp $6, %r8\n   cmova %r9d, %eax\n"
    ASM_RET
    "3:  xor %eax, %eax\n"
    ASM_RET
    // Eight bytes would leave the page: a word of one to six, byte by byte.
    "4:  lea -1(%r8), %rcx\n   cmp $5, %rcx\n   ja 3b\n   xor %edx, %edx\n   mov %r8, %rcx\n"
    ".p2align 4\n5:  shl $8, %rdx\n   movzbl -1(%rsi,%rcx), %eax\n   or %rax, %rdx\n   dec %rcx\n   jnz 5b\n"
    "jmp 1b\n"
    ".pushsection .rodata\n   .balign 16\n.Lparse_keyword_x64_slots:\n"
    PARSE_KEYWORD_SLOTS
    ".popsection\n"
    ASM_END(parse_keyword_of)
);
#elif ARM64
__asm__(
    ASM_FUNC(parse_keyword_of)
    "ldr w2, [x0]\n   cmp w2, #1\n   b.ne 3f\n"
    "ldp x1, x3, [x0, #16]\n   adr x10, 6f\n"
    // An empty word may point anywhere, so it reads the slots instead.
    "cmp x3, #0\n   csel x1, x10, x1, eq\n"
    "and x4, x1, #4095\n   cmp x4, #4088\n   b.hi 4f\n   ldr x5, [x1]\n"
    // The key: the word's bytes, the rest cut away.
    "1:  lsl x6, x3, #3\n   mov x7, #-1\n   lsl x7, x7, x6\n   bic x5, x5, x7\n"
    "mov x8, #0x954f\n   movk x8, #0x14d4, lsl #16\n   movk x8, #0x0418, lsl #32\n   movk x8, #0xd1ea, lsl #48\n"
    "mul x9, x5, x8\n   lsr x9, x9, #59\n   add x10, x10, x9, lsl #4\n"
    "ldp x11, x12, [x10]\n   cmp x11, x5\n   csel w0, w12, wzr, eq\n"
    "cmp x3, #6\n   csel w0, w0, wzr, ls\n"
    ASM_RET
    "3:  mov w0, #0\n"
    ASM_RET
    // Eight bytes would leave the page: a word of one to six, byte by byte.
    "4:  sub x6, x3, #1\n   cmp x6, #5\n   b.hi 3b\n   mov x5, #0\n   mov x6, x3\n"
    ".p2align 4\n5:  sub x6, x6, #1\n   ldrb w7, [x1, x6]\n   orr x5, x7, x5, lsl #8\n   cbnz x6, 5b\n   b 1b\n"
    ".balign 16\n6:\n"
    PARSE_KEYWORD_SLOTS
    ASM_END(parse_keyword_of)
);
#elif RISCV64
__asm__(
    ASM_FUNC(parse_keyword_of)
    "lw t0, 0(a0)\n   li t1, 1\n   bne t0, t1, 3f\n"
    "ld a1, 16(a0)\n   ld a2, 24(a0)\n   addi t2, a2, -1\n   li t1, 5\n   bgtu t2, t1, 3f\n"
    // Byte by byte: a misaligned load is not something every core does.
    "li a3, 0\n   mv t2, a2\n"
    "1:  addi t2, t2, -1\n   add t3, a1, t2\n   lbu t4, 0(t3)\n   slli a3, a3, 8\n   or a3, a3, t4\n   bnez t2, 1b\n"
    "li t0, 0xd1ea041814d4954f\n   mul t0, a3, t0\n   srli t0, t0, 59\n   slli t0, t0, 4\n"
    "lla t1, .Lparse_keyword_riscv_slots\n   add t1, t1, t0\n"
    "ld t2, 0(t1)\n   lw a0, 8(t1)\n   bne t2, a3, 3f\n"
    ASM_RET
    "3:  li a0, 0\n"
    ASM_RET
    ".pushsection .rodata\n   .balign 16\n.Lparse_keyword_riscv_slots:\n"
    PARSE_KEYWORD_SLOTS
    ".popsection\n"
    ASM_END(parse_keyword_of)
);
#endif

#endif /* SH_PARSE_KEYWORD_OF_ASM_IMPLEMENTATION */

#ifdef SH_PARSE_WORD_KIND_ASM_IMPLEMENTATION
#undef SH_PARSE_WORD_KIND_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(parse_word_kind)
    "lea string_set_name(%rip), %r8\n   xor %eax, %eax\n"
    ".p2align 4\n1:  movzbl (%rdi,%rax), %ecx\n   cmpb $0, (%r8,%rcx)\n   je 2f\n"
    "movzbl 1(%rdi,%rax), %ecx\n   cmpb $0, (%r8,%rcx)\n   je 3f\n   add $2, %rax\n   jmp 1b\n"
    "3:  inc %rax\n"
    // The name is %rax bytes and %ecx the byte after it.
    "2:  xor %r9d, %r9d\n   test %rax, %rax\n   jz 5f\n   movzbl (%rdi), %r10d\n   sub $48, %r10d\n"
    "cmp $9, %r10d\n   jbe 5f\n   cmp $91, %ecx\n   je 9f\n   cmp $61, %ecx\n   jne 4f\n   mov $1, %r9d\n   jmp 5f\n"
    "4:  cmp $43, %ecx\n   jne 5f\n   cmpb $61, 1(%rdi,%rax)\n   jne 5f\n   mov $2, %r9d\n"
    // Whether expansion leaves the rest alone too.
    "5:  mov %rax, (%rdx)\n   lea expand_literal_set(%rip), %r8\n"
    ".p2align 4\n6:  lea 1(%rax), %r10\n   cmp %rsi, %r10\n   jae 11f\n"
    "movzbl (%rdi,%rax), %r11d\n   cmpb $0, (%r8,%r11)\n   je 8f\n"
    "movzbl 1(%rdi,%rax), %r11d\n   cmpb $0, (%r8,%r11)\n   je 8f\n   add $2, %rax\n   jmp 6b\n"
    "11: cmp %rsi, %rax\n   jae 7f\n   movzbl (%rdi,%rax), %r11d\n   cmpb $0, (%r8,%r11)\n   je 8f\n"
    "7:  lea 4(%r9), %eax\n"
    ASM_RET
    // A lone [ is the test command, which expansion leaves alone.
    "8:  cmp $1, %rsi\n   jne 10f\n   cmpb $91, (%rdi)\n   jne 10f\n   or $4, %r9d\n"
    "10: mov %r9d, %eax\n"
    ASM_RET
    "9:  jmp parse_word_kind_subscript\n"
    ASM_END(parse_word_kind)
);
#elif ARM64
__asm__(
    ASM_FUNC(parse_word_kind)
    "adrp x8, string_set_name\n   add x8, x8, :lo12:string_set_name\n   mov x3, #0\n"
    ".p2align 4\n1:  ldrb w4, [x0, x3]\n   ldrb w5, [x8, x4]\n   cbz w5, 2f\n   add x3, x3, #1\n"
    "ldrb w4, [x0, x3]\n   ldrb w5, [x8, x4]\n   cbz w5, 2f\n   add x3, x3, #1\n   b 1b\n"
    // The name is x3 bytes and w4 the byte after it.
    "2:  mov w9, #0\n   cbz x3, 5f\n   ldrb w5, [x0]\n   sub w5, w5, #48\n   cmp w5, #9\n   b.ls 5f\n"
    "cmp w4, #91\n   b.eq 9f\n   cmp w4, #61\n   b.ne 4f\n   mov w9, #1\n   b 5f\n"
    "4:  cmp w4, #43\n   b.ne 5f\n   add x5, x0, x3\n   ldrb w5, [x5, #1]\n   cmp w5, #61\n   b.ne 5f\n   mov w9, #2\n"
    // Whether expansion leaves the rest alone too.
    "5:  str x3, [x2]\n   adrp x8, expand_literal_set\n   add x8, x8, :lo12:expand_literal_set\n"
    ".p2align 4\n6:  add x10, x3, #1\n   cmp x10, x1\n   b.hs 11f\n"
    "ldrb w4, [x0, x3]\n   ldrb w5, [x8, x4]\n   cbz w5, 8f\n   ldrb w4, [x0, x10]\n   ldrb w5, [x8, x4]\n   cbz w5, 8f\n"
    "add x3, x3, #2\n   b 6b\n"
    "11: cmp x3, x1\n   b.hs 7f\n   ldrb w4, [x0, x3]\n   ldrb w5, [x8, x4]\n   cbz w5, 8f\n"
    "7:  orr w0, w9, #4\n"
    ASM_RET
    // A lone [ is the test command, which expansion leaves alone.
    "8:  cmp x1, #1\n   b.ne 10f\n   ldrb w5, [x0]\n   cmp w5, #91\n   b.ne 10f\n   orr w9, w9, #4\n"
    "10: mov w0, w9\n"
    ASM_RET
    "9:  b parse_word_kind_subscript\n"
    ASM_END(parse_word_kind)
);
#elif RISCV64
__asm__(
    ASM_FUNC(parse_word_kind)
    "lla t0, string_set_name\n   li t1, 0\n"
    ".p2align 4\n1:  add t2, a0, t1\n   lbu t3, 0(t2)\n   add t4, t0, t3\n   lbu t4, 0(t4)\n   beqz t4, 2f\n"
    "addi t1, t1, 1\n   j 1b\n"
    // The name is t1 bytes and t3 the byte after it, at t2.
    "2:  li a3, 0\n   beqz t1, 5f\n   lbu t5, 0(a0)\n   addi t5, t5, -48\n   li t6, 9\n   bleu t5, t6, 5f\n"
    "li t6, 91\n   beq t3, t6, 9f\n   li t6, 61\n   bne t3, t6, 4f\n   li a3, 1\n   j 5f\n"
    "4:  li t6, 43\n   bne t3, t6, 5f\n   lbu t5, 1(t2)\n   li t6, 61\n   bne t5, t6, 5f\n   li a3, 2\n"
    // Whether expansion leaves the rest alone too.
    "5:  sd t1, 0(a2)\n   lla t0, expand_literal_set\n"
    ".p2align 4\n6:  bgeu t1, a1, 7f\n   add t2, a0, t1\n   lbu t3, 0(t2)\n   add t4, t0, t3\n   lbu t4, 0(t4)\n"
    "beqz t4, 8f\n   addi t1, t1, 1\n   j 6b\n"
    "7:  ori a0, a3, 4\n"
    ASM_RET
    // A lone [ is the test command, which expansion leaves alone.
    "8:  li t6, 1\n   bne a1, t6, 10f\n   lbu t5, 0(a0)\n   li t6, 91\n   bne t5, t6, 10f\n   ori a3, a3, 4\n"
    "10: mv a0, a3\n"
    ASM_RET
    "9:  tail parse_word_kind_subscript\n"
    ASM_END(parse_word_kind)
);
#endif

#endif /* SH_PARSE_WORD_KIND_ASM_IMPLEMENTATION */
