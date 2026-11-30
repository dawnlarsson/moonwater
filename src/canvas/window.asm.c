/*
        Moonwater window: the system call a client of the shared window table makes (window_call), in inline assembly:
        SYSCALL on x86-64, SVC #0 on arm64 and ECALL on riscv64, six arguments in and the result out.

        The assembly of window.c, which includes this file where the call is defined and keeps the rest in C. A build with
        STANDARD_MODERN_C takes system_call_6 from the library instead and does not include it.
*/
#ifndef MOONWATER_CANVAS_WINDOW_ASM_H
#define MOONWATER_CANVAS_WINDOW_ASM_H

#if defined(__x86_64__)
static long window_call(long number, long a, long b, long c, long d, long e, long f)
{
        register long r10 __asm__("r10") = d, r8 __asm__("r8") = e, r9 __asm__("r9") = f;
        long result;

        __asm__ volatile("syscall" : "=a"(result) : "a"(number), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9) : "rcx", "r11", "memory");
        return result;
}
#elif defined(__aarch64__)
static long window_call(long number, long a, long b, long c, long d, long e, long f)
{
        register long x8 __asm__("x8") = number, x0 __asm__("x0") = a, x1 __asm__("x1") = b, x2 __asm__("x2") = c, x3 __asm__("x3") = d, x4 __asm__("x4") = e, x5 __asm__("x5") = f;

        __asm__ volatile("svc #0" : "+r"(x0) : "r"(x8), "r"(x1), "r"(x2), "r"(x3), "r"(x4), "r"(x5) : "memory");
        return x0;
}
#else
static long window_call(long number, long a, long b, long c, long d, long e, long f)
{
        register long a7 __asm__("a7") = number, a0 __asm__("a0") = a, a1 __asm__("a1") = b, a2 __asm__("a2") = c, a3 __asm__("a3") = d, a4 __asm__("a4") = e, a5 __asm__("a5") = f;

        __asm__ volatile("ecall" : "+r"(a0) : "r"(a7), "r"(a1), "r"(a2), "r"(a3), "r"(a4), "r"(a5) : "memory");
        return a0;
}
#endif

#endif /* MOONWATER_CANVAS_WINDOW_ASM_H */
