# REFS — Galaxy S6 (`zeroflte`) port references

Collected 2026-12-18. Reference clones are side by side under `../refs/` (outside this
repository); raw iOSPlus10/OneiOS files are under `../refs/iOSPlus10/` and
`../refs/OneiOS/`.

## Base

| Repo | Branch | Commit | Use |
| --- | --- | --- | --- |
| `Scion-Project/scion-kernel` (fork: `cuentalibredelafamily-del/scion-kernel`) | `main` | `5ed59326159dec0bae2b7762dce373f67be68388` | base: Samsung Exynos, TWRP install (no fastboot), EAGL -> Mesa Panfrost OpenGL ES, USB console |

## Reference repos (cloned, side by side)

| Local dir | Repo | Branch | Commit | Use |
| --- | --- | --- | --- | --- |
| `refs/scion-starlte` | `Scion-Project/scion-starlte` | `main` | `077d97f29fbbba873ce4f6235b5f293530f421af` | closest working Samsung Exynos TWRP port: Panfrost OpenGL ES, USB gadget console, UFS root, Wi-Fi, audio |
| `refs/ios-a5xelte` | `wardevsa/ios-a5xelte` | `main` | `11da58bd050672960c0a83b5bef2176047eea479` | ios-sweet lineage used by S7 herolte / S6 Edge+ report |
| `refs/ios-a5xelte-gracerlte` | `egemengunel/ios-a5xelte` | `gracerlte` | `76abd2e6d97e9b60464255d1c6cf1d2e57a9325d` | Galaxy Note FE (Exynos 8890, Mali-T880 Midgard): Panfrost ES, touch, Wi-Fi, audio |
| `refs/ios-s7edge-community-v6` | `zoltansepsi2021-afk/ios-s7edge` | `community-v6` | `e30b16fe5e85a53abfe71da55d4e5f2ac893a552` | Galaxy S7 Edge (Exynos 8890, Mali-T880): HakiOS EAGL -> Mesa Panfrost |
| `refs/UniXNU-hero2lte` | `DokuroMitsukai/UniXNU-hero2lte` | `main` | `33ca6933fc94aeced28610b9e1fe5743e7f172dd` | Galaxy S7 Edge UniXNU + Mu-Silicium record (display/input verified) |

## Raw files from akshaynexus/iOSPlus10 (MIT), branch `main`, fetched 2026-12-18

| Local file | SHA-256 (first 12) | Use |
| --- | --- | --- |
| `refs/iOSPlus10/patches/xnu/README-bootlog.md` | `db29b4fc739b` | boot log on userdata (0367), slots, read-back commands |
| `refs/iOSPlus10/patches/xnu/0367-negroni-bootlog.patch` | `a0b674642dae` | kernel patch: keep last 8 boot consoles on userdata |
| `refs/iOSPlus10/patches/xnu/README-panic.md` | `849197213715` | panic over USB, ctl after panic, timed reset |
| `refs/iOSPlus10/patches/xnu/0360-negroni-panic-usb.patch` | `353b880d2b1a` | kernel patch: keep USB link alive after panic |
| `refs/iOSPlus10/patches/xnu/README-usb.md` | `8bafd25991a3` | negroni USB Ethernet gadget (CDC-ECM, UDP 5140 log, UDP 5141 ctl) |
| `refs/iOSPlus10/scripts/debug/usblog.sh` | `c6f177f3394c` | host live log capture (192.168.7.1, UDP 5140/5141) |
| `refs/iOSPlus10/docs/usb-network.md` | `a391309289f7` | host side USB network setup |

## Raw files from akshaynexus/OneiOS (MIT), branch `main`, fetched 2026-12-18

| Local file | SHA-256 (first 12) | Use |
| --- | --- | --- |
| `refs/OneiOS/tools/oneios-tool/README.md` | `9fe1fd9de798` | `oneios-tool phone log --follow`, stage, sums, image-check, ioslog, sym |
| `refs/OneiOS/kernel/patches/oneios-hosted/README.md` | `569a2bb3138a` | hosted boot diagnosis, blocked-thread debug, log persist |
| `refs/OneiOS/kernel/patches/oneios-hosted/codec/README.md` | `74751040c31c` | VideoToolbox paravirtualization / MediaCodec HEVC encoder (white widgets fix) |
| `refs/OneiOS/docs/booter.md` | `133d998a3f6e` | hosted boot flow and guest console |

## Phone hardware reference (not cloned)

- `LineageOS/android_device_samsung_zerofltexx`, `Exynos7420/android_device_samsung_zero-common`,
  `Exynos7420/android_kernel_samsung_exynos7420` (LineageOS/TWRP device trees and kernel:
  UFS `15570000.ufs`, panel, FT6BH touch, WM1840 codec, BCM4358 Wi-Fi, Shannon 333 modem).
- `TeamWin/android_device_samsung_zeroflte` (TWRP).
- `farovitus/android_device_samsung_zeroflte` (unofficial LineageOS 24 / Linux 6.18 with Mesa Panfrost).
- `ivoszbg/uniLoader` `board/samsung/board-zeroflte.c` (secondary loader for zeroflte).
- Web: LineageOS wiki `zerofltexx`, postmarketOS wiki `Samsung Galaxy S6 (samsung-zerofltexx)`,
  GSMArena, TechInsights teardown (2026-12-10), DeviWiki.

## Tracker records

- Device: `s6` (new, added 2026-12-18), page https://hackios.appaiproxy.com/device/s6
- Same-chip port: `s6-edge-plus` (`zenlte`, Exynos 7420, Mali-T760 MP8): iOS 12.5.8 to
  SpringBoard/lock screen, glitchy and slow; touch broken; built on the S7 herolte repo;
  no public repo. Source: https://www.reddit.com/r/hackios/comments/1xexy4n/ios_1258_on_the_samsung_galaxy_s6_edge_plus
- Same GPU family working ports: `s9` (`starlte`, Scion; `unixnu:starlte`),
  `s7-edge` (`hero2lte`), `s7`, `note-fe` (Exynos 8890, Mali-T880, Panfrost ES).
