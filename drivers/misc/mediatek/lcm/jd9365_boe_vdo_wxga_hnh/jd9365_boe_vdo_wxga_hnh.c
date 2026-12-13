/*
 * BOE JD9365 panel, 480x854, 2-lane DSI, burst video mode.
 *
 * Reconstructed from the closed-source boot.img of this device
 * (k39tv1_64_bsp / t960_39_P, built 2022-06-01 with clang 6.0.2 r316199).
 *
 * Everything below - resolution, DSI mode, lane count, porch values, PLL
 * clock and the whole 36-entry init sequence - was recovered from the
 * vendor's LCM_DRIVER object in that image:
 *
 *   LCM_DRIVER struct  @ 0xffffff80095fd830 (file 0x157d830)
 *     .name            -> "jd9365_boe_vdo_wxga_hnh"
 *     .set_util_funcs  @ 0xffffff80085a2844
 *     .get_params      @ 0xffffff80085a286c   (480x854, 2 lanes, PLL 200)
 *     .init            @ 0xffffff80085a28f8   (push_table, 36 entries)
 *     .suspend         @ 0xffffff80085a291c
 *     .resume          @ 0xffffff80085a29c8   (== init)
 *   init table         @ 0xffffff80095fd948 (file 0x157d948)
 *     record = { u32 cmd; u8 count; u8 para[64]; }  -> 72 bytes each
 *     markers: 0xAC = delay (ms), 0xAD = end of table
 *
 * The "wxga" in the name is a reference-design leftover: the panel is a
 * 480x854 QHD-class BOE unit, which is why the stock config's
 * CONFIG_MTK_LCM_PHYSICAL_ROTATION is 270.
 *
 * Copyright (C) 2015 MediaTek Inc.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 */

#ifdef BUILD_LK
#include <string.h>
#else
#include <linux/string.h>
#include <linux/wait.h>
#include <linux/platform_device.h>
/* <linux/delay.h> must NOT be included here: it defines mdelay()/udelay()
 * as function-like macros, which would break lcm_util.mdelay()/udelay()
 * member calls. Delays go through LCM_UTIL_FUNCS. */
#endif

#include "lcm_drv.h"

/* ------------------------------------------------------------------------- */
/* Local constants                                                           */
/* ------------------------------------------------------------------------- */
#define FRAME_WIDTH		(480)
#define FRAME_HEIGHT		(854)

#define REGFLAG_DELAY		0xAC
#define REGFLAG_END_OF_TABLE	0xAD

static LCM_UTIL_FUNCS lcm_util;

#define MDELAY(n)	(lcm_util.mdelay(n))
#define UDELAY(n)	(lcm_util.udelay(n))
#define dsi_set_cmdq_V2(cmd, count, ppara, force_update) \
	lcm_util.dsi_set_cmdq_V2(cmd, count, ppara, force_update)

/* ------------------------------------------------------------------------- */
/* Init sequence (verbatim from the vendor image)                            */
/* ------------------------------------------------------------------------- */
struct LCM_setting_table {
	unsigned int cmd;
	unsigned char count;
	unsigned char para_list[64];
};

static struct LCM_setting_table lcm_initialization_setting[] = {
	{0x11, 0, {} },
	{REGFLAG_DELAY, 200, {} },
	{0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x10} },
	{0xC0, 2, {0xE9, 0x03} },
	{0xC1, 2, {0x11, 0x02} },
	{0xC2, 2, {0x31, 0x08} },
	{0xB0, 16, {0x00, 0x0D, 0x14, 0x0D, 0x10, 0x05, 0x02, 0x08,
		    0x08, 0x1E, 0x05, 0x13, 0x11, 0xA3, 0x29, 0x18} },
	{0xB1, 16, {0x00, 0x0C, 0x14, 0x0C, 0x10, 0x05, 0x03, 0x08,
		    0x07, 0x20, 0x05, 0x13, 0x11, 0xA4, 0x29, 0x18} },
	{0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x11} },
	{0xB0, 1, {0x6C} },
	{0xB1, 1, {0x43} },
	{0xB2, 1, {0x07} },
	{0xB3, 1, {0x80} },
	{0xB5, 1, {0x47} },
	{0xB7, 1, {0x8A} },
	{0xB8, 1, {0x20} },
	{0xC1, 1, {0x78} },
	{0xC2, 1, {0x78} },
	{0xD0, 1, {0x88} },
	{REGFLAG_DELAY, 100, {} },
	{0xE0, 3, {0x00, 0x00, 0x02} },
	{0xE1, 11, {0x08, 0x00, 0x0A, 0x00, 0x07, 0x00, 0x09, 0x00,
		    0x00, 0x33, 0x33} },
	{0xE2, 13, {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		    0x00, 0x00, 0x00, 0x00, 0x00} },
	{0xE3, 4, {0x00, 0x00, 0x33, 0x33} },
	{0xE4, 2, {0x44, 0x44} },
	{0xE5, 16, {0x0E, 0x60, 0xA0, 0xA0, 0x10, 0x60, 0xA0, 0xA0,
		    0x0A, 0x60, 0xA0, 0xA0, 0x0C, 0x60, 0xA0, 0xA0} },
	{0xE6, 4, {0x00, 0x00, 0x33, 0x33} },
	{0xE7, 2, {0x44, 0x44} },
	{0xE8, 16, {0x0D, 0x60, 0xA0, 0xA0, 0x0F, 0x60, 0xA0, 0xA0,
		    0x09, 0x60, 0xA0, 0xA0, 0x0B, 0x60, 0xA0, 0xA0} },
	{0xEB, 7, {0x02, 0x01, 0xE4, 0xE4, 0x44, 0x00, 0x40} },
	{0xEC, 2, {0x02, 0x01} },
	{0xED, 16, {0xAB, 0x89, 0x76, 0x54, 0x01, 0xFF, 0xFF, 0xFF,
		    0xFF, 0xFF, 0xFF, 0x10, 0x45, 0x67, 0x98, 0xBA} },
	{0xFF, 5, {0x77, 0x01, 0x00, 0x00, 0x00} },
	{0x29, 0, {} },
	{REGFLAG_DELAY, 30, {} },
	{REGFLAG_END_OF_TABLE, 0x00, {} }
};

/* Sleep-in sequence used by the vendor's suspend path. */
static struct LCM_setting_table lcm_suspend_setting[] = {
	{0x28, 0, {} },
	{REGFLAG_DELAY, 120, {} },
	{0x10, 0, {} },
	{REGFLAG_DELAY, 20, {} },
	{REGFLAG_END_OF_TABLE, 0x00, {} }
};

/* ------------------------------------------------------------------------- */
/* Local functions                                                           */
/* ------------------------------------------------------------------------- */
static void push_table(struct LCM_setting_table *table, unsigned int count,
		       unsigned char force_update)
{
	unsigned int i;
	unsigned int cmd;

	for (i = 0; i < count; i++) {
		cmd = table[i].cmd;

		switch (cmd) {
		case REGFLAG_DELAY:
			MDELAY(table[i].count);
			break;

		case REGFLAG_END_OF_TABLE:
			break;

		default:
			dsi_set_cmdq_V2(cmd, table[i].count,
					table[i].para_list, force_update);
			break;
		}
	}
}

static void lcm_set_util_funcs(const LCM_UTIL_FUNCS *util)
{
	memcpy(&lcm_util, util, sizeof(LCM_UTIL_FUNCS));
}

static void lcm_get_params(LCM_PARAMS *params)
{
	memset(params, 0, sizeof(LCM_PARAMS));
	pr_notice("[PORT/LCM] jd9365_boe_vdo_wxga_hnh get_params: "
		  "480x854, BURST VDO, 2-lane, PLL 200, "
		  "v[4/25/25] h[10/50/50]\n");

	params->type = LCM_TYPE_DSI;

	params->width = FRAME_WIDTH;
	params->height = FRAME_HEIGHT;

	/* Vendor kernel leaves density at 0; user space supplies it. */

	params->dsi.mode = BURST_VDO_MODE;
	params->dsi.LANE_NUM = LCM_TWO_LANE;

	params->dsi.data_format.color_order = LCM_COLOR_ORDER_RGB;
	params->dsi.data_format.trans_seq = LCM_DSI_TRANS_SEQ_MSB_FIRST;
	params->dsi.data_format.padding = LCM_DSI_PADDING_ON_LSB;
	params->dsi.data_format.format = LCM_DSI_FORMAT_RGB888;

	params->dsi.intermediat_buffer_num = 2;
	params->dsi.PS = LCM_PACKED_PS_24BIT_RGB888;

	params->dsi.vertical_sync_active = 4;
	params->dsi.vertical_backporch = 25;
	params->dsi.vertical_frontporch = 25;
	params->dsi.vertical_active_line = FRAME_HEIGHT;

	params->dsi.horizontal_sync_active = 10;
	params->dsi.horizontal_backporch = 50;
	params->dsi.horizontal_frontporch = 50;
	params->dsi.horizontal_active_pixel = FRAME_WIDTH;

	params->dsi.PLL_CLOCK = 200;
}

static void lcm_init_lcm(void)
{
	unsigned int n = sizeof(lcm_initialization_setting) /
			 sizeof(struct LCM_setting_table);
	pr_notice("[PORT/LCM] pushing %u vendor init entries\n", n);
	push_table(lcm_initialization_setting, n, 1);
	pr_notice("[PORT/LCM] vendor init table done\n");
}

static void lcm_suspend(void)
{
	push_table(lcm_suspend_setting,
		   sizeof(lcm_suspend_setting) /
		   sizeof(struct LCM_setting_table), 1);
}

static void lcm_resume(void)
{
	lcm_init_lcm();
}

LCM_DRIVER jd9365_boe_vdo_wxga_hnh_lcm_drv = {
	.name = "jd9365_boe_vdo_wxga_hnh",
	.set_util_funcs = lcm_set_util_funcs,
	.get_params = lcm_get_params,
	.init = lcm_init_lcm,
	.suspend = lcm_suspend,
	.resume = lcm_resume,
};
