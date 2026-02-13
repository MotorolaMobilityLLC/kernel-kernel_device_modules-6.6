// SPDX-License-Identifier: GPL-2.0
/*
 * Copyright (c) 2019 MediaTek Inc.
 */

#include <linux/backlight.h>
#include <drm/drm_mipi_dsi.h>
#include <drm/drm_panel.h>
#include <drm/drm_modes.h>
#include <linux/delay.h>
#include <drm/drm_connector.h>
#include <drm/drm_device.h>

#include <linux/gpio/consumer.h>
#include <linux/regulator/consumer.h>

#include <video/mipi_display.h>
#include <video/of_videomode.h>
#include <video/videomode.h>

#include <linux/module.h>
#include <linux/of_platform.h>
#include <linux/of_graph.h>
#include <linux/platform_device.h>

#define CONFIG_MTK_PANEL_EXT
#if defined(CONFIG_MTK_PANEL_EXT)
#include "../mediatek/mediatek_v2/mtk_panel_ext.h"
#include "../mediatek/mediatek_v2/mtk_drm_graphics_base.h"
#endif
#include "../mediatek/mediatek_v2/mtk_dsi.h"

//#include "../../../misc/mediatek/gate_ic/gate_i2c.h"
#include "include/dsi-panel-mot-csot-vtdr6126a-678-fhdp-vdo-merc-lhbm-alpha.h"

/* enable this to check panel self -bist pattern */
/* #define PANEL_BIST_PATTERN */
/****************TPS65132***********/
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
//#include "lcm_i2c.h"

enum panel_version{
	PANEL_V1 = 1,
	PANEL_V2,
	PANEL_V3,
};

struct lcm {
	struct device *dev;
	struct drm_panel panel;
	struct backlight_device *backlight;
	struct gpio_desc *reset_gpio;
	bool prepared;
	bool enabled;

	int error;

	bool lhbm_en;
	atomic_t hbm_mode;
	atomic_t hbm_apl_mode;
	atomic_t dc_mode;
	atomic_t od_mode;
	atomic_t apl_mode;
	atomic_t current_bl;
	atomic_t current_fps;
	atomic_t pcd_mode;
	atomic_t pcd_status;
	atomic_t doze_enable;
	atomic_t doze_starting;
	enum panel_version version;

	unsigned int seq_pre;
	unsigned int seq_dis;
	unsigned int seq_unp;
};

static struct lcm *g_ctx = NULL;

static unsigned int vtdr6126a_vdo_buf_thresh[14] = {896, 1792, 2688, 3584, 4480, 5376, 6272, 6720, 7168, 7616, 7744, 7872, 8000, 8064};
static unsigned int vtdr6126a_vdo_range_min_qp[15] = {0, 4, 5, 5, 7, 7, 7, 7, 7, 7, 9, 9, 9, 13, 16};
static unsigned int vtdr6126a_vdo_range_max_qp[15] = {8, 8, 9, 10, 11, 11, 11, 12, 13, 14, 14, 15, 15, 16, 17};
static int vtdr6126a_vdo_range_bpg_ofs[15] = {2, 0, 0, -2, -4, -6, -8, -8, -8, -10, -10, -12, -12, -12, -12};

#define AOD_ENABLE		1
#define AOD_ESD_EN		1

#define OD_SUPPORT		1

#define UEVENT_SUPPORT		1

#define PCD_CQA_EN		0
#define PCD_REG_READ_EN	1
#define PCD_REG_LEN		5
#define PCD_REG_OFFSET		4
#define PCD_READ_REG		0xD0
#define PCD_REG_CHECK_INTERVAL_MINS		600

#define lcm_dcs_write_seq(ctx, seq...)                                         \
	({                                                                     \
		const u8 d[] = { seq };                                        \
		BUILD_BUG_ON_MSG(ARRAY_SIZE(d) > 64,                           \
				 "DCS sequence too big for stack");            \
		lcm_dcs_write(ctx, d, ARRAY_SIZE(d));                          \
	})

#define lcm_dcs_write_seq_static(ctx, seq...)                                  \
	({                                                                     \
		static const u8 d[] = { seq };                                 \
		lcm_dcs_write(ctx, d, ARRAY_SIZE(d));                          \
	})

static inline struct lcm *panel_to_lcm(struct drm_panel *panel)
{
	return container_of(panel, struct lcm, panel);
}

#ifdef PANEL_SUPPORT_READBACK
static int lcm_dcs_read(struct lcm *ctx, u8 cmd, void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;

	if (ctx->error < 0)
		return 0;

	ret = mipi_dsi_dcs_read(dsi, cmd, data, len);
	if (ret < 0) {
		dev_info(ctx->dev, "error %d reading dcs seq:(%#x)\n", ret,
			 cmd);
		ctx->error = ret;
	}

	return ret;
}

static void lcm_panel_get_data(struct lcm *ctx)
{
	u8 buffer[3] = { 0 };
	static int ret;

	pr_info("%s+\n", __func__);

	if (ret == 0) {
		ret = lcm_dcs_read(ctx, 0x0A, buffer, 1);
		pr_info("%s  0x%08x\n", __func__, buffer[0] | (buffer[1] << 8));
		dev_info(ctx->dev, "return %d data(0x%08x) to dsi engine\n",
			ret, buffer[0] | (buffer[1] << 8));
	}
}
#endif

static void lcm_dcs_write(struct lcm *ctx, const void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;
	char *addr;

	if (ctx->error < 0)
		return;

	addr = (char *)data;
	if ((int)*addr < 0xB0)
		ret = mipi_dsi_dcs_write_buffer(dsi, data, len);
	else
		ret = mipi_dsi_generic_write(dsi, data, len);
	if (ret < 0) {
		dev_err(ctx->dev, "error %zd writing seq: %ph\n", ret, data);
		ctx->error = ret;
	}
}

static void lcm_panel_init(struct lcm *ctx)
{
	pr_info("LCM: %s++ csot_vtdr, version:%d\n", __func__, ctx->version);

	lcm_dcs_write_seq_static(ctx, 0x2A, 0x00,0x00,0x04,0xF8);
	lcm_dcs_write_seq_static(ctx, 0x2B, 0x00,0x00,0x05,0x40);

	lcm_dcs_write_seq_static(ctx, 0x03, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x35, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x51, 0x00,0x00);
	lcm_dcs_write_seq_static(ctx, 0x53, 0x20);
	if (ctx->version > 1) {
		lcm_dcs_write_seq_static(ctx, 0x55, 0x10); //ACM on
	}
	lcm_dcs_write_seq_static(ctx, 0x59, 0x09);
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x18);
	lcm_dcs_write_seq_static(ctx, 0xB0, 0x80);

	//OD OFF
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x19);
	lcm_dcs_write_seq_static(ctx, 0xC0, 0x00);

	lcm_dcs_write_seq_static(ctx, 0x5E, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x6B, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x6C, 0x01);
	lcm_dcs_write_seq_static(ctx, 0x6D, 0x00);
	lcm_dcs_write_seq_static(ctx, 0x6F, 0x01);
	//--vesa,v1.2,slice number=2,slice height=12,3.75x
	lcm_dcs_write_seq_static(ctx, 0x70, 0x12,0x00,0x00,0xAB,0x30,0x80,0x0A,0xD4,0x04,0xF8,0x00,0x0C,0x02,0x7C,0x02,0x7C,0x02,0x00,0x01,0x1B,0x00,0x20,0x02,0x71,0x00,0x08,0x00,0x01,0x00,0xBB,0x07,0x32,0x18,0x00,0x10,0xF0,0x07,0x10,0x20,0x00,0x06,0x0F,0x0F,0x33,0x0E,0x1C,0x2A,0x38,0x46,0x54,0x62,0x69,0x70,0x77,0x79,0x7B,0x7D,0x7E,0x02,0x02,0x22,0x00,0x2A,0x40,0x2A,0xBE,0x3A,0xFC,0x3A,0xFA,0x3A,0xF8,0x3B,0x38,0x3B,0x78,0x3B,0xB6,0x4B,0xB6,0x4B,0xF4,0x4B,0xF4,0x6C,0x34,0x84,0x74,0x00,0x00,0x00,0x00,0x00,0x00);

	lcm_dcs_write_seq_static(ctx, 0x72, 0x00);


	//=--by V clear DMR LB ERR
	lcm_dcs_write_seq_static(ctx, 0xff, 0x5a,0x80);
	lcm_dcs_write_seq_static(ctx, 0x65, 0x25);
	lcm_dcs_write_seq_static(ctx, 0xfd, 0x01);

	//=--by V clear DMR SRAM ERR
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x5A,0x83);
	lcm_dcs_write_seq_static(ctx, 0x65, 0x0B);
	lcm_dcs_write_seq_static(ctx, 0xF7, 0x03);
	//--Disable SRAM NEQ and BCRC
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x5A,0x83);
	lcm_dcs_write_seq_static(ctx, 0x65, 0x09);
	lcm_dcs_write_seq_static(ctx, 0xF7, 0x10,0x10);
	//--MTE_VRR_BASE=1,No-otp
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x16);
	lcm_dcs_write_seq_static(ctx, 0xD1, 0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00,0x00);

	if (ctx->version > 1) {
		//--ANRF
		lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x1B);
		lcm_dcs_write_seq_static(ctx, 0xE7, 0x7F);
		lcm_dcs_write_seq_static(ctx, 0x65, 0x08);
		lcm_dcs_write_seq_static(ctx, 0xE7, 0x00,0x17,0x02,0x02);
		lcm_dcs_write_seq_static(ctx, 0x65, 0x0F);
		lcm_dcs_write_seq_static(ctx, 0xE7, 0x01);

		//--MIPI Gatting Error
		lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x10);
		lcm_dcs_write_seq_static(ctx, 0x65, 0x09);
		lcm_dcs_write_seq_static(ctx, 0xCF, 0x5B);
		lcm_dcs_write_seq_static(ctx, 0x65, 0x0B);
		lcm_dcs_write_seq_static(ctx, 0xCF, 0xFD,0x79);
	}

	//--Source performance:
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x5A,0x81);
	lcm_dcs_write_seq_static(ctx, 0x65, 0x03);
	lcm_dcs_write_seq_static(ctx, 0xf3, 0x49);
	lcm_dcs_write_seq_static(ctx, 0x65, 0x0B);
	lcm_dcs_write_seq_static(ctx, 0xf3, 0x58);
	//--AOD MIPI time out off
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x5A,0x80);
	lcm_dcs_write_seq_static(ctx, 0xF9, 0x10);
	lcm_dcs_write_seq_static(ctx, 0x65, 0x0A);
	lcm_dcs_write_seq_static(ctx, 0xF9, 0x1E);

	lcm_dcs_write_seq_static(ctx, 0xF0, 0xaa,0x10);
	lcm_dcs_write_seq_static(ctx, 0xe8, 0x08,0x0B,0x6A,0x95);

	//=--Page off
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x00);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x5A,0x00);

	//Sleep out, display on
	lcm_dcs_write_seq_static(ctx, 0x11);
	usleep_range(85 * 1000, 85 * 1001);
	lcm_dcs_write_seq_static(ctx, 0x29);

#if 0
	//BIST mode enable, DEBUG
	lcm_dcs_write_seq_static(ctx, 0x28);
	lcm_dcs_write_seq_static(ctx, 0x10);
	usleep_range(120 * 1000, 120 * 1001);

	lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x11);
	lcm_dcs_write_seq_static(ctx, 0xDF, 0x00,0x00,0x00,0x10,0xFF);
	lcm_dcs_write_seq_static(ctx, 0xDE, 0xAA,0x55,0x01,0x80);
	//--Page off
	lcm_dcs_write_seq_static(ctx, 0xF0, 0xAA,0x00);
	lcm_dcs_write_seq_static(ctx, 0xFF, 0x5A,0x00);
	//BIST mode END
#endif

	atomic_set(&ctx->hbm_mode, 0);
	atomic_set(&ctx->hbm_apl_mode, 0);
	atomic_set(&ctx->dc_mode, 0);
	atomic_set(&ctx->apl_mode, 0);
	atomic_set(&ctx->current_bl, 0);
	atomic_set(&ctx->od_mode, 0);

	pr_info("LCM: %s--\n", __func__);
}

static int lcm_disable(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (ctx->seq_pre < 2)
		ctx->seq_dis = ctx->seq_pre;
	else
		ctx->seq_dis++;

	pr_info("LCM: %s++, enabled:%d, seq_dis:%d\n", __func__, ctx->enabled, ctx->seq_dis);
	if (!ctx->enabled) {
		pr_info("%s return, already disabled, seq_dis:%d\n", __func__, ctx->seq_dis);
		return 0;
	}

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_POWERDOWN;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = false;

	pr_info("LCM: %s--, set enabled:%d, seq_dis:%d\n", __func__, ctx->enabled, ctx->seq_dis);
	return 0;
}

static int gate_ic_Power_on(struct drm_panel *panel, int enabled)
{
	struct lcm *ctx = panel_to_lcm(panel);
	bool gpio_status;
	struct gpio_desc *pm_en_pin;
	int i;
	pr_info("%s+ lcm: enable %d\n", __func__, enabled);
	gpio_status = enabled ? 1:0;
	if (gpio_status) {
		for (i=0; i < 3; i++) {
			pm_en_pin = NULL;
			pm_en_pin = devm_gpiod_get_index(ctx->dev, "pm-enable", i, GPIOD_OUT_HIGH);
			if (IS_ERR(pm_en_pin)) {
				pr_err("cannot get bias-gpios %d %ld\n", i, PTR_ERR(pm_en_pin));
				return PTR_ERR(pm_en_pin);
			}
			gpiod_set_value(pm_en_pin, gpio_status);
			devm_gpiod_put(ctx->dev, pm_en_pin);
			usleep_range(2000, 2001);
		}
	} else {
		for (i=2; i >=0; i--) {
			pm_en_pin = NULL;
			pm_en_pin = devm_gpiod_get_index(ctx->dev, "pm-enable", i, GPIOD_OUT_LOW);
			if (IS_ERR(pm_en_pin)) {
				pr_err("cannot get bias-gpios %d %ld\n", i, PTR_ERR(pm_en_pin));
				return PTR_ERR(pm_en_pin);
			}
			gpiod_set_value(pm_en_pin, gpio_status);
			devm_gpiod_put(ctx->dev, pm_en_pin);
			usleep_range(3000, 3001);
		}
	}
	return 0;
}

static int lcm_unprepare(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (ctx->seq_pre < 2)
		ctx->seq_unp = ctx->seq_pre;
	else
		ctx->seq_unp++;

	pr_info("LCM: %s++, prepared:%d, seq_unp:%d\n", __func__, ctx->prepared, ctx->seq_unp);
	if (!ctx->prepared) {
		pr_info("%s return !prepared, seq_unp:%d\n", __func__, ctx->seq_unp);
		return 0;
	}

	lcm_dcs_write_seq_static(ctx, 0x28);
	msleep(10);
	lcm_dcs_write_seq_static(ctx, 0x10);
	msleep(90);

	ctx->error = 0;
	ctx->prepared = false;

	pr_info("LCM: %s--, set prepared:%d, seq_unp:%d\n", __func__, ctx->prepared, ctx->seq_unp);
	return 0;
}

static int lcm_prepare(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);
	int ret;

	if (ctx->seq_pre < 90000)
		ctx->seq_pre++;
	else
		ctx->seq_pre = 1;

	pr_info("LCM: %s++, prepared:%d, seq_pre:%d\n", __func__, ctx->prepared, ctx->seq_pre);
	if (ctx->prepared) {
		pr_info("%s return, already prepared\n", __func__);
		return 0;
	}

	// lcd reset L->H -> L -> L
	ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_LOW);
	gpiod_set_value(ctx->reset_gpio, 0);
	usleep_range(2000, 2001);
	gpiod_set_value(ctx->reset_gpio, 1);
	usleep_range(2000, 2001);
	gpiod_set_value(ctx->reset_gpio, 0);
	usleep_range(5000, 5001);
	gpiod_set_value(ctx->reset_gpio, 1);
	usleep_range(25000, 25001);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);
	// end

	lcm_panel_init(ctx);

	ret = ctx->error;
	if (ret < 0) goto error;

	ctx->prepared = true;
#ifdef PANEL_SUPPORT_READBACK
	lcm_panel_get_data(ctx);
#endif

	atomic_set(&ctx->hbm_mode, 0);
	atomic_set(&ctx->hbm_apl_mode, 0);
	atomic_set(&ctx->dc_mode, 0);
	atomic_set(&ctx->od_mode, 0);
	atomic_set(&ctx->apl_mode, 0);
	atomic_set(&ctx->current_bl, 0);
	atomic_set(&ctx->pcd_mode, 0);
	atomic_set(&ctx->pcd_status, 1);
	atomic_set(&ctx->doze_enable, 0);
	atomic_set(&ctx->doze_starting, 0);

	pr_info("LCM: %s--, prepared:%d, seq_pre:%d\n", __func__, ctx->prepared, ctx->seq_pre);
	return ret;

error:
	pr_info("%s ctx error, prepared:%d, start unprepare, seq_pre:%d\n", __func__, ctx->prepared, ctx->seq_pre);
	lcm_unprepare(panel);
	return ret;
}

static int lcm_enable(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	pr_info("LCM: %s++, enabled:%d, seq_pre:%d\n", __func__, ctx->enabled, ctx->seq_pre);
	if (ctx->enabled) {
		pr_info("%s return, already enabled\n", __func__);
		return 0;
	}

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_UNBLANK;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = true;
	pr_info("LCM: %s--, set enabled:%d, seq_pre:%d\n", __func__, ctx->enabled, ctx->seq_pre);
	return 0;
}

#define FHDP_FRAME_WIDTH    (1272)
#define FHDP_HFP            (122)
#define FHDP_HFP_144        (29)
#define FHDP_HSA            (6)
#define FHDP_HBP            (6)
#define FHDP_HTOTAL         (FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA + FHDP_HBP)
#define FHDP_HTOTAL_144     (FHDP_FRAME_WIDTH + FHDP_HFP_144 + FHDP_HSA + FHDP_HBP)
#define FHDP_FRAME_HEIGHT   (2772)
#define FHDP_VFP_144         (84)
#define FHDP_VFP_120        (84)
#define FHDP_VFP_90         (1044)
#define FHDP_VFP_60         (2964)
#define FHDP_VSA            (4)
#define FHDP_VBP            (20)
#define FHDP_VTOTAL_144      (FHDP_FRAME_HEIGHT + FHDP_VFP_144 + FHDP_VSA + FHDP_VBP)
#define FHDP_VTOTAL_120     (FHDP_FRAME_HEIGHT + FHDP_VFP_120 + FHDP_VSA + FHDP_VBP)
#define FHDP_VTOTAL_90      (FHDP_FRAME_HEIGHT + FHDP_VFP_90 + FHDP_VSA + FHDP_VBP)
#define FHDP_VTOTAL_60      (FHDP_FRAME_HEIGHT + FHDP_VFP_60 + FHDP_VSA + FHDP_VBP)
#define FHDP_FRAME_TOTAL_144  (FHDP_VTOTAL_144 * FHDP_HTOTAL_144)
#define FHDP_FRAME_TOTAL_120 (FHDP_VTOTAL_120 * FHDP_HTOTAL)
#define FHDP_FRAME_TOTAL_90  (FHDP_VTOTAL_90 * FHDP_HTOTAL)
#define FHDP_FRAME_TOTAL_60  (FHDP_VTOTAL_60 * FHDP_HTOTAL)
#define FHDP_VREFRESH_144    (144)
#define FHDP_VREFRESH_120   (120)
#define FHDP_VREFRESH_90    (90)
#define FHDP_VREFRESH_60    (60)
#define FHDP_CLK_144_X10     ((FHDP_FRAME_TOTAL_144 * FHDP_VREFRESH_144) / 100)
#define FHDP_CLK_120_X10    ((FHDP_FRAME_TOTAL_120 * FHDP_VREFRESH_120) / 100)
#define FHDP_CLK_90_X10     ((FHDP_FRAME_TOTAL_90 * FHDP_VREFRESH_90) / 100)
#define FHDP_CLK_60_X10     ((FHDP_FRAME_TOTAL_60 * FHDP_VREFRESH_60) / 100)
#define FHDP_CLK_144		   (((FHDP_CLK_144_X10 % 10) != 0) ?             \
				(FHDP_CLK_144_X10 / 10 + 1) : (FHDP_CLK_144_X10 / 10))
#define FHDP_CLK_120		   (((FHDP_CLK_120_X10 % 10) != 0) ?             \
			(FHDP_CLK_120_X10 / 10 + 1) : (FHDP_CLK_120_X10 / 10))
#define FHDP_CLK_90		   (((FHDP_CLK_90_X10 % 10) != 0) ?             \
				(FHDP_CLK_90_X10 / 10 + 1) : (FHDP_CLK_90_X10 / 10))
#define FHDP_CLK_60		   (((FHDP_CLK_60_X10 % 10) != 0) ?             \
				(FHDP_CLK_60_X10 / 10 + 1) : (FHDP_CLK_60_X10 / 10))

#define FPS_144HZ_EN		1

#if FPS_144HZ_EN
static const struct drm_display_mode mode_144hz = {
	.clock = FHDP_CLK_144,
	.hdisplay = FHDP_FRAME_WIDTH,
	.hsync_start = FHDP_FRAME_WIDTH + FHDP_HFP_144,//HFP
	.hsync_end = FHDP_FRAME_WIDTH + FHDP_HFP_144 + FHDP_HSA,//HSA
	.htotal = FHDP_FRAME_WIDTH + FHDP_HFP_144 + FHDP_HSA + FHDP_HBP,//HBP
	.vdisplay = FHDP_FRAME_HEIGHT,
	.vsync_start = FHDP_FRAME_HEIGHT + FHDP_VFP_144,//VFP
	.vsync_end = FHDP_FRAME_HEIGHT + FHDP_VFP_144 + FHDP_VSA,//VSA
	.vtotal = FHDP_FRAME_HEIGHT + FHDP_VFP_144 + FHDP_VSA + FHDP_VBP,//VBP
};
#endif

#if 1 // 60/90
static const struct drm_display_mode mode_60hz = {
	.clock = FHDP_CLK_60,
	.hdisplay = FHDP_FRAME_WIDTH,
	.hsync_start = FHDP_FRAME_WIDTH + FHDP_HFP,//HFP
	.hsync_end = FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA,//HSA
	.htotal = FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA + FHDP_HBP,//HBP
	.vdisplay = FHDP_FRAME_HEIGHT,
	.vsync_start = FHDP_FRAME_HEIGHT + FHDP_VFP_60,//VFP
	.vsync_end = FHDP_FRAME_HEIGHT + FHDP_VFP_60 + FHDP_VSA,//VSA
	.vtotal = FHDP_FRAME_HEIGHT + FHDP_VFP_60 + FHDP_VSA + FHDP_VBP,//VBP
};

static const struct drm_display_mode mode_90hz = {
	.clock = FHDP_CLK_90,
	.hdisplay = FHDP_FRAME_WIDTH,
	.hsync_start = FHDP_FRAME_WIDTH + FHDP_HFP,//HFP
	.hsync_end = FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA,//HSA
	.htotal = FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA + FHDP_HBP,//HBP
	.vdisplay = FHDP_FRAME_HEIGHT,
	.vsync_start = FHDP_FRAME_HEIGHT + FHDP_VFP_90,//VFP
	.vsync_end = FHDP_FRAME_HEIGHT + FHDP_VFP_90 + FHDP_VSA,//VSA
	.vtotal = FHDP_FRAME_HEIGHT + FHDP_VFP_90 + FHDP_VSA + FHDP_VBP,//VBP
};
#endif

static const struct drm_display_mode mode_120hz = {
	.clock = FHDP_CLK_120,
	.hdisplay = FHDP_FRAME_WIDTH,
	.hsync_start = FHDP_FRAME_WIDTH + FHDP_HFP,//HFP
	.hsync_end = FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA,//HSA
	.htotal = FHDP_FRAME_WIDTH + FHDP_HFP + FHDP_HSA + FHDP_HBP,//HBP
	.vdisplay = FHDP_FRAME_HEIGHT,
	.vsync_start = FHDP_FRAME_HEIGHT + FHDP_VFP_120,//VFP
	.vsync_end = FHDP_FRAME_HEIGHT + FHDP_VFP_120 + FHDP_VSA,//VSA
	.vtotal = FHDP_FRAME_HEIGHT + FHDP_VFP_120 + FHDP_VSA + FHDP_VBP,//VBP
};

#if defined(CONFIG_MTK_PANEL_EXT)
#if FPS_144HZ_EN
static struct mtk_panel_params ext_params_144hz = {
	.pll_clk = 580,
	//.vfp_low_power = 4180,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.hs_read_bta_with_hsclk = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x66,
		.count = 2,
		.para_list[0] = 0x00,
		.para_list[1] = 0x00,
		.mask_list[0] = 0xFB,
#if AOD_ESD_EN
		.para_list_aod[0] = 0x08,
		.para_list_aod[1] = 0x00,
		.esd_check_aod_enable = 1,
		.esd_aod_para2 = 1,
		.para_list_aod2[0] = 0x09,
		.para_list_aod2[1] = 0x00,
#endif
		//.esd_read_use_hs = 1,
	},
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,
	.ovl_wcg_for_moto_colormode = 1,
	.physical_width_um = 71868,
	.physical_height_um = 156618,
	.lp_perline_en = 1,
	.vdo_per_frame_lp_enable = 1,
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.dsc_param_load_mode = 0, //0: default flow; 1: key param only; 2: full control
	.dsc_params = {
		.enable = 1,
		.ver = 18,
		.slice_mode = 1,
		.rgb_swap = 0,
		.dsc_cfg = 40,	// As per panel spec requirement
		.rct_on = 1,
		.bit_per_channel = 10,
		.dsc_line_buf_depth = 11,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = 2772,
		.pic_width = 1272,
		.slice_height = 12,
		.slice_width = 636,
		.chunk_size = 636,
		.xmit_delay = 512,
		.dec_delay = 283,
		.scale_value = 32,
		.increment_interval = 625,
		.decrement_interval = 8,
		.line_bpg_offset = 1,
		.nfl_bpg_offset = 187,
		.slice_bpg_offset = 1842,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 7,
		.flatness_maxqp = 16,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 15,
		.rc_quant_incr_limit1 = 15,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,

		.ext_pps_cfg = {
			.enable = 1,
			.rc_buf_thresh = vtdr6126a_vdo_buf_thresh,
			.range_min_qp = vtdr6126a_vdo_range_min_qp,
			.range_max_qp = vtdr6126a_vdo_range_max_qp,
			.range_bpg_ofs = vtdr6126a_vdo_range_bpg_ofs,
		},
	},

	.data_rate = 1160,
	.lfr_enable = 0,
	.lfr_minimum_fps = 60,

	.change_fps_by_vfp_send_cmd = 1,
	.fps_switch_cmd_to_vdo_data_delay_us = 10,
	.dyn_fps = {
		.switch_en = 0,
		.vact_timing_fps = 144,
		.dfps_cmd_grp_table[0] = {2, {0x6C, 0x00} },
		.dfps_cmd_grp_size = 1,
	},

	.panel_cellid_reg = 0x5A,
	.panel_cellid_offset_reg = 0x65,
	.panel_cellid_len = 23,
	.panel_ver = 1,
	.panel_name = "csot_vtdr6126a_678_vdo_1272_2772",
	.panel_supplier = "csot-vtdr6126a",

	.check_panel_feature = 1,
	.pcd_params = {
		.check_en = 1,
		.reg_rlen = PCD_REG_LEN,
		.reg_offset = PCD_REG_OFFSET,
		.reg = PCD_READ_REG,
		.reg_read_cmd_table_size = 1,
		.reg_read_cmd_table[0] = {3, {0xF0, 0xAA, 0x12}},
//		.reg_read_cmd_table[1] = {2, {0x65, 0x04}},
		.reg_read_delay_ms = 20,
		.check_interval_in_mins = PCD_REG_CHECK_INTERVAL_MINS,
	},
};
#endif

#if 1 // 60/90
static struct mtk_panel_params ext_params_60hz = {
	.pll_clk = 580,
	//.vfp_low_power = 4180,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.hs_read_bta_with_hsclk = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x66,
		.count = 2,
		.para_list[0] = 0x00,
		.para_list[1] = 0x00,
		.mask_list[0] = 0xFB,
#if AOD_ESD_EN
		.para_list_aod[0] = 0x08,
		.para_list_aod[1] = 0x00,
		.esd_check_aod_enable = 1,
		.esd_aod_para2 = 1,
		.para_list_aod2[0] = 0x09,
		.para_list_aod2[1] = 0x00,
#endif
		//.esd_read_use_hs = 1,
	},
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,
	.ovl_wcg_for_moto_colormode = 1,
	.physical_width_um = 71868,
	.physical_height_um = 156618,
	.lp_perline_en = 1,
	.vdo_per_frame_lp_enable = 1,
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.dsc_param_load_mode = 0, //0: default flow; 1: key param only; 2: full control
	.dsc_params = {
		.enable = 1,
		.ver = 18,
		.slice_mode = 1,
		.rgb_swap = 0,
		.dsc_cfg = 40,
		.rct_on = 1,
		.bit_per_channel = 10,
		.dsc_line_buf_depth = 11,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = 2772,
		.pic_width = 1272,
		.slice_height = 12,
		.slice_width = 636,
		.chunk_size = 636,
		.xmit_delay = 512,
		.dec_delay = 283,
		.scale_value = 32,
		.increment_interval = 625,
		.decrement_interval = 8,
		.line_bpg_offset = 1,
		.nfl_bpg_offset = 187,
		.slice_bpg_offset = 1842,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 7,
		.flatness_maxqp = 16,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 15,
		.rc_quant_incr_limit1 = 15,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,

		.ext_pps_cfg = {
			.enable = 1,
			.rc_buf_thresh = vtdr6126a_vdo_buf_thresh,
			.range_min_qp = vtdr6126a_vdo_range_min_qp,
			.range_max_qp = vtdr6126a_vdo_range_max_qp,
			.range_bpg_ofs = vtdr6126a_vdo_range_bpg_ofs,
		},
	},

	.data_rate = 1160,
	.lfr_enable = 0,
	.lfr_minimum_fps = 60,
	.change_fps_by_vfp_send_cmd = 1,
	.fps_switch_cmd_to_vdo_data_delay_us = 10,
	.dyn_fps = {
		.switch_en = 0,
		.vact_timing_fps = 120,
		.dfps_cmd_grp_table[0] = {2, {0x6C, 0x03} },
		.dfps_cmd_grp_size = 1,
	},

	.panel_cellid_reg = 0x5A,
	.panel_cellid_offset_reg = 0x65,
	.panel_cellid_len = 23,
	.panel_ver = 1,
	.panel_name = "csot_vtdr6126a_678_vdo_1272_2772",
	.panel_supplier = "csot-vtdr6126a",

	.check_panel_feature = 1,
	.pcd_params = {
		.check_en = 1,
		.reg_rlen = PCD_REG_LEN,
		.reg_offset = PCD_REG_OFFSET,
		.reg = PCD_READ_REG,
		.reg_read_cmd_table_size = 1,
		.reg_read_cmd_table[0] = {3, {0xF0, 0xAA, 0x12}},
//		.reg_read_cmd_table[1] = {2, {0x65, 0x04}},
		.reg_read_delay_ms = 20,
		.check_interval_in_mins = PCD_REG_CHECK_INTERVAL_MINS,
	},
};

static struct mtk_panel_params ext_params_90hz = {
	.pll_clk = 580,
	//.vfp_low_power = 2578,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.hs_read_bta_with_hsclk = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x66,
		.count = 2,
		.para_list[0] = 0x00,
		.para_list[1] = 0x00,
		.mask_list[0] = 0xFB,
#if AOD_ESD_EN
		.para_list_aod[0] = 0x08,
		.para_list_aod[1] = 0x00,
		.esd_check_aod_enable = 1,
		.esd_aod_para2 = 1,
		.para_list_aod2[0] = 0x09,
		.para_list_aod2[1] = 0x00,
#endif
		//.esd_read_use_hs = 1,
	},
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,
	.ovl_wcg_for_moto_colormode = 1,
	.physical_width_um = 71868,
	.physical_height_um = 156618,
	.lp_perline_en = 1,
	.vdo_per_frame_lp_enable = 1,
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.dsc_param_load_mode = 0, //0: default flow; 1: key param only; 2: full control
	.dsc_params = {
		.enable = 1,
		.ver = 18,
		.slice_mode = 1,
		.rgb_swap = 0,
		.dsc_cfg = 40,
		.rct_on = 1,
		.bit_per_channel = 10,
		.dsc_line_buf_depth = 11,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = 2772,
		.pic_width = 1272,
		.slice_height = 12,
		.slice_width = 636,
		.chunk_size = 636,
		.xmit_delay = 512,
		.dec_delay = 283,
		.scale_value = 32,
		.increment_interval = 625,
		.decrement_interval = 8,
		.line_bpg_offset = 1,
		.nfl_bpg_offset = 187,
		.slice_bpg_offset = 1842,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 7,
		.flatness_maxqp = 16,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 15,
		.rc_quant_incr_limit1 = 15,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,

		.ext_pps_cfg = {
			.enable = 1,
			.rc_buf_thresh = vtdr6126a_vdo_buf_thresh,
			.range_min_qp = vtdr6126a_vdo_range_min_qp,
			.range_max_qp = vtdr6126a_vdo_range_max_qp,
			.range_bpg_ofs = vtdr6126a_vdo_range_bpg_ofs,
		},
	},
	.data_rate = 1160,
	.lfr_enable = 0,
	.lfr_minimum_fps = 60,

	.change_fps_by_vfp_send_cmd = 1,
	.fps_switch_cmd_to_vdo_data_delay_us = 10,
	.dyn_fps = {
		.switch_en = 0,
		.vact_timing_fps = 120,
		.dfps_cmd_grp_table[0] = {2, {0x6C, 0x02} },
		.dfps_cmd_grp_size = 1,
	},

	.panel_cellid_reg = 0x5A,
	.panel_cellid_offset_reg = 0x65,
	.panel_cellid_len = 23,
	.panel_ver = 1,
	.panel_name = "csot_vtdr6126a_678_vdo_1272_2772",
	.panel_supplier = "csot-vtdr6126a",

	.check_panel_feature = 1,
	.pcd_params = {
		.check_en = 1,
		.reg_rlen = PCD_REG_LEN,
		.reg_offset = PCD_REG_OFFSET,
		.reg = PCD_READ_REG,
		.reg_read_cmd_table_size = 1,
		.reg_read_cmd_table[0] = {3, {0xF0, 0xAA, 0x12}},
//		.reg_read_cmd_table[1] = {2, {0x65, 0x04}},
		.reg_read_delay_ms = 20,
		.check_interval_in_mins = PCD_REG_CHECK_INTERVAL_MINS,
	},
};
#endif

static struct mtk_panel_params ext_params_120hz = {
	.pll_clk = 580,
	//.vfp_low_power = 2578,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.hs_read_bta_with_hsclk = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x66,
		.count = 2,
		.para_list[0] = 0x00,
		.para_list[1] = 0x00,
		.mask_list[0] = 0xFB,
#if AOD_ESD_EN
		.para_list_aod[0] = 0x08,
		.para_list_aod[1] = 0x00,
		.esd_check_aod_enable = 1,
		.esd_aod_para2 = 1,
		.para_list_aod2[0] = 0x09,
		.para_list_aod2[1] = 0x00,
#endif
		//.esd_read_use_hs = 1,
	},
	.lcm_color_mode = MTK_DRM_COLOR_MODE_DISPLAY_P3,
	.ovl_wcg_for_moto_colormode = 1,
	.physical_width_um = 71868,
	.physical_height_um = 156618,
	.lp_perline_en = 1,
	.vdo_per_frame_lp_enable = 1,
	.output_mode = MTK_PANEL_DSC_SINGLE_PORT,
	.dsc_param_load_mode = 0, //0: default flow; 1: key param only; 2: full control
	.dsc_params = {
		.enable = 1,
		.ver = 18,
		.slice_mode = 1,
		.rgb_swap = 0,
		.dsc_cfg = 40,
		.rct_on = 1,
		.bit_per_channel = 10,
		.dsc_line_buf_depth = 11,
		.bp_enable = 1,
		.bit_per_pixel = 128,
		.pic_height = 2772,
		.pic_width = 1272,
		.slice_height = 12,
		.slice_width = 636,
		.chunk_size = 636,
		.xmit_delay = 512,
		.dec_delay = 283,
		.scale_value = 32,
		.increment_interval = 625,
		.decrement_interval = 8,
		.line_bpg_offset = 1,
		.nfl_bpg_offset = 187,
		.slice_bpg_offset = 1842,
		.initial_offset = 6144,
		.final_offset = 4336,
		.flatness_minqp = 7,
		.flatness_maxqp = 16,
		.rc_model_size = 8192,
		.rc_edge_factor = 6,
		.rc_quant_incr_limit0 = 15,
		.rc_quant_incr_limit1 = 15,
		.rc_tgt_offset_hi = 3,
		.rc_tgt_offset_lo = 3,

		.ext_pps_cfg = {
			.enable = 1,
			.rc_buf_thresh = vtdr6126a_vdo_buf_thresh,
			.range_min_qp = vtdr6126a_vdo_range_min_qp,
			.range_max_qp = vtdr6126a_vdo_range_max_qp,
			.range_bpg_ofs = vtdr6126a_vdo_range_bpg_ofs,
		},
	},
	.data_rate = 1160,
	.lfr_enable = 0,
	.lfr_minimum_fps = 60,
	.change_fps_by_vfp_send_cmd = 1,
	.fps_switch_cmd_to_vdo_data_delay_us = 10,
	.dyn_fps = {
		.switch_en = 0,
		.vact_timing_fps = 120,
		.dfps_cmd_grp_table[0] = {2, {0x6C, 0x01} },
		.dfps_cmd_grp_size = 1,
	},

	.panel_cellid_reg = 0x5A,
	.panel_cellid_offset_reg = 0x65,
	.panel_cellid_len = 23,
	.panel_ver = 1,
	.panel_name = "csot_vtdr6126a_678_vdo_1272_2772",
	.panel_supplier = "csot-vtdr6126a",

	.check_panel_feature = 1,
	.pcd_params = {
		.check_en = 1,
		.reg_rlen = PCD_REG_LEN,
		.reg_offset = PCD_REG_OFFSET,
		.reg = PCD_READ_REG,
		.reg_read_cmd_table_size = 1,
		.reg_read_cmd_table[0] = {3, {0xF0, 0xAA, 0x12}},
//		.reg_read_cmd_table[1] = {2, {0x65, 0x04}},
		.reg_read_delay_ms = 20,
		.check_interval_in_mins = PCD_REG_CHECK_INTERVAL_MINS,
	},
};

static int panel_ata_check(struct drm_panel *panel)
{
	/* Customer test by own ATA tool */
	return 1;
}

#if OD_SUPPORT
#define PANEL_OD_BL_THRESHOLD		 2168		// set PANEL_OD_BL_THRESHOLD 2168(0x878) per OP. When bl level low, set OD on, otherwise set OD off.

static struct mtk_panel_para_table panel_od_off[] = {
	{2, {0xA4, 0x01}},
	{3, {0xF0, 0xAA,0x19}},
	{2, {0xC0, 0x00}},
	{3, {0xF0, 0xAA,0x00}},
	{2, {0xA4, 0x00}},
	{2, {0xA6, 0x01}},
};

static struct mtk_panel_para_table panel_od_on[] = {
	{2, {0xA4, 0x01}},
	{3, {0xF0, 0xAA,0x19}},
	{2, {0xC0, 0xA2}},
	{3, {0xF0, 0xAA,0x00}},
	{2, {0xA4, 0x00}},
	{2, {0xA6, 0x01}},
};

static int panel_od_set_cmds(struct lcm *ctx, void *dsi, dcs_write_gce cb, void *handle, u8 od_en)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;

	if (!ctx) {
		pr_info("%s: ctx NULL return\n", __func__);
		return 0;
	}

#if AOD_ENABLE
	if (atomic_read(&ctx->doze_enable) && od_en) {
		//skip set OD ON when doze enable
		pr_debug("%s: skip od_en:%d in AOD\n", __func__, od_en);
		return 0;
	}
#endif

	if (od_en) {
		para_count = sizeof(panel_od_on) / sizeof(struct mtk_panel_para_table);
		pTable = panel_od_on;
	}
	else {
		para_count = sizeof(panel_od_off) / sizeof(struct mtk_panel_para_table);
		pTable = panel_od_off;
	}

	cb(dsi, handle, pTable, para_count);
	atomic_set(&ctx->od_mode, od_en);
	pr_info("%s: od_mode %d\n", __func__, atomic_read(&ctx->od_mode));

	return 0;
}

static int panel_od_update_by_bl(struct lcm *ctx, void *dsi, dcs_write_gce cb, void *handle, unsigned int level)
{
	if (!ctx) {
		pr_info("%s: ctx NULL return\n", __func__);
		return 0;
	}

	if (!level) {
		//skip set OD when level 0
		return 0;
	}

	u8 od_last_state = atomic_read(&ctx->od_mode);

	if ((level <= PANEL_OD_BL_THRESHOLD) && !od_last_state)
		panel_od_set_cmds(ctx, dsi, cb, handle, 1);
	else if ((level > PANEL_OD_BL_THRESHOLD) && od_last_state)
		panel_od_set_cmds(ctx, dsi, cb, handle, 0);

	return 0;
}
#endif	//OD_SUPPORT

#define AOD_LIGHT_MODE_BL_HIGH		0	// High brightness 160nit
#define AOD_LIGHT_MODE_BL_MID		1	// Mid brightness 60nit
#define AOD_LIGHT_MODE_BL_LOW		2	// Low brightness 5nit

#if AOD_ENABLE
static unsigned int current_aod_light_mode = 3;
static int lcm_get_aod_light_mode_by_bl(unsigned int level) {
	int aod_light_mode;

	if (level > 7300)
		aod_light_mode = AOD_LIGHT_MODE_BL_HIGH;
	else if (level > 4400)
		aod_light_mode = AOD_LIGHT_MODE_BL_MID;
	else
		aod_light_mode = AOD_LIGHT_MODE_BL_LOW;

	return aod_light_mode;
}
#endif

static int lcm_setbacklight_cmdq(void *dsi, dcs_write_gce cb,
	void *handle, unsigned int level)
{
	struct lcm *ctx = g_ctx;
	char bl_tb[] = {0x51, 0x3F, 0xff};
#if AOD_ENABLE
	char bl_tb_aod[] = {0x6D, 0x02};
	unsigned int aod_light_mode = 0;
#endif

	if (atomic_read(&ctx->hbm_apl_mode) && level) {
		pr_info("hbm_apl_mode = %d, skip backlight(%d)\n", atomic_read(&ctx->hbm_apl_mode), level);
		atomic_set(&ctx->current_bl, level);
		return 0;
	}

	if (!cb)
		return -1;

	bl_tb[1] = (level >> 8) & 0x3F;
	bl_tb[2] = level & 0xFF;
	cb(dsi, handle, bl_tb, ARRAY_SIZE(bl_tb));

	int bl_log = 1;
#if AOD_ENABLE
	if (level) {
		aod_light_mode = lcm_get_aod_light_mode_by_bl(level);

		if (current_aod_light_mode != aod_light_mode) {
			current_aod_light_mode = aod_light_mode;
			//set aod_light_mode when doze
			int doze_en = atomic_read(&ctx->doze_enable);
			int doze_start = atomic_read(&ctx->doze_starting);
			if (doze_en || doze_start) {
				bl_tb_aod[1] = aod_light_mode;
				cb(dsi, handle, bl_tb_aod, ARRAY_SIZE(bl_tb_aod));
				pr_info("%s: backlight_level %d, doze_enable %d, aod_light_mode %d\n", __func__, level, doze_en, aod_light_mode);
				bl_log = 0;
			}
		}
	}
#endif
	if (bl_log)
		pr_info("%s backlight level = %d\n",__func__,level);

#if OD_SUPPORT
	panel_od_update_by_bl(ctx, dsi, cb, handle, level);
#endif

	if (!(atomic_read(&ctx->current_bl) && level)) {
#if UEVENT_SUPPORT
		char *envp[2];
		char brightness[36];
		struct mtk_dsi * mtk_dsi = (struct mtk_dsi *) dsi;

		snprintf(brightness, 36, "SOURCE=backlight-%u", level);
		envp[0] = brightness;
		envp[1] = NULL;
		kobject_uevent_env(&mtk_dsi->dev->kobj, KOBJ_CHANGE, envp);
#endif
		pr_info("backlight changed from %u to %u\n", atomic_read(&ctx->current_bl),level);
	} else
		pr_debug("backlight changed from %u to %u\n", atomic_read(&ctx->current_bl), level);

	atomic_set(&ctx->current_bl, level);
	if (!level)
		atomic_set(&ctx->hbm_mode, 0);
	return 0;
}

static int panel_ext_reset(struct drm_panel *panel, int on)
{
	struct lcm *ctx = panel_to_lcm(panel);

	ctx->reset_gpio =
		devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	gpiod_set_value(ctx->reset_gpio, on);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

	return 0;
}

struct drm_display_mode *get_mode_by_id(struct drm_connector *connector,
	unsigned int mode)
{
	struct drm_display_mode *m;
	unsigned int i = 0;

	list_for_each_entry(m, &connector->modes, head) {
		if (i == mode)
			return m;
		i++;
	}
	return NULL;
}

static int mtk_panel_ext_param_set(struct drm_panel *panel,
			struct drm_connector *connector, unsigned int mode)
{
	struct mtk_panel_ext *ext = find_panel_ext(panel);
	int ret = 0;
	int dst_fps = 0;
	struct drm_display_mode *m = get_mode_by_id(connector, mode);
	struct lcm *ctx = panel_to_lcm(panel);

	dst_fps = m ? drm_mode_vrefresh(m) : -EINVAL;

	pr_info("%s: dst_fps %d\n", __func__, dst_fps);
#if 1 //TBD 60/90
	if (dst_fps == 60) {
		ext->params = &ext_params_60hz;
	} else if (dst_fps == 90) {
		ext->params = &ext_params_90hz;
	} else if (dst_fps == 120) {
		ext->params = &ext_params_120hz;
#if FPS_144HZ_EN
	} else if (dst_fps == 144) {
		ext->params = &ext_params_144hz;
#endif
	} else {
		pr_warn("%s, dst_fps %d unsupport\n", __func__, dst_fps);
		ret = -EINVAL;
	}
#endif

	if (!ret)
		atomic_set(&ctx->current_fps, drm_mode_vrefresh(m));
	return ret;
}

static int mtk_panel_ext_param_get(struct drm_panel *panel,
	struct drm_connector *connector,
	struct mtk_panel_params **ext_param,
	unsigned int mode)
{
	int ret = 0;
	struct drm_display_mode *m = get_mode_by_id(connector, mode);
	struct lcm *ctx = panel_to_lcm(panel);

	//*ext_param = &ext_params_120hz;
#if 1 // 60/90/120
	if (drm_mode_vrefresh(m) == 120)
		*ext_param = &ext_params_120hz;
	else if (drm_mode_vrefresh(m) == 90)
		*ext_param = &ext_params_90hz;
	else if (drm_mode_vrefresh(m) == 60)
		*ext_param = &ext_params_60hz;
#if FPS_144HZ_EN
	else if (drm_mode_vrefresh(m) == 144)
		*ext_param = &ext_params_144hz;
#endif
	else
		ret = 1;
#endif

	if (!ret)
		atomic_set(&ctx->current_fps, drm_mode_vrefresh(m));

	return ret;
}

#define REAL_MODE_NUM           (3)
int mtk_scaling_mode_mapping(int mode_idx)
{
	return (mode_idx % REAL_MODE_NUM);
}

static struct mtk_panel_para_table panel_lhbm_on[] = {
	{5, {0x63, 0x0f, 0xff, 0x0f, 0xa0}},
	{2, {0x62, 0x03}},

};

static struct mtk_panel_para_table panel_lhbm_off[] = {
	{2, {0x62, 0x00}},
	{3, {0x51, 0x03, 0xff}},

};

static int panel_lhbm_set_cmdq(void *dsi, dcs_grp_write_gce cb, void *handle, uint32_t on, uint32_t bl_level, uint32_t fps)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;
	struct mtk_panel_para_table *pTable_alpha;
	unsigned int alpha = 0;

	if (on) {
		if (bl_level <= 0x0DBF) {
			pTable_alpha = &panel_lhbm_on[0];

			alpha = lhbm_alpha[bl_level];

			pTable_alpha->para_list[1] = (alpha >> 8) & 0xFF;
			pTable_alpha->para_list[2] = alpha & 0xFF;
			pTable_alpha->para_list[3] = 0x0D;
			pTable_alpha->para_list[4] = 0xC0;
			pr_info("%s: backlight %d=0x%02x alpha:0x%04x, alpha para: 0x%02x 0x%02x 0x%02x 0x%02x\n", __func__, bl_level, bl_level, alpha, pTable_alpha->para_list[1], pTable_alpha->para_list[2], pTable_alpha->para_list[3], pTable_alpha->para_list[4]);

			para_count = sizeof(panel_lhbm_on) / sizeof(struct mtk_panel_para_table);
			pTable = panel_lhbm_on;
		} else {
			pTable_alpha = &panel_lhbm_on[0];

			pTable_alpha->para_list[1] = 0x10;
			pTable_alpha->para_list[2] = 0x00;
			pTable_alpha->para_list[3] = (bl_level >> 8) & 0xFF;
			pTable_alpha->para_list[4] = bl_level & 0xFF;

			pr_info("%s: backlight %d=0x%02x alpha para: 0x%02x 0x%02x 0x%02x 0x%02x\n", __func__, bl_level, bl_level, pTable_alpha->para_list[1], pTable_alpha->para_list[2], pTable_alpha->para_list[3], pTable_alpha->para_list[4]);
			para_count = sizeof(panel_lhbm_on) / sizeof(struct mtk_panel_para_table);
			pTable = panel_lhbm_on;
		}

	  cb(dsi, handle, pTable, para_count);

	} else {

			pTable_alpha = &panel_lhbm_off[1];
			pTable_alpha->para_list[1] = (bl_level >> 8) & 0xFF;
			pTable_alpha->para_list[2] = bl_level & 0xFF;

			para_count = sizeof(panel_lhbm_off) / sizeof(struct mtk_panel_para_table);
			pTable = panel_lhbm_off;
			cb(dsi, handle, pTable, para_count);
	}
	return 0;

}

//set HBM APL ON for APL5200 1800nit with DSC 51 cmd 0x3FFC (16380).
static struct mtk_panel_para_table panel_hbm_apl_on[] = {
	{3, {0x51, 0x3F, 0xFC}},
};

//set HBM APL off to normal 500nit with DSC 51 cmd 0x2C50 (11344).
static struct mtk_panel_para_table panel_hbm_apl_off[] = {
	{3, {0x51, 0x2C, 0x50}},
};

static int panel_hbm_apl_set_cmds(struct lcm *ctx, void *dsi, dcs_grp_write_gce cb, void *handle, u8 apl_status)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;

	if (!ctx) {
		pr_info("%s: ctx NULL return\n", __func__);
		return 0;
	}

#if AOD_ENABLE
	if (atomic_read(&ctx->doze_enable)) {
		//skip set hbm apl when doze enable
		pr_info("%s: skip apl cmd:%d in AOD\n", __func__, apl_status);
		return 0;
	}
#endif

	if (apl_status) {
		para_count = sizeof(panel_hbm_apl_on) / sizeof(struct mtk_panel_para_table);
		pTable = panel_hbm_apl_on;
	}
	else {
		para_count = sizeof(panel_hbm_apl_off) / sizeof(struct mtk_panel_para_table);
		pTable = panel_hbm_apl_off;
	}

	cb(dsi, handle, pTable, para_count);
	atomic_set(&ctx->hbm_apl_mode, apl_status);
	pr_info("%s: hbm_apl_mode %d\n", __func__, atomic_read(&ctx->hbm_apl_mode));

	return 0;
}

static int panel_hbm_set_cmdq(struct lcm *ctx, void *dsi, dcs_grp_write_gce cb, void *handle, uint32_t hbm_state)
{
	//struct mtk_panel_para_table hbm_on_table = {3, {0x51, 0x0F, 0xFF}};
	unsigned int level = atomic_read(&ctx->current_bl);
	unsigned int fps = atomic_read(&ctx->current_fps);

	if (hbm_state > 2) return -1;

	pr_info("%s: hbm_state:%d\n", __func__, hbm_state);
	switch (hbm_state)
	{
		case 0:
			if (ctx->lhbm_en){
				panel_lhbm_set_cmdq(dsi, cb, handle, 0, level,  fps);
			}

			//apl off
			if (atomic_read(&ctx->hbm_apl_mode)) {
				panel_hbm_apl_set_cmds(ctx, dsi, cb, handle, 0);
			}

			break;
		case 1:
			if (ctx->lhbm_en) {
				panel_lhbm_set_cmdq(dsi, cb, handle, 0, level,  fps);
			}

			//apl on
			if (!atomic_read(&ctx->hbm_apl_mode)) {
				panel_hbm_apl_set_cmds(ctx, dsi, cb, handle, 1);
			}

			break;
		case 2:
			if (ctx->lhbm_en){
				panel_lhbm_set_cmdq(dsi, cb, handle, 1, level,  fps);
			}
			break;
		default:
			break;
	}

	atomic_set(&ctx->hbm_mode, hbm_state);
	return 0;
}

static struct mtk_panel_para_table panel_dc_off[] = {
	{2, {0x5e, 0x00}},
};

static struct mtk_panel_para_table panel_dc_on[] = {
	{2, {0x5e, 0x01}},
};

static int pane_dc_set_cmdq(struct lcm *ctx, void *dsi, dcs_grp_write_gce cb, void *handle, uint32_t dc_state)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;

	if (dc_state) {
		para_count = sizeof(panel_dc_on) / sizeof(struct mtk_panel_para_table);
		pTable = panel_dc_on;
	} else {
		para_count = sizeof(panel_dc_off) / sizeof(struct mtk_panel_para_table);
		pTable = panel_dc_off;
	}
	cb(dsi, handle, pTable, para_count);
	atomic_set(&ctx->dc_mode, dc_state);
	pr_info("%s: current_fps %d\n", __func__, atomic_read(&ctx->current_fps));
	return 0;
}

static int panel_feature_set(struct drm_panel *panel, void *dsi,
			      dcs_grp_write_gce cb, void *handle, struct panel_param_info param_info)
{

	struct lcm *ctx = panel_to_lcm(panel);
	int ret = 0;
	if ((!cb) || (!ctx->enabled))
		return -1;
	pr_info("%s: set feature %d to %d\n", __func__, param_info.param_idx, param_info.value);

	switch (param_info.param_idx) {
		case PARAM_CABC:
			break;
		case PARAM_ACL:
			ret = -1;
			break;
		case PARAM_HBM:
			atomic_set(&ctx->hbm_mode, param_info.value);
			panel_hbm_set_cmdq(ctx, dsi, cb, handle, param_info.value);
			break;
		case PARAM_DC:
			pane_dc_set_cmdq(ctx, dsi, cb, handle, param_info.value);
			atomic_set(&ctx->dc_mode, param_info.value);
			break;
		default:
			ret = -1;
			break;
	}
	pr_info("%s: set feature %d to %d success\n", __func__, param_info.param_idx, param_info.value);
	return ret;
}

static int panel_feature_get(struct drm_panel *panel, struct panel_param_info *param_info){

	struct lcm *ctx = panel_to_lcm(panel);
	int ret = 0;

	switch (param_info->param_idx) {
		case PARAM_CABC:
			break;
		case PARAM_ACL:
			ret = -1;
			break;
		case PARAM_HBM:
			param_info->value = atomic_read(&ctx->hbm_mode);
			break;
		case PARAM_DC:
			param_info->value = atomic_read(&ctx->dc_mode);
			break;
		default:
			ret = -1;
			break;
	}
	return ret;

}

#if PCD_CQA_EN
static struct mtk_panel_para_table panel_pcd_on[] = {
	{3, {0xF0, 0xAA, 0x12}},
	{3, {0xD0, 0x08, 0x02}},
};

static struct mtk_panel_para_table panel_pcd_off[] = {
	{3, {0xF0, 0xAA, 0x12}},
	{3, {0xD0, 0x00, 0x00}},
	{3, {0xF0, 0xAA, 0x00}},
};

static int panel_pcd_get(struct drm_panel *panel, int *state)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (!ctx)
		return -1;

	*state = atomic_read(&ctx->pcd_mode);

	return 0;
}

static int panel_pcd_set_cmdq(struct drm_panel *panel, void *dsi,
			      dcs_grp_write_gce cb, void *handle, int en)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;
	struct lcm *ctx = panel_to_lcm(panel);

	if (!cb)
		return -1;

	if (atomic_read(&ctx->pcd_mode) == en) {
		return 0;
	}

	if(en){
		para_count = sizeof(panel_pcd_on) / sizeof(struct mtk_panel_para_table);
		pTable = panel_pcd_on;
	} else {
		para_count = sizeof(panel_pcd_off) / sizeof(struct mtk_panel_para_table);
		pTable = panel_pcd_off;
	}

	cb(dsi, handle, pTable, para_count);

	atomic_set(&ctx->pcd_mode, en);

	pr_info("%s: set panel pcd to %d success\n", __func__, en);
	return 0;
}
#endif //PCD_CQA_EN

#if PCD_REG_READ_EN
static struct mtk_panel_para_table panel_pcd_enable[] = {
	{3, {0xF0, 0xAA, 0x12}},
	{3, {0xD0, 0x08, 0x02}},
};
static struct mtk_panel_para_table panel_pcd_disable[] = {
	{3, {0xF0, 0xAA, 0x12}},
	{3, {0xD0, 0x00, 0x00}},
	{3, {0xF0, 0xAA, 0x00}},
};

static int panel_pcd_enable_cmdq(struct drm_panel *panel, void *dsi,
			      dcs_grp_write_gce cb, void *handle, bool en)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;

	pr_debug("%s: pcd en:%d\n", __func__, en);
	if (!cb)
		return -1;

	if(en) {
		para_count = sizeof(panel_pcd_enable) / sizeof(struct mtk_panel_para_table);
		pTable = panel_pcd_enable;
	} else {
		para_count = sizeof(panel_pcd_disable) / sizeof(struct mtk_panel_para_table);
		pTable = panel_pcd_disable;
	}

	cb(dsi, handle, pTable, para_count);

	pr_info("%s: set panel pcd to %d success\n", __func__, en);
	return 0;
}

static int panel_pcd_status_get(struct drm_panel *panel, int* status)
{
	struct lcm *ctx = panel_to_lcm(panel);

	if (!ctx)
		return -1;

	*status = atomic_read(&ctx->pcd_status);
	return 0;
}

#define PCD_REG_VALUE_MAX 0x85
#define PCD_REG_VALUE_MIN 0x80

static int panel_pcd_reg_value_parse(struct drm_panel *panel, u8 *reg_value)
{
	u8 pcd_reg_value = 0;
	struct lcm *ctx = panel_to_lcm(panel);

	if (!reg_value)
		return -1;

	pr_debug("%s: pcd read len:%d, offset:%d\n", __func__, PCD_REG_LEN, PCD_REG_OFFSET);

	pcd_reg_value = reg_value[0] & 0xFF;
	if ((pcd_reg_value > PCD_REG_VALUE_MAX) || (pcd_reg_value < PCD_REG_VALUE_MIN)) {
			atomic_set(&ctx->pcd_status, 0);
	} else {
			atomic_set(&ctx->pcd_status, 1);
	}
	pr_info("%s: pcd_reg_value = 0x%02X, pcd_status:%d\n", __func__, pcd_reg_value, atomic_read(&ctx->pcd_status));

	return 0;
}
#endif //PCD_REG_READ_EN

static int panel_ext_init_power(struct drm_panel *panel)
{
	int ret;
	struct lcm *ctx = panel_to_lcm(panel);

	ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_LOW);
	gpiod_set_value(ctx->reset_gpio, 0);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

	ret = gate_ic_Power_on(panel, 1);
	return ret;
}

static int panel_ext_powerdown(struct drm_panel *panel)
{
	struct lcm *ctx = panel_to_lcm(panel);

	pr_info("%s++ : lcm ctx prepared:%d\n", __func__, ctx->prepared);
	if (ctx->prepared) {
		pr_info("%s !prepared return\n", __func__);
	    return 0;
	}

	ctx->reset_gpio = devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_LOW);
	gpiod_set_value(ctx->reset_gpio, 0);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);
	usleep_range(2000, 2001);
	gate_ic_Power_on(panel, 0);

	pr_info("%s-- :lcm:\n", __func__);
	return 0;
}

#if AOD_ENABLE
static struct mtk_panel_para_table aod_en_start_cmd[] = {
		{1, {0x28}},
		{2, {0x6F, 0x02}},
		{1, {0x39}},
		{2, {0x6D, 0x01}},
	};

static int panel_doze_enable_start(struct drm_panel *panel, void *dsi, dcs_write_gce cb,
	void *handle)
{
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;
	struct lcm *ctx = panel_to_lcm(panel);
	unsigned int i = 0;

	if (!cb)
		return -1;

	atomic_set(&ctx->doze_starting, 1);
	para_count = sizeof(aod_en_start_cmd) / sizeof(struct mtk_panel_para_table);
	pr_info("%s: para_count %d\n", __func__, para_count);

	for(i = 0; i < para_count; i++) {
		pTable = &aod_en_start_cmd[i];
		if (0x6D == pTable->para_list[0]) {
			if (current_aod_light_mode > 2)
				current_aod_light_mode = lcm_get_aod_light_mode_by_bl(atomic_read(&ctx->current_bl));

			//set AOD light mode
			pTable->para_list[1] = current_aod_light_mode;
			pr_info("%s: para: 0x%02X, count %d, aod_light_mode:%d\n", __func__, pTable->para_list[0], pTable->count, current_aod_light_mode);
		}
		else
			pr_info("%s: para: 0x%02X, count %d\n", __func__, pTable->para_list[0], pTable->count);

		cb(dsi, handle, pTable->para_list, pTable->count);
	}

	usleep_range(17 * 1000, 18 * 1000);
	return 0;
}

static struct mtk_panel_para_table aod_en_cmd[] = {
		{3, {0x44,0x06,0x8C} },
		{1, {0x29}},
	};

static int panel_doze_enable(struct drm_panel *panel, void *dsi, dcs_write_gce cb,
	void *handle)
{
	struct lcm *ctx = panel_to_lcm(panel);
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;
	unsigned int i = 0;

	pr_info("%s: %d -> %d, aod light_mode:%d\n", __func__, atomic_read(&ctx->doze_enable), 1, current_aod_light_mode);

	if (!cb)
		return -1;

	para_count = sizeof(aod_en_cmd) / sizeof(struct mtk_panel_para_table);

	pr_info("%s: para_count %d\n", __func__, para_count);

	for(i = 0; i < para_count; i++) {
		pTable = &aod_en_cmd[i];
		pr_info("%s: para: 0x%x , count %d\n", __func__, pTable->para_list[0], pTable->count);
		cb(dsi, handle, pTable->para_list, pTable->count);
	}

	atomic_set(&ctx->doze_enable, 1);
	atomic_set(&ctx->doze_starting, 0);

#if OD_SUPPORT
	if (atomic_read(&ctx->od_mode)) {
		//disable OD in AOD
		panel_od_set_cmds(ctx, dsi, cb, handle, 0);
	}
#endif

	return 0;
}

static struct mtk_panel_para_table aod_disable_cmd[] = {
		{2, {0xA4,0x01} },
		{1, {0x38} },
		{2, {0x6F,0x01} },
		{3, {0x44,0x00,0x00} },
		{2, {0xA4,0x00} },
		{2, {0xA6,0x01} },
	};

static int panel_doze_disable(struct drm_panel *panel, void *dsi, dcs_write_gce cb,
	void *handle)
{
	struct lcm *ctx = panel_to_lcm(panel);
	unsigned int para_count = 0;
	struct mtk_panel_para_table *pTable;
	unsigned int i = 0;

	pr_info("%s: %d -> %d\n", __func__, atomic_read(&ctx->doze_enable), 0);

	if (!cb)
		return -1;

	para_count = sizeof(aod_disable_cmd) / sizeof(struct mtk_panel_para_table);

	pr_info("%s: para_count %d\n", __func__, para_count);

	for(i = 0; i < para_count; i++) {
		pTable = &aod_disable_cmd[i];
		pr_info("%s: para: 0x%x , count %d\n", __func__, pTable->para_list[0], pTable->count);
		cb(dsi, handle, pTable->para_list, pTable->count);
	}

	atomic_set(&ctx->doze_enable, 0);
	atomic_set(&ctx->doze_starting, 0);

#if OD_SUPPORT
	panel_od_update_by_bl(ctx, dsi, cb, handle, atomic_read(&ctx->current_bl));
#endif

	usleep_range(70 * 1000, 71 * 1000);

	return 0;
}

static unsigned long panel_doze_get_mode_flags(struct drm_panel *panel,
	int doze_en)
{
	unsigned long mode_flags;

	if (doze_en) {
		mode_flags = MIPI_DSI_MODE_NO_EOT_PACKET
		       | MIPI_DSI_CLOCK_NON_CONTINUOUS;
	} else {
		mode_flags = MIPI_DSI_MODE_VIDEO
		       | MIPI_DSI_MODE_VIDEO_SYNC_PULSE
		       | MIPI_DSI_MODE_NO_EOT_PACKET
		       | MIPI_DSI_CLOCK_NON_CONTINUOUS;
	}
	pr_info("%s: mode_flags %ld\n", __func__, mode_flags);
	return mode_flags;
}
#endif

static struct mtk_panel_funcs ext_funcs = {
	.reset = panel_ext_reset,
	.set_backlight_cmdq = lcm_setbacklight_cmdq,
	.init_power = panel_ext_init_power,
	.power_down = panel_ext_powerdown,
	.ata_check = panel_ata_check,
	.ext_param_set = mtk_panel_ext_param_set,
	.ext_param_get = mtk_panel_ext_param_get,
	//.mode_switch = mode_switch,
	.panel_feature_set = panel_feature_set,
	.panel_feature_get = panel_feature_get,
	.scaling_mode_mapping = mtk_scaling_mode_mapping,
#if AOD_ENABLE
	.doze_get_mode_flags = panel_doze_get_mode_flags,
	.doze_enable_start = panel_doze_enable_start,
	.doze_disable = panel_doze_disable,
	.doze_enable = panel_doze_enable,
#endif
#if PCD_CQA_EN
	.panel_pcd_set_cmdq = panel_pcd_set_cmdq,
	.panel_pcd_get = panel_pcd_get,
#endif
#if PCD_REG_READ_EN
	.panel_pcd_enable_cmdq = panel_pcd_enable_cmdq,
	.panel_pcd_status_get = panel_pcd_status_get,
	.panel_pcd_reg_value_parse =panel_pcd_reg_value_parse,
#endif
};
#endif

static int lcm_get_modes(struct drm_panel *panel,
					struct drm_connector *connector)
{
	struct drm_display_mode *mode1;
	struct drm_display_mode *mode2;
	struct drm_display_mode *mode3;
#if FPS_144HZ_EN
	struct drm_display_mode *mode4;
#endif

	mode1 = drm_mode_duplicate(connector->dev, &mode_120hz);
	if (!mode1) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			 mode_120hz.hdisplay, mode_120hz.vdisplay,
			 drm_mode_vrefresh(&mode_120hz));
		return -ENOMEM;
	}

	drm_mode_set_name(mode1);
	mode1->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode1);

#if 1 // 60/90
	mode2 = drm_mode_duplicate(connector->dev, &mode_90hz);
	if (!mode2) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			 mode_90hz.hdisplay, mode_90hz.vdisplay,
			 drm_mode_vrefresh(&mode_90hz));
		return -ENOMEM;
	}

	drm_mode_set_name(mode2);
	mode2->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode2);

	mode3 = drm_mode_duplicate(connector->dev, &mode_60hz);
	if (!mode3) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			 mode_60hz.hdisplay, mode_60hz.vdisplay,
			 drm_mode_vrefresh(&mode_60hz));
		return -ENOMEM;
	}
	drm_mode_set_name(mode3);
	mode3->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode3);
#endif

#if FPS_144HZ_EN
	mode4 = drm_mode_duplicate(connector->dev, &mode_144hz);
	if (!mode4) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			 mode_144hz.hdisplay, mode_144hz.vdisplay,
			 drm_mode_vrefresh(&mode_144hz));
		return -ENOMEM;
	}

	drm_mode_set_name(mode4);
	mode4->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode4);
#endif

	connector->display_info.width_mm = 70;
	connector->display_info.height_mm = 154;

	return 1;
}

static const struct drm_panel_funcs lcm_drm_funcs = {
	.disable = lcm_disable,
	.unprepare = lcm_unprepare,
	.prepare = lcm_prepare,
	.enable = lcm_enable,
	.get_modes = lcm_get_modes,
};

static int lcm_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct device_node *dsi_node, *remote_node = NULL, *endpoint = NULL;
	struct lcm *ctx;
	struct device_node *backlight;
//	unsigned int value;
	int ret;
	const u32 *val;

	pr_info("%s+ lcm,csot,vtdr6126a,vdo,678\n", __func__);

	dsi_node = of_get_parent(dev->of_node);
	if (dsi_node) {
		endpoint = of_graph_get_next_endpoint(dsi_node, NULL);
		if (endpoint) {
			remote_node = of_graph_get_remote_port_parent(endpoint);
			if (!remote_node) {
				pr_info("No panel connected,skip probe lcm\n");
				return -ENODEV;
			}
			pr_info("device node name:%s\n", remote_node->name);
		}
	}
	if (remote_node != dev->of_node) {
		pr_info("%s+ skip probe due to not current lcm\n", __func__);
		return -ENODEV;
	}

	ctx = devm_kzalloc(dev, sizeof(struct lcm), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	mipi_dsi_set_drvdata(dsi, ctx);
	g_ctx = ctx;
	ctx->dev = dev;
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE |
			MIPI_DSI_MODE_NO_EOT_PACKET |
			MIPI_DSI_CLOCK_NON_CONTINUOUS;

	backlight = of_parse_phandle(dev->of_node, "backlight", 0);
	if (backlight) {
		ctx->backlight = of_find_backlight_by_node(backlight);
		of_node_put(backlight);

		if (!ctx->backlight)
			return -EPROBE_DEFER;
	}

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(dev, "cannot get reset-gpios %ld\n",
			 PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);
	}
	devm_gpiod_put(dev, ctx->reset_gpio);

	ctx->prepared = true;
	ctx->enabled = true;
	drm_panel_init(&ctx->panel, dev, &lcm_drm_funcs, DRM_MODE_CONNECTOR_DSI);

	drm_panel_add(&ctx->panel);

	val = of_get_property(dev->of_node, "panel-version", NULL);
	ctx->version = val ? be32_to_cpup(val) : 3;
	pr_info("%s: panel version 0x%x\n", __func__, ctx->version);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0)
		drm_panel_remove(&ctx->panel);

#if defined(CONFIG_MTK_PANEL_EXT)
	mtk_panel_tch_handle_reg(&ctx->panel);
	ret = mtk_panel_ext_create(dev, &ext_params_120hz, &ext_funcs, &ctx->panel);
	if (ret < 0)
		return ret;
#endif
	atomic_set(&ctx->hbm_mode, 0);
	atomic_set(&ctx->hbm_apl_mode, 0);
	atomic_set(&ctx->dc_mode, 0);
	atomic_set(&ctx->apl_mode, 0);
	atomic_set(&ctx->current_fps, 120);
	atomic_set(&ctx->pcd_mode, 0);
	atomic_set(&ctx->pcd_status, 1);

	ctx->seq_pre = 0;
	ctx->seq_dis = 0;
	ctx->seq_unp = 0;

	ctx->lhbm_en = 1;

	pr_info("%s: csot_vtdr6126a end\n", __func__);
	return ret;
}

static void lcm_remove(struct mipi_dsi_device *dsi)
{
	struct lcm *ctx = mipi_dsi_get_drvdata(dsi);
#if defined(CONFIG_MTK_PANEL_EXT)
	struct mtk_panel_ctx *ext_ctx = find_panel_ctx(&ctx->panel);
#endif

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);
#if defined(CONFIG_MTK_PANEL_EXT)
	mtk_panel_detach(ext_ctx);
	mtk_panel_remove(ext_ctx);
#endif

}

static const struct of_device_id lcm_of_match[] = {
	{
	    .compatible = "csot,vtdr6126a,vdo,678",
	},
	{}
};

MODULE_DEVICE_TABLE(of, lcm_of_match);

static struct mipi_dsi_driver lcm_driver = {
	.probe = lcm_probe,
	.remove = lcm_remove,
	.driver = {
		.name = "csot_vtdr6126a_678_vdo_1272_2772",
		.owner = THIS_MODULE,
		.of_match_table = lcm_of_match,
	},
};

module_mipi_dsi_driver(lcm_driver);

MODULE_AUTHOR("shaohua deng <shaohua.deng@mediatek.com>");
MODULE_DESCRIPTION("csot vtdr6126a VDO 120HZ OLED Panel Driver");
MODULE_LICENSE("GPL v2");
