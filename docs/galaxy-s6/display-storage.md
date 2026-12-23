# Galaxy S6 steps 2-3: display and storage, in code (not yet on a phone)

Status: written against Samsung's Exynos 7420 kernel and device trees, gated and
refusing safely when the boot state is not what it expects. Nothing here has run
on an SM-G920F: there is no bootable zeroflte image yet (steps 0-1 built the
SoC layer only), and the local checks that need a C compiler or the XNU fork
checkout could not run in this environment (see "Checks" below).

## Step 2: screen

Two new drivers, both `default n` in `drivers/display/conf`, built only by the
7420 fragment (`socs/exynos7420/configs/exynos7420.config`):

- `drivers/display/dpu/hakios.exynos7420_decon.c` (`CONFIG_HAKIOS_EXYNOS7420_DPU`):
  the scan-out API the display service calls (`hakios_scanout_*`), for DECON0
  with its VPP blocks (the 7420 has no DPP/IDMA). The probe reads the DECON and
  the window the boot loader left on, logs every window's channel, buffer and
  OSD, and only proceeds if one window reads the boot framebuffer at the given
  size in MIPI command mode with the HW trigger on.
  - `fb_flip=1`: flips between three buffers of the panel's 1440x2560 (in the
    DT's video region, after the boot framebuffer), masking the HW trigger and
    protecting the window while the address changes, then the standalone
    shadow update (DECON_UPDATE).
  - `fb_dpp=1`: moves the window to the VG0 VPP (or reuses the boot window's
    VPP), scaled to the panel with Catmull-Rom taps computed here, the size,
    ratio, QoS, gating and alpha writes Samsung's VPP driver makes; registers
    are read back, and the boot setup is restored on any error.
  - Not done: `fb_psr` (left at the boot loader's trigger auto-mask) and
    `fb_planes` (always refused: layers are blended on the processor).
    DECON_CFRMID is returned as the refresh count and logged with
    DECON_RRFRMID at the probe: which one counts frames is not established
    from the sources and is for the phone's log to show.
- `drivers/display/panel/hakios.s6e3ha0.c` (`CONFIG_HAKIOS_S6E3HA0`): the panel
  on the 7420's DSIM0 (different registers from the S9's: PKTHDR 0x3C, PAYLOAD
  0x40, RXFIFO 0x44, INTSRC bits 28/29/18). With `panel=1` it reads the panel
  ID and MTP (44 bytes at C8) under the F0 key, decides HA2 vs HA0 from the ID
  as Samsung's driver does (`lcdtype` masked), and registers the brightness:
  the level's AID packet (B2) behind the F0/FC keys with both takes (F7 03,
  F7 00), from `hakios.s6e3ha0_aid.h` (br_tbl and the RC/RE rows, generated
  from Samsung's tables; see that file).
  - Not done: the gamma worked out from the MTP (Samsung's dimming core) —
    brightness here is the AID alone over the boot loader's gamma, so the
    light moves from the boot level down. ELVSS (B6) and VINT (F4) supplies,
    ACL, TSET and HBM are not touched. On an S6E3HA0 nothing is sent:
    Samsung's dynamic driver sets no brightness on that panel either.
  - `panel_sleep=1` maps iOS screen off/on to display off/sleep-in and
    sleep-out/display-on (the bare sequences of Samsung's exit/display-on);
    the halt blank uses the same exit. The entry points keep the
    `hakios_s6e3ha8_*` names the common callers use.
  - Boot args are the existing ones: `panel`, `panel_brightness`,
    `panel_write` (0 = read-only diagnostics), `panel_sleep`,
    `panel_gamma_log` (also reads CA and B2). No new names.

Discrepancy reported, not chosen silently: the DT node is named
`s6e3ha0_wqhd` with `type_of_ddi=<0>`, but Samsung's driver decides HA0 vs HA2
from the panel ID passed as `lcdtype=` by its boot loader. This driver reads
the ID itself and logs which panel it found; until a phone answers, which of
the two a given SM-G920F carries (both were shipped) stays open.

## Step 3: storage

UFS is now a built block for this SoC (`tools/soc-check.py --status`:
`exynos7420 built: ufs`), with an `exynos7420` entry in `hakios.ufshc.c`'s
`hc_socs` table:

- Same controller and vendor registers as the 9810's (HCI 0x15570000, vendor
  0x15570100), 32-bit DMA, UTRLCLR clears with ones, PRDT entry sizes 12 and
  the nexus type as `exynos_adopt` checks. The 7420's BSP sets no PRDT byte
  granularity, so descriptor offsets are in dwords; the protector's data
  unit is 4096 (FMP_BLK_SIZE in its tree). The PRDT entry size (128, type 3
  as on the S9) is not sourced for this phone: own mode's layout read proves
  or refuses it before anything carrying data, as on the S9.
- No IO-coherency word: the 7420 BSP sets none (searched ufs-exynos.c), so
  the header's coherency address and bits are the guessed zeros the checker
  allows (`/* guess: ... */`), and `exynos_look` skips the read instead of
  peeking address 0. This driver cleans/invalidates either way, as documented.
- The blocks beside differ in size: UniPro is 0x200 bytes and the PMA 0x240
  (DT), not the 9810's 0x8000/0x800. The new `unipro_size`/`pma_size` table
  fields gate those reads so nothing is read past the smaller blocks; lane 1
  of the PMA is past 0x240 and is reported, not read.
- Own mode's memory is `video_ext` (0xF0E00000, 6 MB), the reserved-memory
  region beside the display's video region, one request at a time
  (`default_slots=1`) until the phone says more are safe.

Not wired up: `ufs=3` also needs the loader's block service and the
`ufs_native_soc=exynos7420` run needs a loader that leaves the controller up
and a descriptor list to adopt (step 1-2 of own mode reads and refuses
otherwise). The persistent-`/var` boot args (`system_apfs=ufs_SYSTEM`,
`var_hfs=ufs_USERDATA_data`, `ufs_write=1`) are existing symbols, not yet set
by any zeroflte defconfig: there is no `devices/zeroflte` layer yet, and no
image is bootable from TWRP/S-Boot.

## Fase 0: the real phone, read-only (2026-12-19)

SM-G920F (`zerofltexx`) over adb root, booted Android 11 on a custom
3.10.108 kernel (`Hyper-Perf-flx`), not TWRP. Read-only dumps of the live
device tree, `/proc/iomem`, framebuffer and by-name partitions:

- Confirmed against `socs/exynos7420`: DECON0 `0x13930000` (0x10000), DSIM0
  `0x13900000`, the four VPP blocks at `0x13E02000`-`0x13E05000` with their
  SYSMMUs at `0x13E20000`/`0x13E30000`, UFS HCI/VS/UniPro/protector/PMA/PMU
  exactly as the header has them. Live DT: `ip_ver=2`, `max_win=7`,
  `psr_mode=2` (MIPI command), `trig_mode=0` (HW), `dsi_mode=0`, 4 lanes.
  Reserved-memory: video `0xE2A00000+0xE400000`, video_ext
  `0xF0E00000+0x600000`, mfc_fw `0xE2800000+0x200000`, iram_vector
  `0xF2A00000+0x200000`, sss_debug `0xF2C00000+0x100000` — all as the sources
  say. RAM is `0x40000000`-`0xFE800000` in 512 MB chunks (the top 24 MB is
  not RAM: TrustZone/firmware). Android's fb0: 1440x2560, stride 5760.
- **The plan's partition indices are wrong for this phone's GPT** (the plan
  copied the generic Samsung table). Live by-name map (authoritative):
  BOTA0 sda1, BOTA1 sda2, EFS sda3, PARAM sda4, BOOT sda5 (28 MiB),
  RECOVERY sda6 (34 MiB), RADIO sda8, PERSISTENT sda11, VENDOR sda17,
  SYSTEM sda15 (~8.9 GiB), USERDATA sda19 (~21.9 GiB); the UFS is 32 GB.
- This Android kernel has no `/dev/mem` (CONFIG_DEVKMEM off): MMIO register
  reads from Android are impossible, so register-level evidence comes from
  our own kernel's probe logs later. It also exposes no kexec sysctls.
- Re-checked inside the phone's TWRP (3.3.1-0, kernel
  3.10.61-twrp-zeroflte-eur-1.7 of 2016): also no `/dev/mem`, no kexec
  sysctls or binary. So the first entry is not kexec from either system: it
  is an `ANDROID!` boot image in RECOVERY (what the current recovery
  partition already is: page 2048, kernel 17 MiB at `0x10008000`, ramdisk
  at `0x11000000`, tags at `0x10f00000`), loaded by S-Boot with a small
  loader stub as the kernel entry handing our XNU its payload — the
  `xnuloader/sboot` shape, to be written for this phone.
- The current RECOVERY (sda6, 34 MiB) was backed up read-only before
  anything else: exact-size copy kept off-repo, sha256
  `95f9770ef063fd144b4c1464695ab78934a3d446d39194d84e36d45c1dd99bd5`.
  (Over `adb exec-out` this old adbd mixes dd's stderr into the stream;
  `dd` to a file on the phone plus `adb pull` is exact.) EFS (sda3, 20 MiB,
  sha256 `c1542b47...`) and PARAM (sda4, 8 MiB, sha256 `f2e338b5...`) were
  backed up the same way, also kept off-repo.

## Fase 2: the stage-0 probe image (built, not yet flashed)

`xnuloader/sboot/zeroflte/` is a port of `../probe.{S,c}` + `fbtext`:
MMU off, FDT from S-Boot in x0, text on the firmware framebuffer
(`0xE2A00000`, 1440x2560, DECON `0x13930000` trigger `0x6B0 = 0x2058`, all
uniLoader `board-zeroflte.c`), the handoff registers and initrd range
printed, a 45 s countdown, then a halt (no PMU download reboot is wired
for the 7420). `pack-boot.py` (from `tools/ios27/starlte-pack-boot.py`,
re-based on the backed-up RECOVERY as template: page 2048, DTBH kept)
packs it into a recovery image host-side. CI compiles `probe.Image` into
the `xnu-kernel` artifact (run 50530998162, success); packed locally the
image is 1,474,560 bytes, sha256
`4349791c67610ced39f8695f09d971ee384adb9c27958b42ca1b7cf3e559ddd8`.
**Flashed once, with the owner's go, and restored.** First light achieved:
S-Boot loaded the probe image from RECOVERY and the panel showed teal with
`ZEROFLTE XNU PROBE 1` and the handoff numbers (the framebuffer address and
DECON trigger above are right on this unit). Two lessons, both now design
requirements for the real loader:

- **The boot-mode loop (mechanism corrected 2026-12-21):** `adb reboot
  recovery` looped the bare probe. This phone's GPT has no `misc`
  partition (live by-name list, 2026-12-21): Android asks for recovery
  through the PMU INFORM registers instead — `sec_reboot.c` in Samsung's
  kernel writes INFORM2 `0x12345678` and INFORM3 `0x12345670 |
  REBOOT_MODE_RECOVERY` (4), and S-Boot re-reads INFORM3 on every reset.
  TWRP's kernel clears it on boot; the bare probe did not, so every reset
  re-entered the probe (the Download key combo, whose scan window is a
  fraction of a second after the PMU reset, was the only exit). The fix
  needs no storage: the loader rewrites INFORM3 to the normal-boot value
  at entry, consuming the request, so any later reset boots the system.
  Recovery then was by Download Mode + Odin with the backed-up image
  (Odin wants USTAR tars and the MD5 line appended with no extra blank
  line; the first package failed both checks).
- After the restore, RECOVERY hashes byte-for-byte to the backup
  (`95f9770e...`) and the phone boots its Pixel Experience normally
  (`boot_completed=1` verified over adb).
- Probe v2 (entered by the physical Recovery combo, so no BCB is set;
  its SWRESET reboot returned straight to Android) photographed the
  S-Boot state: `VIDOUTCON0 = 0x01800000` (I80IF + LCD on), `TRIGCON`
  already `0x2058`, window 0 enabled as ARGB8888 on DMA reading
  `0xE2A00000` (exactly the boot window `hakios.exynos7420_decon.c`
  expects), `DECON_UPDATE` idle, frame-id registers both single-digit,
  the VG0 block reading all zeros (unpowered in the splash state: an
  `fb_dpp` scaler cannot be assumed until its power domain is handled),
  the empty ramdisk placed at `0x43000000` (0x1000), EL1 with MMU off,
  Cortex-A53 (MIDR part D03). Values transcribed from the owner's photo;
  only the clear digits are relied on.

## Checks

Compiled and linked in CI: the fork's `xnu-linux` workflow (run 50524343143,
success) links the default kernel, every SoC's table by `tools/soc-compile.sh`
(exynos7420 among them, so the display, panel and UFS drivers above compiled
and linked), `starlte_defconfig` and `zeroflte_defconfig`, and builds the
loader; its `xnu-kernel` artifact (kernel, `loader.efi`, payload script,
SHA256SUMS) downloads cleanly. The workflow copies the zeroflte kernel itself
into that artifact (`hakios-kernel-zeroflte`) since the run after 50524343143.
(Two pre-existing fork breaks had to be fixed to get there: `make-kernel.sh`
called trace scripts that are not in this tree, now guarded by existence; and
pushes to the fork do not start runs, so the workflow is dispatched by hand
with `gh workflow run xnu-linux.yml`.)
Locally (Windows, no C compiler): `tools/soc-check.py` (exit 0;
`exynos7420 built: ufs`, 18 built blocks), `tools/arch-check.py` (exit 0;
ufshc.c's allowance raised 3796 to 3854 in the same change, as
`docs/architecture.md` prescribes), `tools/hakios-device.py check` (exit 0),
`tools/hakios-config.py defconfig exynos7420` + `check` (exit 0),
`tools/docs-check.py`, `git diff --check`, and `tools/boot-args.py --check`
(exit 0, with `rm` on the path for its fork checkout).
`tools/drivers-check.py`'s map and conf logic was run through its own
functions (no problems): the tool itself compares paths with `/` joins and
fails on Windows before reporting, with or without a fork checkout — an
environment limit here, not a finding; CI on Linux runs it in full.
`drivers/soc/exynos/hakios.soc_runtime.c` was regenerated; its header lives
in the XNU fork and needs `tools/soc-runtime.py --fork` there.

## Minimal XNU loader (skeleton)

xnuloader/sboot/zeroflte/loader.S + loader.c (built by the same
uild.sh as out/loader.Image, packed with the same pack-boot.py) is the
minimal "real loader" step: it looks for a SWEETXNU v1 payload appended to the
boot image (or in S-Boot's initrd), validates the payload window against the
7420 DRAM/reserved map, copies segments and ADT into the payload's own DRAM
window, builds Apple oot_args (revision 2, physical addresses, video set to
the S-Boot framebuffer, command line from the payload), records a small log at
 x47fff000 (ZEROFF0L), and jumps to the kernel entry with x0 = boot_args
/ x1-x3 = 0, MMU/caches off and TPIDRRO_EL0 = 0 (S-Boot entry state).

On any error it prints the reason on screen and reboots normally via the 7420
PMU SWRESET (INFORM2/3 + SWRESET, 
egs-pmu-exynos7420.h) — no /misc BCB
write — so it is safe to enter only by the physical Recovery combo.

What it is **not** yet: no UFS/store read, no menu/USB/fastboot, no
b_dpp/panel bring-up, no warm-restart contract, and no Mach-O loader. The
built hakios-kernel-zeroflte is a Mach-O; packaging it into a SWEETXNU v1
payload (and producing a small zeroflte ADT/boot-args payload) is the next gap
before this loader can boot XNU on hardware. This is compile-checked in CI, not
hardware-tested.

To package a bootable test image (host-side only; do **not** flash without the
owner's explicit go and a fresh RECOVERY backup):

`sh
# 1) build ADT + SWEETXNU payload from the CI-built Mach-O
python3 tools/ios27/mkpayload_zeroflte.py hakios-kernel-zeroflte out/zeroflte.xnupayload --cpus 1
# 2) append payload to the loader and pack into a zeroflte RECOVERY image
python3 xnuloader/sboot/zeroflte/pack-boot.py pack \
  backups/recovery-sda6-original.img \
  xnuloader/sboot/zeroflte/out/loader.Image \
  out/recovery-zeroflte-xnu.img \
  --append out/zeroflte.xnupayload
`

mkadt_zeroflte.py is a bring-up ADT (7420 DT + probe facts; DRAM window 0x44000000..0xC0000000 (starts 64 MiB above DRAM
base; see the loader overlap note below), GICv2 0x11001000/0x11002000, 8 CPUs listed
A53-first per the DT / MIDR part D03 probe fact, S-Boot framebuffer). It is not
a complete iOS device tree; first boot target is entry+log, not userland.


## Platform enablement for the generic (ios-16.5) kernel

Written host-side; compile-checked in CI, not yet run on the phone. The
ios-16.5 kernel is built for the generic BCM2837 machine config, whose
platform layer already has the pieces a 7420 needs (GICv3 file with a
GICv2/GIC-400 path, PSCI SMP, architected timer, framebuffer console).
Three gaps were in *our* inputs rather than the fork:

- **ADT vs. the kernel's checks.** `mkadt_zeroflte.py` now emits what
  `xnu-src` fork-745c2ea772bd actually reads: the GIC node's compatible
  is exactly `arm,gic-400` (any other string takes the GICv3
  redistributor path this SoC lacks); `arm-io/ranges` is the three-u64
  herolte form (`pe_arm_get_soc_base_phys()` reads `ranges[1]`);
  `/chosen/psci-method = "smc"` (7420 EL3 firmware, and the property's
  presence is what lets `PSCI_SYSTEM_OFF` work at all); cpu nodes carry
  `cluster-type` SMP, `state` running/stopped, and the frequency
  properties `pe_identify_machine()` reads.
- **Samsung UART console.** A new repo patch,
  `xnu/patches/exynos7420-platform/` (applied by `tools/make-kernel.sh`
  beside `display-handoff`), includes `apple_uart_regs.h` in the
  BCM2837 board config so `APPLE_UART` compiles, and stops the PL011
  probe from claiming a `uart-1,samsung` uart0. The ADT gains that node
  for UART1 (`0x14C20000`, DT `serial_1`) with `enable-legacy-serial`;
  no `interrupts` property, so it stays a polled console until an IRQ
  shim exists. Its baud divisor comes from cpu0 `fixed-frequency`,
  set to 200 MHz as a marked guess (serial_0's sourced sclk frequency;
  serial_1 names none) — unverified on hardware, and the framebuffer
  console does not depend on it.
- **Panic log + loader log placement.** The ADT gains `/pram` at
  `0xC0000000` (1 MiB, `embedded-panic-log-size` 0x80000), just above
  the payload DRAM window, so `pe_init` maps a panic buffer the kernel
  allocator never reuses. The S-Boot loader's log page moved with it,
  from `0x47fff000` — inside the window, where the loader's own overlap
  check would have refused every payload — to `0xC0100000`, and the
  loader now also refuses a payload window overlapping `/pram`.
  `mkpayload_zeroflte.py` derives `cpus=N` in the default command line
  from `--cpus`, matching `ml_parse_cpu_topology()`.

First-boot expectations are unchanged in kind: entry, early console on
the retained S-Boot framebuffer, then a panic or hang at the first
hardware this bring-up does not yet drive (no rootfs in the payload).
The UART is a second evidence channel only if the board's debug port
is wired to something listening.


### First XNU jump (2026-12-21, photographed)

With the DECON trigger armed in the loader (it was missing; v4-v6 ran
invisibly behind the S-Boot splash while their fail holds expired),
the loader reached its payload check and stopped, photographed:
`PAYLOAD OVERLAPS RESERVED`, CODE `0x40000000`. S-Boot loads the
loader image at DRAM base + text_offset (`SELF 0x40205000`), inside a
payload window starting at `dram-base 0x40000000`. The window moved
up instead: `dram-base 0x44000000`, size `0x7C000000`, still ending
at `/pram` 0xC0000000 (`mkadt_zeroflte.py`; kernel and loader
unchanged, payload repacked host-side).

Next boot, photographed: `RAM BASE 0x44000000`, `MEM SIZE
0x7C000000`, `COPYING KERNEL`, `ENTRY 0x454AD510`, `BOOTARGS
0x46469000`, `JUMP TO XNU`, `JUMPING NOW` — then XNU hung with no
reset and no further screen change (adb absent indefinitely; a
forced Power+VolDown reboot returned straight to Android, the
INFORM3 consumption working as designed). So the handoff itself
(x0 = boot_args PA into `start_first_cpu`) works on hardware; the
kernel dies or spins before the framebuffer console takes the
screen. Next diagnostic step is an early-exit channel back to the
loader (the fork's `loader_stub_slot` checkpoints / early-exception
return) or the Samsung UART, to see where in `start.s`/`arm_init`
it stops. RAM-resident logs (loader page, `/pram`) cannot be read
back afterwards: neither Android nor TWRP on this phone exposes
`/dev/mem`.


### Loop escape after the first jump (2026-12-21)

After the v8 jump the phone re-entered the loader text on resets
instead of returning to Android, so the INFORM3 consumption alone
does not explain the whole loop once XNU has run (whether the EL3
firmware restores the recovery request on a PSCI reset, or held keys
kept re-triggering entry, was not isolated — the owner's Home button
also intermittently failed to register, dust-related, which defeated
several combo attempts). Escape used the proven path: Download Mode
(VolDown+Home+Power held through resets until the scan caught Home,
after cleaning the button) + Odin AP =
`recovery-zeroflte-fixed.tar.md5` (USTAR, MD5 verified host-side,
member `recovery.img` = the backed-up TWRP). TWRP booted, RECOVERY
re-verified byte-for-byte (`95f9770e...`), and the phone then
rebooted cleanly to Pixel Experience (`boot_completed=1`). The
loader-side fix for the next attempt must therefore not rely on
INFORM3 alone: the early-exit/checkpoint return to the loader (or
making the kernel's own reset path write the normal-boot INFORM3)
needs to cover a reset issued from inside XNU/EL3, not just from
the loader.


## Diagnostic return path (loader v9-v16, 2026-12-21)

The loader now has a return channel from the kernel and an automatic
way back to the system, and each piece was photographed on the phone:

- **Return stub.** The loader scans the copied kernel for the
  `XNULDRST` slot (as `xnuloader/loader.c` does), patches stub PA,
  checkpoint (`DIAG_CHECKPOINT`, 4 = before the MMU enable) and slide.
  `diag_trampoline` (loader.S) drops the MMU and tail-calls
  `zero_diag_c` with the kernel's registers (log PA/len, reason,
  ESR, ELR, FAR): it paints reason/registers plus the kernel log tail,
  holds 20 s and reboots.
- **INFORM3 is the boot-mode request, not /misc** (there is no misc
  partition on this phone): Samsung's `sec_reboot.c` writes INFORM2
  `0x12345678` + INFORM3 `0x12345670 | mode`, and S-Boot re-reads it on
  every reset. The loader consumes it at entry, and the attempt marker
  below covers firmware that restores it (photographed `INFORM3 IN
  0x12345674` on an entry the loader had already consumed).
- **Attempt marker.** `LOG_BASE+0xF00` is written right before the
  jump; on the next entry, if still set, loader.S reboots to the
  system instead of trying the kernel again. DRAM survives warm
  resets; a system boot clears it. One failed attempt per entry.
- **Rescue core.** Before the jump the loader starts the second A53
  (`PSCI CPU_ON` via SMC: photographed `MPIDR 0x80000100`, `ON64 0`,
  `RESCUE ARMED`). It polls a cancel flag against a 90 s CNTPCT
  deadline (24 MHz fallback: CNTFRQ_EL0 reads 0 here) and resets the
  phone to the system on a silent hang. Its wait loop must spin, not
  `wfe` (a fresh core has no pending event). v15 returned to Android
  by itself ~2 min after the jump with no button presses.
- **The stub first died on ARMv8.1 instructions**: `msr PAN/UAO` are
  UNDEFINED on the A53/A57 (v8.0), so the red screen never appeared
  even for the early-exception path. Removed for this loader (it never
  returns to UEFI). The kernel itself detects PAN at runtime
  (`hakios_cpu_has_pan`).

What is still open: whether XNU reaches checkpoint 4 (the red screen
with `REASON 2 CODE 4`) or hangs earlier; the next run's photo decides
it. A `RESCUE ON`-style status is in INFORM2/INFORM3/PSCI lines on the
loader screen.


### XNU's VM is up on the 7420 (2026-12-22)

Checkpoint bisection through the return stub, each step a photographed
red screen (`REASON 2`, the code is the checkpoint):

| checkpoint | passed | what it bounds |
|---|---|---|
| 5 | yes | MMU and caches enabled in `common_start` |
| 11 | yes | `arm_init` entered, `PE_init_platform` done |
| 30 | yes | `configure_timer_apple_regs` |
| 42 | yes | `ml_parse_cpu_topology`, `thread_bootstrap` |
| 14 | yes | `cpu_bootstrap`, `rtclock_early_init` (GIC and timer alive) |
| **17** | **yes** | **`arm_vm_init`: XNU's virtual memory is up** |

The log tail from the cp17 return shows the kernel's own view:
`MPIDR 80000100 MIDR 410FD032`, `TOPOLOGY: 1 CPU, 1 CLUSTERS, CPU 0
PHYS 100 CLUSTER 0 TYPE 0` (our ADT is read correctly), and
`VM_CACHE_GEOMETRY_COLORS: 1 ... I:32768 D:32768 (SEPARATE), 16-WAY
ASSOC, 64 BYTES/LINE` for the A53's caches.

Next: with the checkpoint disabled (`DIAG_CHECKPOINT 0`) and
`loader_return_after=25` the kernel hands back its full log after 25 s
(thread_call works past cp50), so one run shows the furthest point the
boot reaches with its real messages, instead of one checkpoint per run.


### XNU reaches BSD init on the 7420 (2026-12-22)

Photographed, in order, each step one host-side fix and one 10-minute
phone cycle:

- **NVRAM**: `/options` node + a valid empty `NVV3` store in `/chosen`
  (`nvram-bank-size`, `nvram-bank-count`, `nvram-current-bank`,
  `nvram-raw`, `nvram-proxy-data`). The V3 header's name constant is
  `'NVV3'` = `0x4E565633` (N most significant) and `common_size`
  counts the 24-byte header.
- With that, no more panic: at 25 s the kernel returns orderly
  (`loader_return_after`) after **MiniIOMobileFramebuffer** and the
  accelerator initialise (1440x2560 panel, 1125x2001 points, 60 Hz),
  and at 60 s it is in **BSD init**: `GENERICARM PE: ... 1
  PROCESSORS RUNNING`, `MEMORY: FREE 1947, WIRED 360`, waiting on a
  root device (it walks `APPLE_HFS` providers) with no panic.

So the kernel-side bring-up for this stage is done: entry, VM, IOKit
services, BSD init. What it waits for next is a root filesystem (a
ramdisk `md0` image, then UFS for persistence) and, beyond that, the
iOS userland of the plan's later steps. The `#define` checkpoint
bisection (5,11,30,42,14,17) and the panic log above document how it
was located.


### Process 1 runs on the 7420 (2026-12-22)

With an APFS ramdisk (`tools/apfs/mkapfs.py`, the kernel's read-only
APFS) appended to the payload and `rd=md0`, BSD mounts it as root and
execs `/sbin/launchd`. Photographed along the way:

- First run: `PROCESS 1 EXEC OF /SBIN/LAUNCHD FAILED, ERRNO 13` - the
  file had no execute bit (Windows host modes). `mkapfs.py` takes modes
  from a manifest (`Root=DIR,manifest=FILE`, tab-separated
  `mode uid gid path`); the path must be relative (`sbin/launchd`, not
  `/sbin/launchd` - it is split on `/`) and the mode carries the type
  bits (`100755`).
- Second run: the exec succeeds, the test program (the CI-built
  `hfs_test` Mach-O) runs as process 1 and exits, and the kernel
  panics `INITPROC FAILED TO START - EXIT REASON NAMESPACE 2 SUBCODE
  0x4` - which is the kernel doing the right thing: a process 1 that
  exits is fatal. Mount, exec and userland execution are proven on
  hardware; what is missing is a real Darwin userland (the repo's
  `userland/src/init.c` + Apple's launchd), not a kernel path.


### SMP: the second A53 starts, then a timebase assert (2026-12-22)

With `cpus=2` (the rescue core moved to the A53 `0x103` so PSCI CPU_ON
does not collide with the kernel's own starts), the log shows
`ARM_CPU_INIT(): CPU 1 ONLINE` and the GICv2 setup on CPU 1 - the
secondary core really starts through PSCI on this firmware. Then the
kernel panics in `recount_processor_run` (`recount.c:964`,
`(snap->rsn_time_mach & RCT_PR_IDLING) == 0`), and its own GIC line
prints `CNTPCT - CNTVCT = 0x3EED...` (~2^50 ticks): the virtual
counter offset is per-core (CNTVOFF_EL2 is banked), so the two cores
disagree about the timebase unless CNTVOFF is equalized before they
run. Fixing that needs a core-timebase offset the kernel can see per
CPU (or a PSCI/firmware setup that equalizes CNTVOFF), which is real
platform work; `cpus=1` boots fine meanwhile, and SMP is not on the
path to a first SpringBoard. Parked with this evidence.


### The real Darwin init runs on the 7420 (2026-12-22)

The IPSW was unpacked (`sysimage/unpack.sh`: 3.1 GB rootfs, cryptex
images, 2.6 GB dyld shared cache, DeviceTree.d22ap.im4p) and the
userland built in WSL with `ALONE=1 PREBUILT=1` (`userland/build.sh`):
`root.apfs` (4 MB, the whole root; init is its `/sbin/launchd`) and
`system.apfs` (2.5 GB, for the later full boot). `root.apfs` went into
the payload as `md0` (`rd=md0`).

Photographed (two runs, 60 s and 80 s): BSD init, then the project's
init running as process 1 - `LOAD_INIT_PROGRAM: ATTEMPTING TO LOAD
/USR/APPLEINTERNAL/SBIN/LAUNCHD.DEVELOPMENT`, unode/alias creation for
it, `GENERICARM PE: THIS SLOWER CORES STARTED TOO: 1 PROCESSORS
RUNNING`, memory stats - with no panic at all. The 7420 now runs a
Darwin userland init from its own APFS root.

What this does not show yet: the real launchd, SpringBoard or any
window - the 2.5 GB system image cannot ride in RECOVERY (34 MiB).
Getting it aboard is the UFS work: a region the loader/kernel reads
from USERDATA (the owner's sandbox requirement, plan.md), which is
also where the boot menu lives (BOOT partition loader). The small
image alone (ALONE=1) is the right size for RECOVERY and is what these
runs used.


### UFS own mode on the 7420: refused, and why (2026-12-22)

The system image was placed in USERDATA as an ordinary file
(`/data/hakios-system.apfs`, 2638880768 bytes) and its physical extents
read host-side over adb from ext4 metadata only (no Python on the
device, `/data` never mounted by iOS): 39 extents, manifest sha256
`cff923a5...`, embedded in the small RAM image (`FILEVOL_EXTENTS`,
`/redwood/share/system-extents.json`). Booted with
`rd=md0 ufs_native=4 ufs_native_soc=exynos7420 system_apfs=filevol
ufs_native_ro=1` and photographed:

- `MPIDR 0x80000100`, `PSCI VER 0`, `AFFINITY 0xFFFFFFFF`,
  `ON64 0`: the rescue core is started by SMC CPU_ON (the PSCI
  AFFINITY_INFO is not implemented by this firmware, but CPU_ON is).
- `UFS: OWN: EXYNOS7420: STEP 1 OF 5 ... CONTROLLER AT 15570000 ...`
  then the refusal: `UFS: OWN: NOT USED: NOT ENABLED, AND ON THIS SoC
  ITS PHY, CLOCKS AND POWER ARE UEFI'S TO SET UP, NOT THIS KERNEL's`.
- `FILEVOL: NO USABLE USERDATA GPT PARTITION (6, BLOCK SIZE 0)`, root
  falls back to `md0`, and `exec /sbin/launchd` fails ENOENT (the
  small image's init is at a different path than the system image's
  stage0).

S-Boot disables the UFS controller (HCE=0) when it hands over, and the
7420's `ufshc_soc` entry does not let this kernel enable it
(`may_enable` unset): the 7420's UFS PHY, clocks and power setup is a
real driver task (Samsung's `ufs-exynos.c`/`phy-exynos-ufs.c`: CMU_UFS
gates, the PHY block at 0x15571800, PMU UFS_PHY_CONTROL at
0x105C0720). Until that is ported, own mode cannot reach the storage,
and filevol has no device to bind. Everything else of the path is
ready and verified: the file, the extents, the manifest, the driver's
GPT/bounds checks and the read-only policy.


### UFS: the link is up, NOP OUT is not answered (2026-12-22)

With `ufs_native_cold=1` (the 7420's PHY power, PMU UFS_PHY_CONTROL bit
0) and `ufs_native_step=5`, own mode on the 7420 gets much further,
photographed step by step:

- controller read: `CAP 0383FF0F` (16 slots, 64-bit), `VER 00000200`,
  `HCE 0`, `HCS 0000010F` (device present, list ready), S-Boot's list at
  `B0001000`, `RUN 1`;
- `ENABLING IT HERE` -> `HCE 1`;
- `DME_LINKSTARTUP 1: RESULT 0, HCS 0000010F` - **the UFS link starts**;
- memory: the driver's list and slots come from the video_ext carve
  (`F0E00000`), the linker outside XNU's RAM;
- `LIST ... IN`, `1 SLOT(S) OF 256 KB ... PRDT ENTRIES OF 128 BYTES`,
- then: `SLOT 0 <NOP OUT>: NOT DONE IN 10 S (DOORBELL 00000000, HCS
  0000010F): THIS PATH IS OFF FROM NOW ON`, with the descriptor
  `10000000`, `UTRLRSR 00000000` and `UTRL_NEXUS_TYPE 00000000` in the
  stuck analysis.

So PHY, link and list setup work, but the controller does not execute
the NOP OUT: the doorbell does not even stay set and UTRLRSR reads 0
again. That is the host-side init Samsung does after the PHY: an HCI
software reset, the HCI core clock, UniPro configuration, the device's
hibern8/power mode before the first command (exynos_ufs_host_init /
post_link in ufs-exynos.c). Next is porting that sequence into the 7420
own-mode path, using the BSP as the reference.

Phone state: RECOVERY holds this loader image (not TWRP); Android boots
normally and TWRP is restored by flashing the backed-up image.


### UFS host bring-up: the port map (2026-12-22, to continue)

State proven on hardware: PHY power (PMU bit 0) lets `DME_LINKSTARTUP`
succeed and the controller take our list (v52); adding the BSP's
UniPro+link soft reset (`HCI_SW_RST`, vendor 0x50) makes link startup
return RESULT 0 but the device never reports present again
(`DME_LINKSTARTUP 1/2/3: RESULT 0, HCS ...`, v53-v55): a reset link
needs the M-PHY re-initialized. The BSP sequence to port, in order,
from Samsung's `drivers/scsi/ufs/ufs-exynos.c` (7420):
`exynos_ufs_host_reset` (done: SW reset), `exynos_ufs_phy_init`
(tbl_phy_init writes to PMA), `exynos_ufs_config_unipro`
(UNIP_DME_PACP_CNFBIT, PA_DBG_CLK_PERIOD, PA_TXTRAILINGCLOCKS),
`exynos_ufs_config_phy_time_v`/`_cap_attr`, `exynos_ufs_line_rest_ctrl`,
link startup, then `exynos_ufs_post_establish_connt`, `fit_aggr_timeout`
(HCI_1US_TO_CNT_VAL at 24 MHz), `DATA_REORDER`, PRDT entry sizes 12,
UTRL/UTMRL nexus types all ones, hibern8 exit, power-mode change and
`fDeviceInit` before the first NOP OUT. The driver already has DME_GET;
DME_SET (UIC 0x02) and DME_PEER_SET (0x04) helpers are the first new
pieces. Each step is one loader+kernel cycle (~30 min with CI) and the
log is read with `diag_from=` paging (loader boot-arg).
