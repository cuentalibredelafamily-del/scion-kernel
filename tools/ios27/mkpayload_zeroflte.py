#!/usr/bin/env python3
"""Pack a zeroflte SWEETXNU payload (kernel Mach-O + zeroflte ADT).

Usage:
  mkpayload_zeroflte.py KERNEL OUT [--cmdline "..."] [--cpus N] [--adt-out PATH]
                                  [--ramdisk IMAGE]
                                  [--template BOOTIMG --loader-image IMAGE
                                   --out-image RECOVERY-OUT]

Builds a minimal zeroflte ADT (mkadt_zeroflte.py) and packs it with the
kernel using the SWEETXNU v1 format (herolte/mkpayload.py). With
--template/--loader-image/--out-image it also packs the payload onto the
S-Boot loader image into a flashable zeroflte RECOVERY image (the same
pack-boot.py --append step, run for you). Host-side only: nothing here
touches the phone.
"""
import argparse, os, subprocess, sys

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
    ap.add_argument('--ramdisk', help='root image appended as a segment (boot with rd=md0)')
    ap.add_argument('--template', help='boot image template for --out-image (e.g. the backed-up RECOVERY)')
    ap.add_argument('--loader-image', help='loader.Image to append the payload to')
    ap.add_argument('--out-image', help='also pack a flashable RECOVERY image here')
    a = ap.parse_args()
    if bool(a.template) != bool(a.out_image) or bool(a.loader_image) != bool(a.out_image):
        ap.error('--template, --loader-image and --out-image go together')

    # ml_parse_cpu_topology() honours cpus=N: keep it in step with the ADT's
    # cpu count unless the caller spelled out a full command line.
    cmdline = a.cmdline if a.cmdline is not None else \
        f'debug=0x8 serial=3 keepsyms=1 -v cpus={a.cpus}' + (' rd=md0' if a.ramdisk else '')

    root = mkadt_zeroflte.build(ncpus=a.cpus)
    adt_blob = adt.serialize(root)
    adt_path = a.adt_out or (a.out + '.adt')
    open(adt_path, 'wb').write(adt_blob)
    print(f'adt: {adt_path} ({len(adt_blob)} bytes, cpus={a.cpus})')

    blob, info = mkpayload.build(a.kernel, adt_path, cmdline, ramdisk_path=a.ramdisk)
    open(a.out, 'wb').write(blob)
    for k, v in info.items():
        if k != 'segs':
            print(f'{k}: {v}')
    for s in info['segs']:
        print('  ', *s)
    print(f'payload: {a.out} ({len(blob)} bytes)')

    if a.out_image:
        pack = os.path.join(HERE, '..', '..', 'xnuloader', 'sboot', 'zeroflte', 'pack-boot.py')
        subprocess.run([sys.executable, pack, 'pack', a.template, a.loader_image,
                        a.out_image, '--append', a.out], check=True)


if __name__ == '__main__':
    main()
