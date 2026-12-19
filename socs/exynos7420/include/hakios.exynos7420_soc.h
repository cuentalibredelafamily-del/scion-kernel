/*
 * The Samsung Exynos 7420 (S5E7420): its blocks, each number with the source named in soc.conf. Compile-tested at most; never booted.
 * Only numbers the sources give; a driver whose numbers are not all here is not built for this SoC (tools/soc-check.py).
 *
 * B  Exynos7420/android_kernel_samsung_exynos7420@31cf7c958143 arch/arm64/boot/dts/exynos7420.dtsi
 * Z  same tree, arch/arm64/boot/dts/exynos7420-zero_common.dtsi
 * F  same tree, arch/arm64/boot/dts/exynos7420-zeroflte_eur_open_00.dts
 * M  same tree, arch/arm64/mach-exynos/include/mach/map.h and arch/arm64/plat-samsung/include/plat/cpu.h
 * S  same tree, drivers/trace/exynos-ss.c
 */
#ifndef _SYS_HAKIOS_EXYNOS7420_SOC_H_
#define _SYS_HAKIOS_EXYNOS7420_SOC_H_

/* The SoC */
#define EXYNOS_SOC_BASE_PA                    0x10000000UL   /* M */
#define EXYNOS_CHIPID_PA                      0x10000000UL   /* M */
#define EXYNOS_PRODUCT_ID                     0xE7420000u    /* M: plat/cpu.h */
#define EXYNOS_PMU_PA                         0x105C0000UL   /* M */

/* Interrupts, timer, watchdog */
#define EXYNOS_GIC_DIST_PA                    0x11001000UL   /* B */
#define EXYNOS_GIC_CPU_PA                     0x11002000UL   /* B */
#define EXYNOS_MCT_PA                         0x101C0000UL   /* B */
#define EXYNOS_WDT_CL0_PA                     0x10020000UL   /* B */

/* The power processor */
#define EXYNOS_APM_MBOX_PA                    0x11240000UL   /* M */
#define EXYNOS_APM_SRAM_PA                    0x11200000UL   /* M */

/* UFS */
#define EXYNOS_UFS_HCI_PA                     0x15570000UL   /* B */
#define EXYNOS_UFS_VS_PA                      0x15570100UL   /* B */
#define EXYNOS_UFS_UNIPRO_PA                  0x15571000UL   /* B */
#define EXYNOS_UFS_PMA_PA                     0x15571800UL   /* B */
#define EXYNOS_UFS_PMU_PHY_PA                 0x105C0720UL   /* B */
#define EXYNOS_UFS_SYSREG_COH_PA              0x0UL          /* guess: no IO-coherency word: the 7420 BSP (ufs-exynos.c) sets none, 0 is absent */
#define EXYNOS_UFS_EXY_SYSREG_COH_BITS        0x0u           /* guess: with the word above */

/* USB */
#define EXYNOS_CMU_FSYS0_PA                   0x10E90000UL   /* M */
#define EXYNOS_CMU_TOP_PA                     0x10570000UL   /* M: map.h calls it CMU_TOPC */
#define EXYNOS_USB_DWC3_PA                    0x15400000UL   /* B */

/* Display */
#define EXYNOS_DECON_PA                       0x13930000UL   /* B */
#define EXYNOS_DSIM0_PA                       0x13900000UL   /* B */
#define EXYNOS_VPP_VG0_PA                     0x13E02000UL   /* B */
#define EXYNOS_VPP_VG1_PA                     0x13E03000UL   /* B */
#define EXYNOS_VPP_VGR0_PA                    0x13E04000UL   /* B */
#define EXYNOS_VPP_VGR1_PA                    0x13E05000UL   /* B */

/* Reserved memory (the board's reserved-memory node): the display's video region, and video_ext, UFS own mode's carve */
#define EXYNOS_7420_MEM_VIDEO_PA              0xE2A00000UL   /* B: reserved-memory's video */
#define EXYNOS_7420_MEM_VIDEO_SIZE            0xE400000u     /* B */
#define EXYNOS_7420_MEM_UFS_PA                0xF0E00000UL   /* B: reserved-memory's video_ext */
#define EXYNOS_7420_MEM_UFS_SIZE              0x600000u      /* B */

/* GPU */
#define EXYNOS_CMU_G3D_PA                     0x14AA0000UL   /* M */
#define EXYNOS_MALI_PA                        0x14AC0000UL   /* B */

/* Video */
#define EXYNOS_CMU_MFC_PA                     0x15280000UL   /* M */
#define EXYNOS_MFC_SYSMMU0_PA                 0x15200000UL   /* B */
#define EXYNOS_MFC_SYSMMU1_PA                 0x15210000UL   /* B */
#define EXYNOS_MFC_PA                         0x152E0000UL   /* B */

#endif /* _SYS_HAKIOS_EXYNOS7420_SOC_H_ */
