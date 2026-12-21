# Exynos 7420 platform enablement on the generic board config

The ios-16.5 kernel is built for the generic `BCM2837` machine config
(`profiles/ios-16.5.conf`), whose platform files already carry generic
support (`osfmk/arm64/gic_v3_irq.c` GICv2 path, `psci_smp.c`, architected
timer). What that config does **not** compile is the Samsung UART driver
in `pexpert/arm/pe_serial.c` (`APPLE_UART`): `apple_uart_regs.h` is only
included via `apple_arm64_common.h`, which `BCM2837.h` never pulls in.
On a Samsung board a `uart0` node would therefore be claimed by the
PL011 (`VMAPPLE_UART`) probe — wrong register layout for an Exynos UART.

This patch (applied by `tools/make-kernel.sh`, like `display-handoff`):

- includes `<pexpert/arm/apple_uart_regs.h>` in `BCM2837.h`'s
  non-assembler section, which defines `APPLE_UART`;
- in `pe_serial.c`'s `uart0` probe, leaves a node whose compatible is
  `uart-1,samsung` to the Samsung driver instead of registering PL011.

The Samsung driver then registers only when the ADT has a node named
`uart0` with compatible `uart-1,samsung` and `enable-legacy-serial`
(`tools/ios27/mkadt_zeroflte.py` emits exactly that for UART1 at
`0x14C20000`). Other generic boards (QEMU virt PL011, crosvm ns16550a,
Raspberry Pi mini-UART) keep their existing console: none of them
presents that compatible.

Not covered here (separate pieces, see `docs/galaxy-s6/plan.md`):
GICv2 routing for device interrupts beyond the timer (the `gic_v3_irq`
SPI attach path is the vehicle), Samsung clock/reset for the UART
clock gate, and any 7420-specific `board_config` values.
