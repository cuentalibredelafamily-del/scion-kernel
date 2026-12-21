#!/usr/bin/env python3
"""Pack a zeroflte SWEETXNU payload (kernel Mach-O + zeroflte ADT).

Usage:
  mkpayload_zeroflte.py KERNEL OUT [--cmdline "..."] [--cpus N] [--adt-out PATH]

Builds a minimal zeroflte ADT (mkadt_zeroflte.py) and packs it with the
kernel using the SWEETXNU v1 format (herolte/mkpayload.py). The resulting
payload can be appended to the zeroflte S-Boot loader image (loader.Image)
and booted via the physical Recovery combo.
"""
import argparse, os, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, 'herolte'))
sys.path.insert(0, HERE)
import mkpayload  # noqa: E402
import mkadt_zeroflte  # noqa: E402
import adt  # noqa: E402


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('kernel', help='hakios-kernel-zeroflte Mach-O')
    ap.add_argument('out', help='output SWEETXNU payload')
    ap.add_argument('--cmdline', default=None,
                    help='boot-args (default derived: debug/serial/keepsyms/-v plus cpus=N)')
    ap.add_argument('--cpus', type=int, default=1)
    ap.add_argument('--adt-out', help='also write the ADT blob here')
    a = ap.parse_args()

    # ml_parse_cpu_topology() honours cpus=N: keep it in step with the ADT's
    # cpu count unless the caller spelled out a full command line.
    cmdline = a.cmdline if a.cmdline is not None else \
        f'debug=0x8 serial=3 keepsyms=1 -v cpus={a.cpus}'

    root = mkadt_zeroflte.build(ncpus=a.cpus)
    adt_blob = adt.serialize(root)
    adt_path = a.adt_out or (a.out + '.adt')
    open(adt_path, 'wb').write(adt_blob)
    print(f'adt: {adt_path} ({len(adt_blob)} bytes, cpus={a.cpus})')

    blob, info = mkpayload.build(a.kernel, adt_path, cmdline)
    open(a.out, 'wb').write(blob)
    for k, v in info.items():
        if k != 'segs':
            print(f'{k}: {v}')
    for s in info['segs']:
        print('  ', *s)
    print(f'payload: {a.out} ({len(blob)} bytes)')


if __name__ == '__main__':
    main()
