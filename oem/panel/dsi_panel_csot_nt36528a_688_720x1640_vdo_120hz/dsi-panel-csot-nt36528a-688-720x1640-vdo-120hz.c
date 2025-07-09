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
#include <linux/of_gpio.h>
#include <linux/platform_device.h>
#include <linux/proc_fs.h>
#include "../backlight_i2c_map.h"
#include "../ocp2131_i2c.h"

#define CONFIG_MTK_PANEL_EXT
#if defined(CONFIG_MTK_PANEL_EXT)
//#include "../../../drivers/gpu/drm/mediatek/mediatek_v2/mtk_disp_aal.h"
#include "../../../drivers/gpu/drm/mediatek/mediatek_v2/mtk_panel_ext.h"
#include "../../../drivers/gpu/drm/mediatek/mediatek_v2/mtk_drm_graphics_base.h"
#endif

#ifdef CONFIG_MTK_ROUND_CORNER_SUPPORT
#include "../../../drivers/gpu/drm/mediatek/mediatek_v2/mtk_corner_pattern/mtk_data_hw_roundedpattern.h"
#endif

#if IS_ENABLED(CONFIG_OEM_DEVINFO)
#include "../../devinfo/dev_info.h"
#endif

#define ONTIM_LCM_OEM_CONFIG
#if defined(ONTIM_LCM_OEM_CONFIG)
int nvt_gesture_mode = 0;
EXPORT_SYMBOL(nvt_gesture_mode);
bool csot_nvt_probe_flag = false;
EXPORT_SYMBOL(csot_nvt_probe_flag);
#endif

#define OCP2131_REG_WRITE(add, data)	ocp2131_i2c_write_byte(add, data)

int hbm;
bool is_hbm;
int is_extra;
bool is_suspend;
static unsigned char extra_buf[16] = {0};
static unsigned char hbm_buf[16] = {0};
struct csot *ptx;

struct csot {
	struct device *dev;
	struct drm_panel panel;
	struct backlight_device *backlight;
	struct gpio_desc *reset_gpio;
	//struct gpio_desc *vddio_gpio;
	struct gpio_desc *bias_pos, *bias_neg;
	//struct gpio_desc *bl_en_gpio;

	bool prepared;
	bool enabled;

	int tp_rst_gpio;
	int error;
};

#define csot_dcs_write_seq(ctx, seq...) \
({\
	const u8 d[] = { seq };\
	BUILD_BUG_ON_MSG(ARRAY_SIZE(d) > 64, "DCS sequence too big for stack");\
	csot_dcs_write(ctx, d, ARRAY_SIZE(d));\
})

#define csot_dcs_write_seq_static(ctx, seq...) \
({\
	static const u8 d[] = { seq };\
	csot_dcs_write(ctx, d, ARRAY_SIZE(d));\
})

static inline struct csot *panel_to_lcm(struct drm_panel *panel)
{
	return container_of(panel, struct csot, panel);
}

static void csot_dcs_write(struct csot *ctx, const void *data, size_t len)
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
		dev_info(ctx->dev, "error %zd writing seq: %ph\n", ret, data);
		ctx->error = ret;
	}
}

#ifdef PANEL_SUPPORT_READBACK
static int csot_dcs_read(struct csot *ctx, u8 cmd, void *data, size_t len)
{
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	ssize_t ret;

	if (ctx->error < 0)
		return 0;

	ret = mipi_dsi_dcs_read(dsi, cmd, data, len);
	if (ret < 0) {
		dev_info(ctx->dev, "error %d reading dcs seq:(%#x)\n", ret, cmd);
		ctx->error = ret;
	}

	return ret;
}

static void csot_panel_get_data(struct csot *ctx)
{
	u8 buffer[3] = {0};
	static int ret;

	if (ret == 0) {
		ret = csot_dcs_read(ctx,  0x0A, buffer, 1);
		dev_info(ctx->dev, "return %d data(0x%08x) to dsi engine\n",
			 ret, buffer[0] | (buffer[1] << 8));
	}
}
#endif

#if defined(CONFIG_RT5081_PMU_DSV) || defined(CONFIG_MT6370_PMU_DSV)
static struct regulator *disp_bias_pos;
static struct regulator *disp_bias_neg;


static int csot_panel_bias_regulator_init(void)
{
	static int regulator_inited;
	int ret = 0;

	if (regulator_inited)
		return ret;

	/* please only get regulator once in a driver */
	disp_bias_pos = regulator_get(NULL, "dsv_pos");
	if (IS_ERR(disp_bias_pos)) { /* handle return value */
		ret = PTR_ERR(disp_bias_pos);
		pr_info("get dsv_pos fail, error: %d\n", ret);
		return ret;
	}

	disp_bias_neg = regulator_get(NULL, "dsv_neg");
	if (IS_ERR(disp_bias_neg)) { /* handle return value */
		ret = PTR_ERR(disp_bias_neg);
		pr_info("get dsv_neg fail, error: %d\n", ret);
		return ret;
	}

	regulator_inited = 1;
	return ret; /* must be 0 */

}

static int csot_panel_bias_enable(void)
{
	int ret = 0;
	int retval = 0;

	csot_panel_bias_regulator_init();

	/* set voltage with min & max*/
	ret = regulator_set_voltage(disp_bias_pos, 5400000, 5400000);
	if (ret < 0)
		pr_info("set voltage disp_bias_pos fail, ret = %d\n", ret);
	retval |= ret;

	ret = regulator_set_voltage(disp_bias_neg, 5400000, 5400000);
	if (ret < 0)
		pr_info("set voltage disp_bias_neg fail, ret = %d\n", ret);
	retval |= ret;

	/* enable regulator */
	ret = regulator_enable(disp_bias_pos);
	if (ret < 0)
		pr_info("enable regulator disp_bias_pos fail, ret = %d\n", ret);
	retval |= ret;

	ret = regulator_enable(disp_bias_neg);
	if (ret < 0)
		pr_info("enable regulator disp_bias_neg fail, ret = %d\n", ret);
	retval |= ret;

	return retval;
}

static int csot_panel_bias_disable(void)
{
	int ret = 0;
	int retval = 0;

	csot_panel_bias_regulator_init();

	ret = regulator_disable(disp_bias_neg);
	if (ret < 0)
		pr_info("disable regulator disp_bias_neg fail, ret = %d\n", ret);
	retval |= ret;

	ret = regulator_disable(disp_bias_pos);
	if (ret < 0)
		pr_info("disable regulator disp_bias_pos fail, ret = %d\n", ret);
	retval |= ret;

	return retval;
}
#endif

static void csot_panel_init(struct csot *ctx)
{
	ctx->reset_gpio =
		devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(ctx->dev, "%s: cannot get reset_gpio %ld\n",
			__func__, PTR_ERR(ctx->reset_gpio));
		return;
	}

	gpiod_set_value(ctx->reset_gpio, 1);
	udelay(5 * 1000);
	gpiod_set_value(ctx->reset_gpio, 0);
	udelay(5 * 1000);
	gpiod_set_value(ctx->reset_gpio, 1);
	udelay(5 * 1000);
	gpiod_set_value(ctx->reset_gpio, 0);
	udelay(5 * 1000);
	gpiod_set_value(ctx->reset_gpio, 1);
	udelay(10 * 1000);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

	csot_dcs_write_seq_static(ctx,0XFF,0X23);
	csot_dcs_write_seq_static(ctx,0XFB,0X01);
	csot_dcs_write_seq_static(ctx,0X10,0X00);
	csot_dcs_write_seq_static(ctx,0X11,0X00);
	csot_dcs_write_seq_static(ctx,0X12,0XB9);
	csot_dcs_write_seq_static(ctx,0X15,0XE3);
	csot_dcs_write_seq_static(ctx,0X16,0X14);
	csot_dcs_write_seq_static(ctx,0X03,0X00);
	csot_dcs_write_seq_static(ctx,0X30,0XFF);
	csot_dcs_write_seq_static(ctx,0X31,0XFF);
	csot_dcs_write_seq_static(ctx,0X32,0XFF);
	csot_dcs_write_seq_static(ctx,0X33,0XFB);
	csot_dcs_write_seq_static(ctx,0X34,0XF6);
	csot_dcs_write_seq_static(ctx,0X35,0XF2);
	csot_dcs_write_seq_static(ctx,0X36,0XF0);
	csot_dcs_write_seq_static(ctx,0X37,0XEE);
	csot_dcs_write_seq_static(ctx,0X38,0XEC);
	csot_dcs_write_seq_static(ctx,0X39,0XEA);
	csot_dcs_write_seq_static(ctx,0X3A,0XE8);
	csot_dcs_write_seq_static(ctx,0X3B,0XE6);
	csot_dcs_write_seq_static(ctx,0X3D,0XE4);
	csot_dcs_write_seq_static(ctx,0X3F,0XE2);
	csot_dcs_write_seq_static(ctx,0X40,0XE0);
	csot_dcs_write_seq_static(ctx,0X41,0XDE);
	csot_dcs_write_seq_static(ctx,0X58,0XFF);
	csot_dcs_write_seq_static(ctx,0X59,0XFF);
	csot_dcs_write_seq_static(ctx,0X5A,0XF8);
	csot_dcs_write_seq_static(ctx,0X5B,0XEE);
	csot_dcs_write_seq_static(ctx,0X5C,0XE4);
	csot_dcs_write_seq_static(ctx,0X5D,0XDC);
	csot_dcs_write_seq_static(ctx,0X5E,0XD8);
	csot_dcs_write_seq_static(ctx,0X5F,0XD4);
	csot_dcs_write_seq_static(ctx,0X60,0XCD);
	csot_dcs_write_seq_static(ctx,0X61,0XC9);
	csot_dcs_write_seq_static(ctx,0X62,0XC5);
	csot_dcs_write_seq_static(ctx,0X63,0XC1);
	csot_dcs_write_seq_static(ctx,0X64,0XBF);
	csot_dcs_write_seq_static(ctx,0X65,0XBD);
	csot_dcs_write_seq_static(ctx,0X66,0XBB);
	csot_dcs_write_seq_static(ctx,0X67,0XB9);
	csot_dcs_write_seq_static(ctx,0X19,0X00);
	csot_dcs_write_seq_static(ctx,0X1A,0X00);
	csot_dcs_write_seq_static(ctx,0X1B,0X10);
	csot_dcs_write_seq_static(ctx,0X1C,0X20);
	csot_dcs_write_seq_static(ctx,0X1D,0X24);
	csot_dcs_write_seq_static(ctx,0X1E,0X26);
	csot_dcs_write_seq_static(ctx,0X1F,0X28);
	csot_dcs_write_seq_static(ctx,0X20,0X2A);
	csot_dcs_write_seq_static(ctx,0X21,0X2C);
	csot_dcs_write_seq_static(ctx,0X22,0X2E);
	csot_dcs_write_seq_static(ctx,0X23,0X30);
	csot_dcs_write_seq_static(ctx,0X24,0X32);
	csot_dcs_write_seq_static(ctx,0X25,0X34);
	csot_dcs_write_seq_static(ctx,0X26,0X36);
	csot_dcs_write_seq_static(ctx,0X27,0X38);
	csot_dcs_write_seq_static(ctx,0X28,0X3A);
	csot_dcs_write_seq_static(ctx,0X29,0X10);
	csot_dcs_write_seq_static(ctx,0X2B,0X3F);
	csot_dcs_write_seq_static(ctx,0XFF,0X20);
	csot_dcs_write_seq_static(ctx,0XFB,0X01);
	csot_dcs_write_seq_static(ctx,0XC0,0x02,0x03,0x05,0x06,0x08,0x0C,0x10,0x12,0x20,0x2C,0x30,0x30,0x2C,0x24,0x24,0x20);
	csot_dcs_write_seq_static(ctx,0XC1,0x1A,0x18,0x16,0x14,0x10,0x0C,0x08,0x06,0x05,0x04,0x03,0x02);
	csot_dcs_write_seq_static(ctx,0XC2,0x02,0x03,0x05,0x06,0x08,0x0C,0x10,0x12,0x20,0x2C,0x30,0x30,0x2C,0x24,0x24,0x20);
	csot_dcs_write_seq_static(ctx,0XC3,0x1A,0x18,0x16,0x14,0x10,0x0C,0x08,0x06,0x05,0x04,0x03,0x02);
	csot_dcs_write_seq_static(ctx,0XC4,0x02,0x03,0x05,0x06,0x08,0x0C,0x10,0x12,0x20,0x2C,0x30,0x30,0x2C,0x24,0x24,0x20);
	csot_dcs_write_seq_static(ctx,0XC5,0x1A,0x18,0x16,0x14,0x10,0x0C,0x08,0x06,0x05,0x04,0x03,0x02);
	csot_dcs_write_seq_static(ctx,0xFF,0x23);
	csot_dcs_write_seq_static(ctx,0xFB,0x01);
	csot_dcs_write_seq_static(ctx,0x8D,0x01);
	csot_dcs_write_seq_static(ctx,0xFF,0x27);
	csot_dcs_write_seq_static(ctx,0xFB,0x01);
	csot_dcs_write_seq_static(ctx,0x5F,0x01);
	csot_dcs_write_seq_static(ctx,0xFF,0x10);
	csot_dcs_write_seq_static(ctx,0xFB,0x01);
	csot_dcs_write_seq_static(ctx,0xBA,0x03);
	csot_dcs_write_seq_static(ctx,0x51,0x00,0x00);
	csot_dcs_write_seq_static(ctx,0x53,0x2C);
	csot_dcs_write_seq_static(ctx,0x68,0x03,0x01);
	csot_dcs_write_seq_static(ctx,0x55,0x01);
	csot_dcs_write_seq_static(ctx,0x35,0x00);
	csot_dcs_write_seq_static(ctx, 0x11);
	msleep(100);
	csot_dcs_write_seq_static(ctx, 0x29);
	msleep(10);
}

static int csot_disable(struct drm_panel *panel)
{
	struct csot *ctx = panel_to_lcm(panel);

	if (!ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_POWERDOWN;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = false;

	return 0;
}

static int csot_unprepare(struct drm_panel *panel)
{
	struct csot *ctx = panel_to_lcm(panel);

	pr_info("%s +\n", __func__);

	if (!ctx->prepared)
		return 0;

	is_suspend = 1;

	csot_dcs_write_seq_static(ctx, 0x51,0x00,0x00);
	csot_dcs_write_seq_static(ctx, 0x28);
	msleep(1);
	csot_dcs_write_seq_static(ctx, 0x10);
	msleep(60);

	ctx->error = 0;
	ctx->prepared = false;

#ifdef ONTIM_LCM_OEM_CONFIG
	// gesture_mode = fts_lcd_gesture_control();
	if(nvt_gesture_mode && !in_esd_recovery_flg) {
		pr_info("%s nt36528a Skip Power Control !\n", __func__);
		return 0;
	}
#endif

#if defined(CONFIG_RT5081_PMU_DSV) || defined(CONFIG_MT6370_PMU_DSV)
	csot_panel_bias_disable();
#else
#if 0
	ctx->reset_gpio =
		devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(ctx->dev, "%s: cannot get reset_gpio %ld\n",
			__func__, PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);
	}
	gpiod_set_value(ctx->reset_gpio, 0);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

	udelay(10000);
#endif

	ctx->bias_neg = devm_gpiod_get_index(ctx->dev,
		"bias", 1, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_neg)) {
		dev_info(ctx->dev, "%s: cannot get bias_neg %ld\n",
			__func__, PTR_ERR(ctx->bias_neg));
		return PTR_ERR(ctx->bias_neg);
	}
	gpiod_set_value(ctx->bias_neg, 0);
	devm_gpiod_put(ctx->dev, ctx->bias_neg);

	udelay(3000);

	ctx->bias_pos = devm_gpiod_get_index(ctx->dev,
		"bias", 0, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_pos)) {
		dev_info(ctx->dev, "%s: cannot get bias_pos %ld\n",
			__func__, PTR_ERR(ctx->bias_pos));
		return PTR_ERR(ctx->bias_pos);
	}
	gpiod_set_value(ctx->bias_pos, 0);
	devm_gpiod_put(ctx->dev, ctx->bias_pos);
#endif

#if 0
	udelay(5000);

	ctx->vddio_gpio =
		devm_gpiod_get(ctx->dev, "vddio", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->vddio_gpio)) {
		dev_info(ctx->dev, "%s: cannot get vddio_gpio %ld\n",
			__func__, PTR_ERR(ctx->vddio_gpio));
		return PTR_ERR(ctx->vddio_gpio);
	}
	gpiod_set_value(ctx->vddio_gpio, 0);
	devm_gpiod_put(ctx->dev, ctx->vddio_gpio);
#endif
	pr_info("%s -\n", __func__);

	return 0;
}

static int csot_prepare(struct drm_panel *panel)
{
	struct csot *ctx = panel_to_lcm(panel);
	int ret;

	pr_info("%s csot nt36528a +\n", __func__);

	if (ctx->prepared)
		return 0;

#ifdef ONTIM_LCM_OEM_CONFIG
	// gesture_mode = fts_lcd_gesture_control();
	if(nvt_gesture_mode && !in_esd_recovery_flg) {
		udelay(10000);
		csot_panel_init(ctx);
		ret = ctx->error;
		if (ret < 0)
			csot_unprepare(panel);
		ctx->prepared = true;
#if defined(CONFIG_MTK_PANEL_EXT)
		mtk_panel_tch_rst(panel);
#endif
#ifdef PANEL_SUPPORT_READBACK
		csot_panel_get_data(ctx);
#endif
	is_suspend = 0;
	pr_info("%s nt36528a Skip Power Control !\n", __func__);
	return ret;
	}
	else
#endif

#if 0
	ctx->vddio_gpio =
		devm_gpiod_get(ctx->dev, "vddio", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->vddio_gpio)) {
		dev_info(ctx->dev, "%s: cannot get vddio_gpio %ld\n",
			__func__, PTR_ERR(ctx->vddio_gpio));
		return PTR_ERR(ctx->vddio_gpio);
	}
	gpiod_set_value(ctx->vddio_gpio, 1);
	devm_gpiod_put(ctx->dev, ctx->vddio_gpio);

	udelay(5000);
#endif

	ctx->reset_gpio =
		devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(ctx->dev, "%s: cannot get reset_gpio %ld\n",
			__func__, PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);;
	}

	gpiod_set_value(ctx->reset_gpio, 0);
	udelay(5 * 1000);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

#if defined(CONFIG_RT5081_PMU_DSV) || defined(CONFIG_MT6370_PMU_DSV)
	csot_panel_bias_enable();
#else
	ctx->bias_pos = devm_gpiod_get_index(ctx->dev,
		"bias", 0, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_pos)) {
		dev_info(ctx->dev, "%s: cannot get bias_pos %ld\n",
			__func__, PTR_ERR(ctx->bias_pos));
		return PTR_ERR(ctx->bias_pos);
	}
	gpiod_set_value(ctx->bias_pos, 1);
	devm_gpiod_put(ctx->dev, ctx->bias_pos);

	OCP2131_REG_WRITE(0x00, 0x14);
	udelay(2000);
	OCP2131_REG_WRITE(0x01, 0x14);
	udelay(5 * 1000);

	ctx->bias_neg = devm_gpiod_get_index(ctx->dev,
		"bias", 1, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_neg)) {
		dev_info(ctx->dev, "%s: cannot get bias_neg %ld\n",
			__func__, PTR_ERR(ctx->bias_neg));
		return PTR_ERR(ctx->bias_neg);
	}
	gpiod_set_value(ctx->bias_neg, 1);
	devm_gpiod_put(ctx->dev, ctx->bias_neg);
#endif

	udelay(10 * 1000);
	csot_panel_init(ctx);

	ret = ctx->error;
	if (ret < 0)
		csot_unprepare(panel);

	ctx->prepared = true;

#if defined(CONFIG_MTK_PANEL_EXT)
	mtk_panel_tch_rst(panel);
#endif
#ifdef PANEL_SUPPORT_READBACK
	csot_panel_get_data(ctx);
#endif

	is_suspend = 0;
	pr_info("%s -\n", __func__);

	return ret;
}

static int csot_enable(struct drm_panel *panel)
{
	struct csot *ctx = panel_to_lcm(panel);

	if (ctx->enabled)
		return 0;

	if (ctx->backlight) {
		ctx->backlight->props.power = FB_BLANK_UNBLANK;
		backlight_update_status(ctx->backlight);
	}

	ctx->enabled = true;

	return 0;
}

#define VSA (2)
#define VBP (24)
#define VAC (1640)
#define VFP_60 (2328)
#define VFP_90 (996)
#define VFP_120 (331)


#define HFP (28)
#define HSA (4)
#define HBP (28)
#define HAC (720)

#define FPS (60)

static const struct drm_display_mode default_mode = {
	.clock = (int)((HAC + HFP + HSA + HBP) * (VAC + VFP_60+ VSA + VBP) * 60 / 1000),
	.hdisplay = HAC,
	.hsync_start = HAC + HFP,
	.hsync_end = HAC + HFP + HSA,
	.htotal = HAC + HFP + HSA + HBP,
	.vdisplay = VAC,
	.vsync_start = VAC + VFP_60,
	.vsync_end = VAC + VFP_60 + VSA,
	.vtotal = VAC + VFP_60 + VSA + VBP,
};

static const struct drm_display_mode performance_mode_90 = {
	.clock = (int)((HAC + HFP + HSA + HBP) * (VAC + VFP_90+ VSA + VBP) * 90 / 1000),
	.hdisplay = HAC,
	.hsync_start = HAC + HFP,
	.hsync_end = HAC + HFP + HSA,
	.htotal = HAC + HFP + HSA + HBP,
	.vdisplay = VAC,
	.vsync_start = VAC + VFP_90,
	.vsync_end = VAC + VFP_90 + VSA,
	.vtotal = VAC + VFP_90 + VSA + VBP,
};

static const struct drm_display_mode performance_mode_120 = {
	.clock = (int)((HAC + HFP + HSA + HBP) * (VAC + VFP_120+ VSA + VBP) * 120 / 1000),
	.hdisplay = HAC,
	.hsync_start = HAC + HFP,
	.hsync_end = HAC + HFP + HSA,
	.htotal = HAC + HFP + HSA + HBP,
	.vdisplay = VAC,
	.vsync_start = VAC + VFP_120,
	.vsync_end = VAC + VFP_120 + VSA,
	.vtotal = VAC + VFP_120 + VSA + VBP,
};

#if defined(CONFIG_MTK_PANEL_EXT)
static int panel_ext_reset(struct drm_panel *panel, int on)
{
	struct csot *ctx = panel_to_lcm(panel);

	ctx->reset_gpio =
		devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(ctx->dev, "%s: cannot get reset_gpio %ld\n",
			__func__, PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);
	}
	gpiod_set_value(ctx->reset_gpio, on);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

	return 0;
}

static int panel_ata_check(struct drm_panel *panel)
{
	struct csot *ctx = panel_to_lcm(panel);
	struct mipi_dsi_device *dsi = to_mipi_dsi_device(ctx->dev);
	unsigned char data[3] = {0x00, 0x00, 0x00};
	unsigned char id[3] = {0x00, 0x80, 0x00};
	ssize_t ret;

	ret = mipi_dsi_dcs_read(dsi, 0x4, data, 3);
	if (ret < 0) {
		pr_info("%s error\n", __func__);
		return 0;
	}

	pr_info("ATA read data %x %x %x\n", data[0], data[1], data[2]);

	if (data[0] == id[0] &&
			data[1] == id[1] &&
			data[2] == id[2])
		return 1;

	pr_info("ATA expect read data is %x %x %x\n",
			id[0], id[1], id[2]);

	return 0;
}

#define NORMAL_MAX_LEVEL 233
#define HBM_MAX_LEVEL 247
#define MIN(a, b) ((a) < (b) ? (a) : (b))

static int csot_setbacklight_cmdq(void *dsi, dcs_write_gce cb,
	void *handle, unsigned int level)
{
	if (!cb)
		return -1;

	unsigned int clamped_level = level;
	if (likely(!is_hbm)) {
		clamped_level = MIN(level, NORMAL_MAX_LEVEL);
	} else {
		clamped_level = MIN(level, HBM_MAX_LEVEL);
	}

	const unsigned int bl_lvl = backlight_i2c_map4[clamped_level];
	char bl_tb0[] = {
		0x51,
		(u8)((bl_lvl >> 8) & 0x0F),
		(u8)(bl_lvl & 0xFF)
	};

	pr_info("%s: level=%d->%d, bl_lvl=%d, hbm=%d\n",
		__func__, level, clamped_level, bl_lvl, is_hbm);

	cb(dsi, handle, bl_tb0, ARRAY_SIZE(bl_tb0));
	return 0;
}

static struct mtk_panel_params ext_params = {
	.pll_clk = 627,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0a,
		.count = 1,
		.para_list[0] = 0x9c,
	},
	.ssc_enable = 0,
 	.dyn = {
		.switch_en = 0,
		.pll_clk = 553,
		.hbp = 92,
	},
};

static struct mtk_panel_params ext_params_90hz = {
	.pll_clk = 627,
	// .vfp_low_power = 300,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0a,
		.count = 1,
		.para_list[0] = 0x9c,
	},
	.ssc_enable = 0,
	.dyn = {
		.switch_en = 0,
		.pll_clk = 553,
		.hbp = 92,
	},
};

static struct mtk_panel_params ext_params_120hz = {
	.pll_clk = 627,
	// .vfp_low_power = 300,
	.cust_esd_check = 1,
	.esd_check_enable = 1,
	.lcm_esd_check_table[0] = {
		.cmd = 0x0a,
		.count = 1,
		.para_list[0] = 0x9c,
	},
	.ssc_enable = 0,
 	.dyn = {
		.switch_en = 0,
		.pll_clk = 553,
		.hbp = 92,
	},
};

struct drm_display_mode *get_mode_by_id_hfp(struct drm_connector *connector,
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
	struct drm_display_mode *m = get_mode_by_id_hfp(connector, mode);

	if (m == NULL) {
		pr_err("%s:%d invalid display_mode\n", __func__, __LINE__);
		return -1;
	}

	if (drm_mode_vrefresh(m) == 60)
		ext->params = &ext_params;
	else if (drm_mode_vrefresh(m) == 90)
		ext->params = &ext_params_90hz;
	else if (drm_mode_vrefresh(m) == 120)
		ext->params = &ext_params_120hz;
	else
		ret = 1;

	return ret;
}

static struct mtk_panel_funcs ext_funcs = {
	.reset = panel_ext_reset,
	.set_backlight_cmdq = csot_setbacklight_cmdq,
	.ext_param_set = mtk_panel_ext_param_set,
	.ata_check = panel_ata_check,
};
#endif

struct panel_desc {
	const struct drm_display_mode *modes;
	unsigned int num_modes;

	unsigned int bpc;

	struct {
		unsigned int width;
		unsigned int height;
	} size;

	struct {
		unsigned int prepare;
		unsigned int enable;
		unsigned int disable;
		unsigned int unprepare;
	} delay;
};

static int csot_get_modes(struct drm_panel *panel, struct drm_connector *connector)
{
	struct drm_display_mode *mode;
	struct drm_display_mode *mode2;
	struct drm_display_mode *mode3;

	mode = drm_mode_duplicate(connector->dev, &default_mode);
	if (!mode) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			default_mode.hdisplay, default_mode.vdisplay,
			drm_mode_vrefresh(&default_mode));
		return -ENOMEM;
	}

	drm_mode_set_name(mode);
	mode->type = DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
	drm_mode_probed_add(connector, mode);

	mode2 = drm_mode_duplicate(connector->dev, &performance_mode_90);
	if (!mode2) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			 performance_mode_90.hdisplay, performance_mode_90.vdisplay,
			 drm_mode_vrefresh(&performance_mode_90));
		return -ENOMEM;
	}

	drm_mode_set_name(mode2);
	mode2->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode2);

	mode3 = drm_mode_duplicate(connector->dev, &performance_mode_120);
	if (!mode3) {
		dev_info(connector->dev->dev, "failed to add mode %ux%ux@%u\n",
			 performance_mode_120.hdisplay, performance_mode_120.vdisplay,
			 drm_mode_vrefresh(&performance_mode_120));
		return -ENOMEM;
	}

	drm_mode_set_name(mode3);
	mode3->type = DRM_MODE_TYPE_DRIVER;
	drm_mode_probed_add(connector, mode3);

	connector->display_info.width_mm = 70;
	connector->display_info.height_mm = 160;

	return 1;
}

static const struct drm_panel_funcs csot_drm_funcs = {
	.disable = csot_disable,
	.unprepare = csot_unprepare,
	.prepare = csot_prepare,
	.enable = csot_enable,
	.get_modes = csot_get_modes,
};

static struct proc_dir_entry *proc_dir_csot_lcd_info;

typedef struct {
	char *name;
	struct proc_dir_entry *node;
	struct proc_ops *fops;
	bool isCreated;
} csot_proc_node;

#if 1
static ssize_t csot_extra_brightness_read(struct file *filp, char __user *buff, size_t size, loff_t *pos)
{
	u32 len = 0;

	pr_info("%s enter!\n", __func__);

	if (*pos != 0)
		return 0;

	memset(extra_buf, 0, 16 * sizeof(unsigned char));
	len += snprintf(extra_buf + len, 16 - len, "%d\n", is_extra);

	if (copy_to_user((char *)buff, extra_buf, len))
		pr_err("Failed to copy data to user space\n");

	*pos += len;

	return len;
}

static ssize_t csot_extra_brightness_write(struct file *filp, const char *buff, size_t size, loff_t *pos)
{
	char cmd[16] = { 0 };
	ssize_t ret;

	pr_info("%s enter!\n", __func__);

	if (is_suspend) {
		pr_info("In suspend, no write node, return now");
		return -1;
	}

	if ((size - 1) > sizeof(cmd)) {
		pr_err("ERROR! input length is larger than local buffer\n");
		return -1;
	}
	if (buff != NULL) {
		if (copy_from_user(cmd, buff, size)) {
			pr_err("Failed to copy data from user space\n");
			size = -1;
			goto out;
		}
	}

	is_extra = simple_strtol(cmd, NULL, 0);

	pr_info("%s end! is_extra = %d\n", __func__, is_extra);

out:
	ret = size;
	return ret;
}


static ssize_t csot_hbm_read(struct file *filp, char __user *buff, size_t size, loff_t *pos)
{
	u32 len = 0;

	pr_info("%s enter! hbm=%d\n", __func__, hbm);

	if (*pos != 0)
		return 0;

	memset(hbm_buf, 0, 16 * sizeof(unsigned char));
	len += snprintf(hbm_buf + len, 16 - len, "%d\n", hbm);

	if (copy_to_user((char *)buff, hbm_buf, len))
		pr_err("Failed to copy data to user space\n");

	*pos += len;

	return len;
}

static ssize_t csot_hbm_write(struct file *filp, const char *buff, size_t size, loff_t *pos)
{

	char cmd[16] = { 0 };
	int hbm_en;
	ssize_t ret;

	pr_info("%s enter!\n", __func__);

	if (is_suspend) {
		pr_info("In suspend, no write hbm, return now");
		return -1;
	}

	if ((size - 1) > sizeof(cmd)) {
		pr_err("ERROR! input length is larger than local buffer\n");
		return -1;
	}
	if (buff != NULL) {
		if (copy_from_user(cmd, buff, size)) {
			pr_err("Failed to copy data from user space\n");
			size = -1;
			goto out;
		}
	}

	hbm_en = simple_strtol(cmd, NULL, 0);

	if (0 == hbm_en) {
		pr_info("%s Disable hbm!\n", __func__);

#if 0
		ptx->bl_en_gpio =
				devm_gpiod_get(ptx->dev, "bl-enable", GPIOD_OUT_LOW);
		if (IS_ERR(ptx->bl_en_gpio)) {
			dev_info(ptx->dev, "%s: cannot get bl_en_gpio %ld\n",
							__func__, PTR_ERR(ptx->bl_en_gpio));
			return PTR_ERR(ptx->bl_en_gpio);
		}
		gpiod_set_value(ptx->bl_en_gpio, 0);
		devm_gpiod_put(ptx->dev, ptx->bl_en_gpio);
#endif
		is_hbm = false;
	} else if (1 == hbm_en) {
		pr_info("%s Enable hbm!\n", __func__);

		is_hbm = true;

#if 0
		ptx->bl_en_gpio =
				devm_gpiod_get(ptx->dev, "bl-enable", GPIOD_OUT_LOW);
		if (IS_ERR(ptx->bl_en_gpio)) {
			dev_info(ptx->dev, "%s: cannot get bl_en_gpio %ld\n",
							__func__, PTR_ERR(ptx->bl_en_gpio));
			return PTR_ERR(ptx->bl_en_gpio);
		}
		gpiod_set_value(ptx->bl_en_gpio, 1);
		devm_gpiod_put(ptx->dev, ptx->bl_en_gpio);
#endif
	} else if (2 == hbm_en) {
		pr_info("%s Enable hbm & ultra hbm!\n", __func__);

#if 0
		ptx->bl_en_gpio =
				devm_gpiod_get(ptx->dev, "bl-enable", GPIOD_OUT_LOW);
		if (IS_ERR(ptx->bl_en_gpio)) {
			dev_info(ptx->dev, "%s: cannot get bl_en_gpio %ld\n",
							__func__, PTR_ERR(ptx->bl_en_gpio));
			return PTR_ERR(ptx->bl_en_gpio);
		}
		gpiod_set_value(ptx->bl_en_gpio, 1);
		devm_gpiod_put(ptx->dev, ptx->bl_en_gpio);
#endif
	} else {
		pr_err("%s Wrong parameter hbm_en=%d, cmd=%s !\n", __func__, hbm_en, cmd);
		goto out;
	}
	hbm = hbm_en;

	pr_info("%s end! hbm=%d\n", __func__, hbm);

out:
	ret =size;
	return ret;
}

static struct proc_ops proc_csot_hbm_fops = {
	.proc_read = csot_hbm_read,
	.proc_write = csot_hbm_write,
	.proc_lseek = default_llseek,
};

static struct proc_ops proc_csot_extra_fops = {
	.proc_read = csot_extra_brightness_read,
	.proc_write = csot_extra_brightness_write,
	.proc_lseek = default_llseek,
};

csot_proc_node lcd_info_proc[] = {
	{"backlight_hbm", NULL, &proc_csot_hbm_fops, false},
	{"extra_brightness", NULL, &proc_csot_extra_fops, false},
};
#endif

static int csot_probe(struct mipi_dsi_device *dsi)
{
	struct device *dev = &dsi->dev;
	struct csot *ctx;
	struct device_node *backlight;
	int ret;
	int i = 0;
	struct device_node *dsi_node, *remote_node = NULL, *endpoint = NULL;

	pr_info("nt36528a %s --- begin\n", __func__);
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

	ctx = devm_kzalloc(dev, sizeof(struct csot), GFP_KERNEL);
	if (!ctx)
		return -ENOMEM;

	mipi_dsi_set_drvdata(dsi, ctx);

	ctx->dev = dev;
	dsi->lanes = 4;
	dsi->format = MIPI_DSI_FMT_RGB888;
	dsi->mode_flags = MIPI_DSI_MODE_VIDEO | MIPI_DSI_MODE_VIDEO_SYNC_PULSE;

	backlight = of_parse_phandle(dev->of_node, "backlight", 0);
	if (backlight) {
		ctx->backlight = of_find_backlight_by_node(backlight);
		of_node_put(backlight);

		if (!ctx->backlight)
			return -EPROBE_DEFER;
	}

	ctx->reset_gpio = devm_gpiod_get(dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(dev, "%s: cannot get reset-gpios %ld\n",
			__func__, PTR_ERR(ctx->reset_gpio));
		return PTR_ERR(ctx->reset_gpio);
	}
	devm_gpiod_put(dev, ctx->reset_gpio);
	ctx->tp_rst_gpio = of_get_named_gpio(dev->of_node, "tp-rst-gpios", 0);
	dev_info(ctx->dev, "%s: get tp reset gpio %d\n",__func__, ctx->tp_rst_gpio);
	if (ctx->tp_rst_gpio < 0)
		dev_info(ctx->dev, "%s: cannot get tp reset gpio\n",__func__);
#if 0
	ctx->vddio_gpio = devm_gpiod_get(dev, "vddio", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->vddio_gpio)) {
		dev_info(dev, "%s: cannot get vddio-gpios %ld\n",
			__func__, PTR_ERR(ctx->vddio_gpio));
		return PTR_ERR(ctx->vddio_gpio);
	}
	devm_gpiod_put(dev, ctx->vddio_gpio);
#endif
	ctx->bias_pos = devm_gpiod_get_index(dev, "bias", 0, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_pos)) {
		dev_info(dev, "%s: cannot get bias-pos 0 %ld\n",
			__func__, PTR_ERR(ctx->bias_pos));
		return PTR_ERR(ctx->bias_pos);
	}
	devm_gpiod_put(dev, ctx->bias_pos);

	ctx->bias_neg = devm_gpiod_get_index(dev, "bias", 1, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_neg)) {
		dev_info(dev, "%s: cannot get bias-neg 1 %ld\n",
			__func__, PTR_ERR(ctx->bias_neg));
		return PTR_ERR(ctx->bias_neg);
	}
	devm_gpiod_put(dev, ctx->bias_neg);

#if 0
	ctx->bl_en_gpio = devm_gpiod_get(dev, "bl-enable", GPIOD_OUT_LOW);
	if (IS_ERR(ctx->bl_en_gpio)) {
		dev_info(dev, "%s: cannot get bl-enable-gpios %ld\n",
			__func__, PTR_ERR(ctx->bl_en_gpio));
		return PTR_ERR(ctx->bl_en_gpio);
	}
	gpiod_set_value(ctx->bl_en_gpio, 0);
	devm_gpiod_put(dev, ctx->bl_en_gpio);
#endif
	ctx->prepared = true;
	ctx->enabled = true;

	drm_panel_init(&ctx->panel, dev, &csot_drm_funcs, DRM_MODE_CONNECTOR_DSI);
	ctx->panel.dev = dev;
	ctx->panel.funcs = &csot_drm_funcs;

	drm_panel_add(&ctx->panel);

	ret = mipi_dsi_attach(dsi);
	if (ret < 0)
		drm_panel_remove(&ctx->panel);

	pr_info("lcd_info_node_init\n");
	proc_dir_csot_lcd_info = proc_mkdir("lcd_info", NULL);
	for (; i < ARRAY_SIZE(lcd_info_proc); i++) {
		lcd_info_proc[i].node = proc_create(lcd_info_proc[i].name, 0644,
					proc_dir_csot_lcd_info, lcd_info_proc[i].fops);
		if (lcd_info_proc[i].node == NULL) {
			lcd_info_proc[i].isCreated = false;
			pr_err("Failed to create %s under /proc\n", lcd_info_proc[i].name);
		} else {
			lcd_info_proc[i].isCreated = true;
			pr_err("Succeed to create %s under /proc\n", lcd_info_proc[i].name);
		}
	}

#if defined(CONFIG_MTK_PANEL_EXT)
	//mtk_panel_tch_handle_reg(&ctx->panel);
	ret = mtk_panel_ext_create(dev, &ext_params, &ext_funcs, &ctx->panel);
	if (ret < 0)
		return ret;
#endif

#if IS_ENABLED(CONFIG_OEM_DEVINFO)
	FULL_PRODUCT_DEVICE_INFO(ID_LCD, "CSOT-NT36528A-VDO");
#endif

	ptx = ctx;
	hbm = 0;
	is_extra = 0;
	csot_nvt_probe_flag = true;

	pr_info("nt36528a %s --- end\n", __func__);

	return ret;
}

/* static int csot_remove(struct mipi_dsi_device *dsi)
{
	struct csot *ctx = mipi_dsi_get_drvdata(dsi);

	mipi_dsi_detach(dsi);
	drm_panel_remove(&ctx->panel);

	return 0;
} */

#if 1
static void csot_shutdown(struct mipi_dsi_device *dsi)
{
	struct csot *ctx = mipi_dsi_get_drvdata(dsi);

	pr_notice("%s+\n", __func__);

	ctx->error = 0;
	ctx->prepared = false;
#ifdef ONTIM_LCM_OEM_CONFIG
	pr_info("%s + ! start + !\n", __func__);

#if defined(CONFIG_RT5081_PMU_DSV) || defined(CONFIG_MT6370_PMU_DSV)
	csot_panel_bias_disable();
#else
#if 1
	if (gpio_is_valid(ctx->tp_rst_gpio)) {
		pr_info("%s tp rst gpio pull down\n", __func__);
		gpio_set_value(ctx->tp_rst_gpio, 0);
		udelay(3000);
	}
	ctx->reset_gpio =
		devm_gpiod_get(ctx->dev, "reset", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->reset_gpio)) {
		dev_info(ctx->dev, "%s: cannot get reset_gpio %ld\n",
			__func__, PTR_ERR(ctx->reset_gpio));
	}
	gpiod_set_value(ctx->reset_gpio, 0);
	devm_gpiod_put(ctx->dev, ctx->reset_gpio);

	udelay(5000);
#endif

	ctx->bias_neg = devm_gpiod_get_index(ctx->dev,
		"bias", 1, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_neg)) {
		dev_info(ctx->dev, "%s: cannot get bias_neg %ld\n",
			__func__, PTR_ERR(ctx->bias_neg));
	}
	gpiod_set_value(ctx->bias_neg, 0);
	devm_gpiod_put(ctx->dev, ctx->bias_neg);

	udelay(1000);

	ctx->bias_pos = devm_gpiod_get_index(ctx->dev,
		"bias", 0, GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->bias_pos)) {
		dev_info(ctx->dev, "%s: cannot get bias_pos %ld\n",
			__func__, PTR_ERR(ctx->bias_pos));
	}
	gpiod_set_value(ctx->bias_pos, 0);
	devm_gpiod_put(ctx->dev, ctx->bias_pos);
#endif

#if 0
	udelay(5000);

	ctx->vddio_gpio =
		devm_gpiod_get(ctx->dev, "vddio", GPIOD_OUT_HIGH);
	if (IS_ERR(ctx->vddio_gpio)) {
		dev_info(ctx->dev, "%s: cannot get vddio_gpio %ld\n",
			__func__, PTR_ERR(ctx->vddio_gpio));
	}
	gpiod_set_value(ctx->vddio_gpio, 0);
	devm_gpiod_put(ctx->dev, ctx->vddio_gpio);
#endif
	//csot_disable(&ctx->panel);
	pr_info("%s - ! end - !\n", __func__);
#endif
}
#endif

static const struct of_device_id csot_of_match[] = {
	{ .compatible = "csot,nt36528a,vdo", },
	{ }
};

MODULE_DEVICE_TABLE(of, csot_of_match);

static struct mipi_dsi_driver csot_driver = {
	.probe = csot_probe,
	//.remove = csot_remove,
	.driver = {
		.name = "nt36528a_dsi_vdo_csot",
		.owner = THIS_MODULE,
		.of_match_table = csot_of_match,
	},
	.shutdown = csot_shutdown,
};

static int __init csot_drv_init(void)
{
	int ret = 0;

	pr_notice("%s+\n", __func__);
	//mtk_panel_lock();
	ret = mipi_dsi_driver_register(&csot_driver);
	if (ret < 0)
		pr_notice("%s, Failed to register jdi driver: %d\n",
			__func__, ret);

	//mtk_panel_unlock();
	pr_notice("%s- ret:%d\n", __func__, ret);
	return 0;
}

static void __exit csot_drv_exit(void)
{
	pr_notice("%s+\n", __func__);
	//mtk_panel_lock();
	mipi_dsi_driver_unregister(&csot_driver);
	//mtk_panel_unlock();
	pr_notice("%s-\n", __func__);
}
module_init(csot_drv_init);
module_exit(csot_drv_exit);

MODULE_AUTHOR("Ning Feng <Ning.Feng@mediatek.com>");
MODULE_DESCRIPTION("csot nt36528a VDO LCD Panel Driver");
MODULE_LICENSE("GPL v2");

