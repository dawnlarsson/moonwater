/*
        The assembly of src/sh/expand.c, kept out of it:
          - arith_plain_natural : a plain decimal operand and nothing else,
                                  its value and where it ends, in the two
                                  return registers
          - arith_plain_scalar  : a variable that already holds a decimal --
                                  blanks, a sign, the digits, blanks, the
                                  end -- read in one body

        One body each for x86-64, arm64 and riscv64, with no C in any of them.
        expand.c includes this file at the two places the assembly used to
        be, each time with the macro of the routine it asks for defined, so
        the declarations and the accounts of the routines stay beside the C
        that uses them: SH_EXPAND_ARITH_PLAIN_NATURAL_ASM_IMPLEMENTATION and
        SH_EXPAND_ARITH_PLAIN_SCALAR_ASM_IMPLEMENTATION.
*/

#ifdef SH_EXPAND_ARITH_PLAIN_NATURAL_ASM_IMPLEMENTATION
#undef SH_EXPAND_ARITH_PLAIN_NATURAL_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(arith_plain_natural)
    "movzbl (%rdi), %eax\n   sub $48, %eax\n   cmp $9, %eax\n   ja 8f\n"
    "lea string_set_name(%rip), %r10\n   test %eax, %eax\n   jz 5f\n"
    "lea 1(%rdi), %rdx\n   movzbl (%rdx), %ecx\n   lea -48(%rcx), %r9d\n   cmp $9, %r9d\n   ja 4f\n"
    ".p2align 4\n1:  lea (%rax,%rax,4), %rax\n   lea (%r9,%rax,2), %rax\n   inc %rdx\n"
    "movzbl (%rdx), %ecx\n   lea -48(%rcx), %r9d\n   cmp $9, %r9d\n   jbe 1b\n"
    // %ecx is the byte after the digits, %rdx where it stands.
    "cmpb $0, (%r10,%rcx)\n   jne 8f\n   mov %rdx, %rcx\n   sub %rdi, %rcx\n   cmp $18, %rcx\n   ja 6f\n"
    ASM_RET
    "4:  cmpb $0, (%r10,%rcx)\n   jne 8f\n"
    ASM_RET
    // A zero on its own: not in front of a digit, a letter, _ or #.
    "5:  movzbl 1(%rdi), %ecx\n   cmp $35, %ecx\n   je 8f\n   cmpb $0, (%r10,%rcx)\n   jne 8f\n"
    "lea 1(%rdi), %rdx\n"
    ASM_RET
    // Nineteen digits are exact in 64 bits and fit when the sign is clear.
    "6:  cmp $19, %rcx\n   ja 8f\n   test %rax, %rax\n   js 8f\n"
    ASM_RET
    "8:  xor %eax, %eax\n   xor %edx, %edx\n"
    ASM_RET
    ASM_END(arith_plain_natural)
);
#elif ARM64
__asm__(
    ASM_FUNC(arith_plain_natural)
    "ldrb w2, [x0]\n   sub w2, w2, #48\n   cmp w2, #9\n   b.hi 8f\n"
    "adrp x10, string_set_name\n   add x10, x10, :lo12:string_set_name\n   cbz w2, 5f\n"
    "add x1, x0, #1\n   ldrb w4, [x1]\n   sub w5, w4, #48\n   cmp w5, #9\n   b.hi 4f\n"
    ".p2align 4\n1:  add x2, x2, x2, lsl #2\n   add x2, x5, x2, lsl #1\n"
    "ldrb w4, [x1, #1]!\n   sub w5, w4, #48\n   cmp w5, #9\n   b.ls 1b\n"
    // w4 is the byte after the digits, x1 where it stands.
    "ldrb w6, [x10, x4]\n   cbnz w6, 8f\n   sub x6, x1, x0\n   cmp x6, #18\n   b.hi 6f\n"
    "3:  mov x0, x2\n"
    ASM_RET
    "4:  ldrb w6, [x10, x4]\n   cbnz w6, 8f\n   mov x0, x2\n"
    ASM_RET
    // A zero on its own: not in front of a digit, a letter, _ or #.
    "5:  ldrb w4, [x0, #1]\n   cmp w4, #35\n   b.eq 8f\n   ldrb w6, [x10, x4]\n   cbnz w6, 8f\n"
    "add x1, x0, #1\n   mov x0, #0\n"
    ASM_RET
    // Nineteen digits are exact in 64 bits and fit when the sign is clear.
    "6:  cmp x6, #19\n   b.hi 8f\n   tbz x2, #63, 3b\n"
    "8:  mov x0, #0\n   mov x1, #0\n"
    ASM_RET
    ASM_END(arith_plain_natural)
);
#elif RISCV64
__asm__(
    ASM_FUNC(arith_plain_natural)
    "lbu t0, 0(a0)\n   addi t0, t0, -48\n   li t1, 10\n   bgeu t0, t1, 8f\n"
    "lla t6, string_set_name\n   beqz t0, 5f\n"
    "addi a1, a0, 1\n   lbu t3, 0(a1)\n   addi t4, t3, -48\n   bgeu t4, t1, 4f\n"
    "1:  slli t5, t0, 2\n   add t0, t0, t5\n   slli t0, t0, 1\n   add t0, t0, t4\n"
    "addi a1, a1, 1\n   lbu t3, 0(a1)\n   addi t4, t3, -48\n   bltu t4, t1, 1b\n"
    // t3 is the byte after the digits, a1 where it stands.
    "add t5, t6, t3\n   lbu t5, 0(t5)\n   bnez t5, 8f\n   sub t5, a1, a0\n   li t4, 18\n   bgtu t5, t4, 6f\n"
    "3:  mv a0, t0\n"
    ASM_RET
    "4:  add t5, t6, t3\n   lbu t5, 0(t5)\n   bnez t5, 8f\n   mv a0, t0\n"
    ASM_RET
    // A zero on its own: not in front of a digit, a letter, _ or #.
    "5:  lbu t3, 1(a0)\n   li t4, 35\n   beq t3, t4, 8f\n   add t5, t6, t3\n   lbu t5, 0(t5)\n   bnez t5, 8f\n"
    "addi a1, a0, 1\n   li a0, 0\n"
    ASM_RET
    // Nineteen digits are exact in 64 bits and fit when the sign is clear.
    "6:  li t4, 19\n   bgtu t5, t4, 8f\n   bgez t0, 3b\n"
    "8:  li a0, 0\n   li a1, 0\n"
    ASM_RET
    ASM_END(arith_plain_natural)
);
#endif

#endif /* SH_EXPAND_ARITH_PLAIN_NATURAL_ASM_IMPLEMENTATION */

#ifdef SH_EXPAND_ARITH_PLAIN_SCALAR_ASM_IMPLEMENTATION
#undef SH_EXPAND_ARITH_PLAIN_SCALAR_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(arith_plain_scalar)
    "test %rdi, %rdi\n   jz 9f\n   movzbl (%rdi), %eax\n   xor %r11d, %r11d\n"
    "sub $48, %eax\n   cmp $9, %eax\n   ja 30f\n"
    // The digits, the first one's value in %eax at %rdi.
    "2:  lea 1(%rdi), %rdx\n   movzbl (%rdx), %ecx\n   test %eax, %eax\n   jz 4f\n"
    "lea -48(%rcx), %r9d\n   cmp $9, %r9d\n   ja 4f\n"
    ".p2align 4\n3:  lea (%rax,%rax,4), %rax\n   lea (%r9,%rax,2), %rax\n   inc %rdx\n"
    "movzbl (%rdx), %ecx\n   lea -48(%rcx), %r9d\n   cmp $9, %r9d\n   jbe 3b\n"
    // Nineteen digits are exact in 64 bits and fit when the sign is clear.
    "mov %rdx, %r8\n   sub %rdi, %r8\n   cmp $18, %r8\n   jbe 4f\n"
    "cmp $19, %r8\n   ja 9f\n   test %rax, %rax\n   js 9f\n"
    // %ecx is the byte after the digits, or after a lone 0, at %rdx.
    "4:  test %ecx, %ecx\n   jnz 12f\n"
    "8:  test %r11d, %r11d\n   jnz 14f\n   mov $1, %edx\n"
    ASM_RET
    "14: neg %rax\n   mov $1, %edx\n"
    ASM_RET
    // Blanks after the number, then the end.
    ".p2align 4\n12: cmp $32, %ecx\n   je 13f\n   cmp $9, %ecx\n   jne 9f\n"
    "13: inc %rdx\n   movzbl (%rdx), %ecx\n   test %ecx, %ecx\n   jz 8b\n   jmp 12b\n"
    // Not a digit in front: blanks, then the end, a sign or a digit.
    "30: add $48, %eax\n"
    ".p2align 4\n31: cmp $32, %eax\n   je 32f\n   cmp $9, %eax\n   jne 33f\n"
    "32: inc %rdi\n   movzbl (%rdi), %eax\n   jmp 31b\n"
    "33: test %eax, %eax\n   jz 7f\n   cmp $45, %eax\n   je 34f\n   cmp $43, %eax\n   je 35f\n"
    "sub $48, %eax\n   cmp $9, %eax\n   jbe 2b\n   jmp 9f\n"
    "34: mov $1, %r11d\n"
    "35: inc %rdi\n   movzbl (%rdi), %eax\n   sub $48, %eax\n   cmp $9, %eax\n   jbe 2b\n"
    "9:  xor %eax, %eax\n   xor %edx, %edx\n"
    ASM_RET
    "7:  xor %eax, %eax\n   mov $1, %edx\n"
    ASM_RET
    ASM_END(arith_plain_scalar)
);
#elif ARM64
__asm__(
    ASM_FUNC(arith_plain_scalar)
    "cbz x0, 9f\n   ldrb w2, [x0]\n   mov w11, #0\n"
    "sub w2, w2, #48\n   cmp w2, #9\n   b.hi 30f\n"
    // The digits, the first one's value in w2 at x0.
    "2:  add x1, x0, #1\n   ldrb w4, [x1]\n   cbz w2, 4f\n"
    "sub w5, w4, #48\n   cmp w5, #9\n   b.hi 4f\n"
    ".p2align 4\n3:  add x2, x2, x2, lsl #2\n   add x2, x5, x2, lsl #1\n"
    "ldrb w4, [x1, #1]!\n   sub w5, w4, #48\n   cmp w5, #9\n   b.ls 3b\n"
    // Nineteen digits are exact in 64 bits and fit when the sign is clear.
    "sub x6, x1, x0\n   cmp x6, #18\n   b.ls 4f\n   cmp x6, #19\n   b.hi 9f\n   tbnz x2, #63, 9f\n"
    // w4 is the byte after the digits, or after a lone 0, at x1.
    "4:  cbnz w4, 12f\n"
    "8:  cbnz w11, 14f\n   mov x0, x2\n   mov x1, #1\n"
    ASM_RET
    "14: neg x0, x2\n   mov x1, #1\n"
    ASM_RET
    // Blanks after the number, then the end.
    ".p2align 4\n12: cmp w4, #32\n   ccmp w4, #9, #4, ne\n   b.ne 9f\n"
    "ldrb w4, [x1, #1]!\n   cbz w4, 8b\n   b 12b\n"
    // Not a digit in front: blanks, then the end, a sign or a digit.
    "30: add w2, w2, #48\n"
    ".p2align 4\n31: cmp w2, #32\n   ccmp w2, #9, #4, ne\n   b.ne 33f\n   ldrb w2, [x0, #1]!\n   b 31b\n"
    "33: cbz w2, 7f\n   cmp w2, #45\n   b.eq 34f\n   cmp w2, #43\n   b.eq 35f\n"
    "sub w2, w2, #48\n   cmp w2, #9\n   b.ls 2b\n   b 9f\n"
    "34: mov w11, #1\n"
    "35: ldrb w2, [x0, #1]!\n   sub w2, w2, #48\n   cmp w2, #9\n   b.ls 2b\n"
    "9:  mov x0, #0\n   mov x1, #0\n"
    ASM_RET
    "7:  mov x0, #0\n   mov x1, #1\n"
    ASM_RET
    ASM_END(arith_plain_scalar)
);
#elif RISCV64
__asm__(
    ASM_FUNC(arith_plain_scalar)
    "beqz a0, 9f\n   lbu t0, 0(a0)\n   li a5, 0\n   li t6, 10\n"
    "addi t0, t0, -48\n   bgeu t0, t6, 30f\n"
    // The digits, the first one's value in t0 at a0.
    "2:  addi a1, a0, 1\n   lbu t3, 0(a1)\n   beqz t0, 4f\n"
    "addi t4, t3, -48\n   bgeu t4, t6, 4f\n"
    "3:  slli t5, t0, 2\n   add t0, t0, t5\n   slli t0, t0, 1\n   add t0, t0, t4\n"
    "addi a1, a1, 1\n   lbu t3, 0(a1)\n   addi t4, t3, -48\n   bltu t4, t6, 3b\n"
    // Nineteen digits are exact in 64 bits and fit when the sign is clear.
    "sub t5, a1, a0\n   li t4, 18\n   bleu t5, t4, 4f\n   li t4, 19\n   bgtu t5, t4, 9f\n   bltz t0, 9f\n"
    // t3 is the byte after the digits, or after a lone 0, at a1.
    "4:  bnez t3, 12f\n"
    "8:  bnez a5, 14f\n   mv a0, t0\n   li a1, 1\n"
    ASM_RET
    "14: neg a0, t0\n   li a1, 1\n"
    ASM_RET
    // Blanks after the number, then the end.
    ".p2align 4\n12: li t1, 32\n   beq t3, t1, 13f\n   li t1, 9\n   bne t3, t1, 9f\n"
    "13: addi a1, a1, 1\n   lbu t3, 0(a1)\n   beqz t3, 8b\n   j 12b\n"
    // Not a digit in front: blanks, then the end, a sign or a digit.
    "30: addi t0, t0, 48\n"
    ".p2align 4\n31: li t1, 32\n   beq t0, t1, 32f\n   li t1, 9\n   bne t0, t1, 33f\n"
    "32: addi a0, a0, 1\n   lbu t0, 0(a0)\n   j 31b\n"
    "33: beqz t0, 7f\n   li t1, 45\n   beq t0, t1, 34f\n   li t1, 43\n   beq t0, t1, 35f\n"
    "addi t0, t0, -48\n   bltu t0, t6, 2b\n   j 9f\n"
    "34: li a5, 1\n"
    "35: addi a0, a0, 1\n   lbu t0, 0(a0)\n   addi t0, t0, -48\n   bltu t0, t6, 2b\n"
    "9:  li a0, 0\n   li a1, 0\n"
    ASM_RET
    "7:  li a0, 0\n   li a1, 1\n"
    ASM_RET
    ASM_END(arith_plain_scalar)
);
#endif

#endif /* SH_EXPAND_ARITH_PLAIN_SCALAR_ASM_IMPLEMENTATION */
