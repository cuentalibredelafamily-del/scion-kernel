#!/bin/sh
# Build the zeroflte stage-0 handoff probe: out/probe.Image, a raw arm64 Image
# (position independent, header fields filled in by pack-boot.py). Ported from
# ../build.sh (starlte). No packaging or flashing here.
# Any bare-metal or Linux aarch64 GCC works, e.g. CROSS=aarch64-linux-gnu- sh build.sh
set -eu
cd "$(dirname "$0")"
: "${CROSS:=}"   # native gcc in the aarch64 VM; set aarch64-linux-gnu- elsewhere
mkdir -p out
CFLAGS="-c -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pic -fno-pie -nostdlib -fno-asynchronous-unwind-tables -fno-jump-tables -fno-tree-switch-conversion -fno-tree-loop-distribute-patterns -mgeneral-regs-only -mstrict-align -mcpu=cortex-a53 -Wall -Wextra -Werror -I.."

objs=""
for src in probe.S probe.c fbtext.c ../fdt.c; do
    obj="out/probe_$(echo "$src" | tr . _ | tr / _).o"
    "${CROSS}gcc" $CFLAGS "$src" -o "$obj"
    objs="$objs $obj"
done
"${CROSS}ld" -static -T ../image.ld --build-id=none --no-warn-rwx-segments $objs -o "out/probe.elf"
# A raw Image must be position independent: no absolute relocations.
if "${CROSS}readelf" -r $objs | grep -q 'ABS64'; then
    echo "probe: absolute relocation found" >&2
    exit 1
fi
"${CROSS}objcopy" -O binary "out/probe.elf" "out/probe.Image"
end=$("${CROSS}nm" "out/probe.elf" | awk '$3 == "_image_end" { print $1 }')
python3 - "out/probe.Image" "$end" <<'PY'
import sys
from pathlib import Path
p = Path(sys.argv[1]).read_bytes()
assert p[56:60] == b'ARMd', 'missing arm64 Image magic'
# The payload appends at the 4 KiB-padded end, which must be _image_end.
assert (len(p) + 4095) // 4096 * 4096 == int(sys.argv[2], 16), '_image_end mismatch'
print(f'{sys.argv[1]}: {len(p)} bytes; arm64 Image header OK')
PY

# --- minimal XNU loader (SWEETXNU v1 payload -> boot_args -> jump) ---
objs=""
for src in loader.S loader.c fbtext.c ../fdt.c; do
    obj="out/loader_$(echo "$src" | tr . _ | tr / _).o"
    "${CROSS}gcc" $CFLAGS "$src" -o "$obj"
    objs="$objs $obj"
done
"${CROSS}ld" -static -T ../image.ld --build-id=none --no-warn-rwx-segments $objs -o "out/loader.elf"
if "${CROSS}readelf" -r $objs | grep -q 'ABS64'; then
    echo "loader: absolute relocation found" >&2
    exit 1
fi
"${CROSS}objcopy" -O binary "out/loader.elf" "out/loader.Image"
end=$("${CROSS}nm" "out/loader.elf" | awk '$3 == "_image_end" { print $1 }')
python3 - "out/loader.Image" "$end" <<'PY'
import sys
from pathlib import Path
p = Path(sys.argv[1]).read_bytes()
assert p[56:60] == b'ARMd', 'missing arm64 Image magic'
assert (len(p) + 4095) // 4096 * 4096 == int(sys.argv[2], 16), '_image_end mismatch'
print(f'{sys.argv[1]}: {len(p)} bytes; arm64 Image header OK')
PY
