#include <linux/module.h>
static int his_pps_debug_mask = 1;
module_param_named(debug_mask, his_pps_debug_mask, int,
               S_IRUGO | S_IWUSR | S_IWGRP);
#define pps_dbg(pdpm, reason, fmt, ...)				\
	do {								\
		if (his_pps_debug_mask & (reason))			\
			pr_info("[USBPD-PM]: %s: " fmt, __func__,		\
				##__VA_ARGS__);				\
		else							\
			pr_debug("[USBPD-PM]: %s: " fmt, __func__,		\
				##__VA_ARGS__);				\
	} while (0)
//#define pr_fmt(fmt)	"[USBPD-PM]: %s: " fmt, __func__

#include <linux/slab.h>
#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/power_supply.h>
#include <linux/delay.h>
#include <linux/workqueue.h>
#include <linux/usb/usbpd.h>
#include "pd_policy_manager.h"
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
#include "nopmi_chg.h"
#endif
//extern struct max77729_usbc_platform_data *g_usbc_data;
#define PD_SRC_PDO_TYPE_FIXED       0
#define PD_SRC_PDO_TYPE_BATTERY     1
#define PD_SRC_PDO_TYPE_VARIABLE    2
#define PD_SRC_PDO_TYPE_AUGMENTED   3

#define BATT_MAX_CHG_VOLT           4400
#define BATT_FAST_CHG_CURR          6000
#define	BUS_OVP_THRESHOLD           12000
#define	BUS_OVP_ALARM_THRESHOLD     9500

#define BUS_VOLT_INIT_UP            200

#define BAT_VOLT_LOOP_LMT           BATT_MAX_CHG_VOLT
#define BAT_CURR_LOOP_LMT           BATT_FAST_CHG_CURR
#define BUS_VOLT_LOOP_LMT           BUS_OVP_THRESHOLD

#define PM_WORK_RUN_INTERVAL        600
#define CP_CHG_VOTER		"CP_CHG_VOTER"
enum {
    PM_ALGO_RET_OK,
    PM_ALGO_RET_THERM_FAULT,
    PM_ALGO_RET_OTHER_FAULT,
    PM_ALGO_RET_CHG_DISABLED,
    PM_ALGO_RET_TAPER_DONE,
};

static const struct pdpm_config pm_config = {
    .bat_volt_lp_lmt        = BAT_VOLT_LOOP_LMT,
    .bat_curr_lp_lmt        = BAT_CURR_LOOP_LMT,
    .bus_volt_lp_lmt        = BUS_VOLT_LOOP_LMT,
    .bus_curr_lp_lmt        = (BAT_CURR_LOOP_LMT >> 1),

    .fc2_taper_current      = 2000,
    .fc2_steps      = 1,
    .min_adapter_volt_required  = 10000,
    .min_adapter_curr_required  = 2000,

    .min_vbat_for_cp        = 3500,

    .cp_sec_enable          = false,
    .fc2_disable_sw			= true,
};

static struct usbpd_pm *__pdpm;

static int fc2_taper_timer;
static int ibus_lmt_change_timer;
extern int usbpd_select_pdo_maxim(int pdo, int mv, int ma);
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
extern struct max77729_charger_data *g_77729_charger_data;
extern struct nopmi_chg *g_nopmi_chg;
extern bool get_jeita_st(void);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
static int usbpd_select_pdo(struct usbpd_pm *pdpm, u32 mV, u32 mA)
{
	if(!pdpm)
	{
		return usbpd_select_pdo_maxim(0, mV, mA);
	}
	else
		return usbpd_select_pdo_maxim(pdpm->apdo_selected_pdo, mV, mA);
}

static void usbpd_check_cp_psy(struct usbpd_pm *pdpm)
{
    if (!pdpm->cp_psy) {
        if (pm_config.cp_sec_enable)
			pdpm->cp_psy = power_supply_get_by_name("sc8551-master");
        else
            pdpm->cp_psy = power_supply_get_by_name("sc8551-standalone");
        if (!pdpm->cp_psy)
            pps_dbg(pdpm, PR_INFO,"cp_psy not found\n");
    }
}

static void usbpd_check_cp_sec_psy(struct usbpd_pm *pdpm)
{
    if (!pdpm->cp_sec_psy) {
        pdpm->cp_sec_psy = power_supply_get_by_name("sc8551-slave");
        if (!pdpm->cp_sec_psy)
            pps_dbg(pdpm, PR_INFO,"cp_sec_psy not found\n");
    }
}

static void usbpd_pm_update_cp_status(struct usbpd_pm *pdpm)
{
    int ret;
    union power_supply_propval val = {0,};

    usbpd_check_cp_psy(pdpm);

    if (!pdpm->cp_psy)
        return;

    /*ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BATTERY_VOLTAGE, &val);
    if (!ret)
        pdpm->cp.vbat_volt = val.intval; */

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BATTERY_CURRENT, &val);
    if (!ret)
        pdpm->cp.ibat_curr_cp = val.intval;

    pdpm->cp.ibat_curr = pdpm->cp.ibat_curr_sw ;//+ pdpm->cp.ibat_curr_sw;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BUS_VOLTAGE, &val);
    if (!ret)
        pdpm->cp.vbus_volt = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BUS_CURRENT, &val);
    if (!ret)
        pdpm->cp.ibus_curr_cp = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_VBUS_ERROR_STATUS, &val);
    if (!ret)
    {
        pps_dbg(pdpm, PR_INFO,">>>>vbus error state : %02x\n", val.intval);
        pdpm->cp.vbus_error_low = (val.intval >> 5) & 0x01;
        pdpm->cp.vbus_error_high = (val.intval >> 4) & 0x01;
    }
   pdpm->cp.ibus_curr = pdpm->cp.ibus_curr_cp + pdpm->cp.ibus_curr_sw;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BUS_TEMPERATURE, &val);
    if (!ret)
        pdpm->cp.bus_temp = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BATTERY_TEMPERATURE, &val);
    if (!ret)
        pdpm->cp.bat_temp = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_DIE_TEMPERATURE, &val);
    if (!ret)
        pdpm->cp.die_temp = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_BATTERY_PRESENT, &val);
    if (!ret)
        pdpm->cp.batt_pres = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_VBUS_PRESENT, &val);
    if (!ret)
        pdpm->cp.vbus_pres = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_CHARGING_ENABLED, &val);
    if (!ret)
        pdpm->cp.charge_enabled = val.intval;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_ALARM_STATUS, &val);
    if (!ret) {
        pdpm->cp.bat_ovp_alarm = !!(val.intval & BAT_OVP_ALARM_MASK);
        pdpm->cp.bat_ocp_alarm = !!(val.intval & BAT_OCP_ALARM_MASK);
        pdpm->cp.bus_ovp_alarm = !!(val.intval & BUS_OVP_ALARM_MASK);
        pdpm->cp.bus_ocp_alarm = !!(val.intval & BUS_OCP_ALARM_MASK);
        pdpm->cp.bat_ucp_alarm = !!(val.intval & BAT_UCP_ALARM_MASK);
        pdpm->cp.bat_therm_alarm = !!(val.intval & BAT_THERM_ALARM_MASK);
        pdpm->cp.bus_therm_alarm = !!(val.intval & BUS_THERM_ALARM_MASK);
        pdpm->cp.die_therm_alarm = !!(val.intval & DIE_THERM_ALARM_MASK);
    }

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_SC_FAULT_STATUS, &val);
    if (!ret) {
        pdpm->cp.bat_ovp_fault = !!(val.intval & BAT_OVP_FAULT_MASK);
        pdpm->cp.bat_ocp_fault = !!(val.intval & BAT_OCP_FAULT_MASK);
        pdpm->cp.bus_ovp_fault = !!(val.intval & BUS_OVP_FAULT_MASK);
        pdpm->cp.bus_ocp_fault = !!(val.intval & BUS_OCP_FAULT_MASK);
        pdpm->cp.bat_therm_fault = !!(val.intval & BAT_THERM_FAULT_MASK);
        pdpm->cp.bus_therm_fault = !!(val.intval & BUS_THERM_FAULT_MASK);
        pdpm->cp.die_therm_fault = !!(val.intval & DIE_THERM_FAULT_MASK);
    }
}

static void usbpd_pm_update_cp_sec_status(struct usbpd_pm *pdpm)
{
	int ret;
	union power_supply_propval val = {0,};

	if (!pm_config.cp_sec_enable)
		return;

	usbpd_check_cp_sec_psy(pdpm);

	if (!pdpm->cp_sec_psy)
		return;

	ret = power_supply_get_property(pdpm->cp_sec_psy,
			POWER_SUPPLY_PROP_SC_BUS_CURRENT, &val);
	if (!ret)
		pdpm->cp_sec.ibus_curr = val.intval;

	ret = power_supply_get_property(pdpm->cp_sec_psy,
			POWER_SUPPLY_PROP_CHARGING_ENABLED, &val);
	if (!ret)
		pdpm->cp_sec.charge_enabled = val.intval;
}

static int usbpd_pm_enable_cp(struct usbpd_pm *pdpm, bool enable)
{
    int ret;
    union power_supply_propval val = {0,};

    usbpd_check_cp_psy(pdpm);

    if (!pdpm->cp_psy)
        return -ENODEV;

    val.intval = enable;
    ret = power_supply_set_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_CHARGING_ENABLED, &val);

    return ret;
}

static int usbpd_pm_enable_cp_sec(struct usbpd_pm *pdpm, bool enable)
{
	int ret;
	union power_supply_propval val = {0,};

	usbpd_check_cp_sec_psy(pdpm);

	if (!pdpm->cp_sec_psy)
		return -ENODEV;

	val.intval = enable;
	ret = power_supply_set_property(pdpm->cp_sec_psy,
			POWER_SUPPLY_PROP_CHARGING_ENABLED, &val);

	return ret;
}

static int usbpd_pm_check_cp_enabled(struct usbpd_pm *pdpm)
{
    int ret;
    union power_supply_propval val = {0,};

    usbpd_check_cp_psy(pdpm);

    if (!pdpm->cp_psy)
        return -ENODEV;

    ret = power_supply_get_property(pdpm->cp_psy,
            POWER_SUPPLY_PROP_CHARGING_ENABLED, &val);
    if (!ret)
        pdpm->cp.charge_enabled = !!val.intval;

    return ret;
}

static int usbpd_pm_check_cp_sec_enabled(struct usbpd_pm *pdpm)
{
	int ret;
	union power_supply_propval val = {0,};

	usbpd_check_cp_sec_psy(pdpm);

	if (!pdpm->cp_sec_psy)
		return -ENODEV;

	ret = power_supply_get_property(pdpm->cp_sec_psy,
			POWER_SUPPLY_PROP_CHARGING_ENABLED, &val);
	if (!ret)
		pdpm->cp_sec.charge_enabled = !!val.intval;

	return ret;
}
/*
 * Enable charging of switching charger
 *
 * @en: enable/disable
 */
static int usbpd_pm_enable_sw(struct usbpd_pm *pdpm, bool enable)
{
    union power_supply_propval val = {0,};

    if (!pdpm->sw_psy) {
        pdpm->sw_psy = power_supply_get_by_name("battery");
        if (!pdpm->sw_psy) {
            return -ENODEV;
        }
    }
    pps_dbg(pdpm, PR_INFO,"usbpd_pm_enable_sw enable %d\n",enable);
    if(enable)   val.intval = 2500;
    else         val.intval = 100;

    vote(pdpm->fcc_votable, CP_CHG_VOTER, true, val.intval);
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
    vote(pdpm->chg_disable_votable, CP_CHG_VOTER, false, 0);
#endif
    return 0;
}


static void usbpd_check_charger_psy(struct usbpd_pm *pdpm)
{
	if (!pdpm->usb_psy) { 
		pdpm->usb_psy = power_supply_get_by_name("usb");
		if (!pdpm->usb_psy)
			pps_dbg(pdpm, PR_INFO,"usb psy not found!\n");
	}
}

static int usbpd_pm_check_sw_enabled(struct usbpd_pm *pdpm)
{
    int ret;
    union power_supply_propval val = {0,};

    if (!pdpm->sw_psy) {
        pdpm->sw_psy = power_supply_get_by_name("battery");
        if (!pdpm->sw_psy) {
            return -ENODEV;
        }
    }

    ret = power_supply_get_property(pdpm->sw_psy, 
            POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX, &val);

    if (!ret)
    {
        if(val.intval == 100)
		pdpm->sw.charge_enabled = false;
        else
		pdpm->sw.charge_enabled = true;

	pps_dbg(pdpm, PR_INFO,"val.intval %d sw.charge_enabled %d\n",val.intval,pdpm->sw.charge_enabled);
    }

    return ret;
}

static void usbpd_pm_update_sw_status(struct usbpd_pm *pdpm)
{
    usbpd_pm_check_sw_enabled(pdpm);
}

static void usbpd_pm_evaluate_src_caps_maxim(struct usbpd_pm *pdpm)
{
    int i;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
    union power_supply_propval val = {0};
#endif

    pdpm->pdo = usbpd_fetch_pdo();

#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
   if (NULL == pdpm->pdo )
   	pps_dbg(pdpm, PR_INFO," pdpm->pdo is NULL!\n");
   else {
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
    pdpm->apdo_max_volt = pm_config.min_adapter_volt_required;
    pdpm->apdo_max_curr = pm_config.min_adapter_curr_required;
    pdpm->prev_fixed_selected_pdo =  pdpm->fixed_selected_pdo;
	
    for (i = 0; i < 7; i++) {
        pps_dbg(pdpm, PR_INFO,"[SC manager] %d type %d\n", i, pdpm->pdo[i].apdo);

        if (pdpm->pdo[i].apdo == true) {
            if (pdpm->pdo[i].max_voltage >= pdpm->apdo_max_volt
                    && pdpm->pdo[i].max_current > pdpm->apdo_max_curr) {
                pdpm->apdo_max_volt = pdpm->pdo[i].max_voltage;
                pdpm->apdo_max_curr = pdpm->pdo[i].max_current;
                pdpm->apdo_selected_pdo = i;
                pdpm->pps_supported = true;
                pps_dbg(pdpm, PR_INFO,"[SC manager] vola %d  curr %d\n", 
                        pdpm->apdo_max_volt, pdpm->apdo_max_curr);
            }
        } else{			
			if(pdpm->pdo[i].max_voltage == 9000){
				pdpm->fixed_selected_pdo = i;
			}

        }
    }
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	usbpd_check_charger_psy(pdpm);
	val.intval = pdpm->apdo_max_volt;
	power_supply_set_property(pdpm->usb_psy,
              POWER_SUPPLY_PROP_PD_VOLTAGE_MAX, &val);

	val.intval = pdpm->apdo_max_curr;
	power_supply_set_property(pdpm->usb_psy,
		POWER_SUPPLY_PROP_PD_CURRENT_MAX, &val);
   }
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
    if (pdpm->pps_supported)
        pr_notice("PPS supported, preferred APDO pos:%d, max volt:%d, current:%d\n",
                pdpm->apdo_selected_pdo,
                pdpm->apdo_max_volt,
                pdpm->apdo_max_curr);
    else
        pr_notice("Not qualified PPS adapter\n");
}

static int usbpd_update_ibat_curr(struct usbpd_pm *pdpm)
{
    int ret;
    union power_supply_propval val = {0,};

    if (!pdpm->bms_psy) {
        pdpm->bms_psy = power_supply_get_by_name("bms");
        if (!pdpm->bms_psy) {
            return -ENODEV;
        }
    }

    ret = power_supply_get_property(pdpm->bms_psy, 
            POWER_SUPPLY_PROP_CURRENT_NOW, &val);
    if (!ret)
        pdpm->cp.ibat_curr_sw= (int)(val.intval/1000);

    ret = power_supply_get_property(pdpm->bms_psy, 
            POWER_SUPPLY_PROP_VOLTAGE_NOW, &val);
    if (!ret)
        pdpm->cp.vbat_volt = (int)(val.intval/1000);

	pps_dbg(pdpm, PR_INFO,"usbpd_update_ibat_curr: ibat_curr_fg:%d vbat_volt_fg:%d\n",
		pdpm->cp.ibat_curr_sw, pdpm->cp.vbat_volt);

    return ret;
}

static int usbpd_update_ibus_curr(struct usbpd_pm *pdpm)
{
    int ret;
    union power_supply_propval val = {0,};

    if (!pdpm->sw_psy) {
        pdpm->sw_psy = power_supply_get_by_name("usb");
        if (!pdpm->sw_psy) {
            return -ENODEV;
        }
    }

    ret = power_supply_get_property(pdpm->sw_psy,
            POWER_SUPPLY_PROP_CURRENT_MAX, &val);
    if (!ret)
        pdpm->cp.ibus_curr_sw = (int)(val.intval/1000);

    return ret;
}

#define TAPER_TIMEOUT	(5000 / PM_WORK_RUN_INTERVAL)
#define IBUS_CHANGE_TIMEOUT  (500 / PM_WORK_RUN_INTERVAL)
static int usbpd_pm_fc2_charge_algo(struct usbpd_pm *pdpm)
{
    int steps;
    int sw_ctrl_steps = 0;
    int hw_ctrl_steps = 0;
    int step_vbat = 0;
    int step_ibus = 0;
    int step_ibat = 0;
    int step_bat_reg = 0;
    int ibus_total = 0;

    static int ibus_limit;

    if (ibus_limit == 0)
        ibus_limit = pm_config.bus_curr_lp_lmt;// + 400;

    /* reduce bus current in cv loop */
    if (pdpm->cp.vbat_volt > pm_config.bat_volt_lp_lmt - 50) {
        if (ibus_lmt_change_timer++ > IBUS_CHANGE_TIMEOUT) {
            ibus_lmt_change_timer = 0;
            ibus_limit = pm_config.bus_curr_lp_lmt;// - 400;
        }
    } else if (pdpm->cp.vbat_volt < pm_config.bat_volt_lp_lmt - 250) {
        ibus_limit = pm_config.bus_curr_lp_lmt;// + 400;
        ibus_lmt_change_timer = 0;
    } else {
        ibus_lmt_change_timer = 0;
    }

    /* battery voltage loop*/
    if (pdpm->cp.vbat_volt > pm_config.bat_volt_lp_lmt)
        step_vbat = -pm_config.fc2_steps;
    else if (pdpm->cp.vbat_volt < pm_config.bat_volt_lp_lmt - 7)
        step_vbat = pm_config.fc2_steps;


    /* battery charge current loop*/
    if (pdpm->cp.ibat_curr < pm_config.bat_curr_lp_lmt )
        step_ibat = pm_config.fc2_steps;
    else if (pdpm->cp.ibat_curr > pm_config.bat_curr_lp_lmt + 100)
        step_ibat = -pm_config.fc2_steps;


    /* bus current loop*/
    ibus_total = pdpm->cp.ibus_curr;

    if (pm_config.cp_sec_enable)
		ibus_total += pdpm->cp_sec.ibus_curr;

    if (ibus_total < ibus_limit - 50)
        step_ibus = pm_config.fc2_steps;
    else if (ibus_total > ibus_limit)
        step_ibus = -pm_config.fc2_steps;

    /* hardware regulation loop*/
    /*if (pdpm->cp.vbat_reg || pdpm->cp.ibat_reg)
        step_bat_reg = 5 * (-pm_config.fc2_steps);
    else
        step_bat_reg = pm_config.fc2_steps;*/
    step_bat_reg = pm_config.fc2_steps;

    sw_ctrl_steps = min(min(step_vbat, step_ibus), step_ibat);
    sw_ctrl_steps = min(sw_ctrl_steps, step_bat_reg);

    /* hardware alarm loop */
    if (pdpm->cp.bat_ocp_alarm /*|| pdpm->cp.bat_ovp_alarm */
        || pdpm->cp.bus_ocp_alarm || pdpm->cp.bus_ovp_alarm
        /*|| pdpm->cp.tbat_temp > 60
            || pdpm->cp.tbus_temp > 50*/)
        hw_ctrl_steps = -pm_config.fc2_steps;
    else
        hw_ctrl_steps = pm_config.fc2_steps;

    /* check if cp disabled due to other reason*/
    usbpd_pm_check_cp_enabled(pdpm);
    pps_dbg(pdpm, PR_INFO,">>>>cp enable bit %d\n", pdpm->cp.charge_enabled);
    if (pm_config.cp_sec_enable) {
        usbpd_pm_check_cp_sec_enabled(pdpm);
        pps_dbg(pdpm, PR_INFO,">>>>cp sec enable bit %d\n", pdpm->cp_sec.charge_enabled);
    }

    if (pdpm->cp.bat_therm_fault ) { /* battery overheat, stop charge*/
        pps_dbg(pdpm, PR_INFO,"bat_therm_fault:%d\n", pdpm->cp.bat_therm_fault);
        return PM_ALGO_RET_THERM_FAULT;
    } else if (pdpm->cp.bat_ocp_fault || pdpm->cp.bus_ocp_fault
            || pdpm->cp.bat_ovp_fault || pdpm->cp.bus_ovp_fault) {
        pps_dbg(pdpm, PR_INFO,"bat_ocp_fault:%d, bus_ocp_fault:%d, bat_ovp_fault:%d, \
                bus_ovp_fault:%d\n", pdpm->cp.bat_ocp_fault,
                pdpm->cp.bus_ocp_fault, pdpm->cp.bat_ovp_fault,
                pdpm->cp.bus_ovp_fault);
            return PM_ALGO_RET_OTHER_FAULT; /* go to switch, and try to ramp up*/
    } else if ((!pdpm->cp.charge_enabled && (pdpm->cp.vbus_error_low
                || pdpm->cp.vbus_error_high)) || (pm_config.cp_sec_enable && !pdpm->cp_sec.charge_enabled && !pdpm->cp_sec_stopped)) {
        pps_dbg(pdpm, PR_INFO,"cp.charge_enabled:%d  %d  %d\n",
                pdpm->cp.charge_enabled, pdpm->cp.vbus_error_low, pdpm->cp.vbus_error_high);
        return PM_ALGO_RET_CHG_DISABLED;
    }

#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	else if(!pdpm->cp.charge_enabled && get_jeita_st()){
		pps_dbg(pdpm, PR_INFO,"cp jeita disable\n");
		return PM_ALGO_RET_CHG_DISABLED;
	}
	if(pdpm->cp.charge_enabled && (g_77729_charger_data->cutoff_soc_checked ||
		g_77729_charger_data->bat_max_soc_stop_charge  || g_nopmi_chg->thermal_diable_cp ||
		g_77729_charger_data->phone_call_stats))
		return PM_ALGO_RET_CHG_DISABLED;
#endif /*CONFIG_HS_CHARGE_FG_FUNCTION*/

    /* charge pump taper charge */
    if (pdpm->cp.vbat_volt > pm_config.bat_volt_lp_lmt - 50
            && pdpm->cp.ibat_curr < pm_config.fc2_taper_current) {
        if (fc2_taper_timer++ > TAPER_TIMEOUT) {
            pps_dbg(pdpm, PR_INFO,"charge pump taper charging done\n");
            fc2_taper_timer = 0;
            return PM_ALGO_RET_TAPER_DONE;
        }
    } else {
        fc2_taper_timer = 0;
    }

    /*TODO: customer can add hook here to check system level
        * thermal mitigation*/

    steps = min(sw_ctrl_steps, hw_ctrl_steps);

    pps_dbg(pdpm, PR_INFO,">>>>>>%d %d %d sw %d hw %d all %d\n",
            step_vbat, step_ibat, step_ibus, sw_ctrl_steps, hw_ctrl_steps, steps);

    pdpm->request_voltage += steps * 20;
    if (pdpm->request_voltage > pdpm->apdo_max_volt - 1000)
        pdpm->request_voltage = pdpm->apdo_max_volt - 1000;

    /*if (pdpm->adapter_voltage > 0
            && pdpm->request_voltage > pdpm->adapter_voltage + 500)
        pdpm->request_voltage = pdpm->adapter_voltage + 500;*/

    return PM_ALGO_RET_OK;
}

static const unsigned char *pm_str[] = {
    "PD_PM_STATE_ENTRY",
    "PD_PM_STATE_FC2_ENTRY",
    "PD_PM_STATE_FC2_ENTRY_1",
    "PD_PM_STATE_FC2_ENTRY_2",
    "PD_PM_STATE_FC2_ENTRY_3",
    "PD_PM_STATE_FC2_TUNE",
    "PD_PM_STATE_FC2_EXIT",
};

static void usbpd_pm_move_state(struct usbpd_pm *pdpm, enum pm_state state)
{
    pps_dbg(pdpm, PR_INFO,"state change:%s -> %s\n", 
        pm_str[pdpm->state], pm_str[state]);
    pdpm->state = state;
}


static int usbpd_pm_sm(struct usbpd_pm *pdpm)
{
    int ret;
    int rc = 0;
    static int tune_vbus_retry;
    static bool stop_sw;
    static bool recover;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
    int request_current = 0;
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/

    pps_dbg(pdpm, PR_INFO,">>>>>>>>>>>state phase :%d\n", pdpm->state);
    pps_dbg(pdpm, PR_INFO,">>>>>vbus_vol %d    vbat_vol %d\n", pdpm->cp.vbus_volt, pdpm->cp.vbat_volt);
    pps_dbg(pdpm, PR_INFO,">>>>>ibus_curr %d    ibat_curr %d\n", pdpm->cp.ibus_curr + pdpm->cp_sec.ibus_curr, pdpm->cp.ibat_curr);
    switch (pdpm->state) {
    case PD_PM_STATE_ENTRY:
        stop_sw = false;
        recover = false;

        if (pdpm->cp.vbat_volt < pm_config.min_vbat_for_cp) {
            pr_notice("batt_volt-%d, waiting...\n", pdpm->cp.vbat_volt);
        } else if (pdpm->cp.vbat_volt > pm_config.bat_volt_lp_lmt - 100) {
            pps_dbg(pdpm, PR_INFO,"batt_volt-%d is too high for cp,\
                    charging with switch charger\n",
                    pdpm->cp.vbat_volt);
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
        } else {
            pr_notice("batt_volt-%d is ok, start flash charging\n",
                    pdpm->cp.vbat_volt);
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY);
        }
        break;

    case PD_PM_STATE_FC2_ENTRY:
        if (pm_config.fc2_disable_sw) {
	     usbpd_pm_check_sw_enabled(pdpm);
	     pps_dbg(pdpm, PR_INFO,"sw.charge_enabled %d\n",pdpm->sw.charge_enabled);
            if (pdpm->sw.charge_enabled) {
                usbpd_pm_enable_sw(pdpm, false);
            }
            if (!pdpm->sw.charge_enabled)
                usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_1);
        } else {
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_1);
        }
        break;

    case PD_PM_STATE_FC2_ENTRY_1:
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	 usbpd_pm_enable_sw(pdpm, false);
#endif
        if (pm_config.cp_sec_enable)
            pdpm->request_voltage = pdpm->cp.vbat_volt * 2 + BUS_VOLT_INIT_UP * 2;
        else
            pdpm->request_voltage = pdpm->cp.vbat_volt * 2 + BUS_VOLT_INIT_UP;

#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	 request_current = min(pdpm->apdo_max_curr, pm_config.bus_curr_lp_lmt);
	 pps_dbg(pdpm, PR_INFO,"usbpd cp_ilim_votable %d\n",request_current);
	 vote(pdpm->cp_ilim_votable, CP_VOTER, true, request_current);
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	 pdpm->request_current = min(pdpm->apdo_max_curr, pm_config.bus_curr_lp_lmt);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
        usbpd_select_pdo(pdpm,
                pdpm->request_voltage, pdpm->request_current);
        pps_dbg(pdpm, PR_INFO,"request_voltage:%d, request_current:%d\n",
                pdpm->request_voltage, pdpm->request_current);

        usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_2);

        tune_vbus_retry = 0;
        break;

    case PD_PM_STATE_FC2_ENTRY_2:
        pps_dbg(pdpm, PR_INFO,"tune_vbus_retry %d\n", tune_vbus_retry);
        if (pdpm->cp.vbus_error_low || pdpm->cp.vbus_volt < pdpm->cp.vbat_volt * 207/100) {
            tune_vbus_retry++;
            pdpm->request_voltage += 20;
            usbpd_select_pdo(pdpm,
                        pdpm->request_voltage, pdpm->request_current );
            pps_dbg(pdpm, PR_INFO,"request_voltage:%d, request_current:%d\n",
                    pdpm->request_voltage, pdpm->request_current);
        } else if (pdpm->cp.vbus_error_high || pdpm->cp.vbus_volt > pdpm->cp.vbat_volt * 212/100) {
            tune_vbus_retry++;
            pdpm->request_voltage -= 20;
            usbpd_select_pdo(pdpm,
                        pdpm->request_voltage, pdpm->request_current);
            pps_dbg(pdpm, PR_INFO,"request_voltage:%d, request_current:%d\n",
                    pdpm->request_voltage, pdpm->request_current);
        } else {
            pr_notice("adapter volt tune ok, retry %d times\n", tune_vbus_retry);
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_ENTRY_3);
            break;
        }
        if (tune_vbus_retry > 30) {
            pr_notice("Failed to tune adapter volt into valid range, \
                    charge with switching charger\n");
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
        }
        break;
    case PD_PM_STATE_FC2_ENTRY_3:
        usbpd_pm_check_cp_enabled(pdpm);
        if (!pdpm->cp.charge_enabled) {
	     usbpd_pm_enable_cp(pdpm, true);
            usbpd_pm_check_cp_enabled(pdpm);
        }

        if (pm_config.cp_sec_enable) {
            usbpd_pm_check_cp_sec_enabled(pdpm);
            if(!pdpm->cp_sec.charge_enabled) {
                usbpd_pm_enable_cp_sec(pdpm, true);
                usbpd_pm_check_cp_sec_enabled(pdpm);
            }
        }

        if (pdpm->cp.charge_enabled) {
            if ((pm_config.cp_sec_enable && pdpm->cp_sec.charge_enabled)
                    || !pm_config.cp_sec_enable) {
                usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_TUNE);
                ibus_lmt_change_timer = 0;
                fc2_taper_timer = 0;
                }
        }
        usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_TUNE);
        break;

    case PD_PM_STATE_FC2_TUNE:
        ret = usbpd_pm_fc2_charge_algo(pdpm);
        if (ret == PM_ALGO_RET_THERM_FAULT) {
            pps_dbg(pdpm, PR_INFO,"Move to stop charging:%d\n", ret);
            stop_sw = true;
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
            break;
        } else if (ret == PM_ALGO_RET_OTHER_FAULT || ret == PM_ALGO_RET_TAPER_DONE) {
            pps_dbg(pdpm, PR_INFO,"Move to switch charging:%d\n", ret);
            stop_sw = false;
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
            break;
        } else if (ret == PM_ALGO_RET_CHG_DISABLED) {
              pps_dbg(pdpm, PR_INFO,"Move to switch charging, will try to recover \
                    flash charging:%d\n", ret);
            recover = true;
            stop_sw = false;
            usbpd_pm_move_state(pdpm, PD_PM_STATE_FC2_EXIT);
            break;
        } else {
            usbpd_select_pdo(pdpm,
                        pdpm->request_voltage , pdpm->request_current);
            pps_dbg(pdpm, PR_INFO,"request_voltage:%d, request_current:%d\n",
                    pdpm->request_voltage, pdpm->request_current);
        }

        /*stop second charge pump if either of ibus is lower than 750ma during CV*/
        if (pm_config.cp_sec_enable && pdpm->cp_sec.charge_enabled
				&& pdpm->cp.vbat_volt > pm_config.bat_volt_lp_lmt - 50
				&& (pdpm->cp.ibus_curr < 750 || pdpm->cp_sec.ibus_curr < 750)) {
			pr_notice("second cp is disabled due to ibus < 750mA\n");
			usbpd_pm_enable_cp_sec(pdpm, false);
			usbpd_pm_check_cp_sec_enabled(pdpm);
			pdpm->cp_sec_stopped = true;
		}
        break;

    case PD_PM_STATE_FC2_EXIT:
	  /* select default 5V*/
        usbpd_select_pdo(pdpm, 7000, 2500);
        if (pdpm->cp.charge_enabled) {
		usbpd_pm_enable_cp(pdpm, false);
            usbpd_pm_check_cp_enabled(pdpm);
        }

        if (pm_config.cp_sec_enable && pdpm->cp_sec.charge_enabled) {
			usbpd_pm_enable_cp_sec(pdpm, false);
			usbpd_pm_check_cp_sec_enabled(pdpm);
		}

        pps_dbg(pdpm, PR_INFO,">>>sw state %d   %d\n", stop_sw, pdpm->sw.charge_enabled);
        if (stop_sw && pdpm->sw.charge_enabled)
            usbpd_pm_enable_sw(pdpm, false);
        else if (!stop_sw && !pdpm->sw.charge_enabled)
            usbpd_pm_enable_sw(pdpm, true);

        usbpd_pm_check_sw_enabled(pdpm);

#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
       if (recover && !get_jeita_st() && !g_77729_charger_data->bat_max_soc_stop_charge &&
		!g_77729_charger_data->cutoff_soc_checked && !g_nopmi_chg->thermal_diable_cp &&
		!g_77729_charger_data->phone_call_stats)
            usbpd_pm_move_state(pdpm, PD_PM_STATE_ENTRY);
       else
#else /*CONFIG_HS_CHARGE_FG_FUNCTION*/
        if (recover)
            usbpd_pm_move_state(pdpm, PD_PM_STATE_ENTRY);
        else
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
            rc = 1;

            break;
    }

    return rc;
}



static void usbpd_pm_workfunc(struct work_struct *work)
{
    struct usbpd_pm *pdpm = container_of(work, struct usbpd_pm, pm_work.work);

    usbpd_pm_update_sw_status(pdpm);
    usbpd_update_ibus_curr(pdpm);
    usbpd_update_ibat_curr(pdpm);
    usbpd_pm_update_cp_status(pdpm);
    usbpd_pm_update_cp_sec_status(pdpm);

    if ((!usbpd_pm_sm(pdpm)) && pdpm->pd_active)
        schedule_delayed_work(&pdpm->pm_work, msecs_to_jiffies(PM_WORK_RUN_INTERVAL));

}

static void usbpd_pm_disconnect(struct usbpd_pm *pdpm)
{

   pps_dbg(pdpm, PR_INFO,"usbpd_pm_disconnect\n");
    usbpd_pm_enable_cp(pdpm, false);
    usbpd_pm_check_cp_enabled(pdpm);
    if (pm_config.cp_sec_enable) {
        usbpd_pm_enable_cp_sec(pdpm, false);
        usbpd_pm_check_cp_sec_enabled(pdpm);
    }
    cancel_delayed_work(&pdpm->pm_work);

    if (!pdpm->sw.charge_enabled) {
        usbpd_pm_enable_sw(pdpm, true);
        usbpd_pm_check_sw_enabled(pdpm);
    }

    pdpm->pps_supported = false;
    pdpm->apdo_selected_pdo = 0;

	pdpm->prev_fixed_selected_pdo = 0; 
	pdpm->fixed_selected_pdo = 0;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	pdpm->selected_5v_pdo = 0;
#endif

    usbpd_pm_move_state(pdpm, PD_PM_STATE_ENTRY);
}
static void usbpd_pd_contact(struct usbpd_pm *pdpm, bool connected)
{
	int ret = 0;
	union power_supply_propval propval;

	ret = power_supply_get_property(pdpm->usb_psy, POWER_SUPPLY_PROP_PD_ACTIVE, &propval);
    pdpm->pd_active = connected;
    pps_dbg(pdpm, PR_INFO,"usbpd_pd_contact  pd_active %d\n", pdpm->pd_active);
    if (connected) {
        msleep(10);
	 usbpd_pm_evaluate_src_caps_maxim(pdpm);
        pps_dbg(pdpm, PR_INFO,"start cp1 charging pps support %d\n", pdpm->pps_supported);
        if (pdpm->pps_supported && (propval.intval == PD_PPS_TA)){
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	     if(pdpm->apdo_max_volt > 15000 && (!pdpm->selected_5v_pdo)){
			usbpd_select_fixed_pdo_maxim(0);
			pdpm->selected_5v_pdo = true;
	     }
	     else if(!pdpm->selected_5v_pdo)
#endif
			schedule_delayed_work(&pdpm->pm_work, 0);
        }
	 else{
		pps_dbg(pdpm, PR_INFO,"fixed_selected_pdo = %d prev_fixed_selected_pdo =%d\n",
				pdpm->fixed_selected_pdo,pdpm->prev_fixed_selected_pdo);
		if(pdpm->prev_fixed_selected_pdo !=  pdpm->fixed_selected_pdo){
			usbpd_select_fixed_pdo_maxim(pdpm->fixed_selected_pdo); //request 9V FIXED PDO
		}
		/*to do something for fixed pd*/
		pdpm->pd_active = false;
	}
    } else {
        usbpd_pm_disconnect(pdpm);
    }
}
#if 0
static int usbpd_check_plugout(struct usbpd_pm *pdpm)
{
    int ret;
	union power_supply_propval val = {0,};

	ret = power_supply_get_property(pdpm->usb_psy,
			POWER_SUPPLY_PROP_PRESENT, &val);
	if (!ret) {
        if (!val.intval) {
	      pps_dbg(pdpm, PR_INFO," usb present  :%d\n", val.intval);
            usbpd_pm_enable_cp(pdpm, false);
            usbpd_pm_check_cp_enabled(pdpm);
            if (pm_config.cp_sec_enable) {
                usbpd_pm_enable_cp_sec(pdpm, false);
                usbpd_pm_check_cp_sec_enabled(pdpm);
            }
        }
    }
    return ret;
}
#endif
static void cp_psy_change_work(struct work_struct *work)
{
    struct usbpd_pm *pdpm = container_of(work, struct usbpd_pm,
                    cp_psy_change_work);
#if 0
    union power_supply_propval val = {0,};
    bool ac_pres = pdpm->cp.vbus_pres;
    int ret;


    if (!pdpm->cp_psy)
        return;

    ret = power_supply_get_property(pdpm->cp_psy, POWER_SUPPLY_PROP_TI_VBUS_PRESENT, &val);
    if (!ret)
        pdpm->cp.vbus_pres = val.intval;

    if (!ac_pres && pdpm->cp.vbus_pres)
        schedule_delayed_work(&pdpm->pm_work, 0);
#endif
    pdpm->psy_change_running = false;
}
static void usb_psy_change_work(struct work_struct *work)
{
	int ret = 0;
	union power_supply_propval propval;
	struct usbpd_pm *pdpm = container_of(work, struct usbpd_pm,
					usb_psy_change_work);

       //usbpd_check_plugout(pdpm);
	//if(g_usbc_data->cc_data->ccstat != cc_SINK)
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	usbpd_pm_check_cp_enabled(pdpm);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	ret = power_supply_get_property(pdpm->usb_psy, POWER_SUPPLY_PROP_PD_ACTIVE, &propval);
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	pps_dbg(pdpm, PR_INFO,"pre_pd_active %d,now:%d,cp.charge_enabled: %d,bat_max_soc_stop_charge %d,"
	"cutoff_soc_checked %d,thermal_diable_cp %d,phone_call_stats %d\n",pdpm->pd_active,
	propval.intval,pdpm->cp.charge_enabled,g_77729_charger_data->bat_max_soc_stop_charge,
	g_77729_charger_data->cutoff_soc_checked,g_nopmi_chg->thermal_diable_cp,
	g_77729_charger_data->phone_call_stats);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/

	if (!pdpm->pd_active && propval.intval == PD_NONPPS_TA)
		usbpd_pd_contact(pdpm, true);
	else if (!pdpm->pd_active && propval.intval == PD_PPS_TA)
		usbpd_pd_contact(pdpm, true);
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	else if(!propval.intval)
#else
	else if (pdpm->pd_active && !propval.intval)
#endif
		usbpd_pd_contact(pdpm, false);
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	else if(pdpm->pd_active && !pdpm->cp.charge_enabled && !get_jeita_st() &&
		(propval.intval == PD_NONPPS_TA || propval.intval == PD_PPS_TA) &&
		!g_77729_charger_data->bat_max_soc_stop_charge &&
		!g_77729_charger_data->cutoff_soc_checked &&
		!g_nopmi_chg->thermal_diable_cp &&  !g_77729_charger_data->phone_call_stats){
		pps_dbg(pdpm, PR_INFO,"enable pd connect\n");
		usbpd_pd_contact(pdpm, true);
	}
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	pdpm->psy_change_running = false;

}


static int usbpd_psy_notifier_cb(struct notifier_block *nb, 
			unsigned long event, void *data)
{
    struct usbpd_pm *pdpm = container_of(nb, struct usbpd_pm, nb);
    struct power_supply *psy = data;
    unsigned long flags;

	pps_dbg(pdpm, PR_INFO,"usbpd_psy_notifier_cb  start\n");

    if (event != PSY_EVENT_PROP_CHANGED)
        return NOTIFY_OK;

	usbpd_check_cp_psy(pdpm);
	usbpd_check_charger_psy(pdpm);

    if (!pdpm->cp_psy || !pdpm->usb_psy)
        return NOTIFY_OK;

    //usbpd_check_plugout(pdpm);

    if (psy == pdpm->cp_psy || psy == pdpm->usb_psy) {
        spin_lock_irqsave(&pdpm->psy_change_lock, flags);
        pps_dbg(pdpm, PR_INFO,"[SC manager] >>>pdpm->psy_change_running : %d\n", pdpm->psy_change_running);
        if (!pdpm->psy_change_running) {
            pdpm->psy_change_running = true;
            if (psy == pdpm->cp_psy)
                schedule_work(&pdpm->cp_psy_change_work);
            else
                schedule_work(&pdpm->usb_psy_change_work);
        }
        spin_unlock_irqrestore(&pdpm->psy_change_lock, flags);
    }

    return NOTIFY_OK;
}
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
static int cp_ilim_vote_callback(struct votable *votable, void *data,
			int fcc_ma, const char *client)
{
	struct usbpd_pm *pdpm = data;

	if (fcc_ma < 0)
		return 0;
	if (fcc_ma > 3000)
		fcc_ma = 3000;

	pdpm->request_current = fcc_ma;
	pps_dbg(pdpm, PR_INFO,"%s: request_current = %d\n", __func__,pdpm->request_current);

	return 0;
}
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/

static int __init usbpd_pm_init(void)
{
	struct usbpd_pm *pdpm;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
      int ret = 0;
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	static int probe_cnt = 0;
	pps_dbg(pdpm, PR_INFO,"usbpd_pm_init start: probe_cnt:%d\n", ++probe_cnt);

	pdpm = kzalloc(sizeof(*pdpm), GFP_KERNEL);
	if (!pdpm)
		return -ENOMEM;

	__pdpm = pdpm;

	spin_lock_init(&pdpm->psy_change_lock);

	usbpd_check_charger_psy(pdpm);
#if 0/*since this not probe again when fail, try to get usb psy in notifier again */
	if(!pdpm->usb_psy){
		ret = -EPROBE_DEFER;
		if (probe_cnt <= 10)
			return ret;
	}
#endif

	INIT_WORK(&pdpm->cp_psy_change_work, cp_psy_change_work);
	INIT_WORK(&pdpm->usb_psy_change_work, usb_psy_change_work);
	usbpd_check_cp_psy(pdpm);
	INIT_DELAYED_WORK(&pdpm->pm_work, usbpd_pm_workfunc);

	pdpm->nb.notifier_call = usbpd_psy_notifier_cb;
	power_supply_reg_notifier(&pdpm->nb);
	pdpm->fcc_votable = find_votable("FCC");
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	pdpm->cp_ilim_votable  = create_votable("CP_ILIM", VOTE_MIN,
						cp_ilim_vote_callback,pdpm);
	if (IS_ERR(pdpm->cp_ilim_votable)) {
		ret = PTR_ERR(pdpm->cp_ilim_votable);
		destroy_votable(pdpm->cp_ilim_votable);
		pdpm->cp_ilim_votable = NULL;
		return ret;
	}
	pdpm->chg_disable_votable = find_votable("CHG_DISABLE");
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	pps_dbg(pdpm, PR_INFO,"usbpd_pm_init end\n");
	return 0;
}

static void __exit usbpd_pm_exit(void)
{
    power_supply_unreg_notifier(&__pdpm->nb);
    cancel_delayed_work(&__pdpm->pm_work);
    cancel_work_sync(&__pdpm->cp_psy_change_work);
    cancel_work_sync(&__pdpm->usb_psy_change_work);
}

late_initcall_sync(usbpd_pm_init);
module_exit(usbpd_pm_exit);
