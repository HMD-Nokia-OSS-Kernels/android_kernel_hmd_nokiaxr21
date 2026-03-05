#define pr_fmt(fmt) "nopmi_chg %s: " fmt, __func__
#include <linux/bits.h>
#include "nopmi_chg.h" 

#define PROBE_CNT_MAX	100
#define MAIN_CHG_SUSPEND_VOTER "MAIN_CHG_SUSPEND_VOTER"
#define CHG_INPUT_SUSPEND_VOTER "CHG_INPUT_SUSPEND_VOTER"
#define THERMAL_DAEMON_VOTER            "THERMAL_DAEMON_VOTER"
#define MAIN_ICL_MIN 100

static const int NOPMI_CHG_WORKFUNC_GAP = 10000;
static const int NOPMI_CHG_CV_STEP_MONITOR_WORKFUNC_GAP = 3000;
static const int NOPMI_CHG_WORKFUNC_FIRST_GAP = 5000;

struct nopmi_chg *g_nopmi_chg = NULL;

struct step_config cc_cv_step_config[STEP_TABLE_MAX] = {
	{4390-3,    4680},
	{4450-3,    3740},
};
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
#define MICRO_5V	5000000
#define MICRO_9V	9000000
extern bool vbat_is_dead;
#endif
static void start_nopmi_chg_workfunc(void);
static void stop_nopmi_chg_workfunc(void);

static int nopmi_set_prop_system_temp_level(struct nopmi_chg *nopmi_chg,
				const union power_supply_propval *val)
{
	int  rc = 0;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	int thermal_current;
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/

	if (val->intval < 0 ||
		nopmi_chg->thermal_levels <=0 ||
		val->intval > nopmi_chg->thermal_levels)
		return -EINVAL;

	if (val->intval == nopmi_chg->system_temp_level)
		return rc;

	nopmi_chg->system_temp_level = val->intval;
	pr_err("%s : system_temp_level %d\n", __func__,nopmi_chg->system_temp_level);
	if (nopmi_chg->system_temp_level == 0) {
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		g_nopmi_chg->thermal_diable_cp = false;
		if(nopmi_chg->pd_active){
			if(!nopmi_chg->cp_ilim_votable){
				nopmi_chg->cp_ilim_votable  = find_votable("CP_ILIM");
				if(!nopmi_chg->cp_ilim_votable)
					pr_err("%s cp_ilim_votable error\n",__func__);
			}
			vote(nopmi_chg->cp_ilim_votable, THERMAL_DAEMON_VOTER, false, 0);
		}
#endif
		rc = vote(nopmi_chg->fcc_votable, THERMAL_DAEMON_VOTER, false, 0);
	} else if (nopmi_chg->system_temp_level == nopmi_chg->thermal_levels) { // thermal temp level
		rc = vote(nopmi_chg->usb_icl_votable, THERMAL_DAEMON_VOTER, (bool)val->intval, 0);
	} else {
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		thermal_current = nopmi_chg->thermal_mitigation[nopmi_chg->system_temp_level];
		if(nopmi_chg->pd_active){
			if(!nopmi_chg->cp_ilim_votable){
				nopmi_chg->cp_ilim_votable  = find_votable("CP_ILIM");
				if(!nopmi_chg->cp_ilim_votable)
					pr_err("%s cp_ilim_votable error\n",__func__);
			}

			if(thermal_current > 2500){
				g_nopmi_chg->thermal_diable_cp = false;
				vote(nopmi_chg->cp_ilim_votable, THERMAL_DAEMON_VOTER, true, thermal_current/2);
			}
			else{
				g_nopmi_chg->thermal_diable_cp = true;
				vote(nopmi_chg->fcc_votable, THERMAL_DAEMON_VOTER, true, thermal_current);
			}
		}else{
			rc = vote(nopmi_chg->fcc_votable, THERMAL_DAEMON_VOTER, true, thermal_current);
		}
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
		rc = vote(nopmi_chg->fcc_votable, THERMAL_DAEMON_VOTER, true,
			nopmi_chg->thermal_mitigation[nopmi_chg->system_temp_level]);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	}

	return rc;
}

static int nopmi_get_batt_health(struct nopmi_chg *nopmi_chg)
{
	union power_supply_propval pval = {0, };
	int ret;

	if (nopmi_chg == NULL) {
		pr_err("%s : nopmi_chg is null,can not use\n", __func__);
		return -EINVAL;
	}

	nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_GOOD;
	ret = power_supply_get_property(nopmi_chg->bms_psy, POWER_SUPPLY_PROP_TEMP, &pval);
	if (ret < 0) {
		pr_err("couldn't read batt temp property, ret=%d\n", ret);
		return -EINVAL;
	}

	if(pval.intval >= 550)
	{
		nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_OVERHEAT;
	}
	else if(pval.intval >= 500 && pval.intval < 550)
	{
		nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_WARM;
	}
	else if(pval.intval >= 450 && pval.intval < 500)
	{
		nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_WARM;
	}
	else if(pval.intval >= 150 && pval.intval < 450)
	{
		nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_GOOD;
	}
	else if(pval.intval >= 0 && pval.intval < 150)
	{
		nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_COOL;
	}
	else if(pval.intval < 0)
	{
		nopmi_chg->batt_health = POWER_SUPPLY_HEALTH_COLD;
	}

	return nopmi_chg->batt_health;
}

static enum power_supply_property nopmi_batt_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_HEALTH,
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_CHARGE_TYPE,
	POWER_SUPPLY_PROP_CAPACITY,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
	POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX,
	POWER_SUPPLY_PROP_TEMP,
	POWER_SUPPLY_PROP_TECHNOLOGY,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX,
	POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT,
	POWER_SUPPLY_PROP_CHARGE_COUNTER,
	POWER_SUPPLY_PROP_CYCLE_COUNT,
	POWER_SUPPLY_PROP_CHARGE_FULL,
	POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN,
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	POWER_SUPPLY_PROP_BATTERY_CHARGING_ENABLED,
	POWER_SUPPLY_PROP_INPUT_SUSPEND,
	POWER_SUPPLY_PROP_SYSTEM_TEMP_LEVEL,
	POWER_SUPPLY_PROP_RESISTANCE_ID,
#endif
};

static int nopmi_batt_get_prop(struct power_supply *psy,
		enum power_supply_property psp,
		union power_supply_propval *val)
{
	struct nopmi_chg *nopmi_chg = power_supply_get_drvdata(psy);
	int rc = 0;
	//pr_err("%s get [%d] \n", __func__, psp);
	val->intval = 0;

	nopmi_chg->bms_psy =power_supply_get_by_name("bms");
	if (!nopmi_chg->bms_psy) {
		pr_err("%s get bms psy fail\n", __func__);
		val->intval =-EINVAL;
		goto out;
	}

	nopmi_chg->main_psy = power_supply_get_by_name("bbc");          //get buck boost charger
	if (!nopmi_chg->main_psy) {
		pr_err("%s get main_psy fail\n", __func__);
		val->intval =-EINVAL;
		goto out;		
	}	
	switch (psp) {
	case POWER_SUPPLY_PROP_HEALTH:
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		if(vbat_is_dead)
			val->intval = POWER_SUPPLY_HEALTH_DEAD;
		else
#endif
			val->intval = nopmi_get_batt_health(nopmi_chg);
		//pval->intval = 1;
		break;
	case POWER_SUPPLY_PROP_PRESENT:
		val->intval = 1;
		break;

	case POWER_SUPPLY_PROP_CAPACITY:
	case POWER_SUPPLY_PROP_VOLTAGE_NOW:
	case POWER_SUPPLY_PROP_CURRENT_NOW:
	case POWER_SUPPLY_PROP_TEMP:
	case POWER_SUPPLY_PROP_TECHNOLOGY:
	case POWER_SUPPLY_PROP_CHARGE_COUNTER:
	case POWER_SUPPLY_PROP_CYCLE_COUNT:
	case POWER_SUPPLY_PROP_CHARGE_FULL:
	case POWER_SUPPLY_PROP_CHARGE_FULL_DESIGN:
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	case POWER_SUPPLY_PROP_RESISTANCE_ID:
#endif
	case POWER_SUPPLY_PROP_CURRENT_AVG:
		rc = power_supply_get_property(nopmi_chg->bms_psy, psp, val);
		break;
	case POWER_SUPPLY_PROP_STATUS:
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	case POWER_SUPPLY_PROP_BATTERY_CHARGING_ENABLED:
	case POWER_SUPPLY_PROP_INPUT_SUSPEND:
#endif
 	case POWER_SUPPLY_PROP_CHARGE_TYPE:
		rc = power_supply_get_property(nopmi_chg->main_psy, psp, val);
		break;
 	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT:
		val->intval = nopmi_chg->system_temp_level;
		break;
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT_MAX:
		val->intval = nopmi_chg->thermal_levels;
		break;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	case POWER_SUPPLY_PROP_SYSTEM_TEMP_LEVEL:
		val->intval = nopmi_chg->system_temp_level;
		break;
#endif
	default:
		pr_err("batt power supply prop %d not supported\n", psp);
		return -EINVAL;
	}
	if (rc < 0) {
		pr_debug("Couldn't get prop %d rc = %d\n", psp, rc);
		return -ENODATA;
	}
out:

	return 0;
}

static int nopmi_batt_set_prop(struct power_supply *psy,
		enum power_supply_property psp,
		const union power_supply_propval *val)
{
	struct nopmi_chg *nopmi_chg = power_supply_get_drvdata(psy);
	int rc = 0;	
	pr_err("%s set [%d] \n", __func__, psp);
	

	switch (psp) {
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	case POWER_SUPPLY_PROP_BATTERY_CHARGING_ENABLED:
	case POWER_SUPPLY_PROP_INPUT_SUSPEND:
		rc = power_supply_set_property(nopmi_chg->main_psy, psp, val);
		break;
 	case POWER_SUPPLY_PROP_SYSTEM_TEMP_LEVEL:
		rc = nopmi_set_prop_system_temp_level(nopmi_chg, val);
		break;
#endif
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT:
		rc = nopmi_set_prop_system_temp_level(nopmi_chg, val);
		break;
	case POWER_SUPPLY_PROP_CONSTANT_CHARGE_CURRENT_MAX:
		rc = 	vote(nopmi_chg->fcc_votable, CP_CC_VOTER, true, val->intval);
		break;
	default:
		rc = -EINVAL;
	}
	return rc;
}

static int nopmi_batt_prop_is_writeable(struct power_supply *psy,
		enum power_supply_property psp)
{
	switch (psp) {
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	case POWER_SUPPLY_PROP_BATTERY_CHARGING_ENABLED:
	case POWER_SUPPLY_PROP_INPUT_SUSPEND:
	case POWER_SUPPLY_PROP_SYSTEM_TEMP_LEVEL:
#endif
	case POWER_SUPPLY_PROP_CHARGE_CONTROL_LIMIT:
		return 1;
	default:
		break;
	}
	return 0;
}
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
static enum power_supply_property nopmi_usb_port_props[] = {
	POWER_SUPPLY_PROP_ONLINE,
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_MAX,
};
static int nopmi_usb_port_get_prop(struct power_supply *psy,
		enum power_supply_property psp,
		union power_supply_propval *val)
{
	int rc = 0;
	struct nopmi_chg *nopmi_chg = power_supply_get_drvdata(psy);

	val->intval = 0;
	//pr_err("%s get [%d] \n", __func__, psp);

	nopmi_chg->main_psy = power_supply_get_by_name("bbc");          //get buck boost charger
	if (!nopmi_chg->main_psy) {
		pr_err("%s get main_psy psy fail\n", __func__);
		val->intval =-EINVAL;
		goto out;
	}
	switch (psp) {
		case POWER_SUPPLY_PROP_ONLINE:
			val->intval = (nopmi_chg->usb_online > 0)? 1 : 0;
			if(!val->intval)
				break;
			if(nopmi_chg->real_type == POWER_SUPPLY_TYPE_USB)
				val->intval = 1;
			else
				val->intval = 0;
			break;
		case POWER_SUPPLY_PROP_CURRENT_MAX:
			rc = power_supply_get_property(nopmi_chg->main_psy, psp, val);
			val->intval = val->intval * 1000;
			break;
		case POWER_SUPPLY_PROP_VOLTAGE_MAX:
			val->intval = 5000000;
			break;
		default:
			rc = -EINVAL;
			break;
	}
	if (rc < 0) {
		pr_debug("Couldn't get prop %d rc = %d\n", psp, rc);
		return -ENODATA;
	}
out:
	return 0;	
}
static int nopmi_usb_port_set_prop(struct power_supply *psy,
		enum power_supply_property psp,
		const union power_supply_propval *val)
{
	int rc = 0;

	switch (psp) {
	default:
		pr_err("Set prop %d is not supported in pc_port\n",
				psp);
		rc = -EINVAL;
		break;
	}

	return rc;
}

static int nopmi_get_prop_usb_voltage_max(struct nopmi_chg *nopmi_chg, union power_supply_propval *val)
{
	if(nopmi_chg->pd_active){
		val->intval = nopmi_chg->pd_max_vol*1000;
		return 0;
	}

	switch (nopmi_chg->real_type) {
	case POWER_SUPPLY_TYPE_USB_HVDCP:
	case POWER_SUPPLY_TYPE_USB_HVDCP_3:
		val->intval = MICRO_9V;
		break;

	default:
		val->intval = MICRO_5V;
		break;
	}

	return 0;	
}
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
/************************
 * USB PSY REGISTRATION *
 ************************/		
static enum power_supply_property nopmi_usb_props[] = {
	POWER_SUPPLY_PROP_PRESENT,
	POWER_SUPPLY_PROP_ONLINE,
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	POWER_SUPPLY_PROP_PD_ACTIVE,
	POWER_SUPPLY_PROP_PD_VOLTAGE_MIN,
	POWER_SUPPLY_PROP_PD_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_PD_CURRENT_MAX,
	POWER_SUPPLY_PROP_REAL_TYPE,
	POWER_SUPPLY_PROP_TYPEC_MODE,
	POWER_SUPPLY_PROP_TYPEC_ACCESSORY_MODE,
	POWER_SUPPLY_PROP_TYPEC_CC_ORIENTATION,
#endif
	POWER_SUPPLY_PROP_QUICK_CHARGE_TYPE,
	POWER_SUPPLY_PROP_VOLTAGE_NOW,
	POWER_SUPPLY_PROP_CURRENT_NOW,
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	POWER_SUPPLY_PROP_VOLTAGE_MAX,
	POWER_SUPPLY_PROP_CURRENT_MAX,
#endif
};

static int nopmi_usb_get_prop(struct power_supply *psy,
		enum power_supply_property psp,
		union power_supply_propval *val)
{
	int rc = 0;
 	struct nopmi_chg *nopmi_chg = power_supply_get_drvdata(psy);
	val->intval = 0;
	//pr_err("%s get [%d] \n", __func__, psp);	
	nopmi_chg->bms_psy =power_supply_get_by_name("bms");
	if (!nopmi_chg->bms_psy) {
		pr_err("%s get bms psy fail\n", __func__);
		val->intval =-EINVAL;
		goto out;
	}

	nopmi_chg->main_psy = power_supply_get_by_name("bbc");          //get buck boost charger
	if (!nopmi_chg->main_psy) {
		pr_err("%s get main_psy psy fail\n", __func__);
		val->intval =-EINVAL;
		goto out;		
	}

	switch (psp) {
 		case POWER_SUPPLY_PROP_PRESENT:
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			val->intval = (nopmi_chg->usb_online > 0)? 1 : 0;
			pr_err("%s: present = %d\n",__func__,val->intval);
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
			val->intval = (nopmi_chg->real_type > 0) ? 1 : 0;
		      pr_err("%s real_type=%d,val->intval=%d\n", __func__,
				nopmi_chg->real_type,val->intval);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
			break;
		case POWER_SUPPLY_PROP_ONLINE:
			val->intval = (nopmi_chg->usb_online > 0)? 1 : 0;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			if(!val->intval)
				break;
			if(nopmi_chg->real_type == POWER_SUPPLY_TYPE_USB)
				val->intval = 0;
			else
				val->intval = 1;
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
			break;
		case POWER_SUPPLY_PROP_QUICK_CHARGE_TYPE:
			val->intval = nopmi_get_quick_charge_type(psy);
			break;
		case POWER_SUPPLY_PROP_VOLTAGE_NOW:
		case POWER_SUPPLY_PROP_CURRENT_NOW:
#ifndef CONFIG_HS_CHARGE_FG_FUNCTION
		case POWER_SUPPLY_PROP_CURRENT_MAX:
			break;
#endif
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
 		case POWER_SUPPLY_PROP_TYPEC_MODE:
		case POWER_SUPPLY_PROP_TYPEC_ACCESSORY_MODE:
		case POWER_SUPPLY_PROP_TYPEC_CC_ORIENTATION:
 		case POWER_SUPPLY_PROP_REAL_TYPE:
		case POWER_SUPPLY_PROP_PD_ACTIVE:
			rc = power_supply_get_property(nopmi_chg->main_psy, psp, val);
			break;
		case POWER_SUPPLY_PROP_PD_VOLTAGE_MIN:
			val->intval = nopmi_chg->pd_min_vol;
			break;
		case POWER_SUPPLY_PROP_PD_VOLTAGE_MAX:
			val->intval = nopmi_chg->pd_max_vol;
			break;
		case POWER_SUPPLY_PROP_PD_CURRENT_MAX:
			val->intval = nopmi_chg->pd_cur_max;
			break;
#endif
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		case POWER_SUPPLY_PROP_VOLTAGE_MAX:
			rc = nopmi_get_prop_usb_voltage_max(nopmi_chg, val);
			break;
		case POWER_SUPPLY_PROP_CURRENT_MAX:
			if(nopmi_chg->pd_active)
				val->intval = nopmi_chg->pd_cur_max * 1000;
			else{
				rc = power_supply_get_property(nopmi_chg->main_psy, psp, val);
				val->intval = val->intval * 1000;
			}
			break;
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
		default:
			rc = -EINVAL;
			break;
	}
	if (rc < 0) {
		pr_debug("Couldn't get prop %d rc = %d\n", psp, rc);
		return -ENODATA;
	}
out:	
	return 0;
}

static int nopmi_usb_set_prop(struct power_supply *psy,
		enum power_supply_property psp,
		const union power_supply_propval *val)
{
 	struct nopmi_chg *nopmi_chg = power_supply_get_drvdata(psy);
	int rc = 0;
	pr_err("%s set [%d] \n", __func__, psp);	

	switch (psp) {
 		case POWER_SUPPLY_PROP_ONLINE:
			nopmi_chg->usb_online = val->intval;
			if(g_nopmi_chg->usb_online)
				start_nopmi_chg_workfunc();
			else
				stop_nopmi_chg_workfunc();
			break;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		case POWER_SUPPLY_PROP_PD_VOLTAGE_MIN:
			nopmi_chg->pd_min_vol = val->intval;
			break;
		case POWER_SUPPLY_PROP_PD_VOLTAGE_MAX:
			nopmi_chg->pd_max_vol = val->intval;
			break;
		case POWER_SUPPLY_PROP_PD_CURRENT_MAX:
			nopmi_chg->pd_cur_max = val->intval;
			break;
		case POWER_SUPPLY_PROP_PD_ACTIVE:
			nopmi_chg->pd_active = val->intval;
			rc = power_supply_set_property(nopmi_chg->main_psy, psp, val);
			break;
		case POWER_SUPPLY_PROP_REAL_TYPE:
			nopmi_chg->real_type = val->intval;
			rc = power_supply_set_property(nopmi_chg->main_psy, psp, val);
			break;
		case POWER_SUPPLY_PROP_TYPEC_MODE:
			nopmi_chg->typec_mode = val->intval;
			break;
		case POWER_SUPPLY_PROP_TYPEC_CC_ORIENTATION:
			nopmi_chg->cc_orientation = val->intval;
			break;
#endif
		default:
			rc = -EINVAL;
			break;
	}
	return rc;
}

static int nopmi_usb_prop_is_writeable(struct power_supply *psy,
		enum power_supply_property psp)
{
 	switch (psp) {
	case POWER_SUPPLY_PROP_ONLINE:
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	case POWER_SUPPLY_PROP_PD_ACTIVE:
	case POWER_SUPPLY_PROP_PD_VOLTAGE_MIN:
	case POWER_SUPPLY_PROP_PD_VOLTAGE_MAX:
	case POWER_SUPPLY_PROP_PD_CURRENT_MAX:
	case POWER_SUPPLY_PROP_REAL_TYPE:
	case POWER_SUPPLY_PROP_TYPEC_MODE:
	case POWER_SUPPLY_PROP_TYPEC_CC_ORIENTATION:
#endif
		return 1;
	default:
		break;
	}
	return 0;
}

static const struct power_supply_desc usb_psy_desc = {
	.name = "usb",
	.type = POWER_SUPPLY_TYPE_USB_PD,
	.properties = nopmi_usb_props,
	.num_properties = ARRAY_SIZE(nopmi_usb_props),
	.get_property = nopmi_usb_get_prop,
	.set_property = nopmi_usb_set_prop,
	.property_is_writeable = nopmi_usb_prop_is_writeable,
};

static int nopmi_init_usb_psy(struct nopmi_chg *chg)
{
	struct power_supply_config usb_cfg = {};

	usb_cfg.drv_data = chg;
	usb_cfg.of_node = chg->dev->of_node;
	chg->usb_psy = devm_power_supply_register(chg->dev,
						  &usb_psy_desc,
						  &usb_cfg);
	if (IS_ERR(chg->usb_psy)) {
		pr_err("Couldn't register USB power supply\n");
		return PTR_ERR(chg->usb_psy);
	}

	pr_err("register USB power supply\n");


	return 0;
}

static const struct power_supply_desc batt_psy_desc = {
	.name = "battery",
	.type = POWER_SUPPLY_TYPE_BATTERY,
	.properties = nopmi_batt_props,
	.num_properties = ARRAY_SIZE(nopmi_batt_props),
	.get_property = nopmi_batt_get_prop,
	.set_property = nopmi_batt_set_prop,
	.property_is_writeable = nopmi_batt_prop_is_writeable,
};

static int nopmi_init_batt_psy(struct nopmi_chg *chg)
{
	struct power_supply_config batt_cfg = {};
	int rc = 0;

	if(!chg) {
		pr_err("chg is NULL\n");
		return rc;
	}
	
	batt_cfg.drv_data = chg;
	batt_cfg.of_node = chg->dev->of_node;
	chg->batt_psy = devm_power_supply_register(chg->dev,
					   &batt_psy_desc,
					   &batt_cfg);
	if (IS_ERR(chg->batt_psy)) {
		pr_err("Couldn't register battery power supply\n");
		return PTR_ERR(chg->batt_psy);
	}
	pr_err("register battery power supply\n");

	return rc;
}
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
static const struct power_supply_desc usb_port_psy_desc = {
	.name = "pc_port",
	.type = POWER_SUPPLY_TYPE_USB,
	.properties = nopmi_usb_port_props,
	.num_properties = ARRAY_SIZE(nopmi_usb_port_props),
	.get_property = nopmi_usb_port_get_prop,
	.set_property = nopmi_usb_port_set_prop,
};

static int nopmi_init_usb_port_psy(struct nopmi_chg *chg)
{
	struct power_supply_config usb_port_cfg = {};

	usb_port_cfg.drv_data = chg;
	usb_port_cfg.of_node = chg->dev->of_node;
	chg->usb_port_psy = devm_power_supply_register(chg->dev,
						  &usb_port_psy_desc,
						  &usb_port_cfg);
	if (IS_ERR(chg->usb_port_psy)) {
		pr_err("Couldn't register USB PORT power supply\n");
		return PTR_ERR(chg->usb_port_psy);
	}

	pr_err("register USB PORT power supply\n");


	return 0;
}
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
static int nopmi_parse_dt_jeita(struct nopmi_chg *chg, struct device_node *np)
{
	u32 val;

	if (of_property_read_bool(np, "enable_sw_jeita"))
		chg->jeita_ctl.dt.enable_sw_jeita = true;
	else
		chg->jeita_ctl.dt.enable_sw_jeita = false;

	if (of_property_read_u32(np, "jeita_temp_above_t4_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_above_t4_cv = val;
	else {
		pr_err("use default JEITA_TEMP_ABOVE_T4_CV:%d\n",
		   JEITA_TEMP_ABOVE_T4_CV);
		chg->jeita_ctl.dt.jeita_temp_above_t4_cv = JEITA_TEMP_ABOVE_T4_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_t3_to_t4_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_t3_to_t4_cv	 = val;
	else {
		pr_err("use default JEITA_TEMP_T3_TO_T4_CV:%d\n",
		   JEITA_TEMP_T3_TO_T4_CV);
		chg->jeita_ctl.dt.jeita_temp_t3_to_t4_cv = JEITA_TEMP_T3_TO_T4_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_t2_to_t3_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_t2_to_t3_cv = val;
	else {
		pr_err("use default JEITA_TEMP_T2_TO_T3_CV:%d\n",
		   JEITA_TEMP_T2_TO_T3_CV);
		chg->jeita_ctl.dt.jeita_temp_t2_to_t3_cv = JEITA_TEMP_T2_TO_T3_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_t1p5_to_t2_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_t1p5_to_t2_cv = val;
	else {
		pr_err("use default JEITA_TEMP_T1P5_TO_T2_CV:%d\n",
		   JEITA_TEMP_T1P5_TO_T2_CV);
		chg->jeita_ctl.dt.jeita_temp_t1p5_to_t2_cv = JEITA_TEMP_T1P5_TO_T2_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_t1_to_t1p5_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_t1_to_t1p5_cv = val;
	else {
		pr_err("use default JEITA_TEMP_T1_TO_T1P5_CV:%d\n",
		   JEITA_TEMP_T1_TO_T1P5_CV);
		chg->jeita_ctl.dt.jeita_temp_t1_to_t1p5_cv = JEITA_TEMP_T1_TO_T1P5_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_t0_to_t1_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_t0_to_t1_cv = val;
	else {
		pr_err("use default JEITA_TEMP_T0_TO_T1_CV:%d\n",
		   JEITA_TEMP_T0_TO_T1_CV);
		chg->jeita_ctl.dt.jeita_temp_t0_to_t1_cv = JEITA_TEMP_T0_TO_T1_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_tn1_to_t0_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_tn1_to_t0_cv = val;
	else {
		pr_err("use default JEITA_TEMP_TN1_TO_T0_CV:%d\n",
		   JEITA_TEMP_TN1_TO_T0_CV);
		chg->jeita_ctl.dt.jeita_temp_tn1_to_t0_cv = JEITA_TEMP_TN1_TO_T0_CV;
	}
	if (of_property_read_u32(np, "jeita_temp_below_t0_cv", &val) >= 0)
		chg->jeita_ctl.dt.jeita_temp_below_t0_cv = val;
	else {
		pr_err("use default JEITA_TEMP_BELOW_T0_CV:%d\n",
		   JEITA_TEMP_BELOW_T0_CV);
		chg->jeita_ctl.dt.jeita_temp_below_t0_cv = JEITA_TEMP_BELOW_T0_CV;
	}

	if (of_property_read_u32(np, "normal-charge-voltage", &val) >= 0)
		chg->jeita_ctl.dt.normal_charge_voltage = val;
	else {
		pr_err("use default JEITA_TEMP_NORMAL_VOLTAGE:%d\n",
		   JEITA_TEMP_NORMAL_VOLTAGE);
		chg->jeita_ctl.dt.normal_charge_voltage = JEITA_TEMP_NORMAL_VOLTAGE;
	}
	if (of_property_read_u32(np, "temp_t4_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_t4_thres = val;
	else {
		pr_err("use default TEMP_T4_THRES:%d\n",
		   TEMP_T4_THRES);
		chg->jeita_ctl.dt.temp_t4_thres = TEMP_T4_THRES;
	}
	if (of_property_read_u32(np, "temp_t4_thres_minus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_t4_thres_minus_x_degree = val;
	else {
		pr_err("use default TEMP_T4_THRES_MINUS_X_DEGREE:%d\n",
		   TEMP_T4_THRES_MINUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_t4_thres_minus_x_degree =
				   TEMP_T4_THRES_MINUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_t3_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_t3_thres = val;
	else {
		pr_err("use default TEMP_T3_THRES:%d\n",
		   TEMP_T3_THRES);
		chg->jeita_ctl.dt.temp_t3_thres = TEMP_T3_THRES;
	}
	if (of_property_read_u32(np, "temp_t3_thres_minus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_t3_thres_minus_x_degree = val;
	else {
		pr_err("use default TEMP_T3_THRES_MINUS_X_DEGREE:%d\n",
		   TEMP_T3_THRES_MINUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_t3_thres_minus_x_degree =
				   TEMP_T3_THRES_MINUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_t2_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_t2_thres = val;
	else {
		pr_err("use default TEMP_T2_THRES:%d\n",
		   TEMP_T2_THRES);
		chg->jeita_ctl.dt.temp_t2_thres = TEMP_T2_THRES;
	}
	if (of_property_read_u32(np, "temp_t2_thres_plus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_t2_thres_plus_x_degree = val;
	else {
		pr_err("use default TEMP_T2_THRES_PLUS_X_DEGREE:%d\n",
		   TEMP_T2_THRES_PLUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_t2_thres_plus_x_degree =
				   TEMP_T2_THRES_PLUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_t1p5_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_t1p5_thres = val;
	else {
		pr_err("use default TEMP_T1P5_THRES:%d\n",
		   TEMP_T1P5_THRES);
		chg->jeita_ctl.dt.temp_t1p5_thres = TEMP_T1P5_THRES;
	}
	if (of_property_read_u32(np, "temp_t1p5_thres_plus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_t1p5_thres_plus_x_degree = val;
	else {
		pr_err("use default TEMP_T1P5_THRES_PLUS_X_DEGREE:%d\n",
		   TEMP_T1P5_THRES_PLUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_t1p5_thres_plus_x_degree =
				   TEMP_T1P5_THRES_PLUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_t1_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_t1_thres = val;
	else {
		pr_err("use default TEMP_T1_THRES:%d\n",
		   TEMP_T1_THRES);
		chg->jeita_ctl.dt.temp_t1_thres = TEMP_T1_THRES;
	}
	if (of_property_read_u32(np, "temp_t1_thres_plus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_t1_thres_plus_x_degree = val;
	else {
		pr_err("use default TEMP_T1_THRES_PLUS_X_DEGREE:%d\n",
		   TEMP_T1_THRES_PLUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_t1_thres_plus_x_degree =
				   TEMP_T1_THRES_PLUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_t0_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_t0_thres = val;
	else {
		pr_err("use default TEMP_T0_THRES:%d\n",
		   TEMP_T0_THRES);
		chg->jeita_ctl.dt.temp_t0_thres = TEMP_T0_THRES;
	}
	if (of_property_read_u32(np, "temp_t0_thres_plus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_t0_thres_plus_x_degree = val;
	else {
		pr_err("use default TEMP_T0_THRES_PLUS_X_DEGREE:%d\n",
		   TEMP_T0_THRES_PLUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_t0_thres_plus_x_degree =
				   TEMP_T0_THRES_PLUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_tn1_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_tn1_thres = val;
	else {
		pr_err("use default TEMP_TN1_THRES:%d\n",
		   TEMP_TN1_THRES);
		chg->jeita_ctl.dt.temp_tn1_thres = TEMP_TN1_THRES;
	}
	if (of_property_read_u32(np, "temp_tn1_thres_plus_x_degree", &val) >= 0)
		chg->jeita_ctl.dt.temp_tn1_thres_plus_x_degree = val;
	else {
		pr_err("use default TEMP_TN1_THRES_PLUS_X_DEGREE:%d\n",
		   TEMP_TN1_THRES_PLUS_X_DEGREE);
		chg->jeita_ctl.dt.temp_tn1_thres_plus_x_degree =
				   TEMP_TN1_THRES_PLUS_X_DEGREE;
	}
	if (of_property_read_u32(np, "temp_neg_10_thres", &val) >= 0)
		chg->jeita_ctl.dt.temp_neg_10_thres = val;
	else {
		pr_err("use default TEMP_NEG_10_THRES:%d\n",
		   TEMP_NEG_10_THRES);
		chg->jeita_ctl.dt.temp_neg_10_thres = TEMP_NEG_10_THRES;
	}
	if (of_property_read_u32(np, "temp_t3_to_t4_fcc", &val) >= 0)
		chg->jeita_ctl.dt.temp_t3_to_t4_fcc = val;
	else {
		pr_err("use default TEMP_T3_TO_T4_FCC:%d\n",
		   TEMP_T3_TO_T4_FCC);
		chg->jeita_ctl.dt.temp_t3_to_t4_fcc = TEMP_T3_TO_T4_FCC;
	}
	if (of_property_read_u32(np, "temp_t2_to_t3_fcc", &val) >= 0)
		chg->jeita_ctl.dt.temp_t2_to_t3_fcc = val;
	else {
		pr_err("use default TEMP_T2_TO_T3_FCC:%d\n",
		   TEMP_T2_TO_T3_FCC);
		chg->jeita_ctl.dt.temp_t2_to_t3_fcc = TEMP_T2_TO_T3_FCC;
	}
	if (of_property_read_u32(np, "temp_t1p5_to_t2_fcc", &val) >= 0)
		chg->jeita_ctl.dt.temp_t1p5_to_t2_fcc = val;
	else {
		pr_err("use default TEMP_T1P5_TO_T2_FCC:%d\n",
		   TEMP_T1P5_TO_T2_FCC);
		chg->jeita_ctl.dt.temp_t1p5_to_t2_fcc = TEMP_T1P5_TO_T2_FCC;
	}
	if (of_property_read_u32(np, "temp_t1_to_t1p5_fcc", &val) >= 0)
		chg->jeita_ctl.dt.temp_t1_to_t1p5_fcc = val;
	else {
		pr_err("use default TEMP_T1_TO_T1P5_FCC:%d\n",
		   TEMP_T1_TO_T1P5_FCC);
		chg->jeita_ctl.dt.temp_t1_to_t1p5_fcc = TEMP_T1_TO_T1P5_FCC;
	}
	if (of_property_read_u32(np, "temp_t0_to_t1_fcc", &val) >= 0)
		chg->jeita_ctl.dt.temp_t0_to_t1_fcc = val;
	else {
		pr_err("use default TEMP_T0_TO_T1_FCC:%d\n",
		   TEMP_T0_TO_T1_FCC);
		chg->jeita_ctl.dt.temp_t0_to_t1_fcc = TEMP_T0_TO_T1_FCC;
	}
	if (of_property_read_u32(np, "temp_tn1_to_t0_fcc", &val) >= 0)
		chg->jeita_ctl.dt.temp_tn1_to_t0_fcc = val;
	else {
		pr_err("use default TEMP_TN1_TO_T0_FCC:%d\n",
		   TEMP_TN1_TO_T0_FCC);
		chg->jeita_ctl.dt.temp_tn1_to_t0_fcc = TEMP_TN1_TO_T0_FCC;
	}

	return 0;
}

static int nopmi_parse_dt_thermal(struct nopmi_chg *chg, struct device_node *np)
{
	int byte_len;
	int rc = 0;

	if (of_find_property(np, "nopmi,thermal-mitigation", &byte_len)) {
		chg->thermal_mitigation = devm_kzalloc(chg->dev, byte_len,
			GFP_KERNEL);

		if (chg->thermal_mitigation == NULL)
			return -ENOMEM;

		chg->thermal_levels = byte_len / sizeof(u32);
		rc = of_property_read_u32_array(np,
				"nopmi,thermal-mitigation",
				chg->thermal_mitigation,
				chg->thermal_levels);
		if (rc < 0) {
			pr_err("Couldn't read threm limits rc = %d\n", rc);
			return rc;
		}
	}

	return rc;
}

static int nopmi_parse_dt(struct nopmi_chg *chg)
{
	struct device_node *np = chg->dev->of_node;
	int rc = 0;

	if (!np) {
		pr_err("device tree node missing\n");
		return -EINVAL;
	}

	rc = of_property_read_u32(np,
				"qcom,fv-max-uv", &chg->dt.batt_profile_fv_uv);
	if (rc < 0)
		chg->dt.batt_profile_fv_uv = -EINVAL;
	else
		pr_err("nopmi_parse_dt %d\n",chg->dt.batt_profile_fv_uv);

	rc = nopmi_parse_dt_jeita(chg, np);
	if (rc < 0)
		return rc;

	rc = nopmi_parse_dt_thermal(chg, np);
	if (rc < 0)
		return rc;

	return 0;
};

static void nopmi_chg_workfunc(struct work_struct *work)
{
	struct nopmi_chg *chg = container_of(work,
		struct nopmi_chg, nopmi_chg_work.work);

	pr_err("nopmi_chg_is_usb_present %d\n",nopmi_chg_is_usb_present(chg->usb_psy));
	if(nopmi_chg_is_usb_present(chg->usb_psy))
	{
		start_nopmi_chg_jeita_workfunc();
		schedule_delayed_work(&chg->cvstep_monitor_work, msecs_to_jiffies(NOPMI_CHG_CV_STEP_MONITOR_WORKFUNC_GAP));
		schedule_delayed_work(&chg->nopmi_chg_work, msecs_to_jiffies(NOPMI_CHG_WORKFUNC_GAP));
	}
}

static void start_nopmi_chg_workfunc(void)
{
	if(g_nopmi_chg)
	{
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		pr_err("start_nopmi_chg_workfunc\n");
		schedule_delayed_work(&g_nopmi_chg->nopmi_chg_work, msecs_to_jiffies(2000));
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
		schedule_delayed_work(&g_nopmi_chg->nopmi_chg_work, msecs_to_jiffies(NOPMI_CHG_WORKFUNC_GAP));
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	}
}

static void stop_nopmi_chg_workfunc(void)
{
	if(g_nopmi_chg)
	{
		cancel_delayed_work_sync(&g_nopmi_chg->cvstep_monitor_work);
		cancel_delayed_work_sync(&g_nopmi_chg->nopmi_chg_work);
	}
	stop_nopmi_chg_jeita_workfunc();
}

static void  nopmi_cv_step_monitor_work(struct work_struct *work)
{
	struct nopmi_chg *nopmi_chg = container_of(work,
		struct nopmi_chg, cvstep_monitor_work.work);
	union power_supply_propval pval={0, };
	int rc = 0;
	int batt_curr = 0, batt_volt = 0;
	u32 i = 0, stepdown = 0, finalFCC = 0, votFCC = 0;
	static u32 count = 0;
	struct step_config *pcc_cv_step_config;
	u32 step_table_max;

	if (nopmi_chg->bms_psy) {
		pval.intval = 0;
		rc = power_supply_get_property(nopmi_chg->bms_psy, POWER_SUPPLY_PROP_CURRENT_NOW, &pval);
		if (rc < 0) {
			pr_err("%s : get POWER_SUPPLY_PROP_CURRENT_NOW fail\n", __func__);
			goto out;
		}
		batt_curr = pval.intval / 1000;

		pval.intval = 0;
		rc = power_supply_get_property(nopmi_chg->bms_psy, POWER_SUPPLY_PROP_VOLTAGE_NOW, &pval);
		if (rc < 0) {
			pr_err("%s : get POWER_SUPPLY_PROP_CURRENT_NOW fail\n", __func__);
			goto out;
		}
		batt_volt = pval.intval / 1000;
	}
	else
	{
		goto out;
	}
	pr_err("fg_cc_cv_step_check: batt_volt:%d batt_curr:%d", batt_volt, batt_curr);
	/*discharging*/
  	if(!nopmi_chg->fcc_votable)
        {
          	nopmi_chg->fcc_votable  = find_votable("FCC");
          	if(!nopmi_chg->fcc_votable)
        		goto out;
        }
	if(batt_curr < 0){
		vote(nopmi_chg->fcc_votable, CC_CV_STEP_VOTER, false, votFCC);
		goto out;
	}
	pcc_cv_step_config = cc_cv_step_config;
	step_table_max = STEP_TABLE_MAX;
	for(i = 0; i < step_table_max; i++){
		if(batt_volt >= pcc_cv_step_config[i].volt_lim && batt_curr > pcc_cv_step_config[i].curr_lim){
			count++;
			if(count >= 2){
				stepdown = true;
				count = 0;
				pr_info("fg_cc_cv_step_check:stepdown");
			}
			break;
		}
	}
	finalFCC = get_effective_result(nopmi_chg->fcc_votable);
	if(!stepdown || finalFCC <= pcc_cv_step_config[step_table_max-1].curr_lim)
		goto out;

	if(finalFCC - pcc_cv_step_config[i].curr_lim < STEP_DOWN_CURR_MA)
		votFCC = pcc_cv_step_config[i].curr_lim;
	else
		votFCC = finalFCC - STEP_DOWN_CURR_MA;
	vote(nopmi_chg->fcc_votable, CC_CV_STEP_VOTER, true, votFCC);
	pr_info("fg_cc_cv_step_check:i:%d cccv_step vote:%d stepdown:%d", i, votFCC, stepdown);
out:
	schedule_delayed_work(&nopmi_chg->cvstep_monitor_work, msecs_to_jiffies(NOPMI_CHG_CV_STEP_MONITOR_WORKFUNC_GAP));
}

static int probe_cnt = 0;

static int nopmi_chg_probe(struct platform_device *pdev)
{
	struct nopmi_chg *nopmi_chg = NULL;
	int rc;

	probe_cnt++;

	pr_err(" nopmi_chg_probe [%d]\n",probe_cnt);

	if (!pdev->dev.of_node)
		return -ENODEV;

	if (pdev->dev.of_node) {
		nopmi_chg = devm_kzalloc(&pdev->dev,
			sizeof(struct nopmi_chg),
			GFP_KERNEL);
		if (!nopmi_chg) {
			pr_err("Failed to allocate memory\n");
			return -ENOMEM;
		}
	}
	if (!nopmi_chg) {
		pr_err("No platform data found\n");
		return -EINVAL;
	}

	nopmi_chg->dev = &pdev->dev;
	nopmi_chg->pdev = pdev;
	platform_set_drvdata(pdev, nopmi_chg);

	g_nopmi_chg = nopmi_chg;
	rc = nopmi_parse_dt(nopmi_chg);
	if (rc < 0) {
		pr_err("Couldn't parse device tree rc=%d\n", rc);
		goto err_free;
	}

	nopmi_chg->bms_psy = power_supply_get_by_name("bms");			//get fg psy
	if (!nopmi_chg->bms_psy) {
		pr_err("%s get bms psy fail\n", __func__);
		if (probe_cnt <= PROBE_CNT_MAX)
			rc = -EPROBE_DEFER;
		else
			rc = 0;
		goto err_free;
	}

	nopmi_chg->main_psy = power_supply_get_by_name("bbc");          //get buck boost charger
	if (!nopmi_chg->main_psy) {
		pr_err("%s get main psy fail\n", __func__);
		if (probe_cnt <= PROBE_CNT_MAX)
			rc = -EPROBE_DEFER;
		else
			rc = 0;
		goto err_free;
	}

 	nopmi_init_batt_psy(nopmi_chg);             // abstract battery psy for application
	nopmi_init_usb_psy(nopmi_chg);              // abstract usb psy for application
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	nopmi_init_usb_port_psy(nopmi_chg);
	nopmi_chg->cp_ilim_votable = find_votable("CP_ILIM");
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	INIT_DELAYED_WORK(&nopmi_chg->nopmi_chg_work, nopmi_chg_workfunc);
	INIT_DELAYED_WORK(&nopmi_chg->cvstep_monitor_work, nopmi_cv_step_monitor_work);

	nopmi_chg->fcc_votable = find_votable("FCC");
	nopmi_chg->fv_votable = find_votable("FV");
	nopmi_chg->usb_icl_votable = find_votable("USB_ICL");

	nopmi_chg_jeita_init(&nopmi_chg->jeita_ctl);
	schedule_delayed_work(&nopmi_chg->nopmi_chg_work, msecs_to_jiffies(NOPMI_CHG_WORKFUNC_FIRST_GAP));

	pr_err(" nopmi_chg_probe probe complete------\n");

	return 0;

err_free:
	devm_kfree(&pdev->dev,nopmi_chg);
	return rc;
}

static int nopmi_chg_remove(struct platform_device *pdev)
{
	struct nopmi_chg *nopmi_chg = platform_get_drvdata(pdev);

	nopmi_chg_jeita_deinit(&nopmi_chg->jeita_ctl);

	devm_kfree(&pdev->dev,nopmi_chg);

	return 0;
}

static const struct of_device_id nopmi_chg_dt_match[] = {
	{.compatible = "qcom,nopmi-chg"},
	{},
};

static struct platform_driver nopmi_chg_driver = {
	.driver = {
		.owner = THIS_MODULE,
		.name = "qcom,nopmi-chg",
		.of_match_table = nopmi_chg_dt_match,
		.probe_type = PROBE_PREFER_ASYNCHRONOUS,		
	},
	.probe = nopmi_chg_probe,
	.remove = nopmi_chg_remove,
};

static int __init nopmi_chg_init(void)
{
    platform_driver_register(&nopmi_chg_driver);
	pr_info("nopmi_chg init end\n");
    return 0;
}

static void __exit nopmi_chg_exit(void)
{
	pr_info("nopmi_chg exit\n");
	platform_driver_unregister(&nopmi_chg_driver);
}

//module_init(nopmi_chg_init);
late_initcall_sync(nopmi_chg_init);
module_exit(nopmi_chg_exit);

MODULE_AUTHOR("maxim Inc.");
MODULE_DESCRIPTION("battery driver");
MODULE_LICENSE("GPL");
