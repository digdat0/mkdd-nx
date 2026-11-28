/* Slow-path trampolines for generated code's memory accesses (gc_core.h mmio_rd / mmio_wr).
 *
 * Every guest load and store has an inline MEM1 fast path and an out-of-line call for anything
 * else (hardware registers, the gather pipe, the locked cache). A normal call clobbers every
 * caller-saved register, so with hundreds of such calls in a function the compiler kept most of
 * the game's registers in stack slots (measured: ~12% of game-thread samples on spill loads and
 * stores). These trampolines preserve every register except the result, so the call sites cost
 * the register allocator nothing. AArch64 also writes the gather pipe (the common case) without
 * leaving assembly, and completes 32-byte bursts there too while the CPU FIFO is linked to
 * the GP (hw.c settles the write pointer later); otherwise hw_gather_commit.
 *
 * Entry (AArch64 / Windows x64 / Linux x64): x0/rcx/rdi = Ctx *, x1/rdx/rsi = address,
 * x2/r8/rdx = size, x3/r9/rcx = value (writes). Exit: x0/rax = value read. Everything else unchanged. */
#include "rt.h"

#if defined(__aarch64__)
#define SAVE_ALL                                                                          \
    "stp x29, x30, [sp, #-16]!\n stp x1, x2, [sp, #-16]!\n stp x3, x4, [sp, #-16]!\n"     \
    "stp x5, x6, [sp, #-16]!\n stp x7, x8, [sp, #-16]!\n stp x9, x10, [sp, #-16]!\n"      \
    "stp x11, x12, [sp, #-16]!\n stp x13, x14, [sp, #-16]!\n stp x15, x18, [sp, #-16]!\n" \
    "stp q0, q1, [sp, #-32]!\n stp q2, q3, [sp, #-32]!\n stp q4, q5, [sp, #-32]!\n"       \
    "stp q6, q7, [sp, #-32]!\n stp q8, q9, [sp, #-32]!\n stp q10, q11, [sp, #-32]!\n"     \
    "stp q12, q13, [sp, #-32]!\n stp q14, q15, [sp, #-32]!\n stp q16, q17, [sp, #-32]!\n" \
    "stp q18, q19, [sp, #-32]!\n stp q20, q21, [sp, #-32]!\n stp q22, q23, [sp, #-32]!\n" \
    "stp q24, q25, [sp, #-32]!\n stp q26, q27, [sp, #-32]!\n stp q28, q29, [sp, #-32]!\n" \
    "stp q30, q31, [sp, #-32]!\n"
#define RESTORE_ALL                                                                       \
    "ldp q30, q31, [sp], #32\n ldp q28, q29, [sp], #32\n ldp q26, q27, [sp], #32\n"       \
    "ldp q24, q25, [sp], #32\n ldp q22, q23, [sp], #32\n ldp q20, q21, [sp], #32\n"       \
    "ldp q18, q19, [sp], #32\n ldp q16, q17, [sp], #32\n ldp q14, q15, [sp], #32\n"       \
    "ldp q12, q13, [sp], #32\n ldp q10, q11, [sp], #32\n ldp q8, q9, [sp], #32\n"         \
    "ldp q6, q7, [sp], #32\n ldp q4, q5, [sp], #32\n ldp q2, q3, [sp], #32\n"             \
    "ldp q0, q1, [sp], #32\n"                                                             \
    "ldp x15, x18, [sp], #16\n ldp x13, x14, [sp], #16\n ldp x11, x12, [sp], #16\n"       \
    "ldp x9, x10, [sp], #16\n ldp x7, x8, [sp], #16\n ldp x5, x6, [sp], #16\n"            \
    "ldp x3, x4, [sp], #16\n ldp x1, x2, [sp], #16\n ldp x29, x30, [sp], #16\n"

/* MKDD_MMIO_CENSUS (tools/mmio_census.py): rt_mmio_* record the generated code's call site. */
#ifdef MKDD_MMIO_CENSUS
#define CENSUS_SITE "adrp x16, g_mmio_site\n str x30, [x16, :lo12:g_mmio_site]\n"
#define CENSUS_GATHER "b 9f\n"
#else
#define CENSUS_SITE
#define CENSUS_GATHER
#endif

__asm__(
    ".text\n"
    ".global rt_mmio_read_tramp\n .hidden rt_mmio_read_tramp\n .type rt_mmio_read_tramp, %function\n"
    ".p2align 4\n"
    "rt_mmio_read_tramp:\n"
    CENSUS_SITE
    SAVE_ALL
    "bl rt_mmio_read\n"
    RESTORE_ALL
    "ret\n"
    ".size rt_mmio_read_tramp, .-rt_mmio_read_tramp\n"

    ".global rt_mmio_write_tramp\n .hidden rt_mmio_write_tramp\n .type rt_mmio_write_tramp, %function\n"
    ".p2align 4\n"
    "rt_mmio_write_tramp:\n"
    CENSUS_SITE
    /* gather pipe (0xCC008000..7), not capturing: append big-endian at stage + staged + gathered
     * (hw.c g_gx_gp: stage_len at +0, gather_len at +8, pending at +12) */
    CENSUS_GATHER
    "and w16, w1, #0xfffffff8\n"
    "mov w17, #0x8000\n movk w17, #0xcc00, lsl #16\n"
    "cmp w16, w17\n b.ne 9f\n"
    "adrp x16, g_gx_cap\n ldr x16, [x16, :lo12:g_gx_cap]\n cbnz x16, 9f\n"
    "stp x4, x5, [sp, #-16]!\n"
    "adrp x17, g_gx_gp\n add x17, x17, :lo12:g_gx_gp\n"
    "ldr x4, [x17]\n ldr w5, [x17, #8]\n"
    "adrp x16, g_gx_stage\n add x16, x16, :lo12:g_gx_stage\n"
    "add x16, x16, x4\n add x16, x16, w5, uxtw\n"
    "cmp x2, #4\n b.ne 1f\n rev w4, w3\n str w4, [x16]\n b 5f\n"
    "1: cmp x2, #1\n b.ne 2f\n strb w3, [x16]\n b 5f\n"
    "2: cmp x2, #2\n b.ne 3f\n rev16 w4, w3\n strh w4, [x16]\n b 5f\n"
    "3: cmp x2, #8\n b.ne 8f\n rev x4, x3\n str x4, [x16]\n"
    "5: add w5, w5, w2\n cmp w5, #32\n b.hs 6f\n"
    "str w5, [x17, #8]\n"
    "ldp x4, x5, [sp], #16\n"
    "ret\n"
    /* burst complete: while linked to the GP and the stage has room, just move it to the
     * staged bytes and owe the write-pointer advance (hw.c wptr_sync); else hw_gather_commit */
    "6: adrp x16, g_gx_link\n ldrb w16, [x16, :lo12:g_gx_link]\n cbz w16, 7f\n"
    "ldr x4, [x17]\n add x4, x4, #32\n cmp x4, #16384\n b.hs 7f\n"
    "sub w5, w5, #32\n str x4, [x17]\n str w5, [x17, #8]\n"
    "ldr w16, [x17, #12]\n add w16, w16, #32\n str w16, [x17, #12]\n"
    "ldp x4, x5, [sp], #16\n"
    "ret\n"
    "7: str w5, [x17, #8]\n"
    "ldp x4, x5, [sp], #16\n"
    SAVE_ALL
    "bl hw_gather_commit\n"
    RESTORE_ALL
    "ret\n"
    "8: ldp x4, x5, [sp], #16\n"
    "9:\n"
    SAVE_ALL
    "bl rt_mmio_write\n"
    RESTORE_ALL
    "ret\n"
    ".size rt_mmio_write_tramp, .-rt_mmio_write_tramp\n");

#elif defined(__x86_64__) && defined(_WIN32)
/* Microsoft x64: rax, rcx, rdx, r8-r11 and xmm0-5 are volatile. */
#define TRAMP(name, target)                                                       \
    ".globl " name "\n"                                                           \
    ".p2align 4\n" name ":\n"                                                     \
    "push %rbp\n mov %rsp, %rbp\n"                                                \
    "push %rcx\n push %rdx\n push %r8\n push %r9\n push %r10\n push %r11\n"       \
    "and $-16, %rsp\n sub $128, %rsp\n"                                           \
    "movdqu %xmm0, 32(%rsp)\n movdqu %xmm1, 48(%rsp)\n movdqu %xmm2, 64(%rsp)\n"  \
    "movdqu %xmm3, 80(%rsp)\n movdqu %xmm4, 96(%rsp)\n movdqu %xmm5, 112(%rsp)\n" \
    "call " target "\n"                                                           \
    "movdqu 32(%rsp), %xmm0\n movdqu 48(%rsp), %xmm1\n movdqu 64(%rsp), %xmm2\n"  \
    "movdqu 80(%rsp), %xmm3\n movdqu 96(%rsp), %xmm4\n movdqu 112(%rsp), %xmm5\n" \
    "lea -48(%rbp), %rsp\n"                                                       \
    "pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdx\n pop %rcx\n"             \
    "pop %rbp\n ret\n"
__asm__(".text\n" TRAMP("rt_mmio_read_tramp", "rt_mmio_read") TRAMP("rt_mmio_write_tramp", "rt_mmio_write"));

#elif defined(__x86_64__)
/* System V (Linux): rax, rcx, rdx, rsi, rdi, r8-r11 and every xmm register are volatile. The
 * arguments already sit where rt_mmio_read / rt_mmio_write take them (rdi, rsi, rdx, rcx). The
 * call site stepped over its red zone (gc_core.h). */
#define TRAMP(name, target)                                                            \
    ".globl " name "\n.hidden " name "\n"                                              \
    ".p2align 4\n" name ":\n"                                                          \
    "push %rbp\n mov %rsp, %rbp\n"                                                     \
    "push %rcx\n push %rdx\n push %rsi\n push %rdi\n push %r8\n push %r9\n push %r10\n push %r11\n" \
    "and $-16, %rsp\n sub $256, %rsp\n"                                                \
    "movdqu %xmm0, 0(%rsp)\n movdqu %xmm1, 16(%rsp)\n movdqu %xmm2, 32(%rsp)\n"        \
    "movdqu %xmm3, 48(%rsp)\n movdqu %xmm4, 64(%rsp)\n movdqu %xmm5, 80(%rsp)\n"       \
    "movdqu %xmm6, 96(%rsp)\n movdqu %xmm7, 112(%rsp)\n movdqu %xmm8, 128(%rsp)\n"     \
    "movdqu %xmm9, 144(%rsp)\n movdqu %xmm10, 160(%rsp)\n movdqu %xmm11, 176(%rsp)\n"  \
    "movdqu %xmm12, 192(%rsp)\n movdqu %xmm13, 208(%rsp)\n movdqu %xmm14, 224(%rsp)\n" \
    "movdqu %xmm15, 240(%rsp)\n"                                                       \
    "call " target "\n"                                                                \
    "movdqu 0(%rsp), %xmm0\n movdqu 16(%rsp), %xmm1\n movdqu 32(%rsp), %xmm2\n"        \
    "movdqu 48(%rsp), %xmm3\n movdqu 64(%rsp), %xmm4\n movdqu 80(%rsp), %xmm5\n"       \
    "movdqu 96(%rsp), %xmm6\n movdqu 112(%rsp), %xmm7\n movdqu 128(%rsp), %xmm8\n"     \
    "movdqu 144(%rsp), %xmm9\n movdqu 160(%rsp), %xmm10\n movdqu 176(%rsp), %xmm11\n"  \
    "movdqu 192(%rsp), %xmm12\n movdqu 208(%rsp), %xmm13\n movdqu 224(%rsp), %xmm14\n" \
    "movdqu 240(%rsp), %xmm15\n"                                                       \
    "lea -64(%rbp), %rsp\n"                                                            \
    "pop %r11\n pop %r10\n pop %r9\n pop %r8\n pop %rdi\n pop %rsi\n pop %rdx\n pop %rcx\n" \
    "pop %rbp\n ret\n"
__asm__(".text\n" TRAMP("rt_mmio_read_tramp", "rt_mmio_read") TRAMP("rt_mmio_write_tramp", "rt_mmio_write"));
#endif
