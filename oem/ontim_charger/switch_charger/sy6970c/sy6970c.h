/* SPDX-License-Identifier: GPL-2.0-only */
// SY6970c Charger Driver
// Copyright (C) 2021 Texas Instruments Incorporated - http://www.sg-micro.com

#ifndef _SY6970c_CHARGER_H__
#define _SY6970c_CHARGER_H__

#include <linux/i2c.h>

#define SY6970c_MANUFACTURER	"SILERGY"
#define __SY6970c_CHIP_ID__

#define SY6970c_NAME		"SY6970c"
#define SY6970c_PN_ID	BIT(3)

/*define i2c address*/
#define CHIP_ADDR_SY6970c	0x6a

/*define register*/
#define SY6970c_CHRG_CTRL_0	0x00
#define SY6970c_CHRG_CTRL_1	0x01
#define SY6970c_CHRG_CTRL_2	0x02
#define SY6970c_CHRG_CTRL_3	0x03
#define SY6970c_CHRG_CTRL_4	0x04
#define SY6970c_CHRG_CTRL_5	0x05
#define SY6970c_CHRG_CTRL_6	0x06
#define SY6970c_CHRG_CTRL_7	0x07
#define SY6970c_CHRG_CTRL_9	0x09
#define SY6970c_CHRG_STAT	0x0b
#define SY6970c_CHRG_FAULT	0x0c
#define SY6970c_CHRG_CTRL_a	0x0a
#define SY6970c_CHRG_CTRL_b	0x0b
#define SY6970c_CHRG_CTRL_c	0x0c
#define SY6970c_CHRG_CTRL_d	0x0d
// #define SY6970c_INPUT_DET   	0x0e
#define SY6970c_CHRG_CTRL_f	0x0f


//CON10X
#define SY6970c_CON10X  0x10
#define	CON10X_OVP_MASK		0x03
#define	CON10X_OVP_SHIFT		6

//CON12X
#define SY6970c_CON11X  0x11

//CON12X
#define SY6970c_CON12X  0x12

//CON1BX
#define	SY6970c_CON1BX		0x1B

//CON1BX
#define	SY6970c_CON14		0x14

/* charge status flags  */
#define SY6970c_CHRG_EN	BIT(4)
#define SY6970c_HIZ_EN		BIT(7)
#define SY6970c_TERM_EN	BIT(7)
#define SY6970c_VAC_OVP_MASK	GENMASK(7, 6)
#define SY6970c_DPDM_ONGOING	BIT(7)
#define SY6970c_VBUS_GOOD	BIT(7)

/* Register 0x0A*/
#define SY6970c_BOOSTV_MASK         0xF0
#define SY6970c_BOOSTV_SHIFT        4
#define SY6970c_BOOSTV_BASE         4550000
#define SY6970c_BOOSTV_LSB          64000

#define SY6970c_BOOST_LIM_500MA     0x00
#define SY6970c_BOOST_LIM_700MA     0x01
#define SY6970c_BOOST_LIM_1100MA    0x02
#define SY6970c_BOOST_LIM_1300MA    0x03
#define SY6970c_BOOST_LIM_1600MA    0x04
#define SY6970c_BOOST_LIM_1800MA    0x05
#define SY6970c_BOOST_LIM_2100MA    0x06
#define SY6970c_BOOST_LIM_2400MA    0x07

#define SY6970c_BOOSTV		GENMASK(7, 4)
#define SY6970c_BOOST_LIM		GENMASK(2, 0)
#define SY6970c_OTG_EN		BIT(5)
/*TN Begin modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/
#define SY6970c_FORCE_DPDM	BIT(1)
/*TN End modified by maocai.cao/808964 20231120 CR/EKFOGO4G-3815*/

/* Part ID  */
#define SY6970c_PN_MASK		GENMASK(5, 3)

/* WDT TIMER SET  */
#define SY6970c_WDT_TIMER_MASK		GENMASK(5, 4)
#define SY6970c_WDT_TIMER_DISABLE	0
#define SY6970c_WDT_TIMER_40S		BIT(4)
#define SY6970c_WDT_TIMER_80S		BIT(5)
#define SY6970c_WDT_TIMER_160S		(BIT(4)| BIT(5))

#define SY6970c_WDT_RST_MASK		BIT(6)

/* SAFETY TIMER SET  */
#define SY6970c_SAFETY_TIMER_MASK	GENMASK(3, 3)
#define SY6970c_SAFETY_TIMER_DISABLE	0
#define SY6970c_SAFETY_TIMER_EN	BIT(3)
#define SY6970c_SAFETY_TIMER_5H	0
#define SY6970c_SAFETY_TIMER_10H	BIT(2)
#define SY6970c_SAFETY_TIMER_RM2X	BIT(6)

/* recharge voltage  */
#define SY6970c_VRECHARGE		BIT(0)
#define SY6970c_VRECHRG_STEP_mV	100
#define SY6970c_VRECHRG_OFFSET_mV	100

/* charge status  */
#define SY6970c_VSYS_STAT		BIT(0)
#define SY6970c_THERM_STAT		BIT(1)
#define SY6970c_PG_STAT		BIT(2)
#define SY6970c_CHG_STAT_MASK		GENMASK(4, 3)
#define SY6970c_PRECHRG		BIT(3)
#define SY6970c_FAST_CHRG		BIT(4)
#define SY6970c_TERM_CHRG		(BIT(3)| BIT(4))

/* charge type  */
#define SY6970c_VBUS_STAT_MASK		GENMASK(7, 5)
#define SY6970c_NOT_CHRGING		0
#define SY6970c_USB_SDP		BIT(5)
#define SY6970c_USB_CDP		BIT(6)
#define SY6970c_USB_DCP		(BIT(5) | BIT(6))
#define SY6970c_UNKNOWN		(BIT(7) | BIT(5))
#define SY6970c_NON_STANDARD		(BIT(7) | BIT(6))
#define SY6970c_OTG_MODE		(BIT(7) | BIT(6) | BIT(5))

/* TEMP Status  */
#define SY6970c_TEMP_MASK		GENMASK(2, 0)
#define SY6970c_TEMP_NORMAL		BIT(0)
#define SY6970c_TEMP_WARM		BIT(1)
#define SY6970c_TEMP_COOL		(BIT(0) | BIT(1))
#define SY6970c_TEMP_COLD		(BIT(0) | BIT(3))
#define SY6970c_TEMP_HOT		(BIT(2) | BIT(3))

/* precharge current  */
#define SY6970c_PRECHRG_CUR_MASK		GENMASK(7, 4)
#define SY6970c_PRECHRG_CURRENT_STEP_uA	64000
#define SY6970c_PRECHRG_I_MIN_uA		64000
#define SY6970c_PRECHRG_I_MAX_uA		1024000
#define SY6970c_PRECHRG_I_DEF_uA		128000

/* termination current  */
#define SY6970c_TERMCHRG_CUR_MASK		GENMASK(3, 0)
#define SY6970c_TERMCHRG_CURRENT_STEP_uA	64000
#define SY6970c_TERMCHRG_I_MIN_uA		64000
#define SY6970c_TERMCHRG_I_MAX_uA		1024000
#define SY6970c_TERMCHRG_I_DEF_uA		256000

/* charge current  */
#define SY6970c_ICHRG_I_MASK		GENMASK(6, 0)

#define SY6970c_ICHRG_I_MIN_uA		0
#define SY6970c_ICHRG_I_STEP_uA	64000
#define SY6970c_ICHRG_I_MAX_uA		3700000
#define SY6970c_ICHRG_I_DEF_uA		2048000

/* charge voltage  */
#define SY6970c_VREG_V_MASK		GENMASK(7, 2)
#define SY6970c_VREG_V_MAX_uV		4608000
#define SY6970c_VREG_V_MIN_uV		3840000
#define SY6970c_VREG_V_DEF_uV		4500000
#define SY6970c_VREG_V_STEP_uV		16000

/* iindpm current  */
#define SY6970c_IINDPM_I_MASK		GENMASK(5, 0)
#define SY6970c_IINDPM_I_MIN_uA	100000
#define SY6970c_IINDPM_I_MAX_uA	3250000
#define SY6970c_IINDPM_STEP_uA		50000
#define SY6970c_IINDPM_DEF_uA		500000
// #define SY6970c_DPM_MASK               GENMASK(1, 0)

/* vindpm voltage  */
#define SY6970c_VINDPM_V_MASK		GENMASK(6, 0)
#define SY6970c_VINDPM_V_MIN_uV	3900000
#define SY6970c_VINDPM_V_MAX_uV	15300000
#define SY6970c_VINDPM_STEP_uV		100000
#define SY6970c_VINDPM_DEF_uV		4400000
#define SY6970c_VINDPM_OS_MASK		GENMASK(1, 0)
#define SY6970c_VINDPM_TRACK		GENMASK(1, 0)

#define BA70X_VINDPM_BASE         2600000
#define BA70X_VINDPM_LSB          100000

/* DP DM SEL  */
// #define SY6970c_DP_VSEL_MASK		GENMASK(6, 5)
// #define SY6970c_DM_VSEL_MASK		GENMASK(4, 3)

/* PUMPX SET  */
#define SY6970c_EN_PUMPX		BIT(7)
#define SY6970c_PUMPX_UP		BIT(1)
#define SY6970c_PUMPX_DN		BIT(0)

/* REGISTER RESET*/
#define SGM4151x_REG_RST		BIT(7)

/* INPUT DET DONE */
#define SY6970c_INPUT_DET_DONE_MASK           BIT(7)

struct SY6970c_init_data {
	u32 ichg;	/* charge current		*/
	u32 ilim;	/* input current		*/
	u32 vreg;	/* regulation voltage		*/
	u32 iterm;	/* termination current		*/
	u32 iprechg;	/* precharge current		*/
	u32 vlim;	/* minimum system voltage limit */
	u32 max_ichg;
	u32 max_vreg;
};

struct SY6970c_state {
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
	VENDOR_ID_SY6970c,
};

struct SY6970c_device {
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

	struct SY6970c_init_data init_data;
	struct SY6970c_state state;
	u32 watchdog_timer;
#if 1//defined(CONFIG_MTK_GAUGE_VERSION) && (CONFIG_MTK_GAUGE_VERSION == 30)
	struct charger_device *chg_dev;
#endif
	struct regulator_dev *otg_rdev;

	struct delayed_work charge_detect_delayed_work;
	struct delayed_work charge_monitor_work;
	struct delayed_work retry_charger_detect_work;
	struct notifier_block pm_nb;
	bool SY6970c_suspend_flag;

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
};

#endif /* _SY6970c_CHARGER_H__ */