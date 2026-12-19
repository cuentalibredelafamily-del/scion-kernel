/* SPDX-License-Identifier: GPL-2.0-only
 * Samsung zeroflte (SM-G920F, Exynos 7420) stage-0 handoff probe, ported from
 * ../probe.S (starlte). Diagnostic only: no storage, EFS, PMIC or MMU changes.
 * It records the S-Boot handoff on the firmware framebuffer, waits out its
 * countdown, then halts: force the phone off with the buttons (the 7420's PMU
 * download-mode reboot is not wired here, so nothing writes a reset register
 * on guesswork). The arm64 Image header fields text_offset/image_size/flags
 * are written by pack-boot.py from the template recovery image.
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
halt:
    wfe
    b halt
    .ltorg

.section .data, "aw"
.balign 16
zero_probe_stack:
    .space 8192
zero_probe_stack_top:
