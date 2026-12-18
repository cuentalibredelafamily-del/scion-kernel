# zerotool

One debug entry point for the Galaxy S6 (`zeroflte`, SM-G920F) iOS port. It does not
reimplement anything: it wraps the two existing CLIs.

| zerotool command | native boot (TWRP / USB gadget) | hosted boot (OneiOS under Android) |
| --- | --- | --- |
| `zerotool boot-log [--count N]` | `op10tool bootlog` (0367 boot log slots over UDP 5141, or `--file`) | `oneios-tool phone log --file xnuhost --save ...` |
| `zerotool panic` | newest slot via `op10tool bootlog 1`, prints panic lines | `oneios-tool phone log --file xnuhost --tail 3000`, prints panic lines |
| `zerotool log --follow` | listens on UDP 5140 (negroni USB Ethernet live console), saves `logs/usblog-*.txt` | `oneios-tool phone log --follow` (add `--file ioslog` for iOS os_log) |
| `zerotool ctl <cmd>` | `op10tool ctl <cmd>` (UDP 5141: ping, reboot, bootloader, recovery, poweroff, settime, ...) | not available; use `log --follow` |
| `zerotool phone ...` | `adb ...` passthrough; `status` shows `adb devices` + getprop | `oneios-tool phone ...` (`stage`, `status`, `sums`, `image-check`, `log`, ...) |

`--mode native|hosted|auto` (default `auto`) chooses the path. `auto` is hosted when
`adb shell test -d /data/local/tmp/oneios` succeeds, else native. `--serial S` selects
an adb device.

## Install the wrapped CLIs (MIT)

```sh
cargo install --git https://github.com/akshaynexus/iOSPlus10 op10tool
cargo install --git https://github.com/akshaynexus/OneiOS oneios-tool
```

## Build

```sh
cargo build --release --manifest-path zerotool/Cargo.toml
```

Overrides: `ZEROTOOL_OP10TOOL`, `ZEROTOOL_ONEIOS_TOOL`, `ZEROTOOL_ADB` point at the
binaries when they are not on `PATH`.

## Credits

- `op10tool`: akshaynexus/iOSPlus10 (MIT) — bootlog, ctl, img2simg, ipsw-get, im4p.
- `oneios-tool`: akshaynexus/OneiOS (MIT) — phone log/ioslog/stage, sym, image tools.
- The negroni bootlog (0367) and panic-over-USB (0360) patches and the UDP 5140
  console come from akshaynexus/iOSPlus10.
