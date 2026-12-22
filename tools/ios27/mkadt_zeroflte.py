#!/usr/bin/env python3
"""Build a minimal Apple Device Tree for zeroflte (SM-G920F, Exynos 7420).

Bring-up ADT only: enough for XNU to take the entry, read dram-base/size and
the boot-args, and know the CPU topology/framebuffer. It is NOT a complete
iOS device tree. Values come from the 7420 DT (exynos7420.dtsi) and the
probe-verified S-Boot state where noted; uncertain fields are marked guess.

Usage:  mkadt_zeroflte.py OUT.adt [--dump] [--cpus N]
"""
import hashlib, os, struct, sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), 'herolte'))
import adt  # noqa: E402
import mkadt  # herolte builder helpers

# 7420 DRAM starts at 0x40000000 (DT /memory). The kernel window starts
# 64 MiB above it, not at the base: S-Boot loads our loader image at
# DRAM base + text_offset (0x40205000, photographed on the phone), and a
# window starting at 0x40000000 contains the running loader -- the
# loader's overlap check refused exactly that (2026-12-21). The window
# ends at PRAM_BASE below, well under the video carveout (0xE2A00000);
# real RAM extends higher but has reserved holes.
PHYS_BASE = 0x44000000  # /* L */ 64 MiB above the 7420 DT memory base
MEM_SIZE  = 0x7C000000  # window ..0xC0000000 (PRAM_BASE); /* guess: conservative */

SOC_BASE = 0x10000000   # /* L */ Exynos convention (arm-io ranges base)
# GIC-400 (GICv2), exynos7420.dtsi interrupt-controller@11001000. /* L */
GICD_BASE, GICD_SIZE = 0x11001000, 0x1000
GICC_BASE, GICC_SIZE = 0x11002000, 0x1000

# S-Boot/UniLoader framebuffer (probe v2 verified on SM-G920F). /* L */
FB_BASE, FB_SIZE = 0xE2A00000, 0xE400000
FB_WIDTH, FB_HEIGHT, FB_STRIDE = 1440, 2560, 5760

# /pram panic-log region: just above the payload DRAM window, still plain
# RAM (real DRAM runs to 0xFE800000; the video carve starts at 0xE2A00000),
# so neither the kernel allocator (dram-base..dram-size) nor the S-Boot
# framebuffer ever touches it. pe_init.c maps it only when /pram and
# chosen/embedded-panic-log-size are both present.
PRAM_BASE = PHYS_BASE + MEM_SIZE  # 0xC0000000, first PA above the window
PRAM_SIZE = 0x100000
PANIC_LOG_SIZE = 0x80000

# Samsung UART1 (serial_1 in exynos7420.dtsi, the debug console the board
# DTS enables). Its physical address; the arm-io reg is relative to SOC_BASE.
UART1_PA, UART1_SIZE = 0x14C20000, 0x100  # /* L */ exynos7420.dtsi serial_1
UART1_IRQ = 456  # /* L */ exynos7420.dtsi serial_1 interrupts <0 456 0> (not emitted: polled console)

# ARM generic timer frequency (exynos7420.dtsi timer clock-frequency). /* L */
TIMEBASE = 24000000

# UART source clock (sclk_uart1) for apple_uart_set_baud_rate(), which reads
# cpu0's fixed-frequency. serial_1's DT node carries no frequency; the
# nearest sourced values on this SoC are serial_0's 200 MHz (same clock
# family, exynos7420.dtsi) and serial_4's 117 MHz.
UART_SCLK = 200000000  # /* guess: 200 MHz as serial_0; baud unverified on hardware */

BOOT_MANIFEST_HASH = hashlib.sha384(b'zeroflte boot manifest').digest()

# NVRAM proxy image: IONVRAMV3Handler's store header ('NVV3', version 1,
# system_size 0, common_size = the header). Size is our choice; the handler
# takes the bank size from /chosen.
NVRAM_BANK_SIZE = 0x2000


def nvram_v3_empty():
    # struct v3_store_header, packed, little endian (IONVRAMV3Handler.cpp):
    # name 'NVV3', size, generation, state, flags, version 1, reserved,
    # system_size, common_size. The C constant 'NVV3' is 0x4E565633 (N most
    # significant), and common_size counts the header itself (24 bytes).
    hdr = struct.pack('<IIIBBBBII', 0x4E565633, NVRAM_BANK_SIZE, 1, 0, 0, 1, 0, 0, 24)
    return hdr + bytes(NVRAM_BANK_SIZE - len(hdr))

# CPU topology from exynos7420.dtsi. /* L */
# cpu@100-103: Cortex-A53, MPIDR aff1=1 aff0=0-3 (regs 0x100..0x103)
# cpu@0-3:     Cortex-A57, MPIDR aff1=0 aff0=0-3 (regs 0x0..0x3)
# Probe v2 observed Cortex-A53 (MIDR part D03) as the running CPU.
CPUS = [
    # (name, compatible, reg_mpidr, cluster_id)
    ('cpu0', 'arm,cortex-a53', 0x100, 1),
    ('cpu1', 'arm,cortex-a53', 0x101, 1),
    ('cpu2', 'arm,cortex-a53', 0x102, 1),
    ('cpu3', 'arm,cortex-a53', 0x103, 1),
    ('cpu4', 'arm,cortex-a57', 0x000, 0),
    ('cpu5', 'arm,cortex-a57', 0x001, 0),
    ('cpu6', 'arm,cortex-a57', 0x002, 0),
    ('cpu7', 'arm,cortex-a57', 0x003, 0),
]


def build(ncpus=1):
    seed = os.urandom(64)
    phandle = iter(range(1, 1000))
    ph = lambda: ('AAPL,phandle', mkadt.u32(next(phandle)))

    chosen = mkadt.node('chosen', [
        ph(),
        ('dram-base', mkadt.u64(PHYS_BASE)),
        ('dram-size', mkadt.u64(MEM_SIZE)),
        ('random-seed', seed),
        ('debug-enabled', mkadt.u32(1)),
        ('firmware-version', mkadt.cstr('zeroflte-xnu')),
        ('system-firmware-version', mkadt.cstr('zeroflte-xnu')),
        ('boot-manifest-hash', BOOT_MANIFEST_HASH),
        ('crypto-hash-method', mkadt.cstr('sha2-384')),
        ('display-scale', mkadt.u32(3)),  # /* guess: 1440x2560 @3x like large phone */
        ('effective-production-status-ap', mkadt.u32(0)),
        ('effective-security-mode-sep', mkadt.u32(1)),
        # psci_smp.c: absent means SMC anyway; spelled out so PSCI_SYSTEM_OFF
        # also works (it refuses without the property). 7420 firmware is EL3.
        ('psci-method', mkadt.cstr('smc')),
        ('embedded-panic-log-size', mkadt.u32(PANIC_LOG_SIZE)),
        # NVRAM: IODTNVRAM::initImageFormat (IONVRAM.cpp) reads these and
        # panics unless a format handler accepts the proxy image. An empty
        # V3 store (header only: 'NVV3', version 1) is valid, so no actual
        # variables exist yet; nothing persists across boots (there is no
        # NVRAM controller driver for this phone yet).
        ('nvram-bank-size', mkadt.u32(NVRAM_BANK_SIZE)),
        ('nvram-bank-count', mkadt.u32(1)),
        ('nvram-current-bank', mkadt.u32(0)),  # getNVRAMProperties() requires it too
        ('nvram-raw', mkadt.u32(0)),
        ('nvram-proxy-data', nvram_v3_empty()),
    ], [mkadt.node('memory-map', [ph(),
        # Framebuffer reservation so XNU doesn't trample the scanout.
        ('frame-buffer', struct.pack('<4Q', FB_BASE, FB_SIZE, 0, 0)),
    ]),
        mkadt.node('asmb', [ph(), ('lp-sip0', mkadt.u64(0x6f)), ('lp-sip1', mkadt.u32(1))])])

    cpu_nodes = []
    for i, (name, compat, mpidr, cluster) in enumerate(CPUS[:max(1, ncpus)]):
        cpu_nodes.append(mkadt.node(f'cpu{i}', [
            ph(),
            ('device_type', mkadt.cstr('cpu')),
            ('compatible', mkadt.cstr(compat) + mkadt.cstr('ARM,v8')),
            ('reg', mkadt.u32(mpidr)),
            ('cpu-id', mkadt.u32(i)),
            ('cluster-id', mkadt.u32(cluster)),
            ('cluster-type', mkadt.u32(0)),  # CLUSTER_TYPE_SMP, as herolte
            ('state', mkadt.cstr('running' if i == 0 else 'stopped')),
            ('timebase-frequency', mkadt.u32(TIMEBASE)),
            # pe_identify_machine(): fixed-frequency feeds the Samsung UART
            # baud divisor (apple_uart_set_baud_rate). clock-frequency is
            # the per-cluster max from the plan's hardware section.
            ('fixed-frequency', mkadt.u32(UART_SCLK)),
            ('peripheral-frequency', mkadt.u32(TIMEBASE)),
            ('clock-frequency', mkadt.u32(1500000000 if compat == 'arm,cortex-a53' else 2100000000)),
        ]))
    cpus = mkadt.node('cpus', [ph(), ('#address-cells', mkadt.u32(1)),
                                ('#size-cells', mkadt.u32(0))], cpu_nodes)

    # gic_v3_irq.c (generic GICv2 path): the node's compatible must be
    # exactly "arm,gic-400" (single string) or it takes the GICv3 path and
    # looks for redistributors this SoC does not have.
    gic = mkadt.node('gic', [
        ph(),
        ('compatible', mkadt.cstr('arm,gic-400')),  # GIC-400 / GICv2 /* L */
        ('interrupt-controller', b''),
        ('virtual-timer-intid', mkadt.u32(27)),  # informational; kernel hardcodes INTID 27
        ('reg', mkadt.u64(GICD_BASE - SOC_BASE, GICD_SIZE, GICC_BASE - SOC_BASE, GICC_SIZE)),
    ])
    # pe_serial.c (APPLE_UART path, enabled by the exynos7420-platform
    # patch): a node named uart0 whose compatible is exactly
    # "uart-1,samsung", with enable-legacy-serial, is the Samsung UART
    # driver. No 'interrupts' property: polled console (the IRQ shim is
    # not wired for this board yet).
    uart0 = mkadt.node('uart0', [
        ph(),
        ('compatible', mkadt.cstr('uart-1,samsung')),
        ('reg', mkadt.u64(UART1_PA - SOC_BASE, UART1_SIZE)),
        ('enable-legacy-serial', mkadt.u32(1)),
    ])
    arm_io = mkadt.node('arm-io', [
        ph(),
        ('device_type', mkadt.cstr('exynos7420-io')),
        ('compatible', mkadt.cstr('exynos7420-io') + mkadt.cstr('arm-io')),
        ('#address-cells', mkadt.u32(2)),
        ('#size-cells', mkadt.u32(2)),
        # Three u64s, the herolte convention: pe_arm_get_soc_base_phys()
        # reads ranges[1] as the SoC base every child reg is relative to.
        ('ranges', mkadt.u64(0, SOC_BASE, 0x100000000 - SOC_BASE)),
    ], [gic, uart0,
        mkadt.node('wdt', [ph(), ('no-pmu', mkadt.u32(1))])])

    pram = mkadt.node('pram', [
        ph(),
        ('reg', mkadt.u64(PRAM_BASE, PRAM_SIZE)),
    ])

    # /options: IODTNVRAM wraps this node (IOPlatformExpertDevice::createNVRAM)
    # and IOPlatformExpert::processTopLevel asserts gIOOptionsEntry != NULL.
    # An empty NVRAM node is enough to exist; its variables come from boots
    # that write them. (On the S9's ios-27 base the code path differs, which
    # is why its ADT has none.)
    options = mkadt.node('options', [ph()])

    fbcon = mkadt.node('sweet-fbcon', [
        ph(),
        ('reg', mkadt.u64(FB_BASE, FB_SIZE)),
        ('width', mkadt.u32(FB_WIDTH)),
        ('height', mkadt.u32(FB_HEIGHT)),
        ('stride', mkadt.u32(FB_STRIDE)),
    ])

    defaults = mkadt.node('defaults', [ph(), ('no-effaceable-storage', mkadt.u32(1))])
    product = [mkadt.node('product', [ph()])]  # no D22AP donor; bring-up only

    return mkadt.node('device-tree', [
        ph(),
        ('compatible', mkadt.cstr('zeroflte') + mkadt.cstr('samsung,exynos7420') + mkadt.cstr('AppleARM')),
        ('model', mkadt.cstr('SM-G920F')),
        ('target-type', mkadt.cstr('zeroflte')),
        ('manufacturer', mkadt.cstr('Samsung')),
        ('#address-cells', mkadt.u32(2)),
        ('#size-cells', mkadt.u32(2)),
    ], [chosen, defaults, cpus, arm_io, fbcon, pram, options] + product)


if __name__ == '__main__':
    ncpus = 1
    args = sys.argv[1:]
    if '--cpus' in args:
        i = args.index('--cpus')
        ncpus = int(args[i + 1]); args = args[:i] + args[i+2:]
    root = build(ncpus=ncpus)
    blob = adt.serialize(root)
    out = args[0] if args else 'zeroflte.adt'
    open(out, 'wb').write(blob)
    if '--dump' in args:
        adt.dump(adt.parse(blob)[0])
    print(f'{out}: {len(blob)} bytes, cpus={ncpus}', file=sys.stderr)
