/* ATI Radeon R100/RV100/RV200/RV280 registers used by RADEON.SYS (ATOS, Aramis PCI option).
 * Offsets and bits after the public register headers (Linux include/video/radeon.h,
 * xf86-video-ati radeon_reg.h).  MMIO registers are little endian; the Aramis PCI path keeps
 * byte lanes address invariant, so every 32-bit register access is byte swapped in software.
 * 22.12.2026, Aramis project.  SPDX-License-Identifier: BSD-2-Clause.
 */
#ifndef ATOS_RADEON_REGS_H
#define ATOS_RADEON_REGS_H

#define RADEON_CLOCK_CNTL_INDEX   0x0008u
#define   RADEON_PLL_WR_EN          0x00000080u
#define   RADEON_PLL_DIV_SEL_MASK   0x00000300u
#define   RADEON_PLL_DIV_SEL_3      0x00000300u
#define RADEON_CLOCK_CNTL_DATA    0x000cu
#define RADEON_CRTC_GEN_CNTL      0x0050u
#define   RADEON_CRTC_PIX_WIDTH_SHIFT 8
#define   RADEON_CRTC_EXT_DISP_EN   0x01000000u
#define   RADEON_CRTC_EN            0x02000000u
#define   RADEON_CRTC_DISP_REQ_EN_B 0x04000000u
#define RADEON_CRTC_EXT_CNTL      0x0054u
#define   RADEON_VGA_ATI_LINEAR     0x00000008u
#define   RADEON_XCRT_CNT_EN        0x00000040u
#define   RADEON_CRTC_HSYNC_DIS     0x00000100u
#define   RADEON_CRTC_VSYNC_DIS     0x00000200u
#define   RADEON_CRTC_DISPLAY_DIS   0x00000400u
#define   RADEON_CRTC_CRT_ON        0x00008000u
#define RADEON_DAC_CNTL           0x0058u
#define   RADEON_DAC_8BIT_EN        0x00000100u
#define   RADEON_DAC_VGA_ADR_EN     0x00002000u
#define   RADEON_DAC_PDWN           0x00008000u
#define   RADEON_DAC_MASK_ALL       0xff000000u
#define RADEON_CRTC_STATUS        0x005cu
#define RADEON_GPIO_VGA_DDC       0x0060u
#define RADEON_GPIO_DVI_DDC       0x0064u
#define   RADEON_DDC_DATA_OUT       0x00000001u
#define   RADEON_DDC_CLK_OUT        0x00000002u
#define   RADEON_DDC_DATA_IN        0x00000100u
#define   RADEON_DDC_CLK_IN         0x00000200u
#define   RADEON_DDC_DATA_OUT_EN    0x00010000u
#define   RADEON_DDC_CLK_OUT_EN     0x00020000u
#define RADEON_PALETTE_INDEX      0x00b0u
#define RADEON_PALETTE_DATA       0x00b4u
#define RADEON_CONFIG_MEMSIZE     0x00f8u
#define RADEON_MC_FB_LOCATION     0x0148u
#define RADEON_CRTC_H_TOTAL_DISP  0x0200u
#define RADEON_CRTC_H_SYNC_STRT_WID 0x0204u
#define RADEON_CRTC_V_TOTAL_DISP  0x0208u
#define RADEON_CRTC_V_SYNC_STRT_WID 0x020cu
#define RADEON_CRTC_OFFSET        0x0224u
#define RADEON_CRTC_OFFSET_CNTL   0x0228u
#define RADEON_CRTC_PITCH         0x022cu
#define RADEON_DISPLAY_BASE_ADDR  0x023cu
#define RADEON_SURFACE_CNTL       0x0b00u
#define   RADEON_NONSURF_AP0_SWP_16BPP 0x00100000u
#define   RADEON_NONSURF_AP0_SWP_32BPP 0x00200000u
#define RADEON_RBBM_STATUS        0x0e40u
#define   RADEON_RBBM_FIFOCNT_MASK  0x0000007fu
#define   RADEON_RBBM_ACTIVE        0x80000000u

/* PLL registers (CLOCK_CNTL_INDEX / CLOCK_CNTL_DATA) */
#define RADEON_PPLL_CNTL          0x02u
#define   RADEON_PPLL_RESET         0x00000001u
#define   RADEON_PPLL_SLEEP         0x00000002u
#define   RADEON_PPLL_ATOMIC_UPDATE_EN 0x00010000u
#define   RADEON_PPLL_VGA_ATOMIC_UPDATE_EN 0x00020000u
#define RADEON_PPLL_REF_DIV       0x03u
#define   RADEON_PPLL_REF_DIV_MASK  0x000003ffu
#define   RADEON_PPLL_ATOMIC_UPDATE_W 0x00008000u
#define   RADEON_PPLL_ATOMIC_UPDATE_R 0x00008000u
#define RADEON_PPLL_DIV_3         0x07u
#define   RADEON_PPLL_FB3_DIV_MASK  0x000007ffu
#define   RADEON_PPLL_POST3_DIV_MASK 0x00070000u
#define RADEON_VCLK_ECP_CNTL      0x08u
#define   RADEON_VCLK_SRC_SEL_MASK  0x00000003u
#define   RADEON_VCLK_SRC_SEL_CPUCLK 0x00000000u
#define   RADEON_VCLK_SRC_SEL_PPLLCLK 0x00000003u
#define RADEON_HTOTAL_CNTL        0x09u

/* CRTC pixel formats (CRTC_GEN_CNTL bits 11-8) */
#define RADEON_FMT_8BPP  2u
#define RADEON_FMT_15BPP 3u
#define RADEON_FMT_16BPP 4u
#define RADEON_FMT_32BPP 6u
#endif
