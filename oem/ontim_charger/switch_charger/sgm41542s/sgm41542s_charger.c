// SPDX-License-Identifier: GPL-2.0

/*
 * Copyright (c) 2021 MediaTek Inc.
 */
#define pr_fmt(fmt) "[sgm41542s] %s: " fmt, __func__

#include <linux/types.h>
#include <linux/init.h>		/* For init/exit macros */
#include <linux/module.h>	/* For MODULE_ marcros  */
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/delay.h>
#include <linux/seq_file.h>
#include <linux/proc_fs.h>
#include <linux/interrupt.h>
#ifdef CONFIG_OF
#include <linux/of.h>
#include <linux/of_irq.h>
#include <linux/of_address.h>
#include <linux/of_device.h>
#endif
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/power_supply.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/of_regulator.h>
#include <linux/regulator/machine.h>
#include <linux/iio/consumer.h>
#include <linux/version.h>

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 15, 0))
#include <linux/phy/phy.h>
#define PHY_MODE_BC11_SET 1
#define PHY_MODE_BC11_CLR 2
#endif

#include "sgm41542s.h"

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
#include "charger_class.h"
#include "mtk_charger.h"
#include "mtk_musb.h"
#else
#include <mt-plat/upmu_common.h>
#include <mt-plat/charger_class.h>
#include <mt-plat/mtk_charger.h>
#include <mt-plat/charger_type.h>
#include "mediatek/charger/mtk_charger_intf.h"
#endif /* LINUX_VERSION_CODE */

#if IS_ENABLED(CONFIG_OEM_DEVINFO)
#include <dev_info.h>
#endif /* CONFIG_OEM_DEVINFO */

#if IS_ENABLED(CONFIG_OEM_ONTIM_CHARGER)
#include <ontim_charger.h>
#endif /* CONFIG_OEM_ONTIM_CHARGER */

/**********************************************************
 *
 *   [I2C Slave Setting]
 *
 *********************************************************/

#define SGM41542s_REG_NUM	(0x1C)
#define SINGLE_DUMP_LEN		19
#define TOTAL_DUMP_LEN		(SINGLE_DUMP_LEN * (SGM41542s_REG_NUM))

#define R_VBUS_CHARGER_1   330
#define R_VBUS_CHARGER_2   39

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
static struct proc_dir_entry *entry;
#endif

static bool dump_reg_enable;
static bool allow_set_dp_dm_vol = false;

#if IS_ENABLED(CONFIG_OEM_TURBO_CHARGER)
extern bool turbo_charger_active;
extern bool ffc_batt_full;
#endif

enum vindpm_track {
	SGM41542s_TRACK_DIS,
	SGM41542s_TRACK_200,
	SGM41542s_TRACK_250,
	SGM41542s_TRACK_300,
};

enum vendor_type g_vendor_type = VENDOR_ID_UNKNOW;

/* SGM41542s REG06 BOOST_LIM[5:4], uV */
static const unsigned int BOOST_VOLT_LIMIT[] = {
	4850000, 5000000, 5150000, 5300000,5800000,6400000,6900000,7500000
};

static const unsigned int BOOST_CURRENT_LIMIT[] = {
	500000, 1000000, 1200000, 1500000, 2000000, 2500000, 3000000, 3200000
};

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
static enum power_supply_usb_type SGM41542s_usb_type[] = {
	POWER_SUPPLY_USB_TYPE_UNKNOWN,
	POWER_SUPPLY_USB_TYPE_SDP,
	POWER_SUPPLY_USB_TYPE_DCP,
	POWER_SUPPLY_USB_TYPE_CDP,
};
#endif

static const struct charger_properties SGM41542s_chg_props = {
	.alias_name = SGM41542s_NAME,
};

/**********************************************************
 *
 *   [Global Variable]
 *
 *********************************************************/
static struct power_supply_desc SGM41542s_power_supply_desc;
static struct charger_device *s_chg_dev_otg;
/**********************************************************
 *
 *   [I2C Function For Read/Write SGM41542s]
 *
 *********************************************************/
static int __SGM41542s_read_byte(struct SGM41542s_device *sgm, u8 reg, u8 *data)
{
	s32 ret;

	ret = i2c_smbus_read_byte_data(sgm->client, reg);
	if (ret < 0) {
		pr_err("i2c read fail: can't read from reg 0x%02X\n", reg);
		return ret;
	}

	*data = (u8)ret;

	return 0;
}

static int __SGM41542s_write_byte(struct SGM41542s_device *sgm, int reg, u8 val)
{
	s32 ret;

	ret = i2c_smbus_write_byte_data(sgm->client, reg, val);
	if (ret < 0) {
		pr_err("i2c write fail: can't write 0x%02X to reg 0x%02X: %d\n",
			val, reg, ret);
		return ret;
	}
	return 0;
}

static int SGM41542s_read_reg(struct SGM41542s_device *sgm, u8 reg, u8 *data)
{
	int ret;

	mutex_lock(&sgm->i2c_rw_lock);
	ret = __SGM41542s_read_byte(sgm, reg, data);
	mutex_unlock(&sgm->i2c_rw_lock);

	return ret;
}

__maybe_unused static int SGM41542s_write_reg(struct SGM41542s_device *sgm, u8 reg, u8 val)
{
	int ret;

	mutex_lock(&sgm->i2c_rw_lock);
	ret = __SGM41542s_write_byte(sgm, reg, val);
	mutex_unlock(&sgm->i2c_rw_lock);

	if (ret)
		pr_err("Failed: reg=%02X, ret=%d\n", reg, ret);

	return ret;
}

static int SGM41542s_update_bits(struct SGM41542s_device *sgm, u8 reg,
	u8 mask, u8 val)
{
	int ret;
	u8 tmp;

	mutex_lock(&sgm->i2c_rw_lock);
	ret = __SGM41542s_read_byte(sgm, reg, &tmp);
	if (ret) {
		pr_err("Failed: reg=%02X, ret=%d\n", reg, ret);
		goto out;
	}

	tmp &= ~mask;
	tmp |= val & mask;

	ret = __SGM41542s_write_byte(sgm, reg, tmp);
	if (ret)
		pr_err("Failed: reg=%02X, ret=%d\n", reg, ret);

out:
	mutex_unlock(&sgm->i2c_rw_lock);
	return ret;
}

/**********************************************************
 *
 *   [Internal Function]
 *
 *********************************************************/

static int SGM41542s_set_watchdog_timer(struct SGM41542s_device *sgm, int time)
{
	int ret;
	u8 reg_val;

	if (time == 0)
		reg_val = SGM41542s_WDT_TIMER_DISABLE;
	else if (time == 40)
		reg_val = SGM41542s_WDT_TIMER_40S;
	else if (time == 80)
		reg_val = SGM41542s_WDT_TIMER_80S;
	else
		reg_val = SGM41542s_WDT_TIMER_160S;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_5,
			SGM41542s_WDT_TIMER_MASK, reg_val);

	return ret;
}

static int SGM41542s_set_vindpm_track(struct SGM41542s_device *sgm, enum vindpm_track track)
{
	int ret;
	pr_info("start vindpm track\n");
	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_7,
			SGM41542s_VINDPM_TRACK, track);

	return ret;
}

static int SGM41542s_set_tmr2x(struct SGM41542s_device *sgm, bool enable)
{
	int ret;
	int reg_val = enable ? 1 : 0;
	pr_info("start set tmr2x\n");

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_7,
			SGM41542s_SAFETY_TIMER_RM2X, reg_val);

	return ret;
}

static int SGM41542s_set_dpm_mask(struct SGM41542s_device *sgm)
{
	int ret;
	pr_info("start dpm mask\n");
	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_a,
			SGM41542s_DPM_MASK, SGM41542s_DPM_MASK);

	return ret;
}

__maybe_unused static int SGM41542s_get_term_curr(struct SGM41542s_device *sgm)
{
	int ret;
	u8 reg_val;
	int curr;
	int offset = SGM41542s_TERMCHRG_I_MIN_uA;

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_3, &reg_val);
	if (ret)
		return ret;

	reg_val &= SGM41542s_TERMCHRG_CUR_MASK;
	curr = reg_val * SGM41542s_TERMCHRG_CURRENT_STEP_uA + offset;
	return curr;
}

__maybe_unused static int SGM41542s_get_prechrg_curr(struct SGM41542s_device *sgm)
{
	int ret;
	u8 reg_val;
	int curr;
	int offset = SGM41542s_PRECHRG_I_MIN_uA;

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_3, &reg_val);
	if (ret)
		return ret;

	reg_val = (reg_val & SGM41542s_PRECHRG_CUR_MASK) >> 4;
	curr = reg_val * SGM41542s_PRECHRG_CURRENT_STEP_uA + offset;

	return curr;
}

static int SGM41542s_set_chg_term(struct SGM41542s_device *sgm, bool en)
{
	int reg_val = -1;

	reg_val = en <<  7;
	return SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_5,
					SGM41542s_TERM_EN, reg_val);
}

static int SGM41542s_enable_terminate(struct charger_device *chg_dev, bool en)
{
	int ret;
	struct SGM41542s_device *sgm = dev_get_drvdata(&chg_dev->dev);

	ret = SGM41542s_set_chg_term(sgm, en);
	if (ret < 0)
		pr_err("failed ret(%d)\n", ret);

	return ret;
}

static int SGM41542s_set_term_curr(struct charger_device *chg_dev, u32 uA)
{
	u8 reg_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	if (uA < SGM41542s_TERMCHRG_I_MIN_uA)
		uA = SGM41542s_TERMCHRG_I_MIN_uA;
	else if (uA > SGM41542s_TERMCHRG_I_MAX_uA)
		uA = SGM41542s_TERMCHRG_I_MAX_uA;

	reg_val = (uA - SGM41542s_TERMCHRG_I_MIN_uA) / SGM41542s_TERMCHRG_CURRENT_STEP_uA;

	pr_info("iterm curr = %d uA\n", uA);
	return SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_3,
			SGM41542s_TERMCHRG_CUR_MASK, reg_val);
}

static int SGM41542s_set_prechrg_curr(struct SGM41542s_device *sgm, int uA)
{
	u8 reg_val;

	if (uA < SGM41542s_PRECHRG_I_MIN_uA)
		uA = SGM41542s_PRECHRG_I_MIN_uA;
	else if (uA > SGM41542s_PRECHRG_I_MAX_uA)
		uA = SGM41542s_PRECHRG_I_MAX_uA;

	reg_val = (uA - SGM41542s_PRECHRG_I_MIN_uA) / SGM41542s_PRECHRG_CURRENT_STEP_uA;

	reg_val = reg_val << 4;
	return SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_3,
			SGM41542s_PRECHRG_CUR_MASK, reg_val);
}

static int SGM41542s_get_vbus_voltage(struct SGM41542s_device *sgm, int *vbus_volt)
{
	int ret = 0;
	int value = 0;

	ret = iio_read_channel_processed(sgm->vbus, &value);
	if (ret < 0) {
		pr_err("get vbus voltage failed");
		return -EINVAL;
	}

	*vbus_volt = value + R_VBUS_CHARGER_1 * value / R_VBUS_CHARGER_2;
	pr_info("vbus voltage: %d", *vbus_volt);

	return ret;
}

static int SGM41542s_get_ichg_curr(struct charger_device *chg_dev, u32 *uA)
{
	int ret;
	u8 ichg;
	u32 curr;

	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_2, &ichg);
	if (ret)
		return ret;

	ichg &= SGM41542s_ICHRG_I_MASK;
	curr = ichg * SGM41542s_ICHRG_I_STEP_uA;

	*uA = curr;

	return 0;
}

static int SGM41542s_get_minichg_curr(struct charger_device *chg_dev, u32 *uA)
{
	*uA = SGM41542s_ICHRG_I_MIN_uA;
	return 0;
}

static int SGM41542s_set_ichrg_curr(struct charger_device *chg_dev, unsigned int uA)
{
	int ret;
	u8 reg_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("%d uA\n", uA);

	if (uA < SGM41542s_ICHRG_I_MIN_uA)
		uA = SGM41542s_ICHRG_I_MIN_uA;
	else if ( uA > sgm->init_data.max_ichg)
		uA = sgm->init_data.max_ichg;

	reg_val = (uA +30000) / SGM41542s_ICHRG_I_STEP_uA;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_2,
			SGM41542s_ICHRG_I_MASK, reg_val);

	return ret;
}

static int SGM41542s_set_chrg_volt(struct charger_device *chg_dev, u32 chrg_volt)
{
	int ret;
	u8 reg_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	if (chrg_volt < SGM41542s_VREG_V_MIN_uV)
		chrg_volt = SGM41542s_VREG_V_MIN_uV;
	else if (chrg_volt > sgm->init_data.max_vreg)
		chrg_volt = sgm->init_data.max_vreg;

	reg_val = (chrg_volt - SGM41542s_VREG_V_MIN_uV +SGM41542s_VREG_V_STEP_uV/2) / SGM41542s_VREG_V_STEP_uV;
	//reg_val --;// because sgm41542s term voltage little high, -10mv
	reg_val = reg_val << 1;
	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_4,
			SGM41542s_VREG_V_MASK, reg_val);

	return ret;
}

static int SGM41542s_get_chrg_volt(struct charger_device *chg_dev,unsigned int *volt)
{
	int ret;
	u8 vreg_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_4, &vreg_val);
	if (ret)
		return ret;

	vreg_val = (vreg_val & SGM41542s_VREG_V_MASK) >> 1;

	*volt = vreg_val * SGM41542s_VREG_V_STEP_uV + SGM41542s_VREG_V_MIN_uV;

	return 0;
}

static int SGM41542s_get_vindpm_offset_os(struct SGM41542s_device *sgm)
{
	int ret;
	u8 reg_val;

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_f, &reg_val);
	if (ret)
		return ret;

	reg_val = reg_val & SGM41542s_VINDPM_OS_MASK;

	return reg_val;
}

static int SGM41542s_set_vindpm_offset_os(struct SGM41542s_device *sgm,u8 offset_os)
{
	int ret;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
			SGM41542s_VINDPM_OS_MASK, offset_os);

	if (ret) {
		pr_err("fail\n");
		return ret;
	}

	return ret;
}

static int SGM41542s_set_input_volt_lim(struct charger_device *chg_dev, unsigned int vindpm)
{
	int ret;
	unsigned int offset;
	u8 reg_val;
	u8 os_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	if (vindpm < SGM41542s_VINDPM_V_MIN_uV ||
		vindpm > SGM41542s_VINDPM_V_MAX_uV)
 		return -EINVAL;

	if (vindpm < 5900000) {
		os_val = 0;
		offset = 3900000;
	} else if (vindpm >= 5900000 && vindpm < 7500000) {
		os_val = 1;
		offset = 5900000; //uv
	} else if (vindpm >= 7500000 && vindpm < 10500000) {
		os_val = 2;
		offset = 7500000; //uv
	} else {
		os_val = 3;
		offset = 10500000; //uv
	}

	SGM41542s_set_vindpm_offset_os(sgm,os_val);
	reg_val = (vindpm - offset) / SGM41542s_VINDPM_STEP_uV;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_6,
			SGM41542s_VINDPM_V_MASK, reg_val);

	return ret;
}

static int SGM41542s_get_input_volt_lim(struct charger_device *chg_dev, u32 *uV)
{
	int ret;
	int offset;
	u8 vlim;
	int temp;

	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_6, &vlim);
	if (ret)
		return ret;

	temp = SGM41542s_get_vindpm_offset_os(sgm);
	if (0 == temp)
		offset = 3900000; //uv
	else if (1 == temp)
		offset = 5900000;
	else if (2 == temp)
		offset = 7500000;
	else if (3 == temp)
		offset = 10500000;
	else
		return temp;

	*uV = offset + (vlim & 0x0F) * SGM41542s_VINDPM_STEP_uV;

	return 0;
}

static int SGM41542s_get_ibus(struct charger_device *chg_dev, u32 *ma)
{
	int ret;
	u32 step=25100;//ua
	u8 val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	ret = SGM41542s_read_reg(sgm, sgm41542s_CON18X, &val);  //read ibus adc
	*ma =val*step;

	return 0;
}
__maybe_unused static int SGM41542s_get_input_minvolt_lim(struct charger_device *chg_dev, u32 *uV)
{
	*uV = SGM41542s_VINDPM_V_MIN_uV;

	return 0;
}

static int SGM41542s_set_input_curr_lim(struct charger_device *chg_dev, unsigned int iindpm)
{
	int ret;
	u8 reg_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("%d uA\n", iindpm);

	if (iindpm < SGM41542s_IINDPM_I_MIN_uA ||
		iindpm > SGM41542s_IINDPM_I_MAX_uA)
		return -EINVAL;

	if (g_vendor_type == VENDOR_ID_SGM41542S)
		reg_val = (iindpm - SGM41542s_IINDPM_I_MIN_uA) / SGM41542s_IINDPM_STEP_uA;
	else {
		if (iindpm >= SGM41542s_IINDPM_I_MIN_uA && iindpm <= 3100000) //default
			reg_val = (iindpm - SGM41542s_IINDPM_I_MIN_uA) / SGM41542s_IINDPM_STEP_uA;
		else if (iindpm > 3100000 && iindpm < SGM41542s_IINDPM_I_MAX_uA)
			reg_val = 0x1E;
		else
			reg_val = SGM41542s_IINDPM_I_MASK;
	};

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_0,
			SGM41542s_IINDPM_I_MASK, reg_val);

	return ret;
}

static int SGM41542s_get_input_curr_lim(struct charger_device *chg_dev,unsigned int *ilim)
{
	int ret;
	u8 reg_val;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_0, &reg_val);
	if (ret)
		return ret;

	if (SGM41542s_IINDPM_I_MASK == (reg_val & SGM41542s_IINDPM_I_MASK))
		*ilim =  SGM41542s_IINDPM_I_MAX_uA;
	else
		*ilim = (reg_val & SGM41542s_IINDPM_I_MASK) * SGM41542s_IINDPM_STEP_uA + SGM41542s_IINDPM_I_MIN_uA;

	return 0;
}

static int SGM41542s_get_input_mincurr_lim(struct charger_device *chg_dev,u32 *ilim)
{
	*ilim = SGM41542s_IINDPM_I_MIN_uA;

	return 0;
}

static int SGM41542s_get_state(struct SGM41542s_device *sgm, struct SGM41542s_state *state)
{
	u8 chrg_stat;
	u8 fault;
	u8 det_done;
	u8 chrg_param_0, chrg_param_1, chrg_param_2;
	int ret;

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_STAT, &chrg_stat);
	if (ret) {
		ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_STAT, &chrg_stat);
		if (ret) {
			pr_err("read SGM41542s_CHRG_STAT fail\n");
			return ret;
		}
	}

	state->chrg_type = chrg_stat & SGM41542s_VBUS_STAT_MASK;
	state->chrg_stat = chrg_stat & SGM41542s_CHG_STAT_MASK;
	state->online = !!(chrg_stat & SGM41542s_PG_STAT);
	state->therm_stat = !!(chrg_stat & SGM41542s_THERM_STAT);
	state->vsys_stat = !!(chrg_stat & SGM41542s_VSYS_STAT);


	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_FAULT, &fault);
	if (ret) {
		pr_err("read SGM41542s_CHRG_FAULT fail\n");
		return ret;
	}

	state->chrg_fault = fault;
	state->ntc_fault = fault & SGM41542s_TEMP_MASK;
	state->health = state->ntc_fault;
	ret = SGM41542s_read_reg(sgm, sgm41542s_CON12X, &chrg_param_0);
	if (ret) {
		pr_err("read sgm41542s_CON12X fail\n");
		return ret;
	}
	state->hiz_en = !!(chrg_param_0 & SGM41542s_HIZ_EN);

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_5, &chrg_param_1);
	if (ret) {
		pr_err("read SGM41542s_CHRG_CTRL_5 fail\n");
		return ret;
	}
	state->term_en = !!(chrg_param_1 & SGM41542s_TERM_EN);

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_a, &chrg_param_2);
	if (ret) {
		pr_err("read SGM41542s_CHRG_CTRL_a fail\n");
		return ret;
	}
	state->vbus_gd = !!(chrg_param_2 & SGM41542s_VBUS_GOOD);

	ret = SGM41542s_read_reg(sgm, SGM41542s_INPUT_DET, &det_done);
	if (ret) {
		pr_err("read SGM41542s_INPUT_DET fail\n");
		return ret;
	}
	state->input_det_done = !!(det_done & SGM41542s_INPUT_DET_DONE_MASK);

	pr_info("chrg_type:0x%x, chrg_stat:0x%x, online:%d,vbus:%d;\n",
		state->chrg_type, state->chrg_stat, state->online,state->vbus_gd);

	return 0;
}

static int SGM41542s_get_charge_stat(struct SGM41542s_device *sgm)
{
	u8 chrg_stat;
	int ret;
	int status = POWER_SUPPLY_STATUS_UNKNOWN;

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_STAT, &chrg_stat);
	if (ret) {
		ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_STAT, &chrg_stat);
		if (ret) {
			pr_err("read SGM41542s_CHRG_STAT fail\n");
			return status;
		}
	}

	mutex_lock(&sgm->lock);
	sgm->state.chrg_type = chrg_stat & SGM41542s_VBUS_STAT_MASK;
	sgm->state.chrg_stat = chrg_stat & SGM41542s_CHG_STAT_MASK;
	mutex_unlock(&sgm->lock);

#if IS_ENABLED(CONFIG_OEM_TURBO_CHARGER)
	pr_info("chrg_type:0x%x, chrg_stat:0x%x, turbo_charger_active:%d , ffc_batt_full:%d\n",
		sgm->state.chrg_type, sgm->state.chrg_stat, turbo_charger_active, ffc_batt_full);
#else
	pr_info("chrg_type:0x%x, chrg_stat:0x%x\n",
		sgm->state.chrg_type, sgm->state.chrg_stat);
#endif

	if (!sgm->state.chrg_type || sgm->state.chrg_type == SGM41542s_OTG_MODE) {
		status = POWER_SUPPLY_STATUS_DISCHARGING;
	} else {
		switch (sgm->state.chrg_stat) {
		case SGM41542s_NOT_CHRGING:
			status = POWER_SUPPLY_STATUS_NOT_CHARGING;
			break;
		case SGM41542s_PRECHRG:
		case SGM41542s_FAST_CHRG:
			status = POWER_SUPPLY_STATUS_CHARGING;
			break;
		case SGM41542s_TERM_CHRG:
			status = POWER_SUPPLY_STATUS_FULL;
			break;
		}
	}

#if IS_ENABLED(CONFIG_OEM_TURBO_CHARGER)
	if ((turbo_charger_active == true) && (ffc_batt_full == true))
		status = POWER_SUPPLY_STATUS_FULL;
#endif

	if (sgm->battery_full)
		status = POWER_SUPPLY_STATUS_FULL;

	return status;
}

static int SGM41542s_set_hiz_en(struct charger_device *chg_dev, bool hiz_en)
{
	u8 reg_val,get_hiz;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("set %s\n", hiz_en ? "enable" : "disable");
	reg_val = hiz_en ? SGM41542s_HIZ_EN : 0;

	SGM41542s_read_reg(sgm, sgm41542s_CON12X,&get_hiz);
	if(!reg_val && (get_hiz & SGM41542s_HIZ_EN))
		sgm->set_hiz_disable = true;

	return SGM41542s_update_bits(sgm, sgm41542s_CON12X,
			SGM41542s_HIZ_EN, reg_val);
}

static int SGM41542s_enable_charger(struct SGM41542s_device *sgm)
{
	int ret;

	pr_info("enter\n");

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_CHRG_EN, SGM41542s_CHRG_EN);

	return ret;
}

static int SGM41542s_disable_charger(struct SGM41542s_device *sgm)
{
	int ret;

	pr_info("enter\n");

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_CHRG_EN, 0);

	return ret;
}

static int SGM41542s_is_charging(struct SGM41542s_device *sgm, bool *en)
{
	int ret;
	u8 val;

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_1, &val);
	if (ret) {
		pr_err("read SGM41542s_CHRG_CTRL_a fail\n");
		return ret;
	}
	*en = (val & SGM41542s_CHRG_EN) ? 1 : 0;

	return ret;
}

static int SGM41542s_check_charging_enabled(struct charger_device *chg_dev, bool *en)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	ret = SGM41542s_is_charging(sgm, en);

	return ret;
}

static int SGM41542s_charging_switch(struct charger_device *chg_dev, bool enable)
{
	int ret;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	if (enable)
		ret = SGM41542s_enable_charger(sgm);
	else
		ret = SGM41542s_disable_charger(sgm);

	return ret;
}

static int SGM41542s_set_recharge_volt(struct SGM41542s_device *sgm, int mV)
{
	u8 reg_val;

	reg_val = (mV - SGM41542s_VRECHRG_OFFSET_mV) / SGM41542s_VRECHRG_STEP_mV;

	return SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_4,
			SGM41542s_VRECHARGE, reg_val);
}

static int SGM41542s_set_wdt_rst(struct SGM41542s_device *sgm, bool is_rst)
{
	u8 val;

	if (is_rst)
		val = SGM41542s_WDT_RST_MASK;
	else
		val = 0;

	return SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_WDT_RST_MASK, val);
}

__maybe_unused static int SGM41542s_set_dpdm_hiz(struct SGM41542s_device *sgm)
{
	int ret;
	int reg_val = 0;

	/*set dp in Hiz mode*/
	reg_val = 0 << 3;
	ret = SGM41542s_update_bits(sgm, sgm41542s_CON1BX,
				SGM41542s_DP_VSEL_MASK, reg_val);
	if (ret < 0) {
		pr_err("set dp hiz failed ret(%d)\n", ret);
		return ret;
	}

	/*set dm in Hiz mode*/
	reg_val = 0 << 1;
	ret = SGM41542s_update_bits(sgm, sgm41542s_CON1BX,
				SGM41542s_DM_VSEL_MASK, reg_val);
	if (ret < 0) {
		pr_err("set dm hiz failed ret(%d)\n", ret);
		return ret;
	}

	return ret;
}

/**********************************************************
 *
 *   [Internal Function]
 *
 *********************************************************/
static int SGM41542s_dump_register(struct charger_device *chg_dev)
{

	unsigned char i = 0;
	unsigned int ret = 0;
	unsigned char SGM41542s_reg[SGM41542s_REG_NUM + 1] = { 0 };
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	char reg_buff[TOTAL_DUMP_LEN] = {0};
	char temp_buff[SINGLE_DUMP_LEN] = {0};

	if (dump_reg_enable) {
		for (i = 0; i < SGM41542s_REG_NUM + 1; i++) {
			ret = SGM41542s_read_reg(sgm, i, &SGM41542s_reg[i]);
			if (ret != 0) {
				pr_info("i2c transfor error\n");
				return ret;
			}
			snprintf(temp_buff, SINGLE_DUMP_LEN, "reg[%02x]=%02x ", i, SGM41542s_reg[i]);
			strcat(reg_buff, temp_buff);
		}
		pr_info("%s", reg_buff);
	} else {
		pr_err("dump register has been disabled\n");
	}

	return ret;
}

static int SGM41542s_plug_in(struct charger_device *chg_dev)
{
	int ret = 0;
	struct SGM41542s_device *sgm = dev_get_drvdata(&chg_dev->dev);
	struct SGM41542s_state state;

	pr_info("enter, enable charging\n");

	/* Enable charging */
	ret = SGM41542s_enable_charger(sgm);
	if (ret) {
		pr_err("Failed to enable charging:%d\n", ret);
	}

	ret = SGM41542s_get_state(sgm, &state);
	if (ret) {
		pr_err("Failed to get state:%d\n", ret);
	}

	mutex_lock(&sgm->lock);
	sgm->state = state;
	mutex_unlock(&sgm->lock);

	ret = SGM41542s_update_bits(sgm, sgm41542s_CON11X,
			0x10, 0x10);  //start adc

	power_supply_changed(sgm->charger);
	return ret;
}

static int SGM41542s_plug_out(struct charger_device *chg_dev)
{
	int ret = 0;
	struct SGM41542s_device *sgm = dev_get_drvdata(&chg_dev->dev);

	pr_info("enter\n");

	ret = SGM41542s_set_dpdm_hiz(sgm);
	ret = SGM41542s_disable_charger(sgm);
	if (ret) {
		pr_err("Failed to disable charging:%d\n", ret);
	}
	sgm->pd_type_detected = false;

	ret = SGM41542s_update_bits(sgm, sgm41542s_CON11X,
			0x10, 0x00);  //stop adc
	return ret;
}

/**********************************************************
 *
 *   [Internal Function]
 *
 *********************************************************/
__maybe_unused static int SGM41542s_reset_registers(struct SGM41542s_device *sgm)
{
	int ret = 0;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_b,
					SGM4151x_REG_RST, SGM4151x_REG_RST);
	if (ret < 0) {
		pr_info("reset fail\n");
		return ret;
	}

	return ret;
}

static int SGM41542s_hw_chipid_detect(struct SGM41542s_device *sgm)
{
	struct i2c_client *client = sgm->client;
	unsigned short i2c_addr = client->addr;
	int ret = 0;
	u8 val = 0, reg = 0;

	pr_info("i2c_addr: 0x%x\n", i2c_addr);

	if (i2c_addr == CHIP_ADDR_SGM41542S) {
		ret = SGM41542s_read_reg(sgm,SGM41542s_CHRG_CTRL_b, &reg);
		if (ret < 0) {
			pr_info("read chip id fail\n");
			return ret;
		}

		val = reg & SGM41542s_PN_MASK;
		if (val == SGM41542S_PN_ID)
			g_vendor_type = VENDOR_ID_SGM41542S;
		else {
			pr_err("vendor id is Reg[0x0B]=0x%x\n", val);
			g_vendor_type = VENDOR_ID_UNKNOW;
			return -ENODEV;
		}
	} else {
		pr_err("i2c_addr: 0x%x is mismatch!\n", i2c_addr);
		g_vendor_type = VENDOR_ID_UNKNOW;
		return -ENODEV;
	}

	return 0;
}

static int SGM41542s_reset_watch_dog_timer(struct charger_device *chg_dev)
{
	int ret;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("charging_reset_watch_dog_timer\n");

	ret = SGM41542s_set_wdt_rst(sgm, 0x1);	/* RST watchdog */

	return ret;
}

static int SGM41542s_get_charging_status(struct charger_device *chg_dev, bool *is_done)
{
	//struct SGM41542s_state state;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	//SGM41542s_get_state(sgm, &state);

	if (sgm->state.chrg_stat == SGM41542s_TERM_CHRG)
		*is_done = true;
	else
		*is_done = false;

	if (sgm->battery_full)
		*is_done = true;
	else
		*is_done = false;

#if IS_ENABLED(CONFIG_OEM_TURBO_CHARGER)
	if ((turbo_charger_active == true) && (ffc_batt_full == true))
		*is_done = true;
#endif

	return 0;
}

__maybe_unused static int SGM41542s_enable_powerpath(struct charger_device *chg_dev, bool en)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("enter\n");

	/* Enable/Disable charging */
	if (en) {
		ret = SGM41542s_enable_charger(sgm);
	} else {
		ret = SGM41542s_disable_charger(sgm);
	}

	if (ret) {
		pr_info("Failed to %s charger\n", en ? "enable" : "disable");
	}

	return ret;
}

__maybe_unused static int SGM41542s_is_powerpath_enabled(struct charger_device *chg_dev, bool *en)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("enter\n");

	ret = SGM41542s_is_charging(sgm, en);

	return ret;
}

static int SGM41542s_set_en_timer(struct SGM41542s_device *sgm)
{
	int ret;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_5,
			SGM41542s_SAFETY_TIMER_EN, SGM41542s_SAFETY_TIMER_EN);

	return ret;
}

static int SGM41542s_set_disable_timer(struct SGM41542s_device *sgm)
{
	int ret;

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_5,
			SGM41542s_SAFETY_TIMER_EN, 0);

	return ret;
}

static int SGM41542s_enable_safetytimer(struct charger_device *chg_dev, bool en)
{
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	int ret = 0;

	if (en)
		ret = SGM41542s_set_en_timer(sgm);
	else
		ret = SGM41542s_set_disable_timer(sgm);

	return ret;
}

static int SGM41542s_get_is_safetytimer_enable(struct charger_device *chg_dev, bool *en)
{
	int ret = 0;
	u8 val = 0;

	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	ret = SGM41542s_read_reg(sgm,SGM41542s_CHRG_CTRL_5, &val);
	if (ret < 0) {
		pr_info("read SGM41542s_CHRG_CTRL_5 fail\n");
		return ret;
	}

	*en = !!(val & SGM41542s_SAFETY_TIMER_EN);

	return 0;
}

#if defined(__SGM41542s_CHIP_ID__)
static int sgm41542s_reset_pe_ta(struct charger_device *chg_dev)
{
	pr_info("%s enter!\n", __func__);

	return 0;
}
#define I_100MA 100000
#define I_500MA 500000
#define I_100MA 100000

static int SGM41542s_vbus(struct charger_device *chg_dev)
{
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	int vol;

	if(!sgm->state.online)
		vol=0;
	else
		SGM41542s_get_vbus_voltage(sgm,&vol);

	return vol;
}

static int  SGM41542s_set_pep20_current_pattern(struct charger_device *chg_dev,bool is_up)
{
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

     if( is_up) {

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                    SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_increase() on 1");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                  SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_increase() off 1");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_increase() on 2");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(85);

 
			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_increase() off 2");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_increase() on 3");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(281);

 

 			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                  SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_increase() off 3");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_increase() on 4");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(281);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_increase() off 4");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_increase() on 5");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(281);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_increase() off 5");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_increase() on 6");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(485);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_increase() off 6");

                   msleep(50);

 

                   pr_err("[hl7019d] mtk_ta_increase() end\n");

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(200);

         } else {

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() on 1");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(281);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() off 1");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() on 2");

                    if(SGM41542s_vbus(chg_dev) <4000) return 0;
                  msleep(281);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() off 2");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() on 3");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(281);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() off 3");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() on 4");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() off 4");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() on 5");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() off 5");

                   msleep(85);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() on 6");

                   if(SGM41542s_vbus(chg_dev) <4000) return 0;
                   msleep(485);

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), GENMASK(1, 0));
                   SGM41542s_set_input_curr_lim(chg_dev,I_100MA); /* 100mA */

                   //pr_err("[hl7019d] mtk_ta_decrease() off 6");

                   msleep(50);

 

                   pr_err("[hl7019d] mtk_ta_decrease() end\n");

 

			SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_f,
					GENMASK(1, 0), 0);
                   SGM41542s_set_input_curr_lim(chg_dev,I_500MA);; /* 500mA */

         }
		 return 0;
}
static int  SGM41542s_en_pe_current_partern(struct charger_device *chg_dev, bool is_up)
{
	int ret = 0;
	int done_c=12;
	u8 value;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	return SGM41542s_set_pep20_current_pattern(chg_dev, is_up);

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_d,
			SGM41542s_EN_PUMPX, SGM41542s_EN_PUMPX);
	if (ret < 0) {
		pr_info("read SGM41542s_CHRG_CTRL_d fail\n");
		return ret;
	}

	if (is_up)
		ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_d,
				SGM41542s_PUMPX_UP, SGM41542s_PUMPX_UP);
	else
		ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_d,
				SGM41542s_PUMPX_DN, SGM41542s_PUMPX_DN);
	do{
			msleep(250);
			done_c--;
			SGM41542s_read_reg(sgm,SGM41542s_CHRG_CTRL_d,&value);
			if(is_up){
				if((value & SGM41542s_PUMPX_UP) == 0)
					break;
			}
			else{
				if((value & SGM41542s_PUMPX_DN) == 0)
					break;
			}
                   if(SGM41542s_vbus(chg_dev) <4000)
					break;
	}while(done_c>0);

	pr_info("%s;%d;%x;\n",__func__,done_c,value);

	return ret;
}
#endif

static enum power_supply_property SGM41542s_power_supply_props[] = {
	POWER_SUPPLY_PROP_MANUFACTURER,
	POWER_SUPPLY_PROP_MODEL_NAME,
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
	POWER_SUPPLY_PROP_USB_TYPE,
#endif
	POWER_SUPPLY_PROP_TYPE,
	//POWER_SUPPLY_PROP_CHARGING_ENABLED,
	POWER_SUPPLY_PROP_PRESENT
};

static int SGM41542s_property_is_writeable(struct power_supply *psy,
		enum power_supply_property prop)
{
	switch (prop) {
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT:
	case POWER_SUPPLY_PROP_PRECHARGE_CURRENT:
	case POWER_SUPPLY_PROP_CHARGE_TERM_CURRENT:
	//case POWER_SUPPLY_PROP_CHARGING_ENABLED:
	case POWER_SUPPLY_PROP_ONLINE:
		return true;
	default:
		return false;
	}
}

static int SGM41542s_charger_set_property(struct power_supply *psy,
		enum power_supply_property prop,
		const union power_supply_propval *val)
{
	struct SGM41542s_device *sgm = power_supply_get_drvdata(psy);
	int ret = 0;

	if (IS_ERR_OR_NULL(sgm)) {
		pr_err("get sgm device failed\n");
		return -ENODEV;
	}

	switch (prop) {
	case POWER_SUPPLY_PROP_ONLINE:
		if (val->intval == 2) {
			pr_info("attach is %d, start charger detection\n", val->intval);
			schedule_delayed_work(&sgm->charge_detect_delayed_work, msecs_to_jiffies(600));
		} else if (val->intval == 0) {
			pr_info("attach is %d, vbus not online \n", val->intval);
			sgm->pd_type_detected = false;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
			sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
#endif
			sgm->chg_type = POWER_SUPPLY_TYPE_UNKNOWN;
			/*
			 * if usb cable being plug out between driver probe done and healthd service init done.
			 * healthd service will ignore all the events of switch charger as the desc type of switch charger is being set to unknown.
			 * so we can't set the default desc type of switch charger to unknown.
			 */
			SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_TYPE_C;
			cancel_delayed_work(&sgm->charge_detect_delayed_work);
			power_supply_changed(sgm->charger);
		} else if (val->intval == 5) {
			pr_info("attach is %d, PD type is ATTACH_TYPE_PD_DCP\n", val->intval);
			sgm->pd_type_detected = true;
			sgm->chg_type = POWER_SUPPLY_TYPE_USB_DCP;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
			sgm->psy_usb_type = POWER_SUPPLY_TYPE_USB_PD_DCP;
#endif
			SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_DCP;
			power_supply_changed(sgm->charger);
		}
		break;
	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		ret = SGM41542s_set_input_curr_lim(s_chg_dev_otg, val->intval);
		break;
/*	case POWER_SUPPLY_PROP_CHARGING_ENABLED:
		SGM41542s_charging_switch(s_chg_dev_otg,val->intval);
		break;
	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
		ret = SGM41542s_set_input_volt_lim(s_chg_dev_otg, val->intval);
		break;*/
	default:
		return -EINVAL;
	}

	return ret;
}

static int SGM41542s_charger_get_property(struct power_supply *psy,
		enum power_supply_property psp,
		union power_supply_propval *val)
{
	struct SGM41542s_device *sgm = power_supply_get_drvdata(psy);
	struct SGM41542s_state state;
	int ret = 0;
	int value = 0;

	mutex_lock(&sgm->lock);
	state = sgm->state;
	mutex_unlock(&sgm->lock);

	switch (psp) {
	case POWER_SUPPLY_PROP_STATUS:
		val->intval = SGM41542s_get_charge_stat(sgm);
		break;
	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		switch (state.chrg_stat) {
		case SGM41542s_PRECHRG:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_TRICKLE;
			break;
		case SGM41542s_FAST_CHRG:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_FAST;
			break;
		case SGM41542s_TERM_CHRG:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_TRICKLE;
			break;
		case SGM41542s_NOT_CHRGING:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_NONE;
			break;
		default:
			val->intval = POWER_SUPPLY_CHARGE_TYPE_UNKNOWN;
		}
		break;
	case POWER_SUPPLY_PROP_MANUFACTURER:
		val->strval = SGM41542s_MANUFACTURER;
		break;

	case POWER_SUPPLY_PROP_MODEL_NAME:
		val->strval = SGM41542s_NAME;
		break;

	case POWER_SUPPLY_PROP_ONLINE:
		val->intval = state.online;
		break;

	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = state.vbus_gd;
		break;

	case POWER_SUPPLY_PROP_TYPE:
		val->intval = SGM41542s_power_supply_desc.type;
		break;

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
	case POWER_SUPPLY_PROP_USB_TYPE:
		val->intval = sgm->psy_usb_type;
		break;
#endif

	case POWER_SUPPLY_PROP_HEALTH:
		if (state.chrg_fault & 0xF8)
			val->intval = POWER_SUPPLY_HEALTH_OVERVOLTAGE;
		else
			val->intval = POWER_SUPPLY_HEALTH_GOOD;

		switch (state.health) {
		case SGM41542s_TEMP_HOT:
			val->intval = POWER_SUPPLY_HEALTH_OVERHEAT;
			break;
		case SGM41542s_TEMP_WARM:
			val->intval = POWER_SUPPLY_HEALTH_GOOD;
			break;
		case SGM41542s_TEMP_COOL:
			val->intval = POWER_SUPPLY_HEALTH_GOOD;
			break;
		case SGM41542s_TEMP_COLD:
			val->intval = POWER_SUPPLY_HEALTH_COLD;
			break;
		}
		break;

	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		ret = SGM41542s_get_vbus_voltage(sgm, &value);
		val->intval = value;
		break;
	case POWER_SUPPLY_PROP_CURRENT_NOW:
		//val->intval = state.ibus_adc;
		break;

/*	case POWER_SUPPLY_PROP_INPUT_VOLTAGE_LIMIT:
		ret = SGM41542s_get_input_volt_lim(sgm);
		if (ret < 0)
			return ret;

		val->intval = ret;
		break;*/

	case POWER_SUPPLY_PROP_INPUT_CURRENT_LIMIT:
		break;
#if 0
	case POWER_SUPPLY_PROP_CHARGING_ENABLED:
		val->intval = !state.hiz_en;
		break;
#endif
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_VOLTAGE:
		val->intval = sgm->batt_vol * 1000;
		break;
	default:
		return -EINVAL;
	}

	return ret;
}

__maybe_unused static bool SGM41542s_state_changed(struct SGM41542s_device *sgm,
		struct SGM41542s_state *new_state)
{
	struct SGM41542s_state old_state;

	mutex_lock(&sgm->lock);
	old_state = sgm->state;
	mutex_unlock(&sgm->lock);

	return (old_state.chrg_type != new_state->chrg_type ||
		old_state.chrg_stat != new_state->chrg_stat ||
		old_state.online != new_state->online ||
		old_state.therm_stat != new_state->therm_stat ||
		old_state.vsys_stat != new_state->vsys_stat ||
		old_state.chrg_fault != new_state->chrg_fault
		);
}

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 15, 0))
__maybe_unused static int charger_detect_init(struct SGM41542s_device *sgm)
{
	struct phy *phy;
	int ret;

	pr_info("enter\n");

	phy = phy_get(sgm->dev, "usb2-phy");
	if (IS_ERR_OR_NULL(phy)) {
		pr_err("failed to get usb2-phy\n");
		return -ENODEV;
	}

	ret = phy_set_mode_ext(phy, PHY_MODE_USB_DEVICE, PHY_MODE_BC11_SET);

	if (ret)
		pr_err("failed to set phy ext mode\n");
	phy_put(sgm->dev, phy);

	return ret;
}

__maybe_unused static int charger_detect_release(struct SGM41542s_device *sgm)
{
	struct phy *phy;
	int ret;

	pr_info("enter\n");

	phy = phy_get(sgm->dev, "usb2-phy");
	if (IS_ERR_OR_NULL(phy)) {
		pr_err("failed to get usb2-phy\n");
		return -ENODEV;
	}

	ret = phy_set_mode_ext(phy, PHY_MODE_USB_DEVICE, PHY_MODE_BC11_CLR);

	if (ret)
		pr_err("failed to set phy ext mode\n");
	phy_put(sgm->dev, phy);

	return ret;

}
#endif

#if 0
static int update_battery_info_from_gauge(struct SGM41542s_device *sgm)
{
	int ret = 0;
	union power_supply_propval info;

	if (IS_ERR_OR_NULL(sgm->battery)) {
		sgm->battery = power_supply_get_by_name("battery");
		if (IS_ERR_OR_NULL(sgm->battery)) {
			pr_err("failed to get battery supply\n");
		}
		return -EINVAL;
	}

	/*get Vbat from gauge*/
	ret = power_supply_get_property(sgm->battery,
			POWER_SUPPLY_PROP_VOLTAGE_NOW, &info);
	sgm->batt_vol = info.intval / 1000;
	/*get Ibat from gauge*/
	ret = power_supply_get_property(sgm->battery,
			POWER_SUPPLY_PROP_CURRENT_NOW, &info);
	sgm->batt_curr = info.intval / 1000;

	pr_info("Vbat = %d mV, Ibat = %d mA\n",
			sgm->batt_vol, sgm->batt_curr);

	return ret;
}

static void charger_monitor_work_func(struct work_struct *work)
{
	int ret = 0;
	struct SGM41542s_device *sgm = NULL;
	//static u8 last_chg_method = 0;
	struct SGM41542s_state state;

	sgm = container_of(work, struct SGM41542s_device, charge_monitor_work.work);
	if (sgm == NULL) {
		pr_err("Cann't get sgm \n");
		return;
	}

	ret = SGM41542s_get_state(sgm, &state);
	mutex_lock(&sgm->lock);
	sgm->state = state;
	mutex_unlock(&sgm->lock);

	ret = update_battery_info_from_gauge(sgm);
	if (ret) {
		pr_err("failed to get batt vol and curr\n");
	}

	if (!sgm->state.vbus_gd) {
		pr_err("Vbus not present, disable charge\n");
		SGM41542s_disable_charger(sgm);
		goto out;
	}

	if (!state.online) {
		pr_err("Vbus not online\n");
		goto out;
	}

	SGM41542s_dump_register(sgm->chg_dev);
	pr_info("enter\n");
out:
	schedule_delayed_work(&sgm->charge_monitor_work, 10 * HZ);
}
#endif

/*TN Begin modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/
static int SGM41542s_force_dpdm(struct SGM41542s_device *sgm)
{

	pr_info("enter\n");

	return SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_7,
	        SGM41542s_FORCE_DPDM, SGM41542s_FORCE_DPDM);
}

static void retry_charger_detect_work_func(struct work_struct *work)
{
	struct SGM41542s_device *sgm = NULL;
	int ret;
	sgm = container_of(work, struct SGM41542s_device, retry_charger_detect_work.work);
	if (sgm == NULL) {
		pr_err("Cann't get SGM41542s_device\n");
		return;
	}

	Charger_Detect_Init();

	ret = SGM41542s_force_dpdm(sgm);
	if (ret < 0) {
		pr_err("Cann't force dpdm\n");
		return;
	}

	sgm->force_detect_count++;
	schedule_delayed_work(&sgm->charge_detect_delayed_work, msecs_to_jiffies(1000));

	return;
}
/*TN End modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/

static void charger_detect_work_func(struct work_struct *work)
{
	struct SGM41542s_device *sgm = NULL;
	//static int charge_type_old = 0;
	struct SGM41542s_state state;
	int ret;

	sgm = container_of(work, struct SGM41542s_device, charge_detect_delayed_work.work);
	if (sgm == NULL) {
		pr_err("Cann't get SGM41542s_device\n");
		return;
	}

	if (!sgm->charger_wakelock->active)
		__pm_stay_awake(sgm->charger_wakelock);
	ret = SGM41542s_set_vindpm_track(sgm, SGM41542s_TRACK_300);
	ret = SGM41542s_get_state(sgm, &state);
	mutex_lock(&sgm->lock);
	sgm->state = state;
	mutex_unlock(&sgm->lock);

	if (sgm->pd_type_detected) {
		pr_err("PD type is ATTACH_TYPE_PD_DCP, no need to detect, SGM41542s charger type: DCP\n");
		power_supply_changed(sgm->charger);
		pr_info("Relax wakelock\n");
		__pm_relax(sgm->charger_wakelock);
		return;
	}

/*TN Begin modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/
#if 0
	if (!sgm->state.vbus_gd) {
		pr_err("Vbus not present, disable charge\n");
		SGM41542s_disable_charger(sgm);
		SGM41542s_set_dpdm_hiz(sgm);
		sgm->chg_type = POWER_SUPPLY_TYPE_UNKNOWN;
		sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_UNKNOWN;
		allow_set_dp_dm_vol = false;
		goto err;
	} else {
		allow_set_dp_dm_vol = true;
	}

	if (!state.online) {
		pr_err("Vbus not online\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_UNKNOWN;
		sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_UNKNOWN;
		goto err;
	}
#endif
/*TN End modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/

#if defined(__SGM41542s_CHIP_ID__)
	switch(sgm->state.chrg_type) {
	case SGM41542s_USB_SDP:
		pr_info("SGM41542s charger type: SDP\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_USB;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
		sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_SDP;
#endif
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB;
		break;

	case SGM41542s_USB_CDP:
		pr_info("SGM41542s charger type: CDP\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_USB_CDP;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
		sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_CDP;
#endif
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_CDP;
		break;

	case SGM41542s_USB_DCP:
		pr_info("SGM41542s charger type: DCP\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_USB_DCP;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
		sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_DCP;
#endif
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_DCP;
		break;

	case SGM41542s_UNKNOWN:
		pr_info("SGM41542s charger type: UNKNOWN\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_UNKNOWN;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
		sgm->psy_usb_type = POWER_SUPPLY_USB_TYPE_UNKNOWN;
#endif
		/*
		 * if usb cable being plug out between driver probe done and healthd service init done.
		 * healthd service will ignore all the events of switch charger as the desc type of switch charger is being set to unknown.
		 * so we can't set the default desc type of switch charger to unknown.
		 */
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_TYPE_C;
		if (sgm->force_detect_count < 10) {
			pr_info("SGM41542s charger type: UNKNOWN, retry bc1.2 count:%d\n", sgm->force_detect_count);
			schedule_delayed_work(&sgm->retry_charger_detect_work, msecs_to_jiffies(100));
		}
		break;

	case SGM41542s_NON_STANDARD:
		pr_info("SGM41542s charger type: NON STANDARD\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_USB_NON_STD;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
		sgm->psy_usb_type = POWER_SUPPLY_TYPE_USB_NON_STD;
#endif
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_DCP;
		if (sgm->force_detect_count < 10) {
			pr_info("SGM41542s charger type: NON STANDARD, retry bc1.2 count:%d\n", sgm->force_detect_count);
			schedule_delayed_work(&sgm->retry_charger_detect_work, msecs_to_jiffies(100));
		}
		break;

	default:
		pr_info("SGM41542s charger type: default\n");
		sgm->chg_type = POWER_SUPPLY_TYPE_USB_NON_STD;
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
		sgm->psy_usb_type = POWER_SUPPLY_TYPE_USB_NON_STD;
#endif
		SGM41542s_power_supply_desc.type = POWER_SUPPLY_TYPE_USB_DCP;
		if (sgm->force_detect_count < 10) {
			pr_info("SGM41542s charger type: Default, retry bc1.2 count:%d\n", sgm->force_detect_count);
			schedule_delayed_work(&sgm->retry_charger_detect_work, msecs_to_jiffies(100));
		}
		break;
	}

	if (sgm->state.chrg_type == SGM41542s_USB_SDP || sgm->state.chrg_type == SGM41542s_USB_CDP) {
		Charger_Detect_Release();
	}

	pr_info("Update: chg_type:%d, psy_usb_type:%d\n", sgm->chg_type, sgm->psy_usb_type);
#endif
	//SGM41542s_enable_charger(sgm);
	SGM41542s_dump_register(sgm->chg_dev);

//err:
	//release wakelock
	power_supply_changed(sgm->charger);
	pr_info("Relax wakelock\n");
	__pm_relax(sgm->charger_wakelock);

	return;
}

static irqreturn_t SGM41542s_irq_handler_thread(int irq, void *private)
{
	struct SGM41542s_device *sgm = private;
	struct SGM41542s_state state;
	bool prev_vbus_gd;
	bool prev_online;
	int ret = 0;

	//lock wakelock
	pr_info("enter\n");
	if(sgm->set_hiz_disable)
	{
		sgm->set_hiz_disable = false;
		pr_err("set_hiz_disable;\n");
		return IRQ_HANDLED;
	}
#if 1
	ret = SGM41542s_get_state(sgm, &state);
	if (ret) {
		pr_err("Failed to get state(%d)\n", ret);
		return IRQ_HANDLED;
	}

	mutex_lock(&sgm->lock);
	prev_vbus_gd = sgm->state.vbus_gd;
	prev_online = sgm->state.online;
	sgm->state = state;
	mutex_unlock(&sgm->lock);

	if (!prev_online && sgm->state.online) {
		pr_info("adapter/usb power good, limit input and charger current\n");
		//SGM41542s_set_input_curr_lim(sgm->chg_dev, 100000);
		//SGM41542s_set_ichrg_curr(sgm->chg_dev, 100000);
		SGM41542s_enable_charger(sgm);
		if (sgm->state.input_det_done) {
			schedule_delayed_work(&sgm->charge_detect_delayed_work, msecs_to_jiffies(50));
		}

		/*
		 * sgm415xx can't generate interrupts when booting with cable connected.
		 * so we trigger the interrupt callback manullay in probe.
		 * manully interrupt will enter here firstly. we should clear flags here for hvdcp algorithm.
		 */
		sgm->force_detect_count = 0;
		allow_set_dp_dm_vol = true;
		return IRQ_HANDLED;
	}

	if (!prev_vbus_gd && sgm->state.vbus_gd) {
		pr_info("adapter/usb inserted\n");
		Charger_Detect_Init();
		sgm->force_detect_count = 0;
		allow_set_dp_dm_vol = true;
	} else if (prev_vbus_gd && !sgm->state.vbus_gd) {
		pr_info("adapter/usb removed;\n");
		Charger_Detect_Release();
		SGM41542s_set_dpdm_hiz(sgm);
		allow_set_dp_dm_vol = false;
		power_supply_changed(sgm->charger);
/*TN End modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/
	}
#else
	schedule_delayed_work(&sgm->charge_detect_delayed_work, 100);
#endif
	//power_supply_changed(sgm->charger);

	return IRQ_HANDLED;
}

static char *SGM41542s_charger_supplied_to[] = {
	"battery",
	"mtk-master-charger",
};

static struct power_supply_desc SGM41542s_power_supply_desc = {
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0))
	.name = "primary_chg",
#else
	.name = "ext_charger_type",
#endif
	.type = POWER_SUPPLY_TYPE_USB,
#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
	.usb_types = SGM41542s_usb_type,
	.num_usb_types = ARRAY_SIZE(SGM41542s_usb_type),
#endif
	.properties = SGM41542s_power_supply_props,
	.num_properties = ARRAY_SIZE(SGM41542s_power_supply_props),
	.get_property = SGM41542s_charger_get_property,
	.set_property = SGM41542s_charger_set_property,
	.property_is_writeable = SGM41542s_property_is_writeable,
};

static int SGM41542s_power_supply_init(struct SGM41542s_device *sgm, struct device *dev)
{
	struct power_supply_config psy_cfg = {
		.drv_data = sgm,
		.of_node = dev->of_node,
	};

	psy_cfg.supplied_to = SGM41542s_charger_supplied_to;
	psy_cfg.num_supplicants = ARRAY_SIZE(SGM41542s_charger_supplied_to);

	sgm->charger = devm_power_supply_register(sgm->dev,
			 &SGM41542s_power_supply_desc,
			 &psy_cfg);

	if (IS_ERR(sgm->charger))
		return -EINVAL;

	return 0;
}

static int SGM41542s_hw_init(struct SGM41542s_device *sgm)
{
	int ret = 0;
	struct power_supply_battery_info bat_info = { };

	bat_info.constant_charge_current_max_ua =
			SGM41542s_ICHRG_I_DEF_uA;

	bat_info.constant_charge_voltage_max_uv =
			SGM41542s_VREG_V_DEF_uV;

	bat_info.precharge_current_ua =
			SGM41542s_PRECHRG_I_DEF_uA;

	bat_info.charge_term_current_ua =
			SGM41542s_TERMCHRG_I_DEF_uA;

	sgm->init_data.max_ichg =
			SGM41542s_ICHRG_I_MAX_uA;

	sgm->init_data.max_vreg =
			SGM41542s_VREG_V_MAX_uV;

	SGM41542s_set_watchdog_timer(sgm, 0);
	SGM41542s_set_dpm_mask(sgm);

	SGM41542s_set_tmr2x(sgm, false);
	ret = SGM41542s_set_ichrg_curr(s_chg_dev_otg,
			bat_info.constant_charge_current_max_ua);
	if (ret)
		goto err_out;

	ret = SGM41542s_set_prechrg_curr(sgm, bat_info.precharge_current_ua);
	if (ret)
		goto err_out;

	ret = SGM41542s_set_chrg_volt(s_chg_dev_otg,
			bat_info.constant_charge_voltage_max_uv);
	if (ret)
		goto err_out;

	ret = SGM41542s_set_term_curr(s_chg_dev_otg, bat_info.charge_term_current_ua);
	if (ret)
		goto err_out;

	/*ret = SGM41542s_set_input_volt_lim(sgm, sgm->init_data.vlim);
	if (ret)
		goto err_out;*/

	ret = SGM41542s_set_input_curr_lim(s_chg_dev_otg, sgm->init_data.ilim);
	if (ret)
		goto err_out;
#if 0
	ret = SGM41542s_set_vac_ovp(sgm); //14V
	if (ret)
		goto err_out;
#endif
	ret = SGM41542s_set_recharge_volt(sgm, 200); //100~200mv
	if (ret)
		goto err_out;

	SGM41542s_set_disable_timer(sgm);

	pr_info("ichrg_curr:%d prechrg_curr:%d chrg_vol:%d term_curr:%d input_curr_lim:%d",
		bat_info.constant_charge_current_max_ua,
		bat_info.precharge_current_ua,
		bat_info.constant_charge_voltage_max_uv,
		bat_info.charge_term_current_ua,
		sgm->init_data.ilim);

	return 0;
err_out:
	return ret;
}

static int SGM41542s_parse_dt(struct SGM41542s_device *sgm)
{
	int ret;
	int irq_gpio = 0, irqn = 0;
	int chg_en_gpio = 0;

	ret = device_property_read_u32(sgm->dev,
			"input-voltage-limit-microvolt", &sgm->init_data.vlim);
	if (ret) {
		sgm->init_data.vlim = SGM41542s_VINDPM_DEF_uV;
	}

	if (sgm->init_data.vlim > SGM41542s_VINDPM_V_MAX_uV ||
		sgm->init_data.vlim < SGM41542s_VINDPM_V_MIN_uV) {
		pr_err("VIN DPM out of range\n");
		return -EINVAL;
	}

	ret = device_property_read_u32(sgm->dev,
			"input-current-limit-microamp", &sgm->init_data.ilim);
	if (ret) {
		sgm->init_data.ilim = SGM41542s_IINDPM_DEF_uA;
	}

	if (sgm->init_data.ilim > SGM41542s_IINDPM_I_MAX_uA ||
		sgm->init_data.ilim < SGM41542s_IINDPM_I_MIN_uA) {
		pr_err("IIN DPM out of range\n");
		return -EINVAL;
	}

	irq_gpio = of_get_named_gpio(sgm->dev->of_node, "sgm,irq-gpio", 0);
	if (!gpio_is_valid(irq_gpio)) {
		pr_err("%d gpio get failed\n", irq_gpio);
		return -EINVAL;
	}

	ret = gpio_request(irq_gpio, "SGM41542s irq pin");
	if (ret) {
		pr_err("%d gpio request failed\n", irq_gpio);
		return ret;
	}

	gpio_direction_input(irq_gpio);
	irqn = gpio_to_irq(irq_gpio);
	if (irqn < 0) {
		pr_err("%d gpio_to_irq failed\n", irqn);
		return irqn;
	}

	sgm->client->irq = irqn;

	chg_en_gpio = of_get_named_gpio(sgm->dev->of_node, "sgm,chg-en-gpio", 0);
	if (!gpio_is_valid(chg_en_gpio)) {
		pr_err("%d gpio get failed\n", chg_en_gpio);
		return -EINVAL;
	}

	ret = gpio_request(chg_en_gpio, "sgm chg en pin");
	if (ret) {
		pr_err("%d gpio request failed\n", chg_en_gpio);
		return ret;
	}

	gpio_direction_output(chg_en_gpio, 0); //default enable charge

	return 0;
}

__maybe_unused static int SGM41542s_enable_vbus(void)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(s_chg_dev_otg);

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_OTG_EN, SGM41542s_OTG_EN);

	return ret;
}

__maybe_unused static int SGM41542s_disable_vbus(void)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(s_chg_dev_otg);

	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_OTG_EN, 0);

	return ret;
}

__maybe_unused static int SGM41542s_is_enabled_vbus(struct regulator_dev *rdev)
{
	u8 temp = 0;
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(s_chg_dev_otg);

	ret = SGM41542s_read_reg(sgm, SGM41542s_CHRG_CTRL_1, &temp);
	return (temp&SGM41542s_OTG_EN) ? 1 : 0;
}

/*
 * If operating DP\DM voltage is needed.
 * First, you should define OEM_FIXED_ME macro in you project defconfig.
 * Second, you should add function definition in mtk charger_class.h & charger_class.c
 */

static int SGM41542s_set_volt_to_reg(u32 volt)
{
	int reg_val = 0;
	if (volt == 0)
		reg_val = 0x1;
	else if (volt == 3300000)
		reg_val = 0x3;
	else if (volt == 600000)
		reg_val = 0x2;
	else
		reg_val = 0x0;

	return reg_val;
}

static int SGM41542s_set_dp(struct charger_device *chg_dev, u32 volt)
{
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	int reg_val = 0;

	if (false == allow_set_dp_dm_vol) {
		pr_info("not allow set dp voltage\n");
/*TN Begin modified by maocai.cao/808964 20231124 CR/EKFOGO4G-3815*/
		return -EINVAL;
/*TN End modified by maocai.cao/808964 20231124 CR/EKFOGO4G-3815*/
	}

	reg_val = SGM41542s_set_volt_to_reg(volt);

	reg_val = reg_val << 5;
	pr_info("set_dp = %duV\n", volt);
	return SGM41542s_update_bits(sgm, sgm41542s_CON1BX,
			SGM41542s_DP_VSEL_MASK, reg_val);
}

static int SGM41542s_set_dm(struct charger_device *chg_dev, u32 volt)
{
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	int reg_val = 0;

	if (false == allow_set_dp_dm_vol) {
		pr_info("not allow set dp voltage\n");
/*TN Begin modified by maocai.cao/808964 20231124 CR/EKFOGO4G-3815*/
		return -EINVAL;
/*TN End modified by maocai.cao/808964 20231124 CR/EKFOGO4G-3815*/
	}

	reg_val = SGM41542s_set_volt_to_reg(volt);

	reg_val = reg_val << 3;
	pr_info("set_dm = %duV\n", volt);
	return SGM41542s_update_bits(sgm, sgm41542s_CON1BX,
			SGM41542s_DM_VSEL_MASK, reg_val);
}


#if IS_ENABLED(CONFIG_OEM_TURBO_CHARGER)
static int SGM41542s_enable_dpdm_hiz(struct charger_device *chg_dev)
{
	int ret;
	struct SGM41542s_device *sgm = dev_get_drvdata(&chg_dev->dev);

	ret = SGM41542s_set_dpdm_hiz(sgm);
	if (ret < 0)
		pr_err("set dpdm hiz failed ret(%d)\n", ret);

	return ret;
}
#endif

/*TN Begin modified by lingfei.tang/77407 20231201 CR/EKFOGO4G-5993*/
static int SGM41542s_do_event(struct charger_device *chg_dev, u32 event, u32 args)
{
	struct SGM41542s_device *sgm = dev_get_drvdata(&chg_dev->dev);

	pr_info("event:%d\n", event);

#if (LINUX_VERSION_CODE <= KERNEL_VERSION(4, 19, 0))
	switch (event) {
	case EVENT_EOC:
		charger_dev_notify(chg_dev, CHARGER_DEV_NOTIFY_EOC);
		break;
	case EVENT_RECHARGE:
		charger_dev_notify(chg_dev, CHARGER_DEV_NOTIFY_RECHG);
		break;
	default:
		break;
	}
#else
	switch (event) {
	case EVENT_FULL:
		sgm->battery_full = true;
		break;
	case EVENT_RECHARGE:
	case EVENT_DISCHARGE:
		sgm->battery_full = false;
		break;
	default:
		break;
	}
	power_supply_changed(sgm->charger);
#endif
	return 0;
}
/*TN End modified by lingfei.tang/77407 20231201 CR/EKFOGO4G-5993*/

static int SGM41542s_enable_otg(struct charger_device *chg_dev, bool en)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	pr_info("en = %d\n", en);
	if (en) {
		ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_OTG_EN, SGM41542s_OTG_EN);
	} else {
		ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_OTG_EN, 0);
	}

	return ret;
}

__maybe_unused static int SGM41542s_set_boost_voltage_limit(
		struct charger_device *chg_dev, u32 uV)
{
	int ret = 0;
	char reg_val;
	int i = 0;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);

	while(uV > BOOST_VOLT_LIMIT[i]) i++;

	reg_val = i;

	reg_val = reg_val << 4;
	ret = SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_6,
			SGM41542s_BOOSTV, reg_val);

	return ret;
}

static int SGM41542s_set_boost_current_limit(struct charger_device *chg_dev, u32 uA)
{
	int ret = 0;
	struct SGM41542s_device *sgm = charger_get_data(chg_dev);
	int i = 0;
	int reg_val = 0;

	while(uA > BOOST_CURRENT_LIMIT[i]) i++;

	reg_val = i;


	ret = SGM41542s_update_bits(sgm, sgm41542s_CON10X,
				 SGM41542s_BOOST_LIM,
				 reg_val);
	if (ret) {
		dev_err(sgm->dev, "set boost current limit error!\n");
		return ret;
	}

	pr_info("set boost current limit:%d\n", uA);
	return ret;
}

static int SGM41542s_get_property(struct charger_device *chg_dev,
			enum charger_property prop, union charger_propval *val)
{
	struct SGM41542s_device *sgm = dev_get_drvdata(&chg_dev->dev);
	int ret = 0;
	int value = 0;
#if IS_ENABLED(CONFIG_OEM_ONTIM_CHARGER)
	bool is_enabled = false;
#endif

	pr_info("prop:%d\n", prop);

	switch (prop) {
#if IS_ENABLED(CONFIG_OEM_ONTIM_CHARGER)
	case CHARGER_PROP_CHARGER_ENABLED:
		ret = SGM41542s_is_charging(sgm, &is_enabled);
		if (!ret) {
			val->intval = is_enabled;
		}
		break;
	case CHARGER_PROP_CHARGER_EXIST:
		val->intval = sgm->state.vbus_gd;
		break;
	case CHARGER_PROP_CHARGER_VOLTAGE:
		ret = SGM41542s_get_vbus_voltage(sgm, &value);
		val->intval = value;
		break;
	case CHARGER_PROP_CHARGER_PROP_STATUS:
		ret = SGM41542s_get_charge_stat(sgm);
		if (ret < 0)
			break;
		val->intval = ret;
		break;
	case CHARGER_PROP_CHARGER_TYPE:
		val->intval = sgm->chg_type;
		break;

#endif
	default:
		break;
	}

	return ret;
}

#if 0
static struct regulator_ops SGM41542s_vbus_ops = {
	.enable = SGM41542s_enable_vbus,
	.disable = SGM41542s_disable_vbus,
	.is_enabled = SGM41542s_is_enabled_vbus,
};

static const struct regulator_desc SGM41542s_otg_rdesc = {
	.of_match = "usb-otg-vbus",
	.name = "usb-otg-vbus",
	.ops = &SGM41542s_vbus_ops,
	.owner = THIS_MODULE,
	.type = REGULATOR_VOLTAGE,
	.fixed_uV = 5000000,
	.n_voltages = 1,
};

static int SGM41542s_vbus_regulator_register(struct SGM41542s_device *sgm)
{
	struct regulator_config config = {};
	int ret = 0;
	/* otg regulator */
	config.dev = sgm->dev;
	config.driver_data = sgm;
	sgm->otg_rdev = devm_regulator_register(sgm->dev,
				&SGM41542s_otg_rdesc, &config);
	sgm->otg_rdev->constraints->valid_ops_mask |= REGULATOR_CHANGE_STATUS;
	if (IS_ERR(sgm->otg_rdev)) {
		ret = PTR_ERR(sgm->otg_rdev);
		pr_info("register otg regulator failed(%d)\n", ret);
	}

	return ret;
}
#endif

static struct charger_ops SGM41542s_chg_ops = {
	.dump_registers = SGM41542s_dump_register,
	/* cable plug in/out */
	.plug_in = SGM41542s_plug_in,
	.plug_out = SGM41542s_plug_out,
	/* enable */
	.enable = SGM41542s_charging_switch,
	.is_enabled = SGM41542s_check_charging_enabled,
	/* charging current */
	.set_charging_current = SGM41542s_set_ichrg_curr,
	.get_charging_current = SGM41542s_get_ichg_curr,
	.get_min_charging_current = SGM41542s_get_minichg_curr,
	/* charging voltage */
	.set_constant_voltage = SGM41542s_set_chrg_volt,
	.get_constant_voltage = SGM41542s_get_chrg_volt,
	/* input current limit */
	.set_input_current = SGM41542s_set_input_curr_lim,
	.get_input_current = SGM41542s_get_input_curr_lim,
	.get_min_input_current = SGM41542s_get_input_mincurr_lim,
	/* MIVR */
	.set_mivr = SGM41542s_set_input_volt_lim,
	.get_mivr = SGM41542s_get_input_volt_lim,
	//.get_mivr_state = SGM41542s_get_input_minvolt_lim,
	/* ADC */
	//.get_adc = mt6375_get_adc,
	//.get_vbus_adc = mt6375_get_vbus,
	.get_ibus_adc = SGM41542s_get_ibus,
	//.get_ibat_adc = mt6375_get_ibat,
	//.get_tchg_adc = mt6375_get_tchg,
	//.get_zcv = mt6375_get_zcv,
	/* charing termination */
	.set_eoc_current = SGM41542s_set_term_curr,
	.enable_termination = SGM41542s_enable_terminate,
	//.reset_eoc_state = mt6375_reset_eoc_state,
	//.safety_check = mt6375_sw_check_eoc,
	.is_charging_done = SGM41542s_get_charging_status,
	/* power path */
	//.enable_powerpath = SGM41542s_enable_powerpath,
	//.is_powerpath_enabled = SGM41542s_is_powerpath_enabled,
	/* timer */
	.enable_safety_timer = SGM41542s_enable_safetytimer,
	.is_safety_timer_enabled = SGM41542s_get_is_safetytimer_enable,
	.kick_wdt = SGM41542s_reset_watch_dog_timer,
	/* AICL */
	//.run_aicl = mt6375_run_aicc,
	/* PE+/PE+20 */
#if defined(__SGM41542s_CHIP_ID__)
	.send_ta_current_pattern = SGM41542s_en_pe_current_partern,
#else
	.send_ta_current_pattern = NULL,
#endif
	//.set_pe20_efficiency_table = mt6375_set_pe20_efficiency_table,
	//.send_ta20_current_pattern = mt6375_set_pe20_current_pattern,
	.reset_ta = sgm41542s_reset_pe_ta,
	//.enable_cable_drop_comp = mt6,
	/* OTG */
	.enable_otg = SGM41542s_enable_otg,
	.set_boost_current_limit = SGM41542s_set_boost_current_limit,
	.set_boost_voltage_limit = SGM41542s_set_boost_voltage_limit,
	.enable_hz = SGM41542s_set_hiz_en,

	/* DPDM */
	.set_dp = SGM41542s_set_dp,
	.set_dm = SGM41542s_set_dm,

#if IS_ENABLED(CONFIG_OEM_TURBO_CHARGER)
	.enable_dpdm_hz = SGM41542s_enable_dpdm_hiz,
#endif
	/*TN Begin modified by lingfei.tang/77407 20231201 CR/EKFOGO4G-5993*/
	.event = SGM41542s_do_event,
	/*TN End modified by lingfei.tang/77407 20231201 CR/EKFOGO4G-5993*/

	/* get/set property*/
	.get_property = SGM41542s_get_property,
};

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
static ssize_t dump_reg_ctrl_write(struct file *filp,
	const char *ubuf, size_t cnt, loff_t *data)
{
	char buf[8] = {0};
	long val = 0;
	int ret = 0;

	if (cnt >= sizeof(buf)) {
		pr_err( "cnt is invalid\n");
		return -EINVAL;
	}

	if (copy_from_user(&buf, ubuf, cnt)) {
		pr_err("cnt is invalid\n");
		return -EFAULT;
	}

	buf[cnt] = 0;
	ret = kstrtoul(buf, 10, (unsigned long *)&val);
	if (ret < 0) {
		pr_err("cnt is invalid\n");
		return ret;
	}

	dump_reg_enable = val;
	pr_info("dump_reg_enable is %s\n", dump_reg_enable ? "enable" : "disable");

	return cnt;
}

static int dump_reg_ctrl_show(struct seq_file *m, void *v)
{
	seq_printf(m, "dump reg enable is %s\n", dump_reg_enable ? "enable" : "disable");

	return 0;
}

static int dump_reg_ctrl_open(struct inode *inode, struct file *file)
{
	return single_open(file, dump_reg_ctrl_show, inode->i_private);
}

static const struct proc_ops dump_reg_ctrl_fops = {
	.proc_open = dump_reg_ctrl_open,
	.proc_write = dump_reg_ctrl_write,
	.proc_read = seq_read,
	.proc_lseek = seq_lseek,
	.proc_release = single_release,
};
#endif

static ssize_t SGM41542s_show_registers(struct device *dev,
	struct device_attribute *attr, char *buf)
{
	struct SGM41542s_device *sgm = dev_get_drvdata(dev);
	uint8_t addr;
	uint8_t val;
	uint8_t tmpbuf[300];
	int len;
	int idx = 0;
	int ret;

	idx = snprintf(buf, PAGE_SIZE, "%s:\n", "sgm41542s");

	for (addr = 0; addr < SGM41542s_REG_NUM + 1; addr++) {
		ret = SGM41542s_read_reg(sgm, addr, &val);
		if (ret == 0) {
			len = snprintf(tmpbuf, PAGE_SIZE - idx,
				"Reg[%.2X] = 0x%.2x\n", addr, val);
			memcpy(&buf[idx], tmpbuf, len);
			idx += len;
		}
	}

	return idx;
}

static ssize_t SGM41542s_store_register(struct device *dev,
	struct device_attribute *attr, const char *buf, size_t count)
{
	struct SGM41542s_device *sgm = dev_get_drvdata(dev);
	int ret;
	unsigned int val;
	unsigned int reg;

	ret = sscanf(buf, "%x %x", &reg, &val);
	if (ret == 2 && reg <= SGM41542s_REG_NUM)
		SGM41542s_write_reg(sgm, reg, val);

	return count;
}

static DEVICE_ATTR(registers, 0660, SGM41542s_show_registers, SGM41542s_store_register);

static int SGM41542s_create_device_node(struct device *dev)
{
	int ret = 0;

	ret = device_create_file(dev, &dev_attr_registers);
	if (ret < 0) {
		pr_err("failed to create register attr\n");
		return -ENODEV;
	}

	return ret;
}

static void SGM41542s_destory_device_node(struct device *dev)
{
	device_remove_file(dev, &dev_attr_registers);
}

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0))
static int SGM41542s_driver_probe(struct i2c_client *client)
#else
static int SGM41542s_driver_probe(struct i2c_client *client,
		const struct i2c_device_id *id)
#endif
{
	int ret = 0;
	struct device *dev = &client->dev;
	struct SGM41542s_device *sgm;

	char *name = NULL;

	pr_info("enter\n");

	sgm = devm_kzalloc(dev, sizeof(*sgm), GFP_KERNEL);
	if (!sgm) {
		pr_err("alloc memory failed\n");
		return -ENOMEM;
	}

	sgm->client = client;
	sgm->dev = dev;

	mutex_init(&sgm->lock);
	mutex_init(&sgm->i2c_rw_lock);

	i2c_set_clientdata(client, sgm);

	sgm->vbus = devm_iio_channel_get(sgm->dev, "pmic_vbus");
	if (IS_ERR_OR_NULL(sgm->vbus)) {
		pr_err("sgm41542s get vbus failed\n");
		return -EPROBE_DEFER;
	}

	ret = SGM41542s_hw_chipid_detect(sgm);
	if (ret < 0) {
		pr_err("device not found !!!\n");
		return ret;
	}

	ret = SGM41542s_parse_dt(sgm);
	if (ret) {
		pr_err("parse dts resource failed\n");
		return ret;
	}

	name = devm_kasprintf(sgm->dev, GFP_KERNEL, "%s", "SGM41542s suspend wakelock");
	sgm->charger_wakelock =	wakeup_source_register(sgm->dev, name);

	/* Register charger device */
	sgm->chg_dev = charger_device_register("primary_chg",
				&client->dev, sgm,
				&SGM41542s_chg_ops,
				&SGM41542s_chg_props);

	if (IS_ERR_OR_NULL(sgm->chg_dev)) {
		pr_info("register charger device failed\n");
		ret = PTR_ERR(sgm->chg_dev);
		return ret;
	}

	sgm->battery_full = false;
	sgm->pd_type_detected = false;
	/* otg regulator */
	s_chg_dev_otg = sgm->chg_dev;

	INIT_DELAYED_WORK(&sgm->charge_detect_delayed_work, charger_detect_work_func);
	//INIT_DELAYED_WORK(&sgm->charge_monitor_work, charger_monitor_work_func);
	INIT_DELAYED_WORK(&sgm->retry_charger_detect_work, retry_charger_detect_work_func);

	if (client->irq) {
		ret = devm_request_threaded_irq(dev, client->irq, NULL,
				SGM41542s_irq_handler_thread,
				IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
				dev_name(&client->dev), sgm);
		if (ret) {
			pr_err("request irq failed\n");
			return ret;
		}
		enable_irq_wake(client->irq);
	}

	ret = SGM41542s_power_supply_init(sgm, dev);
	if (ret) {
		pr_err("Failed to register power supply\n");
		return ret;
	}

	ret = SGM41542s_hw_init(sgm);
	if (ret) {
		pr_err("Cannot initialize the chip.\n");
		return ret;
	}

	dump_reg_enable = true;

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(5, 10, 0))
	entry = proc_create("dump_reg_ctrl", 0664, NULL, &dump_reg_ctrl_fops);
	if (!entry) {
		pr_err("create proc directory failed\n");
	}
#endif

	ret = SGM41542s_create_device_node(&(client->dev));

	//ret = SGM41542s_vbus_regulator_register(sgm);

	//schedule_delayed_work(&sgm->charge_monitor_work, msecs_to_jiffies(100));

#if IS_ENABLED(CONFIG_OEM_DEVINFO)
	FULL_PRODUCT_DEVICE_INFO(ID_SWITCH_CHARGER, "SGM41543D");
#endif
/*TN Begin modified by maocai.cao/808964 20231124 CR/EKFOGO4G-3815*/
	SGM41542s_irq_handler_thread(client->irq, (void *)sgm);
/*TN End modified by maocai.cao/808964 20231124 CR/EKFOGO4G-3815*/
	pr_info("successfully\n");
	return ret;
}

#if (LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0))
static void SGM41542s_charger_remove(struct i2c_client *client)
#else
static int SGM41542s_charger_remove(struct i2c_client *client)
#endif
{
	struct SGM41542s_device *sgm = i2c_get_clientdata(client);

	//cancel_delayed_work_sync(&sgm->charge_monitor_work);

	//regulator_unregister(sgm->otg_rdev);

	power_supply_unregister(sgm->charger);

	SGM41542s_destory_device_node(sgm->dev);
	mutex_destroy(&sgm->lock);
	mutex_destroy(&sgm->i2c_rw_lock);

#if !(LINUX_VERSION_CODE >= KERNEL_VERSION(6, 6, 0))
	return 0;
#endif
}

static void SGM41542s_charger_shutdown(struct i2c_client *client)
{
	int ret = 0;
	struct SGM41542s_device *sgm = i2c_get_clientdata(client);

	ret = SGM41542s_disable_charger(sgm);
	if (ret) {
		pr_err("Failed to disable charger, ret(%d)\n", ret);
	}
	//close otg
	SGM41542s_update_bits(sgm, SGM41542s_CHRG_CTRL_1,
			SGM41542s_OTG_EN, 0);
//	ret = SGM41542s_reset_registers(sgm);
	if (ret) {
		pr_err("Failed to reset registers, ret(%d)\n", ret);
	}

	pr_info("SGM41542s_charger_shutdown\n");
}

static const struct i2c_device_id SGM41542s_i2c_ids[] = {
	{ "sgm,sgm41542s", 0 },
	{},
};
MODULE_DEVICE_TABLE(i2c, SGM41542s_i2c_ids);

static const struct of_device_id SGM41542s_of_match[] = {
	{ .compatible = "sgm,sgm41542s", },
	{ },
};
MODULE_DEVICE_TABLE(of, SGM41542s_of_match);

static int SGM41542s_suspend(struct device *dev)
{
	struct SGM41542s_device *sgm = dev_get_drvdata(dev);

	pr_info("enter\n");
	if (device_may_wakeup(dev))
		enable_irq_wake(sgm->client->irq);
	disable_irq(sgm->client->irq);

	return 0;
}

static int SGM41542s_resume(struct device *dev)
{
	struct SGM41542s_device *sgm = dev_get_drvdata(dev);

	pr_info("enter\n");
	enable_irq(sgm->client->irq);
	if (device_may_wakeup(dev))
		disable_irq_wake(sgm->client->irq);

	return 0;
}

static const struct dev_pm_ops SGM41542s_pm_ops = {
	SET_SYSTEM_SLEEP_PM_OPS(SGM41542s_suspend, SGM41542s_resume)
};

static struct i2c_driver SGM41542s_driver = {
	.driver = {
		.name = "SGM41542s-charger",
		.of_match_table = SGM41542s_of_match,
		.pm = &SGM41542s_pm_ops,
	},
	.probe = SGM41542s_driver_probe,
	.remove = SGM41542s_charger_remove,
	.shutdown = SGM41542s_charger_shutdown,
	.id_table = SGM41542s_i2c_ids,
};
module_i2c_driver(SGM41542s_driver);

MODULE_AUTHOR(" qhq <Allen_qin@sg-micro.com>");
MODULE_DESCRIPTION("SGM41542s charger driver");
MODULE_LICENSE("GPL v2");
