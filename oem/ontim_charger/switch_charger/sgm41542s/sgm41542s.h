/* SPDX-License-Identifier: GPL-2.0-only */
// SGM41542s Charger Driver
// Copyright (C) 2021 Texas Instruments Incorporated - http://www.sg-micro.com

#ifndef _SGM41542s_CHARGER_H__
#define _SGM41542s_CHARGER_H__

#include <linux/i2c.h>

#define SGM41542s_MANUFACTURER	"SGMICRO"
#define __SGM41542s_CHIP_ID__

#define SGM41542s_NAME		"SGM41542s"
#define SGM41542S_PN_ID	(BIT(6)| BIT(4))

/*define i2c address*/
#define CHIP_ADDR_SGM41542S	0x6b

/*define register*/
#define SGM41542s_CHRG_CTRL_0	0x00
#define SGM41542s_CHRG_CTRL_1	0x01
#define SGM41542s_CHRG_CTRL_2	0x02
#define SGM41542s_CHRG_CTRL_3	0x03
#define SGM41542s_CHRG_CTRL_4	0x04
#define SGM41542s_CHRG_CTRL_5	0x05
#define SGM41542s_CHRG_CTRL_6	0x06
#define SGM41542s_CHRG_CTRL_7	0x07
#define SGM41542s_CHRG_STAT	0x08
#define SGM41542s_CHRG_FAULT	0x09
#define SGM41542s_CHRG_CTRL_a	0x0a
#define SGM41542s_CHRG_CTRL_b	0x0b
#define SGM41542s_CHRG_CTRL_c	0x0c
#define SGM41542s_CHRG_CTRL_d	0x0d
#define SGM41542s_INPUT_DET   	0x0e
#define SGM41542s_CHRG_CTRL_f	0x0f

//CON10X
#define sgm41542s_CON10X  0x10
#define	CON10X_OVP_MASK		0x03
#define	CON10X_OVP_SHIFT		6

//CON11X
#define sgm41542s_CON11X  0x11

//CON12X
#define sgm41542s_CON12X  0x12

//CON18X
#define	sgm41542s_CON18X		0x18

//CON19X
#define	sgm41542s_CON19X		0x19

//CON1BX
#define	sgm41542s_CON1BX		0x1B

/* charge status flags  */
#define SGM41542s_CHRG_EN	BIT(4)
#define SGM41542s_HIZ_EN		BIT(3)
#define SGM41542s_TERM_EN	BIT(7)
#define SGM41542s_VAC_OVP_MASK	GENMASK(7, 6)
#define SGM41542s_DPDM_ONGOING	BIT(7)
#define SGM41542s_VBUS_GOOD	BIT(7)

#define SGM41542s_BOOSTV		GENMASK(6, 4)
#define SGM41542s_BOOST_LIM		GENMASK(2, 0)
#define SGM41542s_OTG_EN		BIT(5)
/*TN Begin modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/
#define SGM41542s_FORCE_DPDM	BIT(7)
/*TN End modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/

/* Part ID  */
#define SGM41542s_PN_MASK		GENMASK(6, 3)

/* WDT TIMER SET  */
#define SGM41542s_WDT_TIMER_MASK		GENMASK(5, 4)
#define SGM41542s_WDT_TIMER_DISABLE	0
#define SGM41542s_WDT_TIMER_40S		BIT(4)
#define SGM41542s_WDT_TIMER_80S		BIT(5)
#define SGM41542s_WDT_TIMER_160S		(BIT(4)| BIT(5))

#define SGM41542s_WDT_RST_MASK		BIT(6)

/* SAFETY TIMER SET  */
#define SGM41542s_SAFETY_TIMER_MASK	GENMASK(3, 3)
#define SGM41542s_SAFETY_TIMER_DISABLE	0
#define SGM41542s_SAFETY_TIMER_EN	BIT(3)
#define SGM41542s_SAFETY_TIMER_5H	0
#define SGM41542s_SAFETY_TIMER_10H	BIT(2)
#define SGM41542s_SAFETY_TIMER_RM2X	BIT(6)

/* recharge voltage  */
#define SGM41542s_VRECHARGE		BIT(0)
#define SGM41542s_VRECHRG_STEP_mV	100
#define SGM41542s_VRECHRG_OFFSET_mV	100

/* charge status  */
#define SGM41542s_VSYS_STAT		BIT(0)
#define SGM41542s_THERM_STAT		BIT(1)
#define SGM41542s_PG_STAT		BIT(2)
#define SGM41542s_CHG_STAT_MASK		GENMASK(4, 3)
#define SGM41542s_PRECHRG		BIT(3)
#define SGM41542s_FAST_CHRG		BIT(4)
#define SGM41542s_TERM_CHRG		(BIT(3)| BIT(4))

/* charge type  */
#define SGM41542s_VBUS_STAT_MASK		GENMASK(7, 5)
#define SGM41542s_NOT_CHRGING		0
#define SGM41542s_USB_SDP		BIT(5)
#define SGM41542s_USB_CDP		BIT(6)
#define SGM41542s_USB_DCP		(BIT(5) | BIT(6))
#define SGM41542s_UNKNOWN		(BIT(7) | BIT(5))
#define SGM41542s_NON_STANDARD		(BIT(7) | BIT(6))
#define SGM41542s_OTG_MODE		(BIT(7) | BIT(6) | BIT(5))

/* TEMP Status  */
#define SGM41542s_TEMP_MASK		GENMASK(2, 0)
#define SGM41542s_TEMP_NORMAL		BIT(0)
#define SGM41542s_TEMP_WARM		BIT(1)
#define SGM41542s_TEMP_COOL		(BIT(0) | BIT(1))
#define SGM41542s_TEMP_COLD		(BIT(0) | BIT(3))
#define SGM41542s_TEMP_HOT		(BIT(2) | BIT(3))

/* precharge current  */
#define SGM41542s_PRECHRG_CUR_MASK		GENMASK(7, 4)
#define SGM41542s_PRECHRG_CURRENT_STEP_uA	60000
#define SGM41542s_PRECHRG_I_MIN_uA		60000
#define SGM41542s_PRECHRG_I_MAX_uA		780000
#define SGM41542s_PRECHRG_I_DEF_uA		180000

/* termination current  */
#define SGM41542s_TERMCHRG_CUR_MASK		GENMASK(3, 0)
#define SGM41542s_TERMCHRG_CURRENT_STEP_uA	60000
#define SGM41542s_TERMCHRG_I_MIN_uA		60000
#define SGM41542s_TERMCHRG_I_MAX_uA		960000
#define SGM41542s_TERMCHRG_I_DEF_uA		180000

/* charge current  */
#define SGM41542s_ICHRG_I_MASK		GENMASK(6, 0)

#define SGM41542s_ICHRG_I_MIN_uA		0
#define SGM41542s_ICHRG_I_STEP_uA	60000
#define SGM41542s_ICHRG_I_MAX_uA		3700000
#define SGM41542s_ICHRG_I_DEF_uA		2040000

/* charge voltage  */
#define SGM41542s_VREG_V_MASK		GENMASK(7, 1)
#define SGM41542s_VREG_V_MAX_uV		4770000
#define SGM41542s_VREG_V_MIN_uV		3500000
#define SGM41542s_VREG_V_DEF_uV		4500000
#define SGM41542s_VREG_V_STEP_uV		10000

/* iindpm current  */
#define SGM41542s_IINDPM_I_MASK		GENMASK(5, 0)
#define SGM41542s_IINDPM_I_MIN_uA	100000
#define SGM41542s_IINDPM_I_MAX_uA	3300000
#define SGM41542s_IINDPM_STEP_uA		100000
#define SGM41542s_IINDPM_DEF_uA		2400000
#define SGM41542s_DPM_MASK               GENMASK(1, 0)

/* vindpm voltage  */
#define SGM41542s_VINDPM_V_MASK		GENMASK(3, 0)
#define SGM41542s_VINDPM_V_MIN_uV	3900000
#define SGM41542s_VINDPM_V_MAX_uV	12000000
#define SGM41542s_VINDPM_STEP_uV		100000
#define SGM41542s_VINDPM_DEF_uV		3900000
#define SGM41542s_VINDPM_OS_MASK		GENMASK(1, 0)
#define SGM41542s_VINDPM_TRACK		GENMASK(1, 0)

/* DP DM SEL  */
#define SGM41542s_DP_VSEL_MASK		GENMASK(6, 5)
#define SGM41542s_DM_VSEL_MASK		GENMASK(4, 3)

/* PUMPX SET  */
#define SGM41542s_EN_PUMPX		BIT(7)
#define SGM41542s_PUMPX_UP		BIT(6)
#define SGM41542s_PUMPX_DN		BIT(5)

/* REGISTER RESET*/
#define SGM4151x_REG_RST		BIT(7)

/* INPUT DET DONE */
#define SGM41542s_INPUT_DET_DONE_MASK           BIT(7)

struct SGM41542s_init_data {
	u32 ichg;	/* charge current		*/
	u32 ilim;	/* input current		*/
	u32 vreg;	/* regulation voltage		*/
	u32 iterm;	/* termination current		*/
	u32 iprechg;	/* precharge current		*/
	u32 vlim;	/* minimum system voltage limit */
	u32 max_ichg;
	u32 max_vreg;
};

struct SGM41542s_state {
	bool vsys_stat;
	bool therm_stat;
	bool online;
	u8 chrg_stat;
	u8 vbus_status;

	bool chrg_en;
	bool hiz_en;
	bool term_en;
	bool vbus_gd;
	u8 chrg_type;
	u8 health;
	u8 chrg_fault;
	u8 ntc_fault;
	bool input_det_done;
};

enum vendor_type {
	VENDOR_ID_UNKNOW,
	VENDOR_ID_SGM41542S,
};

struct SGM41542s_device {
	struct i2c_client *client;
	struct device *dev;
	struct power_supply *charger;
	struct power_supply *usb;
	struct power_supply *ac;
	struct mutex lock;
	struct mutex i2c_rw_lock;

	struct usb_phy *usb2_phy;
	struct usb_phy *usb3_phy;
	struct notifier_block usb_nb;
	struct work_struct usb_work;
	unsigned long usb_event;
	struct regmap *regmap;

	char model_name[I2C_NAME_SIZE];
	int device_id;

	struct SGM41542s_init_data init_data;
	struct SGM41542s_state state;
	u32 watchdog_timer;
#if 1//defined(CONFIG_MTK_GAUGE_VERSION) && (CONFIG_MTK_GAUGE_VERSION == 30)
	struct charger_device *chg_dev;
#endif
	struct regulator_dev *otg_rdev;

	struct delayed_work charge_detect_delayed_work;
	struct delayed_work charge_monitor_work;
	struct delayed_work retry_charger_detect_work;
	struct notifier_block pm_nb;
	bool SGM41542s_suspend_flag;

	struct wakeup_source *charger_wakelock;
	bool enable_sw_jeita;

	int chg_type;
	int psy_usb_type;
	struct power_supply *battery;
	int batt_vol;
	int batt_curr;
	struct iio_channel *vbus;
	int force_detect_count;
	bool battery_full;
	bool pd_type_detected;
	bool set_hiz_disable;
};

#endif /* _SGM41542s_CHARGER_H__ */
