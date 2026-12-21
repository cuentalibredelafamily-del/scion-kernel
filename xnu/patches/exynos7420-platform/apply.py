"""Enable the Samsung UART (APPLE_UART) on the generic BCM2837 board config.

Two guarded edits, applied by tools/make-kernel.sh next to display-handoff:

1. BCM2837.h: include <pexpert/arm/apple_uart_regs.h> (which defines
   APPLE_UART) in the non-assembler section. Without it pe_serial.c's
   Samsung UART (ucon/ulcon/ufcon layout, compatible "uart-1,samsung")
   is compiled out on every generic board, and a Samsung UART node named
   uart0 would be claimed by the PL011 (VMAPPLE_UART) driver instead.
2. pe_serial.c: in the VMAPPLE_UART uart0 probe, do not claim the node
   as PL011 when its compatible is "uart-1,samsung"; the APPLE_UART
   block below registers the Samsung driver for it (given
   enable-legacy-serial in the ADT, see tools/ios27/mkadt_zeroflte.py).

Boards without a "uart-1,samsung" uart0 (QEMU virt PL011, ns16550a
crosvm, Raspberry Pi mini-UART) are unaffected: the include only adds
register types and a driver that registers for its own compatible.
"""

from pathlib import Path
import sys

BOARD_MARKER = "HAKIOS_EXYNOS7420_PLATFORM"
SERIAL_MARKER = 'uart-1,samsung": the Samsung UART below'

BOARD_ANCHOR = "#define VMAPPLE_UART"
BOARD_ADD = (
    "\n/* HAKIOS_EXYNOS7420_PLATFORM: Samsung UART layout (APPLE_UART). "
    "pe_serial.c\n"
    " * registers it only for a DT node named uart0 with compatible "
    '"uart-1,samsung"\n'
    " * (tools/ios27/mkadt_zeroflte.py). */\n"
    "#include <pexpert/arm/apple_uart_regs.h>\n"
)

SERIAL_ANCHOR = (
    '\t\t} else {\n'
    '\t\t\tvmapple_uart0_base_vaddr = ml_io_map(soc_base + *reg_prop, *(reg_prop + 1));\n'
    '\t\t}\n'
)
SERIAL_REPLACEMENT = (
    '\t\t} else if (uart_compat == NULL || strcmp(uart_compat, "uart-1,samsung") != 0) {\n'
    '\t\t\tvmapple_uart0_base_vaddr = ml_io_map(soc_base + *reg_prop, *(reg_prop + 1));\n'
    '\t\t}\n'
    '\t\t/* else "uart-1,samsung": the Samsung UART below (APPLE_UART) owns uart0. */\n'
)


def patch_board_config(root: Path) -> None:
    source = root / "pexpert/pexpert/arm64/BCM2837.h"
    if not source.is_file():
        raise SystemExit(f"missing board config: {source}")
    content = source.read_text()
    if BOARD_MARKER in content:
        return
    lines = content.splitlines(keepends=True)
    hits = [i for i, line in enumerate(lines) if line.startswith(BOARD_ANCHOR)]
    if len(hits) != 1:
        raise SystemExit("BCM2837.h VMAPPLE_UART anchor not found uniquely; refusing a blind patch")
    lines[hits[0]:hits[0] + 1] = [lines[hits[0]].rstrip("\n") + "\n" + BOARD_ADD]
    source.write_text("".join(lines))


def patch_serial(root: Path) -> None:
    source = root / "pexpert/arm/pe_serial.c"
    if not source.is_file():
        raise SystemExit(f"missing serial driver: {source}")
    content = source.read_text()
    if SERIAL_MARKER in content:
        return
    if content.count(SERIAL_ANCHOR) != 1:
        raise SystemExit("pe_serial.c uart0 probe anchor not found uniquely; refusing a blind patch")
    source.write_text(content.replace(SERIAL_ANCHOR, SERIAL_REPLACEMENT))


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: apply.py XNU_SOURCE_ROOT", file=sys.stderr)
        return 2
    root = Path(sys.argv[1]).resolve()
    patch_board_config(root)
    patch_serial(root)
    print("HAKIOS_EXYNOS7420_PLATFORM: Samsung UART (APPLE_UART) enabled for uart-1,samsung")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
