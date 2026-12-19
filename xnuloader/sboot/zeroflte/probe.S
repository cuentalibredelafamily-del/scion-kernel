/* SPDX-License-Identifier: GPL-2.0-only
 * Samsung zeroflte (SM-G920F, Exynos 7420) stage-0 handoff probe, ported from
 * ../probe.S (starlte). Diagnostic only: no storage, EFS or MMU changes. It
 * records the S-Boot handoff on the firmware framebuffer, waits out its
 * countdown, then reboots normally through the PMU (SWRESET, INFORM normal
 * boot: regs-pmu-exynos7420.h). Enter it only by the physical Recovery combo
 * (Volume Up + Home + Power from off): that path sets no /misc BCB, so the
 * reboot boots the system. Entered any other way it can loop until the
 * backed-up RECOVERY is restored. The arm64 Image header fields
 * text_offset/image_size/flags are written by pack-boot.py from the template
 * recovery image.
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
    adr x22, _start
    adr x14, zero_probe_stack_top
    mov sp, x14
    mov x0, x19
    mov x1, x20
    mov x2, x21
    mov x3, x22
    bl zero_probe_main       /* returns when its countdown ends */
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
    .ltorg

.section .data, "aw"
.balign 16
zero_probe_stack:
    .space 8192
zero_probe_stack_top:
