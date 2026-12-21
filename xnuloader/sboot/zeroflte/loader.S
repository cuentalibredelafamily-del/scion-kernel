/* SPDX-License-Identifier: GPL-2.0-only
 * Samsung zeroflte (SM-G920F, Exynos 7420) S-Boot Image wrapper for XNU.
 * Diagnostic-first: no storage, EFS or MMU changes. It finds a SWEETXNU v1
 * payload appended to this boot image (or in S-Boot's initrd), copies the
 * segments/ADT/boot_args into the payload's DRAM window, then enters XNU with
 * x0 = boot_args PA, MMU and caches off (S-Boot state), like xnu_boot.S.
 *
 * On failure it shows the reason and reboots normally through the PMU
 * (SWRESET, INFORM normal boot: regs-pmu-exynos7420.h).
 *
 * Boot-mode consumption: this phone has no /misc partition. Android asks
 * for recovery by writing the PMU INFORM registers (INFORM2 = 0x12345678,
 * INFORM3 = 0x12345670 | REBOOT_MODE_RECOVERY, sec_reboot.c in Samsung's
 * kernel), and S-Boot re-reads them on every reset, so a request nobody
 * clears re-enters this loader forever (the probe v1 loop). Entry
 * therefore immediately rewrites INFORM3 to the normal-boot value
 * (prefix | REBOOT_MODE_NONE) Android itself writes for an ordinary
 * reboot: any later reset -- loader failure, XNU hang, force-off --
 * boots the system instead of looping back here. That also makes
 * `adb reboot recovery` a safe way in while this loader is installed.
 *
 * The arm64 Image header fields text_offset/image_size/flags are written by
 * pack-boot.py from the template recovery image.
 */
.section .text.head, "ax"
.global _start
_start:
    b entry
    .long 0
    .quad 0x80000            /* text_offset: replaced by the packer */
    .quad 0                  /* image_size: replaced by the packer */
    .quad 0                  /* flags: replaced by the packer */
    .quad 0, 0, 0
    .byte 0x41, 0x52, 0x4d, 0x64
    .long 0

entry:
    msr daifset, #15
    mov x19, x0              /* FDT from S-Boot */
    mrs x20, CurrentEL
    mrs x21, sctlr_el1
    /* Consume any pending boot-mode request (see header): PMU 0x105C0000,
     * INFORM2 = 0x12345678, INFORM3 = 0x12345670 (normal). Done first, so
     * even a hang in the C below resets to the system, not back here.
     * The values as S-Boot left them are kept for the log (x23/x24). */
    ldr x0, =0x105C0000
    ldr w23, [x0, #0x808]
    ldr w24, [x0, #0x80c]
    mrs x25, mpidr_el1
    ldr w14, =0x12345678
    str w14, [x0, #0x808]
    ldr w14, =0x12345670
    str w14, [x0, #0x80c]
    dsb sy
    /* Attempt marker (loader.c writes it right before jumping to the
     * kernel, at LOG_BASE+0xF00): if we are entered again with it set,
     * the previous kernel attempt did not return -- hang, or a reset
     * that the firmware turned back into a recovery entry -- so hand
     * the phone back to the system instead of trying again forever.
     * DRAM survives warm resets; a boot of the system clears it. */
    ldr x13, =0xC0100000
    ldr x26, [x13, #0xF00]
    ldr x27, [x13, #0xF08]
    /* Diagnostic stage 0: paint the first MiB of the framebuffer magenta
     * with bare asm, before any C runs. Seen = S-Boot jumped to our entry;
     * not seen = the image never ran (load/header problem). The DECON HW
     * trigger must be armed first (0x2058 at 0x139306B0, uniLoader): with
     * it off, CPU writes never reach the panel and the S-Boot splash
     * stays frozen no matter what we draw (the v4-v6 invisibility). */
    ldr x9, =0x139306B0
    ldr w11, =0x00002058
    str w11, [x9]
    dsb sy
    ldr x9, =0xE2A00000
    add x10, x9, #0x100000
    ldr w11, =0xFFFF00FF
3:  str w11, [x9], #4
    cmp x9, x10
    b.lo 3b
    dsb sy
    /* Previous attempt did not return (marker set): boot the system. */
    ldr x28, =0x504d5441544c465a /* "ZFLTATMP" */
    cmp x26, x28
    b.ne 4f
    cbz x27, 4f
    ldr x0, =0x105C0000
    ldr w14, =0x12345678
    str w14, [x0, #0x808]
    ldr w14, =0x12345670
    str w14, [x0, #0x80c]
    dsb sy
    mov w14, #1
    str w14, [x0, #0x400]
    dsb sy
5:  wfe
    b 5b
4:
    /* Log page at 0xC0100000 (7420 DRAM, above the payload window's
     * 0x40000000..0xC0000000 so the kernel never reuses it; /pram panic log
     * sits just below at 0xC0000000). Keep in step with loader.c LOG_BASE. */
    ldr x13, =0xC0100000
    mov x14, x13
    add x15, x13, #4096
1:  dc ivac, x14
    add x14, x14, #64
    cmp x14, x15
    b.lo 1b
    dsb sy
    mov x14, x13
2:  stp xzr, xzr, [x14], #16
    cmp x14, x15
    b.lo 2b
    ldr x14, =0x4c3046463052455a /* "ZEROFF0L" */
    str x14, [x13]
    str x20, [x13, #8]
    str x21, [x13, #16]
    str x19, [x13, #24]
    adr x14, _start
    str x14, [x13, #32]
    str x23, [x13, #160]         /* log[20] INFORM2 as S-Boot left it */
    str x24, [x13, #168]         /* log[21] INFORM3 */
    str x25, [x13, #176]         /* log[22] this core's MPIDR */
    str x26, [x13, #0xF10]       /* previous attempt marker (magic, then set) */
    str x27, [x13, #0xF18]
    adrp x14, stack_top
    add x14, x14, :lo12:stack_top
    mov sp, x14
    mrs x22, cpacr_el1
    str x22, [x13, #952]
    orr x14, x22, #(3 << 20) /* FP/SIMD on for the C code */
    msr cpacr_el1, x14
    isb
    mov x0, x19
    mov x1, x13
    mov x2, x20
    mov x3, x21
    bl zero_loader_main
handoff:
    ldr x13, =0xC0100000
    cbz x0, fail
    mov x16, x0              /* entry PA */
    ldr x0, [x13, #136]      /* boot_args PA (log[17]) */
    msr tpidrro_el0, xzr     /* EDK2 SEC reads TPIDRRO_EL0 as a TL base */
    /* MMU is off (we never enabled it): just barrier + icache invalidate. */
    dsb sy
    isb
    ic iallu
    dsb sy
    isb
    mov x1, xzr
    mov x2, xzr
    mov x3, xzr
    msr cpacr_el1, x22       /* restore S-Boot's CPACR_EL1 for the OS */
    isb
    br x16
fail:
    /* PMU 0x105C0000: INFORM2 magic, INFORM3 normal boot, SWRESET (regs-pmu-exynos7420.h). */
    ldr x0, =0x105C0000
    ldr w14, =0x12345678
    str w14, [x0, #0x808]
    ldr w14, =0x12345670
    str w14, [x0, #0x80c]
    dsb sy
    mov w14, #1
    str w14, [x0, #0x400]
    dsb sy
halt:                        /* reached only if the reset did not take */
    wfe
    b halt

/*
 * Diagnostic return stub (loader_stub_slot[1] in the kernel, patched by
 * loader.c after the segments are copied). Entered by the kernel with
 * x0 = loader_log PA, x1 = its length, x2 = reason (1 = early exception,
 * 2 = checkpoint, 0 = orderly return), x3 = ESR/checkpoint, x4 = ELR,
 * x5 = FAR, x6 = LR, x7 = SP -- with the MMU on (identity window) or off.
 * Turns the MMU/caches off like xnuloader/loader.c's stub, sets our
 * stack, and tail-calls the C painter without touching x0-x7.
 */
    .section .text, "ax"
    .global diag_trampoline
diag_trampoline:
    msr daifset, #15
    /* No `msr PAN`/`msr UAO` here: the 7420's Cortex-A53/A57 are ARMv8.0
     * and those registers do not exist -- the undefined instruction
     * took the exception vector and the return was never painted
     * (v15). This stub never goes back to UEFI, so neither is needed. */
    mrs x9, sctlr_el1
    bic x9, x9, #1               /* MMU off */
    bic x9, x9, #4               /* data cache off */
    bic x9, x9, #0x1000          /* instruction cache off */
    msr sctlr_el1, x9
    isb
    ic iallu
    dsb sy
    isb
    msr SPSel, #1
    adrp x9, stack_top
    add x9, x9, :lo12:stack_top
    mov sp, x9
    mrs x9, cpacr_el1
    orr x9, x9, #(3 << 20)       /* FP/SIMD on for the C painter */
    msr cpacr_el1, x9
    isb
    b zero_diag_c

/*
 * Rescue core (PSCI CPU_ON target, started by loader.c before the jump):
 * polls the cancel flag at 0xC0100800 (loader.c RESCUE_FLAG_ADDR; cleared
 * by the loader, set by zero_diag_c on its way out) until a 90 s
 * deadline from entry (CNTFRQ-scaled). On timeout it writes the PMU
 * INFORM normal-boot request and SWRESETs -- the same exit the loader
 * fail path uses -- so a kernel that hangs silently, with no exception
 * and no checkpoint return, still hands the phone back to the system
 * with no button presses. If the flag is set it simply parks (the boot
 * core is already on its way out). Diagnostic-stage limitation: a
 * kernel that legitimately runs past 90 s without returning to the
 * stub would be reset; raise the timeout or cancel from the kernel
 * (loader_live heartbeat) before relying on long boots.
 */
    .section .text, "ax"
    .global rescue_entry
rescue_entry:
    msr daifset, #15
    mrs x9, sctlr_el1
    bic x9, x9, #1               /* MMU off */
    bic x9, x9, #4               /* data cache off: flag reads go to DRAM */
    bic x9, x9, #0x1000          /* instruction cache off */
    msr sctlr_el1, x9
    isb
    msr SPSel, #1
    adrp x9, rescue_stack_top
    add x9, x9, :lo12:rescue_stack_top
    mov sp, x9
    mrs x10, cntfrq_el0
    cbnz x10, 4f                 /* CNTFRQ_EL0 reads 0 on this SoC at boot
                                  * (exynos7420.dtsi timer clock-frequency):
                                  * without the fallback the deadline is
                                  * "now" and the rescue fires instantly. */
    ldr x10, =24000000
4:  mov x11, #90                 /* seconds; keep the comment above in sync */
    madd x11, x11, x10, xzr
    mrs x12, cntpct_el0
    add x19, x12, x11            /* deadline */
    ldr x20, =0xC0100800         /* RESCUE_FLAG_ADDR (loader.c) */
1:  ldr x13, [x20]
    cbnz x13, 3f                 /* cancelled: park */
    mrs x13, cntpct_el0
    cmp x13, x19
    b.hs 2f                      /* deadline reached: fire */
    yield                        /* spin, not wfe: a just-started core may
                                  * have no pending event to wake it */
    b 1b
2:  /* PMU 0x105C0000: INFORM2 magic, INFORM3 normal boot, SWRESET. */
    ldr x0, =0x105C0000
    ldr w14, =0x12345678
    str w14, [x0, #0x808]
    ldr w14, =0x12345670
    str w14, [x0, #0x80c]
    dsb sy
    mov w14, #1
    str w14, [x0, #0x400]
    dsb sy
3:  wfe
    b 3b

.section .bss, "aw", @nobits
.balign 16
stack:
    .space 16384
stack_top:
.balign 16
rescue_stack:
    .space 8192
rescue_stack_top:
