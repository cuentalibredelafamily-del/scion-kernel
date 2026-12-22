# Galaxy S6 (`zeroflte`, SM-G920F) iOS port — plan

Status: approved 2026-12-18. Base: `Scion-Project/scion-kernel` (fork
`cuentalibredelafamily-del/scion-kernel`). Phone: Samsung Galaxy S6, codename
`zeroflte` / `zerofltexx`.

## Hardware

- SoC: Samsung Exynos 7420 (`S5E7420`), 4x Cortex-A57 2.1 GHz + 4x Cortex-A53 1.5 GHz, ARMv8-A.
- GPU: ARM Mali-T760 MP8, Midgard v5. Open driver: Panfrost (Mesa), OpenGL ES 3.1 only
  (no Vulkan/PanVK on Midgard; Metal cannot use the Vulkan path).
- RAM: 3 GB LPDDR4. Storage: 32/64/128 GB UFS 2.0 (`15570000.ufs`). Partition
  indices on the real SM-G920F (live by-name map, Fase 0 in
  [display-storage.md](display-storage.md); names are authoritative):
  BOTA0 `sda1`, BOTA1 `sda2`, EFS `sda3`, PARAM `sda4`, BOOT `sda5`, RECOVERY `sda6`,
  RADIO `sda8`, PERSISTENT `sda11`, SYSTEM `sda15`, VENDOR `sda17`, USERDATA `sda19`.
- Display: 5.1" 2560x1440 Super AMOLED. Touch: STMicroelectronics FT6BH.
- Wi-Fi/BT: Broadcom BCM4358 (Samsung 3853B5 module), 802.11ac 2x2 + BT 4.1.
- Audio: Wolfson/Cirrus WM1840 codec ("Pacific") + Maxim MAX98505 amp.
- Modem: Samsung Shannon 333 (Exynos Modem 333). GNSS: Broadcom BCM4773.
- Bootloader: Samsung Odin download mode only; no fastboot / `fastboot boot`, no OEM
  unlock switch; TWRP exists (`zeroflte`). No Mu-Silicium UEFI port for Exynos 7420.

## Why Scion

HackiOS and ios-sweet need `fastboot boot` (not possible on this phone). Scion boots
from TWRP on Samsung Exynos phones, runs Android's own storage, and has the EAGL -> Mesa
Panfrost OpenGL ES path plus a kernel USB console. The S6 Edge+ (`zenlte`, same chip) report
is prior art (iOS 12.5.8 to SpringBoard, no touch, slow, built on the S7 herolte repo).

## Order of work

0. Setup and first commit: tools (adb, Rust, gh), fork, `REFS.md`, `zerotool`, tracker
   skill, `AGENTS.md`, tracker registration.
   - `zerotool` wraps `op10tool` (iOSPlus10) and `oneios-tool` (OneiOS); commands:
     `boot-log`, `panic`, `log --follow`, `ctl`, `phone`.
   - Boot debugging from the first image: port the negroni bootlog (0367; last 8 boot
     consoles on userdata) and panic-over-USB (0360; USB link alive after panic, panic text
     on UDP 5140, ctl on UDP 5141) to the new board; USB gadget console like
     `scion-starlte` (`usb_gadget=5`, CDC-ACM 1209:0001) and the negroni CDC-ECM live log.
1. Memory map and board details (Exynos 7420): DRAM layout, exynos_ss/pstore ranges,
   UART/USB console, PMIC S2MPS15, clocks, device tree; follow `scion-starlte/README.md`
   (The cores, memory map) and `android_kernel_samsung_exynos7420` dts.
2. Screen: panel driver (S6 panel on Exynos 7420 decon/DPP), 2560x1440 scan-out,
   backlight, brightness; follow `scion-starlte` display docs, `scion-kernel/docs/devices/starlte.md`.
   (Written, not run on a phone: [display-storage.md](display-storage.md).)
3. Storage: native UFS driver at `15570000.ufs`, root on SYSTEM/ USERDATA, persistent
   `/var` in USERDATA (`ufs=3`, `system_apfs=ufs_SYSTEM`, `ufs_write=1`,
   `var_hfs=ufs_USERDATA_data` as on starlte).
   (SoC entry written and built in the table; loader and root/`/var` not wired:
   [display-storage.md](display-storage.md).)
4. Touch and buttons: FT6BH touch controller (I2C/SPI), home/volume/power keys;
   follow S7 herolte/gracerlte input code (`ios-a5xelte*`) and LineageOS zeroflte kernel.
5. GPU acceleration: HakiosMali kernel driver for Mali-T760 (Exynos 7420 power/clocks),
   Mesa Panfrost, EAGL bridge for OpenGL ES; Metal later via the GL route only.
   Follow `scion-starlte/GPU.md`, `refs/ios-a5xelte-gracerlte`, `refs/ios-s7edge-community-v6`.
   Known issues to avoid: white widgets (HEVC encoder missing: VideoToolbox
   paravirtualization over MediaCodec, OneiOS `codec/README.md`), black widgets/blurs
   (failing Metal path: keep widgets on CPU path), GPU faults (recover and log, 4 GB RAM
   OOM on heavy wallpapers).
6. Wi-Fi: BCM4358 (SDIO), firmware load, connect + DHCP without Settings; follow
   `scion-starlte/WIFI.md` and `refs/ios-a5xelte-gracerlte`.
7. Audio: WM1840 codec + MAX98505 amp over I2S, speakers first; follow
   `scion-starlte/AUDIO.md`.
8. Later: video-encode (HEVC via MediaCodec), battery, thermal, sensors, camera, modem.

## Risks

- Unlocking with Odin/TWRP trips KNOX and wipes data. Ask before any flash/wipe.
- No fastboot: every test is an Odin/TWRP image.
- Never write BOTA0/BOTA1/EFS/PERSISTENT/PARAM/bootloader; keep EFS + boot backups.
- 3 GB RAM; Midgard has no Vulkan, so some Metal-only paths may stay black.
- No public zeroflte port: board bring-up is new; only the S6 Edge+ report proves
  SpringBoard can be reached.

## Debug CLI

`zerotool` (this repo, `zerotool/`): wraps `op10tool` and `oneios-tool`:
`boot-log`, `panic`, `log --follow`, `ctl`, `phone`.


## Product requirements from the owner (2026-12-22)

- iOS lives in a **dedicated, sandboxed region**: it must not touch the
  other system partitions.
- Space: at least **2 GB free for the Android user** and **2 GB free
  for installs on the iOS side**.
- On every restart a **menu** asks: open Android or open iOS.

How this maps to what the phone allows, to be refined as the port
boots:

- The SM-G920F GPT has no free space for a new partition (21 by-name
  entries, USERDATA 21.9 GiB). Repartitioning means touching the GPT,
  which sits beside the bootloader: only with full backups and an
  explicit decision, never blind. The safe first shape is a dedicated
  LBA range **inside USERDATA** (sda19) that the loader hands to XNU as
  its own disk, with Android keeping its own 2 GB-and-more of free
  space; the UFS driver already addresses by LBA range, not by name.
- The menu belongs in the BOOT (sda5) loader, the only boot path that
  runs on every restart (S-Boot loads BOOT normally, RECOVERY only by
  combo or PMU request). It would offer Android (chainload the saved
  original boot image) or iOS (our loader). BOOT is on the allowed
  write list; BOTA0/BOTA1/EFS/PARAM/PERSISTENT and the bootloader stay
  untouched.
