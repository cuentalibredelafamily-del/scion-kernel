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

# 7420 DRAM starts at 0x40000000 (DT /memory). Use a conservative 2 GiB window
# below the video reserved-memory (0xE2A00000) so the payload never overlaps
# the framebuffer carveout. (real RAM extends higher but has reserved holes.)
PHYS_BASE = 0x40000000  # /* L */ 7420 DT memory base
MEM_SIZE  = 0x80000000  # /* guess: 2 GiB conservative window below video reserved */

SOC_BASE = 0x10000000   # /* L */ Exynos convention (arm-io ranges base)
# GIC-400 (GICv2), exynos7420.dtsi interrupt-controller@11001000. /* L */
GICD_BASE, GICD_SIZE = 0x11001000, 0x1000
GICC_BASE, GICC_SIZE = 0x11002000, 0x1000

# S-Boot/UniLoader framebuffer (probe v2 verified on SM-G920F). /* L */
FB_BASE, FB_SIZE = 0xE2A00000, 0xE400000
FB_WIDTH, FB_HEIGHT, FB_STRIDE = 1440, 2560, 5760

# ARM generic timer frequency (exynos7420.dtsi timer clock-frequency). /* L */
TIMEBASE = 24000000

BOOT_MANIFEST_HASH = hashlib.sha384(b'zeroflte boot manifest').digest()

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
            ('state', mkadt.cstr('running' if i == 0 else 'wait')),
            ('timebase-frequency', mkadt.u32(TIMEBASE)),
        ]))
    cpus = mkadt.node('cpus', [ph(), ('#address-cells', mkadt.u32(1)),
                                ('#size-cells', mkadt.u32(0))], cpu_nodes)

    gic = mkadt.node('gic', [
        ph(),
        ('compatible', mkadt.cstr('arm,cortex-a15-gic')),  # GIC-400 / GICv2 /* L */
        ('interrupt-controller', b''),
        ('reg', mkadt.u64(GICD_BASE - SOC_BASE, GICD_SIZE, GICC_BASE - SOC_BASE, GICC_SIZE)),
    ])
    arm_io = mkadt.node('arm-io', [
        ph(),
        ('device_type', mkadt.cstr('exynos7420-io')),
        ('compatible', mkadt.cstr('exynos7420-io') + mkadt.cstr('arm-io')),
        ('#address-cells', mkadt.u32(2)),
        ('#size-cells', mkadt.u32(2)),
        ('ranges', mkadt.u64(0, SOC_BASE, 0, SOC_BASE, 0, 0xE0000000)),
    ], [gic,
        mkadt.node('wdt', [ph(), ('no-pmu', mkadt.u32(1))])])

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
    ], [chosen, defaults, cpus, arm_io, fbcon] + product)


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
