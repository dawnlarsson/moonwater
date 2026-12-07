/*
        The shell's own assembly, so that builtin.c is C and nothing else:
          - env_find_hashed_span_probe : a variable by name and hash, the index probed slot
                                         after slot or every variable in turn
          - env_write_destination      : an assignment to a variable that is already there
          - test_operator_kind         : which binary operator a word of test is
          - test_is_binary_floor       : the call to it, spelled so the compiler knows
                                         which registers the call touches
          - shell_name_index_probe     : where a name is in a filled name index
          - shell_key_next             : the next key in a table of two byte keys
          - floodlight_status_clear    : whether /proc/self/status says no filter is on

        Pure arm64, x86-64 and riscv64 assembly, one #if of X64, ARM64 and
        RISCV64 for each (test_is_binary_floor is the C function that makes
        the call, with those three bodies and the plain call as its #else).

        builtin.c includes this file once for each routine, at the spot the
        routine stood, with SH_BUILTIN_<NAME>_ASM_IMPLEMENTATION defined to ask
        for that one; each section undefines its own switch as it is emitted.
        The prototypes, the layout assertions and the account of what each
        routine is for stay in builtin.c beside the C that calls it. The macros
        that spell a name compare once for all three machines are defined with
        env_find_hashed_span_probe, which comes first, and used by
        shell_name_index_probe after it.
*/

#ifdef SH_BUILTIN_ENV_FIND_HASHED_SPAN_PROBE_ASM_IMPLEMENTATION
#undef SH_BUILTIN_ENV_FIND_HASHED_SPAN_PROBE_ASM_IMPLEMENTATION

#if X64
// The name at %rdi, length %rsi, against the text at held: on to fail
// unless they agree. Scratch: off and tmp, whose low byte is tmpb. Under
// eight bytes a word read would straddle what an assignment has only just
// stored, and wait for it, so those go byte by byte as memory_compare's do.
#define ENV_NAME_SAME_X64(held, off, tmp, tmpb, fail)                        \
    "cmp $8, %rsi\n   jb 61f\n   xor %" off ", %" off "\n"                   \
    "60: mov (%" held ",%" off "), %" tmp "\n   cmp (%rdi,%" off "), %" tmp "\n"  \
    "jne " fail "\n   add $8, %" off "\n   lea 8(%" off "), %" tmp "\n"       \
    "cmp %rsi, %" tmp "\n   jbe 60b\n"                                      \
    "mov -8(%" held ",%rsi), %" tmp "\n   cmp -8(%rdi,%rsi), %" tmp "\n"      \
    "jne " fail "\n   jmp 63f\n"                                            \
    "61: test %rsi, %rsi\n   jz 63f\n   xor %" off ", %" off "\n"           \
    "64: movzbl (%" held ",%" off "), %" tmp "d\n   cmpb (%rdi,%" off "), %" tmpb "\n" \
    "jne " fail "\n   inc %" off "\n   cmp %rsi, %" off "\n   jb 64b\n"        \
    "63:\n"

__asm__(
    ASM_FUNC(env_find_hashed_span_probe)
    "mov shell_var_count(%rip), %r8\n   mov shell_vars(%rip), %r9\n"
    // The index, slot after slot from the hash's own.
    "push %rbx\n   push %r12\n   push %r13\n   push %r14\n"
    "mov env_index_slots(%rip), %rcx\n   test %rcx, %rcx\n   jz 40f\n"
    "lea -1(%rcx), %r11\n   mov %rdx, %rax\n   and %r11, %rax\n   mov env_index(%rip), %r10\n"
    "21: lea (%rax,%rax,2), %rbx\n   lea (%r10,%rbx,8), %rbx\n   mov 16(%rbx), %r12\n"
    "test %r12, %r12\n   jz 30f\n   cmp $-1, %r12\n   je 22f\n"
    "cmp (%rbx), %rdx\n   jne 22f\n   cmp 8(%rbx), %rsi\n   jne 22f\n"
    "dec %r12\n   cmp %r8, %r12\n   jae 22f\n   lea (%r12,%r12,4), %rbx\n   mov (%r9,%rbx,8), %rbx\n"
    ENV_NAME_SAME_X64("rbx", "r13", "r14", "r14b", "22f")
    // Found: remembered for the next call.
    "35: mov env_lookup(%rip), %rax\n   test %rax, %rax\n   jnz 36f\n   mov $1, %eax\n"
    "mov %rax, env_lookup(%rip)\n"
    "36: mov %rax, env_lookup+8(%rip)\n   mov %rdx, env_lookup+16(%rip)\n"
    "mov %rsi, env_lookup+24(%rip)\n   mov %r12, env_lookup+32(%rip)\n   mov %r12, %rax\n"
    "pop %r14\n   pop %r13\n   pop %r12\n   pop %rbx\n"
    ASM_RET
    "22: inc %rax\n   and %r11, %rax\n   dec %rcx\n   jnz 21b\n"
    "30: mov %r8, %rax\n   pop %r14\n   pop %r13\n   pop %r12\n   pop %rbx\n"
    ASM_RET
    // No index, which a failed allocation leaves: every variable in turn.
    "40: xor %r12d, %r12d\n"
    "41: cmp %r8, %r12\n   jae 30b\n   lea (%r12,%r12,4), %rbx\n   lea (%r9,%rbx,8), %rbx\n"
    "cmp 8(%rbx), %rdx\n   jne 42f\n   cmp 16(%rbx), %rsi\n   jne 42f\n   mov (%rbx), %rbx\n"
    ENV_NAME_SAME_X64("rbx", "r13", "r14", "r14b", "42f")
    "jmp 35b\n"
    "42: inc %r12\n   jmp 41b\n"
    ASM_END(env_find_hashed_span_probe)
);
#elif ARM64
// The name at x0, length x1, against the text at held: on to fail unless
// they agree. Scratch: x3 to x6.
#define ENV_NAME_SAME_ARM64(held, fail)                                     \
    "cmp x1, #8\n   b.lo 61f\n   mov x5, #0\n"                               \
    "60: ldr x3, [" held ", x5]\n   ldr x4, [x0, x5]\n   cmp x3, x4\n   b.ne " fail "\n" \
    "add x5, x5, #8\n   add x6, x5, #8\n   cmp x6, x1\n   b.ls 60b\n"          \
    "sub x5, x1, #8\n   ldr x3, [" held ", x5]\n   ldr x4, [x0, x5]\n"        \
    "cmp x3, x4\n   b.ne " fail "\n   b 63f\n"                               \
    "61: cbz x1, 63f\n   mov x5, #0\n"                                     \
    "64: ldrb w3, [" held ", x5]\n   ldrb w4, [x0, x5]\n   cmp w3, w4\n   b.ne " fail "\n" \
    "add x5, x5, #1\n   cmp x5, x1\n   b.lo 64b\n"                          \
    "63:\n"

__asm__(
    ASM_FUNC(env_find_hashed_span_probe)
    "adrp x8, shell_var_count\n   ldr x8, [x8, :lo12:shell_var_count]\n"
    "adrp x9, shell_vars\n   ldr x9, [x9, :lo12:shell_vars]\n"
    "adrp x10, env_lookup\n   add x10, x10, :lo12:env_lookup\n"
    // The index, slot after slot from the hash's own.
    "adrp x11, env_index_slots\n   ldr x11, [x11, :lo12:env_index_slots]\n   cbz x11, 40f\n"
    "sub x13, x11, #1\n   and x14, x2, x13\n   adrp x15, env_index\n   ldr x15, [x15, :lo12:env_index]\n"
    "21: mov x16, #24\n   madd x16, x14, x16, x15\n   ldr x17, [x16, #16]\n   cbz x17, 30f\n"
    "cmn x17, #1\n   b.eq 22f\n   ldp x3, x4, [x16]\n   cmp x3, x2\n   ccmp x4, x1, #0, eq\n   b.ne 22f\n"
    "sub x7, x17, #1\n   cmp x7, x8\n   b.hs 22f\n   mov x16, #40\n   madd x12, x7, x16, x9\n   ldr x12, [x12]\n"
    ENV_NAME_SAME_ARM64("x12", "22f")
    // Found: remembered for the next call.
    "35: ldr x3, [x10]\n   cbnz x3, 36f\n   mov x3, #1\n   str x3, [x10]\n"
    "36: stp x3, x2, [x10, #8]\n   stp x1, x7, [x10, #24]\n   mov x0, x7\n"
    ASM_RET
    "22: add x14, x14, #1\n   and x14, x14, x13\n   subs x11, x11, #1\n   b.ne 21b\n"
    "30: mov x0, x8\n"
    ASM_RET
    // No index, which a failed allocation leaves: every variable in turn.
    "40: mov x7, #0\n"
    "41: cmp x7, x8\n   b.hs 30b\n   mov x16, #40\n   madd x16, x7, x16, x9\n"
    "ldr x12, [x16]\n   ldp x3, x4, [x16, #8]\n   cmp x3, x2\n   ccmp x4, x1, #0, eq\n   b.ne 42f\n"
    ENV_NAME_SAME_ARM64("x12", "42f")
    "b 35b\n"
    "42: add x7, x7, #1\n   b 41b\n"
    ASM_END(env_find_hashed_span_probe)
);
#elif RISCV64
// The name at a0, length a1, against the text at held, byte by byte: on to
// fail unless they agree. Scratch: t3 to t5.
#define ENV_NAME_SAME_RISCV(held, fail)                                     \
    "li t5, 0\n   beqz a1, 63f\n"                                           \
    "64: add t3, " held ", t5\n   lbu t3, 0(t3)\n   add t4, a0, t5\n   lbu t4, 0(t4)\n" \
    "bne t3, t4, " fail "\n   addi t5, t5, 1\n   bltu t5, a1, 64b\n"          \
    "63:\n"

__asm__(
    ASM_FUNC(env_find_hashed_span_probe)
    "lla t0, shell_var_count\n   ld a3, 0(t0)\n   lla t0, shell_vars\n   ld a4, 0(t0)\n"
    "lla a5, env_lookup\n"
    // The index, slot after slot from the hash's own.
    "lla t0, env_index_slots\n   ld a7, 0(t0)\n   beqz a7, 40f\n"
    "addi t6, a7, -1\n   and t1, a2, t6\n   lla t0, env_index\n   ld t0, 0(t0)\n"
    "21: li t2, 24\n   mul t2, t1, t2\n   add t2, t0, t2\n   ld a6, 16(t2)\n   beqz a6, 30f\n"
    "li t3, -1\n   beq a6, t3, 22f\n   ld t3, 0(t2)\n   bne t3, a2, 22f\n   ld t3, 8(t2)\n   bne t3, a1, 22f\n"
    "addi a6, a6, -1\n   bgeu a6, a3, 22f\n   li t2, 40\n   mul t2, a6, t2\n   add t2, a4, t2\n   ld t2, 0(t2)\n"
    ENV_NAME_SAME_RISCV("t2", "22f")
    // Found: remembered for the next call.
    "35: ld t0, 0(a5)\n   bnez t0, 36f\n   li t0, 1\n   sd t0, 0(a5)\n"
    "36: sd t0, 8(a5)\n   sd a2, 16(a5)\n   sd a1, 24(a5)\n   sd a6, 32(a5)\n   mv a0, a6\n"
    ASM_RET
    "22: addi t1, t1, 1\n   and t1, t1, t6\n   addi a7, a7, -1\n   bnez a7, 21b\n"
    "30: mv a0, a3\n"
    ASM_RET
    // No index, which a failed allocation leaves: every variable in turn.
    "40: li a6, 0\n"
    "41: bgeu a6, a3, 30b\n   li t2, 40\n   mul t2, a6, t2\n   add t2, a4, t2\n"
    "ld t3, 8(t2)\n   bne t3, a2, 42f\n   ld t3, 16(t2)\n   bne t3, a1, 42f\n   ld t2, 0(t2)\n"
    ENV_NAME_SAME_RISCV("t2", "42f")
    "j 35b\n"
    "42: addi a6, a6, 1\n   j 41b\n"
    ASM_END(env_find_hashed_span_probe)
);
#endif

#endif /* SH_BUILTIN_ENV_FIND_HASHED_SPAN_PROBE_ASM_IMPLEMENTATION */

#ifdef SH_BUILTIN_ENV_WRITE_DESTINATION_ASM_IMPLEMENTATION
#undef SH_BUILTIN_ENV_WRITE_DESTINATION_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(env_write_destination)
    // The variable: the destination, or shell_vars[idx] while idx is one.
    "mov 8(%rsp), %rax\n   test %rax, %rax\n   jnz 1f\n"
    "cmp shell_var_count(%rip), %rcx\n   jae 9f\n"
    "lea (%rcx,%rcx,4), %rax\n   shl $3, %rax\n   add shell_vars(%rip), %rax\n"
    "1: cmpb $0, 35(%rax)\n   jne 9f\n"
    "cmpb $0, 32(%rax)\n   je 9f\n"
    "test %rdi, %rdi\n   jz 9f\n   test %r8, %r8\n   jz 9f\n"
    "movzbl shell_restricted(%rip), %r10d\n   or shell_bash_compat(%rip), %r10b\n   jnz 9f\n"
    "cmp $8, %rsi\n   ja 2f\n   mov $0x150, %r10d\n   bt %esi, %r10d\n   jc 9f\n"
    // The cell: not the one the value is in, and room for sixteen bytes.
    "2: mov (%rax), %r10\n"
    "mov %r8, %r11\n   sub %r10, %r11\n   cmp -8(%r10), %r11\n   jb 9f\n"
    "lea 17(%rsi), %r11\n   cmp -8(%r10), %r11\n   ja 9f\n"
    // Sixteen bytes of the value when they are all on its page, stored
    // whole when the terminator is among them.
    "mov %r8d, %r11d\n   and $4095, %r11d\n   cmp $4080, %r11d\n   ja 9f\n"
    "movdqu (%r8), %xmm0\n   pxor %xmm1, %xmm1\n   pcmpeqb %xmm0, %xmm1\n"
    "pmovmskb %xmm1, %r11d\n   bsf %r11d, %r11d\n   jz 10f\n"
    "movdqu %xmm0, 1(%r10,%rsi)\n"
    "5: movb $0x3d, (%r10,%rsi)\n"
    "mov %r11, 24(%rax)\n   movb $1, 34(%rax)\n"
    "test %r9b, %r9b\n   jz 3f\n   testb $1, shell_options(%rip)\n   jz 3f\n   movb $1, 33(%rax)\n"
    "3: cmpq $0, 8(%rsp)\n   jne 4f\n   cmpb $0, 33(%rax)\n   je 4f\n"
    "movb $1, shell_envp_dirty(%rip)\n"
    "4: mov $1, %eax\n"
    ASM_RET
    "9: jmp env_write_whole\n"
    // Longer: aligned sixteen-byte blocks after the first sixteen, as far as
    // the cell could hold, then sixteen at a time into it, the last sixteen
    // ending on the terminator so nothing past it is read.
    "10: push %rbx\n   push %r12\n"
    "mov -8(%r10), %rbx\n   sub %rsi, %rbx\n   dec %rbx\n"
    "lea 16(%r8), %r12\n   and $-16, %r12\n   pxor %xmm2, %xmm2\n"
    ".p2align 4\n11: mov %r12, %r11\n   sub %r8, %r11\n   cmp %rbx, %r11\n   jae 19f\n"
    "movdqa (%r12), %xmm1\n   pcmpeqb %xmm2, %xmm1\n   pmovmskb %xmm1, %r11d\n"
    "add $16, %r12\n   test %r11d, %r11d\n   jz 11b\n"
    "bsf %r11d, %r11d\n   lea -16(%r12,%r11), %r11\n   sub %r8, %r11\n"
    "cmp %rbx, %r11\n   jae 19f\n"
    "lea 1(%r10,%rsi), %r12\n   lea 1(%r11), %rbx\n   xor %ecx, %ecx\n"
    ".p2align 4\n12: movdqu (%r8,%rcx), %xmm1\n   movdqu %xmm1, (%r12,%rcx)\n   add $16, %rcx\n"
    "lea 16(%rcx), %rdx\n   cmp %rbx, %rdx\n   jb 12b\n"
    "movdqu -16(%r8,%rbx), %xmm1\n   movdqu %xmm1, -16(%r12,%rbx)\n"
    "pop %r12\n   pop %rbx\n   jmp 5b\n"
    "19: pop %r12\n   pop %rbx\n   jmp 9b\n"
    ASM_END(env_write_destination)
);
#elif ARM64
__asm__(
    ASM_FUNC(env_write_destination)
    // The variable: the destination, or shell_vars[idx] while idx is one.
    "mov x9, x6\n   cbnz x6, 1f\n"
    "adrp x10, shell_var_count\n   ldr x10, [x10, :lo12:shell_var_count]\n   cmp x3, x10\n   b.hs 9f\n"
    "adrp x10, shell_vars\n   ldr x10, [x10, :lo12:shell_vars]\n   mov x11, #40\n   madd x9, x3, x11, x10\n"
    "1: ldrb w10, [x9, #35]\n   cbnz w10, 9f\n"
    "ldrb w10, [x9, #32]\n   cbz w10, 9f\n"
    "cbz x0, 9f\n   cbz x4, 9f\n"
    "adrp x10, shell_restricted\n   ldrb w10, [x10, :lo12:shell_restricted]\n"
    "adrp x11, shell_bash_compat\n   ldrb w11, [x11, :lo12:shell_bash_compat]\n"
    "orr w10, w10, w11\n   cbnz w10, 9f\n"
    "cmp x1, #8\n   b.hi 2f\n   mov w10, #0x150\n   lsr w10, w10, w1\n   tbnz w10, #0, 9f\n"
    // The cell: not the one the value is in, and room for sixteen bytes.
    "2: ldr x10, [x9]\n   ldur x11, [x10, #-8]\n"
    "sub x12, x4, x10\n   cmp x12, x11\n   b.lo 9f\n"
    "add x12, x1, #17\n   cmp x12, x11\n   b.hi 9f\n"
    // Sixteen bytes of the value when they are all on its page, stored
    // whole when the terminator is among them.
    "and x12, x4, #4095\n   cmp x12, #4080\n   b.hi 9f\n"
    "ldr q0, [x4]\n   cmeq v1.16b, v0.16b, #0\n   shrn v1.8b, v1.8h, #4\n   fmov x12, d1\n"
    "cbz x12, 10f\n   rbit x12, x12\n   clz x12, x12\n   lsr x12, x12, #2\n"
    "add x13, x10, x1\n   stur q0, [x13, #1]\n"
    "5: add x13, x10, x1\n   mov w14, #0x3d\n   strb w14, [x13]\n"
    "str x12, [x9, #24]\n   mov w14, #1\n   strb w14, [x9, #34]\n"
    "tst w5, #0xff\n   b.eq 3f\n"
    "adrp x15, shell_options\n   ldr x15, [x15, :lo12:shell_options]\n   tbz x15, #0, 3f\n"
    "strb w14, [x9, #33]\n"
    "3: cbnz x6, 4f\n   ldrb w15, [x9, #33]\n   cbz w15, 4f\n"
    "adrp x15, shell_envp_dirty\n   strb w14, [x15, :lo12:shell_envp_dirty]\n"
    "4: mov w0, #1\n"
    ASM_RET
    "9: b env_write_whole\n"
    // Longer: aligned sixteen-byte blocks after the first sixteen, as far as
    // the cell could hold, then sixteen at a time into it, the last sixteen
    // ending on the terminator so nothing past it is read.
    "10: sub x15, x11, x1\n   sub x15, x15, #1\n"
    "add x13, x4, #16\n   and x13, x13, #-16\n"
    ".p2align 4\n11: sub x14, x13, x4\n   cmp x14, x15\n   b.hs 9b\n"
    "ldr q1, [x13], #16\n   cmeq v1.16b, v1.16b, #0\n   shrn v1.8b, v1.8h, #4\n   fmov x14, d1\n"
    "cbz x14, 11b\n"
    "rbit x14, x14\n   clz x14, x14\n   sub x13, x13, #16\n   add x13, x13, x14, lsr #2\n   sub x12, x13, x4\n"
    "cmp x12, x15\n   b.hs 9b\n"
    "add x13, x10, x1\n   add x13, x13, #1\n   add x14, x12, #1\n   mov x16, #0\n"
    ".p2align 4\n12: ldr q1, [x4, x16]\n   str q1, [x13, x16]\n   add x16, x16, #16\n"
    "add x17, x16, #16\n   cmp x17, x14\n   b.lo 12b\n"
    "sub x16, x14, #16\n   ldr q1, [x4, x16]\n   str q1, [x13, x16]\n"
    "b 5b\n"
    ASM_END(env_write_destination)
);
#elif RISCV64
__asm__(
    ASM_FUNC(env_write_destination)
    // The variable: the destination, or shell_vars[idx] while idx is one.
    "mv t0, a6\n   bnez a6, 1f\n"
    "lla t1, shell_var_count\n   ld t1, 0(t1)\n   bgeu a3, t1, 9f\n"
    "lla t1, shell_vars\n   ld t1, 0(t1)\n   li t2, 40\n   mul t0, a3, t2\n   add t0, t0, t1\n"
    "1: lbu t1, 35(t0)\n   bnez t1, 9f\n"
    "lbu t1, 32(t0)\n   beqz t1, 9f\n"
    "beqz a0, 9f\n   beqz a4, 9f\n"
    "lla t1, shell_restricted\n   lbu t1, 0(t1)\n"
    "lla t2, shell_bash_compat\n   lbu t2, 0(t2)\n"
    "or t1, t1, t2\n   bnez t1, 9f\n"
    "li t1, 8\n   bgtu a1, t1, 2f\n   li t1, 0x150\n   srl t1, t1, a1\n   andi t1, t1, 1\n   bnez t1, 9f\n"
    // The cell: not the one the value is in, and room for sixteen bytes.
    "2: ld t1, 0(t0)\n   ld t2, -8(t1)\n"
    "sub t3, a4, t1\n   bltu t3, t2, 9f\n"
    "addi t3, a1, 17\n   bgtu t3, t2, 9f\n"
    // The terminator within sixteen bytes, a byte at a time.
    "mv t3, a4\n   addi t5, a4, 16\n"
    ".p2align 4\n5: lbu t4, 0(t3)\n   beqz t4, 6f\n   addi t3, t3, 1\n   bne t3, t5, 5b\n"
    "j 10f\n"
    // The = and the value with its terminator, four bytes a turn.
    "6: sub t3, t3, a4\n   add t4, t1, a1\n   li t5, 0x3d\n   sb t5, 0(t4)\n"
    "addi t4, t4, 1\n   mv t5, a4\n   add t6, a4, t3\n   addi a3, t6, -3\n"
    "bgtu t5, a3, 8f\n"
    "7: lbu a0, 0(t5)\n   lbu a1, 1(t5)\n   lbu a2, 2(t5)\n   lbu a7, 3(t5)\n"
    "sb a0, 0(t4)\n   sb a1, 1(t4)\n   sb a2, 2(t4)\n   sb a7, 3(t4)\n"
    "addi t5, t5, 4\n   addi t4, t4, 4\n   bleu t5, a3, 7b\n"
    ".p2align 4\n8: bgtu t5, t6, 20f\n   lbu a0, 0(t5)\n   sb a0, 0(t4)\n   addi t5, t5, 1\n   addi t4, t4, 1\n   j 8b\n"
    "20: sd t3, 24(t0)\n   li t4, 1\n   sb t4, 34(t0)\n"
    "andi a5, a5, 0xff\n   beqz a5, 3f\n"
    "lla t5, shell_options\n   ld t5, 0(t5)\n   andi t5, t5, 1\n   beqz t5, 3f\n"
    "sb t4, 33(t0)\n"
    "3: bnez a6, 4f\n   lbu t5, 33(t0)\n   beqz t5, 4f\n"
    "lla t5, shell_envp_dirty\n   sb t4, 0(t5)\n"
    "4: li a0, 1\n"
    ASM_RET
    ".p2align 4\n9: tail env_write_whole\n"
    // Longer: aligned words after the first sixteen bytes, as far as the
    // cell could hold, a zero byte found by the borrow of a subtraction and
    // then placed a byte at a time within its word.
    "10: addi sp, sp, -32\n   sd s1, 0(sp)\n   sd s2, 8(sp)\n   sd s3, 16(sp)\n"
    "sub s3, t2, a1\n   addi s3, s3, -1\n   add s3, s3, a4\n"
    "lla t3, .Lenv_write_bytes\n   ld s1, 0(t3)\n   ld s2, 8(t3)\n"
    "addi t3, a4, 16\n   andi t3, t3, -8\n"
    "11: bgeu t3, s3, 19f\n"
    "ld t4, 0(t3)\n   sub t5, t4, s1\n   not t6, t4\n   and t5, t5, t6\n   and t5, t5, s2\n"
    "addi t3, t3, 8\n   beqz t5, 11b\n"
    "addi t3, t3, -8\n"
    ".p2align 4\n13: lbu t4, 0(t3)\n   beqz t4, 14f\n   addi t3, t3, 1\n   j 13b\n"
    "14: bgeu t3, s3, 19f\n"
    "ld s1, 0(sp)\n   ld s2, 8(sp)\n   ld s3, 16(sp)\n   addi sp, sp, 32\n   j 6b\n"
    "19: ld s1, 0(sp)\n   ld s2, 8(sp)\n   ld s3, 16(sp)\n   addi sp, sp, 32\n   j 9b\n"
    ".pushsection .rodata\n   .balign 8\n"
    ".Lenv_write_bytes:\n   .quad 0x0101010101010101, 0x8080808080808080\n"
    ".popsection\n"
    ASM_END(env_write_destination)
);
#endif

#endif /* SH_BUILTIN_ENV_WRITE_DESTINATION_ASM_IMPLEMENTATION */

#ifdef SH_BUILTIN_TEST_OPERATOR_KIND_ASM_IMPLEMENTATION
#undef SH_BUILTIN_TEST_OPERATOR_KIND_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(test_operator_kind)
    "test %rdi, %rdi\n   jz 9f\n"
    // Offsets 4092 to 4095 of a page: the four bytes may not all be there.
    "lea 4(%rdi), %eax\n   test $0xffc, %eax\n   jz 5f\n"
    "mov (%rdi), %eax\n"
    "cmp $0x3d, %ax\n   je 7f\n"
    "cmp $0x3d21, %ax\n   je 8f\n"
    "1: imul $0x1e2feb89, %eax, %ecx\n   shr $28, %ecx\n"
    "lea .Ltest_operator_keys(%rip), %rdx\n"
    "cmp (%rdx,%rcx,8), %eax\n   jne 3f\n"
    "mov 4(%rdx,%rcx,8), %eax\n"
    ASM_RET
    // Not =, != or a dash operator: ==, < or >.
    "3: mov %eax, %ecx\n   and $0xffffff, %ecx\n"
    "cmp $0x3d3d, %ecx\n   je 7f\n"
    "test $0xff00, %eax\n   jnz 9f\n"
    "2: cmp $0x3c, %al\n   je 6f\n"
    "cmp $0x3e, %al\n   jne 9f\n"
    "mov $13, %eax\n"
    ASM_RET
    "6: mov $12, %eax\n"
    ASM_RET
    "7: mov $1, %eax\n"
    ASM_RET
    "8: test $0xff0000, %eax\n   jnz 9f\n"
    "mov $2, %eax\n"
    ASM_RET
    "9: xor %eax, %eax\n"
    ASM_RET
    // The end of a page: a byte at a time, each only once the last was not
    // the terminator, into the same four-byte key.
    "5: movzbl (%rdi), %eax\n   test %eax, %eax\n   jz 9b\n"
    "movzbl 1(%rdi), %ecx\n   test %ecx, %ecx\n   jz 4f\n"
    "shl $8, %ecx\n   or %ecx, %eax\n"
    "movzbl 2(%rdi), %ecx\n   test %ecx, %ecx\n   jz 10f\n"
    "cmpb $0, 3(%rdi)\n   jne 9b\n"
    "shl $16, %ecx\n   or %ecx, %eax\n   jmp 1b\n"
    "10: cmp $0x3d21, %ax\n   je 8b\n   jmp 3b\n"
    "4: cmp $0x3d, %al\n   je 7b\n   jmp 2b\n"
    ".pushsection .rodata\n   .balign 8\n"
    ".Ltest_operator_keys:\n"
    ".long 0x0066652d, 11, 0, 0, 0x0071652d, 3, 0x00746c2d, 5\n"
    ".long 0, 0, 0x0074672d, 7, 0, 0, 0x00656c2d, 6\n"
    ".long 0x0065672d, 8, 0x00746e2d, 9, 0, 0, 0, 0\n"
    ".long 0x00746f2d, 10, 0x00656e2d, 4, 0, 0, 0, 0\n"
    ".popsection\n"
    ASM_END(test_operator_kind)
);
#elif ARM64
__asm__(
    ASM_FUNC(test_operator_kind)
    "cbz x0, 9f\n"
    "add w9, w0, #4\n   tst w9, #0xffc\n   b.eq 5f\n"
    "ldr w1, [x0]\n"
    "and w9, w1, #0xffff\n   cmp w9, #0x3d\n   b.eq 7f\n"
    "mov w3, #0x3d21\n   cmp w9, w3\n   b.eq 8f\n"
    "1: lsr w9, w1, #8\n   add w9, w9, w1, lsr #14\n   and w9, w9, #15\n"
    "adrp x10, .Ltest_operator_keys\n   add x10, x10, :lo12:.Ltest_operator_keys\n"
    "ldr x11, [x10, x9, lsl #3]\n"
    "cmp w11, w1\n   b.ne 3f\n"
    "lsr x0, x11, #32\n"
    ASM_RET
    // Not =, != or a dash operator: ==, < or >.
    "3: and w2, w1, #0xffffff\n"
    "mov w3, #0x3d3d\n   cmp w2, w3\n   b.eq 7f\n"
    "tst w1, #0xff00\n   b.ne 9f\n"
    "2: and w2, w1, #0xff\n"
    "cmp w2, #0x3c\n   b.eq 6f\n"
    "cmp w2, #0x3e\n   b.ne 9f\n"
    "mov x0, #13\n"
    ASM_RET
    "6: mov x0, #12\n"
    ASM_RET
    "7: mov x0, #1\n"
    ASM_RET
    // != and a terminator after it.
    "8: tst w1, #0xff0000\n   b.ne 9f\n"
    "mov x0, #2\n"
    ASM_RET
    "9: mov x0, #0\n"
    ASM_RET
    // The end of a page: a byte at a time, into the same four-byte key.
    "5: ldrb w1, [x0]\n   cbz w1, 9b\n"
    "ldrb w2, [x0, #1]\n   cbz w2, 4f\n"
    "orr w1, w1, w2, lsl #8\n"
    "ldrb w2, [x0, #2]\n   cbz w2, 10f\n"
    "ldrb w3, [x0, #3]\n   cbnz w3, 9b\n"
    "orr w1, w1, w2, lsl #16\n   b 1b\n"
    "10: mov w3, #0x3d21\n   cmp w1, w3\n   b.eq 8b\n   b 3b\n"
    "4: cmp w1, #0x3d\n   b.eq 7b\n   b 2b\n"
    ".pushsection .rodata\n   .balign 8\n"
    ".Ltest_operator_keys:\n"
    ".long 0x00746f2d, 10, 0x00656c2d, 6, 0, 0, 0x00656e2d, 4\n"
    ".long 0, 0, 0, 0, 0, 0, 0, 0\n"
    ".long 0x0074672d, 7, 0, 0, 0x0071652d, 3, 0, 0\n"
    ".long 0x0065672d, 8, 0x00746c2d, 5, 0x0066652d, 11, 0x00746e2d, 9\n"
    ".popsection\n"
    ASM_END(test_operator_kind)
);
#elif RISCV64
__asm__(
    ASM_FUNC(test_operator_kind)
    "beqz a0, 9f\n"
    "lbu t0, 0(a0)\n   li t3, 45\n   bne t0, t3, 3f\n"
    "lbu t1, 1(a0)\n   beqz t1, 9f\n"
    "lbu t2, 2(a0)\n   beqz t2, 9f\n"
    "lbu t4, 3(a0)\n   bnez t4, 9f\n"
    // The two letters are the key; two shifts and an add spread them.
    "slli t2, t2, 8\n   or t1, t1, t2\n"
    "srli t4, t1, 6\n   add t4, t4, t1\n   andi t4, t4, 15\n   slli t4, t4, 2\n"
    "lla t5, .Ltest_operator_keys\n   add t5, t5, t4\n"
    "lhu t6, 0(t5)\n   bne t6, t1, 9f\n"
    "lhu a0, 2(t5)\n"
    ASM_RET
    // Not a dash operator. One byte: =, < or >.
    "3: beqz t0, 9f\n   lbu t1, 1(a0)\n   bnez t1, 4f\n"
    "li t3, 61\n   beq t0, t3, 7f\n"
    "li t3, 60\n   beq t0, t3, 6f\n"
    "li t3, 62\n   bne t0, t3, 9f\n"
    "li a0, 13\n"
    ASM_RET
    "6: li a0, 12\n"
    ASM_RET
    // Two bytes: != or ==.
    "4: lbu t2, 2(a0)\n   bnez t2, 9f\n"
    "li t3, 61\n   bne t1, t3, 9f\n   beq t0, t3, 7f\n"
    "li t3, 33\n   bne t0, t3, 9f\n"
    "li a0, 2\n"
    ASM_RET
    "7: li a0, 1\n"
    ASM_RET
    "9: li a0, 0\n"
    ASM_RET
    ".pushsection .rodata\n   .balign 4\n"
    ".Ltest_operator_keys:\n"
    ".short 0x746f, 10, 0x656c, 6, 0, 0, 0x656e, 4\n"
    ".short 0, 0, 0, 0, 0, 0, 0, 0\n"
    ".short 0x7467, 7, 0, 0, 0x7165, 3, 0, 0\n"
    ".short 0x6567, 8, 0x746c, 5, 0x6665, 11, 0x746e, 9\n"
    ".popsection\n"
    ASM_END(test_operator_kind)
);
#endif

#endif /* SH_BUILTIN_TEST_OPERATOR_KIND_ASM_IMPLEMENTATION */

#ifdef SH_BUILTIN_TEST_IS_BINARY_FLOOR_ASM_IMPLEMENTATION
#undef SH_BUILTIN_TEST_IS_BINARY_FLOOR_ASM_IMPLEMENTATION

static inline INLINE PURE positive test_is_binary_floor(string_address word)
{
#if X64
        positive kind;

        __asm__("lea -128(%%rsp), %%rsp\n   call test_operator_kind\n   lea 128(%%rsp), %%rsp"
                : "=a"(kind)
                : "D"(word), "m"(*(const p8 (address_to)[4])word)
                : "rcx", "rdx", "cc");
        return kind;
#elif ARM64
        register string_address in __asm__("x0") = word;
        register positive kind __asm__("x0");

        __asm__("bl test_operator_kind"
                : "=r"(kind)
                : "0"(in), "m"(*(const p8 (address_to)[4])word)
                : "x1", "x2", "x3", "x9", "x10", "x11", "x16", "x17", "x30", "cc");
        return kind;
#elif RISCV64
        register string_address in __asm__("a0") = word;
        register positive kind __asm__("a0");

        __asm__("call test_operator_kind"
                : "=r"(kind)
                : "0"(in), "m"(*(const p8 (address_to)[4])word)
                : "ra", "t0", "t1", "t2", "t3", "t4", "t5", "t6");
        return kind;
#else
        return test_operator_kind(word);
#endif
}

#endif /* SH_BUILTIN_TEST_IS_BINARY_FLOOR_ASM_IMPLEMENTATION */

#ifdef SH_BUILTIN_SHELL_NAME_INDEX_PROBE_ASM_IMPLEMENTATION
#undef SH_BUILTIN_SHELL_NAME_INDEX_PROBE_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(shell_name_index_probe)
    "cmp $255, %rsi\n   ja 8f\n"
    // The key: the low half of the hash and the length, shifted as a slot
    // is to drop its row.
    "mov %rdx, %rax\n   and %r8, %rax\n"
    "mov %edx, %edx\n   mov %rsi, %r11\n   shl $32, %r11\n   or %r11, %rdx\n   shl $16, %rdx\n"
    "jmp 1f\n"
    ".p2align 4\n5: inc %rax\n   and %r8, %rax\n"
    "1: mov (%rcx,%rax,8), %r10\n   test %r10, %r10\n   jz 8f\n"
    "mov %r10, %r11\n   shl $16, %r11\n   cmp %rdx, %r11\n   jne 5b\n"
    // The candidate's name, from its row.
    "push %rbx\n"
    "shr $48, %r10\n   shl $4, %r10\n   mov -16(%r9,%r10), %r10\n"
    ENV_NAME_SAME_X64("r10", "rbx", "r11", "r11b", "4f")
    "pop %rbx\n"
    "mov (%rcx,%rax,8), %rax\n   shr $48, %rax\n   dec %rax\n"
    ASM_RET
    "4: pop %rbx\n   jmp 5b\n"
    "8: mov $-1, %rax\n"
    ASM_RET
    ASM_END(shell_name_index_probe)
);
#elif ARM64
__asm__(
    ASM_FUNC(shell_name_index_probe)
    "cmp x1, #255\n   b.hi 8f\n"
    // The name comparison takes x3 to x6, so the index moves out of them.
    "mov x9, x3\n   mov x10, x4\n   mov x11, x5\n   and x12, x2, x10\n"
    "mov w13, w2\n   orr x13, x13, x1, lsl #32\n"
    "b 1f\n"
    ".p2align 4\n5: add x12, x12, #1\n   and x12, x12, x10\n"
    "1: ldr x14, [x9, x12, lsl #3]\n   cbz x14, 8f\n"
    "and x15, x14, #0xffffffffffff\n   cmp x15, x13\n   b.ne 5b\n"
    // The candidate's name, from its row.
    "lsr x14, x14, #48\n   add x14, x11, x14, lsl #4\n   ldur x14, [x14, #-16]\n"
    ENV_NAME_SAME_ARM64("x14", "5b")
    "ldr x0, [x9, x12, lsl #3]\n   lsr x0, x0, #48\n   sub x0, x0, #1\n"
    ASM_RET
    "8: mov x0, #-1\n"
    ASM_RET
    ASM_END(shell_name_index_probe)
);
#elif RISCV64
__asm__(
    ASM_FUNC(shell_name_index_probe)
    "li t0, 255\n   bgtu a1, t0, 8f\n"
    "and t0, a2, a4\n"
    "slli t2, a2, 32\n   srli t2, t2, 32\n   slli t1, a1, 32\n   or t2, t2, t1\n   slli t2, t2, 16\n"
    "j 1f\n"
    ".p2align 4\n5: addi t0, t0, 1\n   and t0, t0, a4\n"
    "1: slli t1, t0, 3\n   add t1, t1, a3\n   ld t6, 0(t1)\n   beqz t6, 8f\n"
    "slli t3, t6, 16\n   bne t3, t2, 5b\n"
    // The candidate's name, from its row.
    "srli t6, t6, 48\n   slli t6, t6, 4\n   add t6, t6, a5\n   ld t6, -16(t6)\n"
    ENV_NAME_SAME_RISCV("t6", "5b")
    "ld a0, 0(t1)\n   srli a0, a0, 48\n   addi a0, a0, -1\n"
    ASM_RET
    "8: li a0, -1\n"
    ASM_RET
    ASM_END(shell_name_index_probe)
);
#endif

#endif /* SH_BUILTIN_SHELL_NAME_INDEX_PROBE_ASM_IMPLEMENTATION */

#ifdef SH_BUILTIN_SHELL_KEY_NEXT_ASM_IMPLEMENTATION
#undef SH_BUILTIN_SHELL_KEY_NEXT_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(shell_key_next)
    "movd %ecx, %xmm0\n   pshuflw $0, %xmm0, %xmm0\n   pshufd $0, %xmm0, %xmm0\n"
    "mov %rdx, %rax\n"
    ".p2align 4\n1: lea 16(%rax), %r8\n   cmp %rsi, %r8\n   ja 3f\n"
    "movdqu (%rdi,%rax,2), %xmm1\n   movdqu 16(%rdi,%rax,2), %xmm2\n"
    "pcmpeqw %xmm0, %xmm1\n   pcmpeqw %xmm0, %xmm2\n   packsswb %xmm2, %xmm1\n"
    "pmovmskb %xmm1, %r9d\n   test %r9d, %r9d\n   jnz 2f\n"
    "mov %r8, %rax\n   jmp 1b\n"
    "2: bsf %r9d, %r9d\n   add %r9, %rax\n"
    ASM_RET
    ".p2align 4\n3: cmp %rsi, %rax\n   jae 4f\n   cmpw %cx, (%rdi,%rax,2)\n   je 4f\n"
    "inc %rax\n   jmp 3b\n"
    "4:\n"
    ASM_RET
    ASM_END(shell_key_next)
);
#elif ARM64
__asm__(
    ASM_FUNC(shell_key_next)
    "dup v0.8h, w3\n   mov x4, x2\n"
    ".p2align 4\n1: add x5, x4, #16\n   cmp x5, x1\n   b.hi 3f\n"
    "add x6, x0, x4, lsl #1\n   ld1 {v1.8h, v2.8h}, [x6]\n"
    "cmeq v1.8h, v1.8h, v0.8h\n   cmeq v2.8h, v2.8h, v0.8h\n"
    "uzp1 v1.16b, v1.16b, v2.16b\n   shrn v1.8b, v1.8h, #4\n   fmov x7, d1\n"
    "cbnz x7, 2f\n   mov x4, x5\n   b 1b\n"
    "2: rbit x7, x7\n   clz x7, x7\n   add x0, x4, x7, lsr #2\n"
    ASM_RET
    ".p2align 4\n3: cmp x4, x1\n   b.hs 4f\n   ldrh w5, [x0, x4, lsl #1]\n   cmp w5, w3, uxth\n   b.eq 4f\n"
    "add x4, x4, #1\n   b 3b\n"
    "4: mov x0, x4\n"
    ASM_RET
    ASM_END(shell_key_next)
);
#elif RISCV64
__asm__(
    ASM_FUNC(shell_key_next)
    // The key in all four halfwords of a word, the ones and the highs of the zero test.
    "slli a3, a3, 48\n   srli a3, a3, 48\n   slli a4, a3, 16\n   or a4, a4, a3\n   slli a5, a4, 32\n   or a4, a4, a5\n"
    "li a5, 0x0001000100010001\n   li a6, 0x8000800080008000\n"
    "mv t0, a2\n"
    // Halfwords until the index is a multiple of four, so the words are aligned.
    ".p2align 4\n1: bgeu t0, a1, 9f\n   andi t1, t0, 3\n   beqz t1, 2f\n"
    "slli t2, t0, 1\n   add t2, t2, a0\n   lhu t3, 0(t2)\n   beq t3, a3, 9f\n   addi t0, t0, 1\n   j 1b\n"
    ".p2align 4\n2: addi t1, t0, 4\n   bltu a1, t1, 5f\n"
    "slli t2, t0, 1\n   add t2, t2, a0\n   ld t3, 0(t2)\n   xor t3, t3, a4\n"
    "sub t4, t3, a5\n   not t3, t3\n   and t4, t4, t3\n   and t4, t4, a6\n   bnez t4, 6f\n"
    "mv t0, t1\n   j 2b\n"
    "6: slli t1, t4, 48\n   bnez t1, 9f\n   addi t0, t0, 1\n   slli t1, t4, 32\n   bnez t1, 9f\n"
    "addi t0, t0, 1\n   slli t1, t4, 16\n   bnez t1, 9f\n   addi t0, t0, 1\n   j 9f\n"
    ".p2align 4\n5: bgeu t0, a1, 9f\n   slli t2, t0, 1\n   add t2, t2, a0\n   lhu t3, 0(t2)\n   beq t3, a3, 9f\n"
    "addi t0, t0, 1\n   j 5b\n"
    "9: mv a0, t0\n"
    ASM_RET
    ASM_END(shell_key_next)
);
#endif

#endif /* SH_BUILTIN_SHELL_KEY_NEXT_ASM_IMPLEMENTATION */

#ifdef SH_BUILTIN_FLOODLIGHT_STATUS_CLEAR_ASM_IMPLEMENTATION
#undef SH_BUILTIN_FLOODLIGHT_STATUS_CLEAR_ASM_IMPLEMENTATION

#if X64
__asm__(
    ASM_FUNC(floodlight_status_clear)
    "test %rsi, %rsi\n   jz 8f\n   cmpb $10, -1(%rdi,%rsi)\n   jne 8f\n"
    "lea (%rdi,%rsi), %r10\n   mov %rdi, %r9\n   and $-32, %r9\n"
    "mov %edi, %ecx\n   and $31, %ecx\n"
    // An S is kept from the first byte on, and the first byte starts a line.
    "mov $-1, %r11d\n   shl %cl, %r11d\n   mov $1, %edx\n   shl %cl, %edx\n"
    "xor %r8d, %r8d\n"
    "mov $0x0a0a0a0a, %eax\n   movd %eax, %xmm6\n   pshufd $0, %xmm6, %xmm6\n"
    "mov $0x53535353, %eax\n   movd %eax, %xmm7\n   pshufd $0, %xmm7, %xmm7\n"
    ".p2align 4\n1:  movdqa (%r9), %xmm0\n   movdqa 16(%r9), %xmm1\n"
    "movdqa %xmm0, %xmm2\n   movdqa %xmm1, %xmm3\n"
    "pcmpeqb %xmm6, %xmm0\n   pcmpeqb %xmm6, %xmm1\n   pcmpeqb %xmm7, %xmm2\n   pcmpeqb %xmm7, %xmm3\n"
    "pmovmskb %xmm0, %eax\n   pmovmskb %xmm1, %ecx\n   shl $16, %ecx\n   or %ecx, %eax\n"
    "pmovmskb %xmm2, %esi\n   pmovmskb %xmm3, %ecx\n   shl $16, %ecx\n   or %esi, %ecx\n"
    // Bit i of the lea is a newline at byte i - 1, the last one carried on;
    // one in front of the first byte is dropped, or the add would carry.
    "and %r11d, %ecx\n   and %r11d, %eax\n   lea (%rdx,%rax,2), %rsi\n"
    "shr $31, %eax\n   mov %eax, %edx\n"
    "and %esi, %ecx\n   jnz 3f\n"
    "2:  mov $-1, %r11d\n   add $32, %r9\n   cmp %r10, %r9\n   jb 1b\n"
    "xor %eax, %eax\n   cmp $3, %r8d\n   sete %al\n"
    ASM_RET
    // A line that starts with S: a name only if eight bytes say so.
    ".p2align 4\n3:  bsf %ecx, %eax\n   lea -1(%rcx), %esi\n   and %esi, %ecx\n   lea (%r9,%rax), %rdi\n"
    "lea 8(%rdi), %rsi\n   cmp %r10, %rsi\n   ja 7f\n   mov (%rdi), %rax\n"
    "movabs $0x3a706d6f63636553, %rsi\n   cmp %rsi, %rax\n   je 4f\n"
    "movabs $0x5f706d6f63636553, %rsi\n   cmp %rsi, %rax\n   jne 7f\n"
    "lea 16(%rdi), %rsi\n   cmp %r10, %rsi\n   ja 7f\n   mov 8(%rdi), %rax\n"
    "movabs $0x3a737265746c6966, %rsi\n   cmp %rsi, %rax\n   jne 7f\n"
    "bts $1, %r8d\n   jc 8f\n   lea 16(%rdi), %rsi\n   jmp 5f\n"
    "4:  bts $0, %r8d\n   jc 8f\n   lea 8(%rdi), %rsi\n"
    // Blanks, one 0 and the newline, the newline no more than 32 bytes in.
    ".p2align 4\n5:  cmp %r10, %rsi\n   jae 8f\n   movzbl (%rsi), %eax\n"
    "cmp $32, %eax\n   je 6f\n   cmp $9, %eax\n   je 6f\n   cmp $48, %eax\n   jne 8f\n"
    "lea 1(%rsi), %rax\n   cmp %r10, %rax\n   jae 8f\n   cmpb $10, (%rax)\n   jne 8f\n"
    "sub %rdi, %rax\n   cmp $32, %rax\n   ja 8f\n"
    "7:  test %ecx, %ecx\n   jnz 3b\n   jmp 2b\n"
    "6:  inc %rsi\n   jmp 5b\n"
    "8:  xor %eax, %eax\n"
    ASM_RET
    ASM_END(floodlight_status_clear)
);
#elif ARM64
__asm__(
    ASM_FUNC(floodlight_status_clear)
    "cbz x1, 8f\n   add x10, x0, x1\n   ldurb w2, [x10, #-1]\n   cmp w2, #10\n   b.ne 8f\n"
    "and x9, x0, #-16\n   and x2, x0, #15\n   lsl x2, x2, #2\n"
    // Four bits a byte: an S is kept from the first byte on, and the first
    // byte starts a line.
    "mov x11, #-1\n   lsl x11, x11, x2\n   mov x12, #15\n   lsl x12, x12, x2\n"
    "mov w8, #0\n   movi v6.16b, #10\n   movi v7.16b, #83\n"
    ".p2align 4\n1:  ldr q0, [x9]\n   cmeq v1.16b, v0.16b, v6.16b\n   cmeq v2.16b, v0.16b, v7.16b\n"
    "shrn v1.8b, v1.8h, #4\n   shrn v2.8b, v2.8h, #4\n   fmov x3, d1\n   fmov x4, d2\n"
    "and x4, x4, x11\n   orr x5, x12, x3, lsl #4\n   lsr x12, x3, #60\n"
    "ands x4, x4, x5\n   b.ne 3f\n"
    "2:  mov x11, #-1\n   add x9, x9, #16\n   cmp x9, x10\n   b.lo 1b\n"
    "cmp w8, #3\n   cset w0, eq\n"
    ASM_RET
    // A line that starts with S: a name only if eight bytes say so.
    "3:  and x4, x4, #0x1111111111111111\n"
    ".p2align 4\n4:  rbit x5, x4\n   clz x5, x5\n   sub x6, x4, #1\n   and x4, x4, x6\n   add x7, x9, x5, lsr #2\n"
    "add x5, x7, #8\n   cmp x5, x10\n   b.hi 7f\n   ldr x5, [x7]\n"
    "mov x6, #0x6553\n   movk x6, #0x6363, lsl #16\n   movk x6, #0x6d6f, lsl #32\n   movk x6, #0x3a70, lsl #48\n"
    "cmp x5, x6\n   b.eq 5f\n   movk x6, #0x5f70, lsl #48\n   cmp x5, x6\n   b.ne 7f\n"
    "add x5, x7, #16\n   cmp x5, x10\n   b.hi 7f\n   ldr x5, [x7, #8]\n"
    "mov x6, #0x6966\n   movk x6, #0x746c, lsl #16\n   movk x6, #0x7265, lsl #32\n   movk x6, #0x3a73, lsl #48\n"
    "cmp x5, x6\n   b.ne 7f\n"
    "tbnz w8, #1, 8f\n   orr w8, w8, #2\n   add x5, x7, #16\n   b 6f\n"
    "5:  tbnz w8, #0, 8f\n   orr w8, w8, #1\n   add x5, x7, #8\n"
    // Blanks, one 0 and the newline, the newline no more than 32 bytes in.
    ".p2align 4\n6:  cmp x5, x10\n   b.hs 8f\n   ldrb w6, [x5]\n   cmp w6, #32\n   ccmp w6, #9, #4, ne\n"
    "b.ne 9f\n   add x5, x5, #1\n   b 6b\n"
    "9:  cmp w6, #48\n   b.ne 8f\n   add x5, x5, #1\n   cmp x5, x10\n   b.hs 8f\n"
    "ldrb w6, [x5]\n   cmp w6, #10\n   b.ne 8f\n   sub x5, x5, x7\n   cmp x5, #32\n   b.hi 8f\n"
    "7:  cbnz x4, 4b\n   b 2b\n"
    "8:  mov w0, #0\n"
    ASM_RET
    ASM_END(floodlight_status_clear)
);
#elif RISCV64
__asm__(
    ASM_FUNC(floodlight_status_clear)
    "beqz a1, 8f\n   add a4, a0, a1\n   lbu t0, -1(a4)\n   li t1, 10\n   bne t0, t1, 8f\n"
    "andi a5, a0, -8\n   andi t2, a0, 7\n   slli t2, t2, 3\n"
    // A byte's top bit: an S is kept from the first byte on, and the first
    // byte starts a line.
    "li a6, -1\n   sll a6, a6, t2\n   li a7, 0x80\n   sll a7, a7, t2\n   li a3, 0\n"
    "li t3, 0x0a0a0a0a0a0a0a0a\n   li t4, 0x5353535353535353\n   li t5, 0x7f7f7f7f7f7f7f7f\n"
    // The exact zero-byte test, so no byte borrows from the one beside it.
    "1:  ld t0, 0(a5)\n"
    "xor t1, t0, t3\n   and t6, t1, t5\n   add t6, t6, t5\n   or t6, t6, t1\n   or t6, t6, t5\n   not t6, t6\n"
    "xor t1, t0, t4\n   and t2, t1, t5\n   add t2, t2, t5\n   or t2, t2, t1\n   or t2, t2, t5\n   not t2, t2\n"
    "and t2, t2, a6\n   slli t1, t6, 8\n   or t1, t1, a7\n   srli a7, t6, 56\n"
    "and t2, t2, t1\n   bnez t2, 3f\n"
    "2:  li a6, -1\n   addi a5, a5, 8\n   bltu a5, a4, 1b\n"
    "addi a3, a3, -3\n   seqz a0, a3\n"
    ASM_RET
    // A line that starts with S, byte by byte: Seccomp, then : or _filters:.
    "3:  mv a0, a5\n"
    "4:  andi t1, t2, 0x80\n   srli t2, t2, 8\n   bnez t1, 5f\n   addi a0, a0, 1\n   j 4b\n"
    "5:  addi t1, a0, 8\n   bgtu t1, a4, 7f\n   li t6, 0x00706d6f63636553\n   mv a1, a0\n"
    "6:  lbu t1, 0(a1)\n   andi t0, t6, 0xff\n   bne t1, t0, 7f\n   srli t6, t6, 8\n   addi a1, a1, 1\n   bnez t6, 6b\n"
    "lbu t1, 0(a1)\n   li t0, 58\n   beq t1, t0, 9f\n   li t0, 95\n   bne t1, t0, 7f\n"
    "addi t1, a0, 16\n   bgtu t1, a4, 7f\n   li t6, 0x3a737265746c6966\n   addi a1, a0, 8\n"
    "10: lbu t1, 0(a1)\n   andi t0, t6, 0xff\n   bne t1, t0, 7f\n   srli t6, t6, 8\n   addi a1, a1, 1\n   bnez t6, 10b\n"
    "andi t1, a3, 2\n   bnez t1, 8f\n   ori a3, a3, 2\n   j 11f\n"
    "9:  andi t1, a3, 1\n   bnez t1, 8f\n   ori a3, a3, 1\n   addi a1, a0, 8\n"
    // Blanks, one 0 and the newline, the newline no more than 32 bytes in.
    ".p2align 4\n11: bgeu a1, a4, 8f\n   lbu t1, 0(a1)\n   li t0, 32\n   beq t1, t0, 12f\n   li t0, 9\n   beq t1, t0, 12f\n"
    "li t0, 48\n   bne t1, t0, 8f\n   addi a1, a1, 1\n   bgeu a1, a4, 8f\n"
    "lbu t1, 0(a1)\n   li t0, 10\n   bne t1, t0, 8f\n   sub a1, a1, a0\n   li t0, 32\n   bgtu a1, t0, 8f\n"
    "7:  addi a0, a0, 1\n   bnez t2, 4b\n   j 2b\n"
    "12: addi a1, a1, 1\n   j 11b\n"
    "8:  li a0, 0\n"
    ASM_RET
    ASM_END(floodlight_status_clear)
);
#endif

#endif /* SH_BUILTIN_FLOODLIGHT_STATUS_CLEAR_ASM_IMPLEMENTATION */
