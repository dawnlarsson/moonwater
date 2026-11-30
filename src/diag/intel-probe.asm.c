/*
 * The assembly of src/diag/intel-probe.c, which includes this file in the
 * freestanding runtime, at the spot memset stood, and keeps only C. It takes
 * the typedefs above that spot (u8, u64, i64) and is one x86-64 Linux file:
 *   memset, memcpy  the compiler's own calls, rep stosb and rep movsb
 *   sys3, sys6      the Linux system call, three arguments and six
 *   _start          the entry: a clear frame pointer, the stack aligned, and
 *                   a call to probe_entry with the initial stack in rdi
 */
#ifndef MOONWATER_DIAG_INTEL_PROBE_ASM_C
#define MOONWATER_DIAG_INTEL_PROBE_ASM_C

__attribute__((used)) void *memset(void *d, int c, u64 n)
{
	void *p = d;

	__asm__ volatile("rep stosb"
			 : "+D"(p), "+c"(n)
			 : "a"((u8)c)
			 : "memory");
	return d;
}

__attribute__((used)) void *memcpy(void *d, const void *s, u64 n)
{
	void *p = d;
	const void *q = s;

	__asm__ volatile("rep movsb"
			 : "+D"(p), "+S"(q), "+c"(n)
			 :
			 : "memory");
	return d;
}

static i64 sys3(i64 n, i64 a, i64 b, i64 c)
{
	i64 r;

	__asm__ volatile("syscall"
			 : "=a"(r)
			 : "a"(n), "D"(a), "S"(b), "d"(c)
			 : "rcx", "r11", "memory");
	return r;
}

static i64 sys6(i64 n, i64 a, i64 b, i64 c, i64 d, i64 e, i64 f)
{
	register i64 r10 __asm__("r10") = d;
	register i64 r8 __asm__("r8") = e;
	register i64 r9 __asm__("r9") = f;
	i64 r;

	__asm__ volatile("syscall"
			 : "=a"(r)
			 : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
			 : "rcx", "r11", "memory");
	return r;
}

__asm__(".text\n"
	".globl _start\n"
	"_start:\n"
	"  xor %ebp, %ebp\n"
	"  mov %rsp, %rdi\n"
	"  and $-16, %rsp\n"
	"  call probe_entry\n"
	"  hlt\n");

#endif /* MOONWATER_DIAG_INTEL_PROBE_ASM_C */
