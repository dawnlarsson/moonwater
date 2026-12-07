/*
        The assembly of src/sh/shell.c, kept out of it: shell_assignment_kind,
        the walk of a word's leading name that answers NAME= (one), NAME+=
        (two) or neither (zero), and the name's length through its second
        argument.

        One body each for x86-64, arm64 and riscv64, with no C in any of them.
        What they call out to, shell_assignment_subscript, and the declaration
        and the account of the routine stay in shell.c, which includes this
        file where the assembly used to be. Define
        SH_SHELL_ASM_IMPLEMENTATION in the one translation unit that is to
        emit the routine.
*/

#ifdef SH_SHELL_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(shell_assignment_kind)
    "lea string_set_name(%rip), %r8\n   xor %eax, %eax\n"
    ".p2align 4\n1:  movzbl (%rdi,%rax), %ecx\n   cmpb $0, (%r8,%rcx)\n   je 2f\n"
    "movzbl 1(%rdi,%rax), %ecx\n   cmpb $0, (%r8,%rcx)\n   je 3f\n   add $2, %rax\n   jmp 1b\n"
    "3:  inc %rax\n"
    // The name is %rax bytes and %ecx the byte after it.
    "2:  test %rax, %rax\n   jz 6f\n   movzbl (%rdi), %edx\n   sub $48, %edx\n   cmp $9, %edx\n   jbe 6f\n"
    "cmp $91, %ecx\n   je 8f\n   test %rsi, %rsi\n   jz 4f\n   mov %rax, (%rsi)\n"
    "4:  cmp $61, %ecx\n   je 5f\n   cmp $43, %ecx\n   jne 7f\n   cmpb $61, 1(%rdi,%rax)\n   jne 7f\n"
    "mov $2, %eax\n"
    ASM_RET
    "5:  mov $1, %eax\n"
    ASM_RET
    "6:  test %rsi, %rsi\n   jz 7f\n   mov %rax, (%rsi)\n"
    "7:  xor %eax, %eax\n"
    ASM_RET
    "8:  mov %rsi, %rdx\n   mov %rax, %rsi\n   jmp shell_assignment_subscript\n"
    ASM_END(shell_assignment_kind)
);
#elif ARM64
__asm__(
    ASM_FUNC(shell_assignment_kind)
    "adrp x8, string_set_name\n   add x8, x8, :lo12:string_set_name\n   mov x2, #0\n"
    ".p2align 4\n1:  ldrb w3, [x0, x2]\n   ldrb w4, [x8, x3]\n   cbz w4, 2f\n   add x2, x2, #1\n"
    "ldrb w3, [x0, x2]\n   ldrb w4, [x8, x3]\n   cbz w4, 2f\n   add x2, x2, #1\n   b 1b\n"
    // The name is x2 bytes and w3 the byte after it.
    "2:  cbz x2, 6f\n   ldrb w5, [x0]\n   sub w5, w5, #48\n   cmp w5, #9\n   b.ls 6f\n"
    "cmp w3, #91\n   b.eq 8f\n   cbz x1, 4f\n   str x2, [x1]\n"
    "4:  cmp w3, #61\n   b.eq 5f\n   cmp w3, #43\n   b.ne 7f\n   add x5, x0, x2\n   ldrb w5, [x5, #1]\n"
    "cmp w5, #61\n   b.ne 7f\n   mov w0, #2\n"
    ASM_RET
    "5:  mov w0, #1\n"
    ASM_RET
    "6:  cbz x1, 7f\n   str x2, [x1]\n"
    "7:  mov w0, #0\n"
    ASM_RET
    "8:  mov x5, x1\n   mov x1, x2\n   mov x2, x5\n   b shell_assignment_subscript\n"
    ASM_END(shell_assignment_kind)
);
#elif RISCV64
__asm__(
    ASM_FUNC(shell_assignment_kind)
    "lla t0, string_set_name\n   li t1, 0\n"
    ".p2align 4\n1:  add t2, a0, t1\n   lbu t3, 0(t2)\n   add t4, t0, t3\n   lbu t4, 0(t4)\n   beqz t4, 2f\n"
    "addi t1, t1, 1\n   j 1b\n"
    // The name is t1 bytes and t3 the byte after it, at t2.
    "2:  beqz t1, 6f\n   lbu t5, 0(a0)\n   addi t5, t5, -48\n   li t6, 9\n   bleu t5, t6, 6f\n"
    "li t6, 91\n   beq t3, t6, 8f\n   beqz a1, 4f\n   sd t1, 0(a1)\n"
    "4:  li t6, 61\n   beq t3, t6, 5f\n   li t6, 43\n   bne t3, t6, 7f\n   lbu t5, 1(t2)\n"
    "li t6, 61\n   bne t5, t6, 7f\n   li a0, 2\n"
    ASM_RET
    "5:  li a0, 1\n"
    ASM_RET
    "6:  beqz a1, 7f\n   sd t1, 0(a1)\n"
    "7:  li a0, 0\n"
    ASM_RET
    "8:  mv a2, a1\n   mv a1, t1\n   tail shell_assignment_subscript\n"
    ASM_END(shell_assignment_kind)
);
#endif

#endif /* SH_SHELL_ASM_IMPLEMENTATION */
