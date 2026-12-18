# AGENTS.md — Galaxy S6 (`zeroflte`) iOS port

This repository is the Galaxy S6 port (`cuentalibredelafamily-del/scion-kernel`), a fork of
`Scion-Project/scion-kernel`. Target: Samsung Galaxy S6 SM-G920F (`zeroflte` / `zerofltexx`),
Samsung Exynos 7420, ARM Mali-T760 MP8 (Midgard v5, Panfrost), 3 GB RAM, UFS 2.0,
5.1" 2560x1440 Super AMOLED, STMicro FT6BH touch, Broadcom BCM4358 Wi-Fi/BT,
Wolfson WM1840 audio codec, Samsung Shannon 333 modem.

## Safety

- The phone has no `fastboot boot`; it boots through Samsung Odin/TWRP. Ask the user
  before anything that flashes or wipes the device.
- Never write `BOTA0`, `BOTA1`, `EFS`, `PERSISTENT`, `PARAM` or the bootloader.
  Port writes go to `BOOT`, `RECOVERY`, `SYSTEM` and `USERDATA` only.
- Keep KNOX/EFS backups before any flash. Never commit vendor firmware, IPSWs or
  personal data.

## Debug CLI: zerotool

All development and debugging go through one command, `zerotool` (`zerotool/`):

```sh
cargo build --release --manifest-path zerotool/Cargo.toml
zerotool boot-log            # last 8 native boots (0367 slots) or hosted xnuhost.log
zerotool panic               # newest panic text and backtrace lines
zerotool log --follow        # live console: UDP 5140 over USB (native) or adb (hosted)
zerotool ctl ping            # native UDP 5141 command server (op10tool ctl)
zerotool phone status        # adb / oneios-tool phone status
```

It wraps `op10tool` (akshaynexus/iOSPlus10, MIT) and `oneios-tool`
(akshaynexus/OneiOS, MIT); do not reimplement what they already do. Install them with
`cargo install --git https://github.com/akshaynexus/iOSPlus10 op10tool` and
`cargo install --git https://github.com/akshaynexus/OneiOS oneios-tool`.

Boot debugging must be wired into every image from the start:
- `0367-negroni-bootlog` keeps the last 8 boot consoles on userdata (survives a boot
  that loses USB).
- `0360-negroni-panic-usb` keeps the USB link alive after a panic (panic log to the
  live console UDP 5140, `ctl` still answers on UDP 5141).
- Host side: `scripts/debug/usblog.sh` (iOSPlus10) and `docs/usb-network.md`.
- On a hosted boot (under One UI), the channel is adb: `oneios-tool phone log --follow`.

## Language and crate-import rule

Write new code in Rust. Do not rewrite logic that exists in popular crates or in the
reference repositories.

1. Use crates.io libraries first for standard formats and protocols (`uefi`,
   `android-sparse`, `lzfse_rust`, `lzma-rs`, `flate2`, `zip`, `plist`, `simple_asn1`,
   `object`, `goblin`, `gimli`, `addr2line`, `macos-unifiedlogs`, `ureq`, `clap`, ...).
2. Import akshaynexus/OneiOS library crates as Cargo git dependencies (MIT):
   `oneios-image`, `oneios-imagebuild`, `oneios-tweaks`, `oneios-ios`, `oneios-sym`,
   `oneios-ksym`, `oneios-log`, `oneios-ioslog`, `oneios-a64`, `oneios-prelink`,
   `oneios-kernel`, `oneios-phone`, `oneios-package`, `oneios-serve`, `oneios-conf`,
   `oneios-json`, `oneios-common`; runtime crates `xh-core`, `xnuhost-abi`,
   `xnuloader`, `onebridges`, `onecamera`, `oneencoder`, `oneios-display`,
   `oneios-switches`, `xnuhost`, `oneios-gunyah`, `drm2kgsl-sys`.
3. Call existing Rust CLIs instead of reimplementing them: `op10tool` (iOSPlus10) and
   `oneios-tool` (OneiOS), installed with `cargo install --git`.
4. Only when nothing above covers it, write new Rust code (tools, loaders, UEFI apps
   with the `uefi` crate, host tools, daemons). Add new tools as subcommands of
   `zerotool` where it fits. Use C or C++ only where Rust cannot go: XNU itself,
   IOKit C++ interfaces, patches to existing C/C++ code, vendor ABIs.
5. No Python in anything that ships or runs on the device. Python is fine for small
   dev scripts.
6. Keep licenses and credit every imported or reused crate and commit. GPL Linux
   drivers are a hardware reference unless the port's license allows copying.

## iOSOnAnd tracker

This port's per-phone status is on the iOSOnAnd tracker
(https://hackios.appaiproxy.com/device/s6), repo
`cuentalibredelafamily-del/scion-kernel`, phone `s6`.
Follow the `iosonand-tracker` skill (`.claude/skills/iosonand-tracker/SKILL.md`; latest at
https://hackios.appaiproxy.com/SKILL.md):
- keep `cli.mjs` outside the repo (`~/.local/share/iosonand/cli.mjs`) and read/verify
  its sha256 before running (recorded sha256:
  `b8cc15d64d948d71197ed8754a5a75d3d0d7e00f6b842e9cbc4dcaa97f7a3841`);
- ask the user once how tracker updates and release posts should go (`auto`, `ask`,
  `off` in `~/.config/iosonand/agent-prefs.json`) and update after a phone boot or
  release as they chose;
- always ask and show the file and caption before uploading any image or video
  (`--photo`, `media-upload`, `update` with files), even when updates are set to `auto`;
- never include personal data, vendor files or keys, and only claim what a log, capture
  or pushed doc shows.

## Build notes on Windows

The upstream tree has `devices/x1slte/carried/docs/devices/x1slte/camera/aux.md`, a
reserved Windows name. This clone uses `core.protectNTFS=false`, `core.longpaths=true`
and `skip-worktree` on that one path. Do not stage or modify it.
