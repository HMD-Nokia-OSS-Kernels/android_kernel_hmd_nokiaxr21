#define pr_fmt(fmt) "nopmi_chg_jeita %s: " fmt, __func__

#include "nopmi_chg_jeita.h" 

struct nopmi_chg_jeita_st *g_nopmi_chg_jeita;

static int nopmi_chg_jeita_get_bat_temperature(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	union power_supply_propval prop = {0, };
	int ret = 0;
	int temp;
	
	pr_err("In %s:\n", __func__);
	nopmi_chg_jeita->bms_psy = power_supply_get_by_name("bms");
	if (!nopmi_chg_jeita->bms_psy) {
		pr_err("bms supply not found, defer probe\n");
		return -EINVAL;
	}
	
	ret = power_supply_get_property(nopmi_chg_jeita->bms_psy,
				POWER_SUPPLY_PROP_TEMP, &prop);
	if (ret < 0) {
		pr_err("couldn't read temperature property, ret=%d\n", ret);
		return -EINVAL;
	}
	temp = prop.intval/10;
	
	pr_err("Out %s:get_bat_temperature is %d\n", __func__, temp);
	return temp;
}

static int nopmi_chg_jeita_get_charger_voltage(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	union power_supply_propval prop = {0, };
	int ret = 0;
	int voltage;
	
	pr_err("In %s: \n", __func__);
	nopmi_chg_jeita->bbc_psy = power_supply_get_by_name("bbc");
	if (!nopmi_chg_jeita->bbc_psy) {
		pr_err("bbc supply not found, defer probe\n");
		return -EINVAL;
	}
	
	ret = power_supply_get_property(nopmi_chg_jeita->bbc_psy,
				POWER_SUPPLY_PROP_VOLTAGE_NOW, &prop);
	if (ret < 0) {
		pr_err("couldn't read voltage property, ret=%d\n", ret);
		return -EINVAL;
	}
	voltage = prop.intval;
	pr_err("Out %s:voltage is %d\n", __func__, voltage);
	return voltage;
}

static int nopmi_chg_jeita_set_charger_current(struct nopmi_chg_jeita_st *nopmi_chg_jeita, int cc)
{
	union power_supply_propval prop = {0, };
	int ret = 0;
	pr_err("In %s:current is %d\n", __func__, cc);
	nopmi_chg_jeita->bbc_psy = power_supply_get_by_name("bbc");
	if (!nopmi_chg_jeita->bbc_psy) {
		pr_err("bbc supply not found, defer probe\n");
		return -EINVAL;
	}
	prop.intval = cc;
	ret = power_supply_set_property(nopmi_chg_jeita->bbc_psy,
				POWER_SUPPLY_PROP_CURRENT_NOW, &prop);
	if (ret < 0) {
		pr_err("couldn't set current property, ret=%d\n", ret);
		return -EINVAL;
	}
	pr_err("Out %s:current is %d\n", __func__, prop.intval);
	return 0;
}

static int nopmi_chg_jeita_set_charger_voltage(struct nopmi_chg_jeita_st *nopmi_chg_jeita, int cv)
{
	union power_supply_propval prop = {0, };
	int ret = 0;
	
	pr_err("In %s:voltage is %d\n", __func__, cv);
	nopmi_chg_jeita->bbc_psy = power_supply_get_by_name("bbc");
	if (!nopmi_chg_jeita->bbc_psy) {
		pr_err("bbc supply not found, defer probe\n");
		return -EINVAL;
	}
	prop.intval = cv;
	ret = power_supply_set_property(nopmi_chg_jeita->bbc_psy,
				POWER_SUPPLY_PROP_VOLTAGE_NOW, &prop);
	if (ret < 0) {
		pr_err("couldn't set voltage property, ret=%d\n", ret);
		return -EINVAL;
	}
	pr_err("Out %s:voltage is %d\n", __func__, prop.intval);
	return 0;
}
#ifndef CONFIG_HS_CHARGE_FG_FUNCTION
static int nopmi_chg_jeita_set_charger_enabled(struct nopmi_chg_jeita_st *nopmi_chg_jeita, bool enabled)
{
	
	union power_supply_propval prop = {0, };
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	int ret = 0;
#endif
	
	pr_err("In %s:enabled is %d\n", __func__, enabled);
	nopmi_chg_jeita->bbc_psy = power_supply_get_by_name("bbc");
	if (!nopmi_chg_jeita->bbc_psy) {
		pr_err("bbc supply not found, defer probe\n");
		return -EINVAL;
	}
	prop.intval = enabled;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	ret = power_supply_set_property(nopmi_chg_jeita->bbc_psy,
				POWER_SUPPLY_PROP_CHARGE_ENABLED, &prop);
	if (ret < 0) {
		pr_err("couldn't set voltage enabled, ret=%d\n", ret);
		return -EINVAL;
	}
#endif
	pr_err("Out %s:enabled is %d\n", __func__, prop.intval);
	return 0;
}
#endif
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
bool jeita_dis_cp = false;
static int nopmi_chg_jeita_set_cp_charger_enabled(struct nopmi_chg_jeita_st *nopmi_chg_jeita, bool enabled)
{
	union power_supply_propval prop = {0, };
	int pd_active = 0, cp_enable = 0;
	int ret = 0;

	if(!enabled){
		nopmi_chg_jeita->bbc_psy = power_supply_get_by_name("bbc");
		if (!nopmi_chg_jeita->bbc_psy) {
			pr_err("bbc supply not found\n");
			return -EINVAL;
		}
		ret = power_supply_get_property(nopmi_chg_jeita->bbc_psy,
					POWER_SUPPLY_PROP_PD_ACTIVE, &prop);
		if (ret < 0) {
			pr_err("couldn't get pd_active, ret=%d\n", ret);
			return -EINVAL;
		}
		pd_active = prop.intval;

		if(pd_active){
			nopmi_chg_jeita->cp_psy = power_supply_get_by_name("sc8551-standalone");
			if (!nopmi_chg_jeita->cp_psy) {
				pr_err("cp supply not found\n");
				return -EINVAL;
			}

			ret = power_supply_get_property(nopmi_chg_jeita->cp_psy,
					POWER_SUPPLY_PROP_CHARGING_ENABLED, &prop);
			if (ret < 0) {
				pr_err("couldn't get cp_enable, ret=%d\n", ret);
				return -EINVAL;
			}
			cp_enable = prop.intval;
			if(cp_enable){
				prop.intval = enabled;
				ret = power_supply_set_property(nopmi_chg_jeita->cp_psy,
					POWER_SUPPLY_PROP_CHARGING_ENABLED, &prop);
				if (ret < 0) {
					pr_err("couldn't set cp_enable, ret=%d\n", ret);
					return -EINVAL;
				}
			pr_err("%s:set cp enabled is %d\n", __func__, prop.intval);
			}
		}
	}
	return 0;
}

bool  get_jeita_st(void)
{
	return jeita_dis_cp;
}
EXPORT_SYMBOL(get_jeita_st);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/

static void nopmi_chg_handle_jeita_current(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	int ret = 0;
	static int jeita_current_limit = TEMP_T2_TO_T3_FCC;
	int chg1_cv = 0;
	struct sw_jeita_data *sw_jeita = nopmi_chg_jeita->sw_jeita;

	pr_err("In %s: entert handle jeita\n",__func__);
	
	sw_jeita->pre_sm = sw_jeita->sm;
	sw_jeita->charging = true;
	/* JEITA battery temp Standard */
	if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t4_thres) {
		pr_err("[SW_JEITA] Battery Over high Temperature(%d) !!\n",
			nopmi_chg_jeita->dt.temp_t4_thres);
		sw_jeita->sm = TEMP_ABOVE_T4;
		sw_jeita->charging = false;
	} else if (nopmi_chg_jeita->battery_temp > nopmi_chg_jeita->dt.temp_t3_thres) {
		/* control 45 degree to normal behavior */
		if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t4_thres_minus_x_degree) {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d,not allow charging yet!!\n",
				nopmi_chg_jeita->dt.temp_t4_thres_minus_x_degree,
				nopmi_chg_jeita->dt.temp_t4_thres);
			sw_jeita->charging = false;
		} else {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
				nopmi_chg_jeita->dt.temp_t3_thres,
				nopmi_chg_jeita->dt.temp_t4_thres);
			sw_jeita->sm = TEMP_T3_TO_T4;
			jeita_current_limit = nopmi_chg_jeita->dt.temp_t3_to_t4_fcc;
		}
	} else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t2_thres) {
		if (((sw_jeita->sm == TEMP_T3_TO_T4)
		     && (nopmi_chg_jeita->battery_temp
			 >= nopmi_chg_jeita->dt.temp_t3_thres_minus_x_degree))
		    || ((sw_jeita->sm == TEMP_T1P5_TO_T2)
			&& (nopmi_chg_jeita->battery_temp
			    <= nopmi_chg_jeita->dt.temp_t2_thres_plus_x_degree))) {
			pr_err("[SW_JEITA] Battery Temperature not recovery to normal temperature charging mode yet!!\n");
		} else {
			pr_err("[SW_JEITA] Battery Normal Temperature between %d and %d !!\n",
				nopmi_chg_jeita->dt.temp_t2_thres,
				nopmi_chg_jeita->dt.temp_t3_thres);
			sw_jeita->sm = TEMP_T2_TO_T3;
			jeita_current_limit = nopmi_chg_jeita->dt.temp_t2_to_t3_fcc;
		}
	} else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t1p5_thres) {
		if ((sw_jeita->sm == TEMP_T1_TO_T1P5
		     || sw_jeita->sm == TEMP_T0_TO_T1)
		    && (nopmi_chg_jeita->battery_temp
			<= nopmi_chg_jeita->dt.temp_t1p5_thres_plus_x_degree)) {
			if (sw_jeita->sm == TEMP_T1_TO_T1P5) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
					nopmi_chg_jeita->dt.temp_t1p5_thres_plus_x_degree,
					nopmi_chg_jeita->dt.temp_t2_thres);
			}
			if (sw_jeita->sm == TEMP_T0_TO_T1) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
					nopmi_chg_jeita->dt.temp_t1_thres_plus_x_degree,
					nopmi_chg_jeita->dt.temp_t1p5_thres);
			}
			if (sw_jeita->sm == TEMP_TN1_TO_T0) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
					nopmi_chg_jeita->dt.temp_t0_thres_plus_x_degree,
					nopmi_chg_jeita->dt.temp_tn1_thres);
			}
		} else {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
				nopmi_chg_jeita->dt.temp_t1p5_thres,
				nopmi_chg_jeita->dt.temp_t2_thres);
			sw_jeita->sm = TEMP_T1P5_TO_T2;
			jeita_current_limit = nopmi_chg_jeita->dt.temp_t1p5_to_t2_fcc;
		}
	} else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t1_thres) {
		if ((sw_jeita->sm == TEMP_T0_TO_T1
			|| sw_jeita->sm == TEMP_BELOW_T0
			|| sw_jeita->sm == TEMP_TN1_TO_T0)
			&& (nopmi_chg_jeita->battery_temp
			<= nopmi_chg_jeita->dt.temp_t1_thres_plus_x_degree)) {
			if (sw_jeita->sm == TEMP_T0_TO_T1) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
					nopmi_chg_jeita->dt.temp_t1_thres_plus_x_degree,
					nopmi_chg_jeita->dt.temp_t1p5_thres);
			}
			if (sw_jeita->sm == TEMP_BELOW_T0) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d,not allow charging yet!!\n",
					nopmi_chg_jeita->dt.temp_tn1_thres,
					nopmi_chg_jeita->dt.temp_tn1_thres_plus_x_degree);
				sw_jeita->charging = false;
			}
		} else {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
				nopmi_chg_jeita->dt.temp_t1_thres,
				nopmi_chg_jeita->dt.temp_t1p5_thres);
			sw_jeita->sm = TEMP_T1_TO_T1P5;
			jeita_current_limit = nopmi_chg_jeita->dt.temp_t1_to_t1p5_fcc;
		}
	} else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t0_thres) {
		if ((sw_jeita->sm == TEMP_BELOW_T0
			|| sw_jeita->sm == TEMP_TN1_TO_T0)
			&& (nopmi_chg_jeita->battery_temp
			<= nopmi_chg_jeita->dt.temp_t0_thres_plus_x_degree)) {
			if (sw_jeita->sm == TEMP_BELOW_T0) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d,not allow charging yet!!\n",
					nopmi_chg_jeita->dt.temp_tn1_thres,
					nopmi_chg_jeita->dt.temp_tn1_thres_plus_x_degree);
				sw_jeita->charging = false;
			} else if (sw_jeita->sm == TEMP_TN1_TO_T0) {
				pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
					nopmi_chg_jeita->dt.temp_t0_thres_plus_x_degree,
					nopmi_chg_jeita->dt.temp_tn1_thres);
			}
		} else {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
				nopmi_chg_jeita->dt.temp_t0_thres,
				nopmi_chg_jeita->dt.temp_t1_thres);
			sw_jeita->sm = TEMP_T0_TO_T1;
			jeita_current_limit = nopmi_chg_jeita->dt.temp_t0_to_t1_fcc;
		}
	} else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_tn1_thres) {
		if ((sw_jeita->sm == TEMP_BELOW_T0)
			&& (nopmi_chg_jeita->battery_temp
			<= nopmi_chg_jeita->dt.temp_tn1_thres_plus_x_degree)) {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d,not allow charging yet!!\n",
				nopmi_chg_jeita->dt.temp_tn1_thres,
				nopmi_chg_jeita->dt.temp_tn1_thres_plus_x_degree);
			sw_jeita->charging = false;
		} else {
			pr_err("[SW_JEITA] Battery Temperature between %d and %d !!\n",
				nopmi_chg_jeita->dt.temp_t0_thres,
				nopmi_chg_jeita->dt.temp_tn1_thres);
			sw_jeita->sm = TEMP_TN1_TO_T0;
			jeita_current_limit = nopmi_chg_jeita->dt.temp_tn1_to_t0_fcc;
		}
	} else {
		pr_err("[SW_JEITA] Battery below low Temperature(%d) !!\n",
			nopmi_chg_jeita->dt.temp_t0_thres);
		sw_jeita->sm = TEMP_BELOW_T0;
		sw_jeita->charging = false;
	}

	if(nopmi_chg_jeita->fcc_votable)
	{
		vote(nopmi_chg_jeita->fcc_votable, JEITA_VOTER, true, jeita_current_limit);
	} else {
		ret = nopmi_chg_jeita_set_charger_current(nopmi_chg_jeita, jeita_current_limit);
	}	
	/* set CV after temperature changed */
	/* In normal range, we adjust CV dynamically */
	if (sw_jeita->sm != TEMP_T2_TO_T3) {
		if (sw_jeita->sm == TEMP_ABOVE_T4)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_above_t4_cv;
		else if (sw_jeita->sm == TEMP_T3_TO_T4)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_t3_to_t4_cv;
		else if (sw_jeita->sm == TEMP_T2_TO_T3)
			sw_jeita->cv = nopmi_chg_jeita->dt.normal_charge_voltage;
		else if (sw_jeita->sm == TEMP_T1P5_TO_T2)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_t1p5_to_t2_cv;
		else if (sw_jeita->sm == TEMP_T1_TO_T1P5)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_t1_to_t1p5_cv;
		else if (sw_jeita->sm == TEMP_T0_TO_T1)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_t0_to_t1_cv;
		else if (sw_jeita->sm == TEMP_TN1_TO_T0)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_tn1_to_t0_cv;
		else if (sw_jeita->sm == TEMP_BELOW_T0)
			sw_jeita->cv = nopmi_chg_jeita->dt.jeita_temp_below_t0_cv;
		else
			sw_jeita->cv = nopmi_chg_jeita->dt.normal_charge_voltage;
	} else {
		sw_jeita->cv = nopmi_chg_jeita->dt.normal_charge_voltage;
	}

#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	if (sw_jeita->sm == TEMP_T2_TO_T3 ||sw_jeita->sm == TEMP_T1P5_TO_T2) {
		jeita_dis_cp = false;
		if(!nopmi_chg_jeita->cp_ilim_votable){
			nopmi_chg_jeita->cp_ilim_votable  = find_votable("CP_ILIM");
			if(!nopmi_chg_jeita->cp_ilim_votable)
				pr_err("[SW_JEITA] cp_ilim_votable error\n");
		}
		vote(nopmi_chg_jeita->cp_ilim_votable, JEITA_VOTER, true, jeita_current_limit/2);
	} else{
		nopmi_chg_jeita_set_cp_charger_enabled(nopmi_chg_jeita, false);
		jeita_dis_cp = true;
	}
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	if(nopmi_chg_jeita->fv_votable)
	{
		chg1_cv =  get_effective_result(nopmi_chg_jeita->fv_votable);
	} else {
		chg1_cv = nopmi_chg_jeita_get_charger_voltage(nopmi_chg_jeita);
	}
	
	if (sw_jeita->cv != chg1_cv) {

		if(nopmi_chg_jeita->fv_votable)
		{
			vote(nopmi_chg_jeita->fv_votable, JEITA_VOTER, true, sw_jeita->cv);
		} else {
			ret = nopmi_chg_jeita_set_charger_voltage(nopmi_chg_jeita, sw_jeita->cv);
			if (ret < 0)
				pr_err("Couldn't set cv to %d, rc:%d\n", sw_jeita->cv, ret);
		}
	}
	pr_err("[SW_JEITA]preState:%d newState:%d tmp:%d cv:%d,%d jeita_current_limit:%d\n",
		sw_jeita->pre_sm, sw_jeita->sm, nopmi_chg_jeita->battery_temp,
		sw_jeita->cv, chg1_cv, jeita_current_limit);
}


static int nopmi_chg_jeita_get_charger_enabled(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	union power_supply_propval prop = {0, };
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	int ret = 0;
#endif
	int voltage;
	
	pr_err("In %s: \n", __func__);
	nopmi_chg_jeita->bbc_psy = power_supply_get_by_name("bbc");
	if (!nopmi_chg_jeita->bbc_psy) {
		pr_err("bbc supply not found, defer probe\n");
		return -EINVAL;
	}
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	ret = power_supply_get_property(nopmi_chg_jeita->bbc_psy,
				POWER_SUPPLY_PROP_CHARGE_ENABLED, &prop);
	if (ret < 0) {
		pr_err("couldn't read voltage property, ret=%d\n", ret);
		return -EINVAL;
	}
#endif
	voltage = prop.intval;
	pr_err("Out %s:voltage is %d\n", __func__, voltage);
	return voltage;
}



static void nopmi_chg_handle_jeita(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	nopmi_chg_jeita->battery_temp = nopmi_chg_jeita_get_bat_temperature(nopmi_chg_jeita);
	nopmi_chg_handle_jeita_current(nopmi_chg_jeita);

	if(nopmi_chg_jeita->sw_jeita->charging == false)
	{
		//nopmi_chg_jeita->sw_jeita->can_recharging = true;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
		vote(nopmi_chg_jeita->chg_disable_votable,JEITA_VOTER, true, 0);
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
		nopmi_chg_jeita_set_charger_enabled(nopmi_chg_jeita, false);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/

	}
	else
	{
		//if(nopmi_chg_jeita->sw_jeita->can_recharging == true)
		//{
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			vote(nopmi_chg_jeita->chg_disable_votable,JEITA_VOTER, false, 0);
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
			nopmi_chg_jeita_set_charger_enabled(nopmi_chg_jeita, true);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
			//nopmi_chg_jeita->sw_jeita->can_recharging = false;
			if(!nopmi_chg_jeita_get_charger_enabled(nopmi_chg_jeita)){
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
				vote(nopmi_chg_jeita->chg_disable_votable,JEITA_VOTER, false, 0);
#else/*CONFIG_HS_CHARGE_FG_FUNCTION*/
				nopmi_chg_jeita_set_charger_enabled(nopmi_chg_jeita, true);
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
			}
		//}
	}
}

static void nopmi_chg_jeita_workfunc(struct work_struct *work)
{
	struct nopmi_chg_jeita_st *chg_jeita = container_of(work,
		struct nopmi_chg_jeita_st, jeita_work.work);

	chg_jeita->usb_present = nopmi_chg_is_usb_present(chg_jeita->usb_psy);
	pr_err("%s:usb_present = %d\n",__func__,chg_jeita->usb_present);
	if (!chg_jeita->usb_present)
		return;
	/* skip elapsed_us debounce for handling battery temperature */
	if(chg_jeita->dt.enable_sw_jeita == true)
	{
		nopmi_chg_handle_jeita(chg_jeita);
		chg_jeita->sw_jeita_start = true;
	}
	else
	{
		chg_jeita->sw_jeita_start = false;
	}
	
}

void start_nopmi_chg_jeita_workfunc(void)
{
	if(g_nopmi_chg_jeita)
	{
		schedule_delayed_work(&g_nopmi_chg_jeita->jeita_work,
			msecs_to_jiffies(JEITA_WORK_DELAY_MS));
	}
}

void stop_nopmi_chg_jeita_workfunc(void)
{
	if(g_nopmi_chg_jeita)
	{
		cancel_delayed_work_sync(&g_nopmi_chg_jeita->jeita_work);
	}
}

static void nopmi_chg_jeita_state_init(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	struct sw_jeita_data *sw_jeita = nopmi_chg_jeita->sw_jeita;
	
	if (nopmi_chg_jeita->dt.enable_sw_jeita == true) {
		nopmi_chg_jeita->battery_temp = nopmi_chg_jeita_get_bat_temperature(nopmi_chg_jeita);
		if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t4_thres)
			sw_jeita->sm = TEMP_ABOVE_T4;
		else if (nopmi_chg_jeita->battery_temp > nopmi_chg_jeita->dt.temp_t3_thres)
			sw_jeita->sm = TEMP_T3_TO_T4;
		else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t2_thres)
			sw_jeita->sm = TEMP_T2_TO_T3;
		else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t1p5_thres)
			sw_jeita->sm = TEMP_T1P5_TO_T2;
		else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t1_thres)
			sw_jeita->sm = TEMP_T1_TO_T1P5;
		else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_t0_thres)
			sw_jeita->sm = TEMP_T0_TO_T1;
		else if (nopmi_chg_jeita->battery_temp >= nopmi_chg_jeita->dt.temp_tn1_thres)
			sw_jeita->sm = TEMP_TN1_TO_T0;
		else
			sw_jeita->sm = TEMP_BELOW_T0;
		
		pr_err("[SW_JEITA] tmp:%d sm:%d\n",
			nopmi_chg_jeita->battery_temp, sw_jeita->sm);
	}
}

int nopmi_chg_jeita_init(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	int rc = 0;
	g_nopmi_chg_jeita = nopmi_chg_jeita;

	pr_err("In %s: start\n",__func__);
	
	if (!nopmi_chg_jeita->sw_jeita ) {
		nopmi_chg_jeita->sw_jeita = kmalloc(sizeof(struct sw_jeita_data), GFP_KERNEL);
		if(!nopmi_chg_jeita->sw_jeita)
		{
			pr_err(" nopmi_chg_jeita_init Failed to allocate memory\n");
			return -ENOMEM;
		}
	}

	nopmi_chg_jeita->fcc_votable = find_votable("FCC"); //fast charging current
	nopmi_chg_jeita->fv_votable = find_votable("FV"); //Float voltage
	nopmi_chg_jeita->usb_icl_votable = find_votable("USB_ICL"); //input current limit
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	nopmi_chg_jeita->cp_ilim_votable = find_votable("CP_ILIM");
	nopmi_chg_jeita->chg_disable_votable = find_votable("CHG_DISABLE");
#endif/*CONFIG_HS_CHARGE_FG_FUNCTION*/
	nopmi_chg_jeita_state_init(nopmi_chg_jeita);
	
	INIT_DELAYED_WORK(&nopmi_chg_jeita->jeita_work, nopmi_chg_jeita_workfunc);

	return rc;
}

int nopmi_chg_jeita_deinit(struct nopmi_chg_jeita_st *nopmi_chg_jeita)
{
	int rc = 0;
	g_nopmi_chg_jeita = NULL;

	pr_err("In %s: start\n",__func__);
	
	if (!nopmi_chg_jeita->sw_jeita ) {
		cancel_delayed_work_sync(&nopmi_chg_jeita->jeita_work);
		kfree(nopmi_chg_jeita->sw_jeita);
	}
	return rc;

}


