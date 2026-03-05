#if !defined(__NOPMI_CHG_COMMON_H__)
#define __NOPMI_CHG_COMMON_H__

#include <linux/slab.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/power_supply.h>
#include <linux/qti_power_supply.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_device.h>
#include <linux/of_irq.h>
#include <linux/pmic-voter.h>
#include "maxim/max77729_charger.h"

struct quick_charge {
	enum power_supply_type adap_type;
	enum power_supply_quick_charge_type adap_cap;
};


int nopmi_chg_is_usb_present(struct power_supply *usb_psy);
int nopmi_get_quick_charge_type(struct power_supply *psy);
#endif

