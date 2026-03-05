
/*******************************************************************************
* Copyright (C) 2021 Maxim Integrated Products, Inc., All Rights Reserved.
*
* Permission is hereby granted, free of charge, to any person obtaining a
* copy of this software and associated documentation files (the "Software"),
* to deal in the Software without restriction, including without limitation
* the rights to use, copy, modify, merge, publish, distribute, sublicense,
* and/or sell copies of the Software, and to permit persons to whom the
* Software is furnished to do so, subject to the following conditions:
*
* The above copyright notice and this permission notice shall be included
* in all copies or substantial portions of the Software.
*
* THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS
* OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF
* MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT.
* IN NO EVENT SHALL MAXIM INTEGRATED BE LIABLE FOR ANY CLAIM, DAMAGES
* OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE,
* ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR
* OTHER DEALINGS IN THE SOFTWARE.
*
* Except as contained in this notice, the name of Maxim Integrated
* Products, Inc. shall not be used except as stated in the Maxim Integrated
* Products, Inc. Branding Policy.
*
* The mere transfer of this software does not imply any licenses
* of trade secrets, proprietary technology, copyrights, patents,
* trademarks, maskwork rights, or any other form of intellectual
* property whatsoever. Maxim Integrated Products, Inc. retains all
* ownership rights.
*******************************************************************************
*/
#include <linux/init.h>
#include <linux/module.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/delay.h>
#include <linux/interrupt.h>
#include <linux/mod_devicetable.h>
#include <linux/power_supply.h>
#include <linux/of.h>
#include <linux/irq.h>
#include <linux/gpio.h>
#include <linux/mfd/max77729-private.h>
#include <linux/platform_device.h>
#include <linux/workqueue.h>
#include <linux/qti_power_supply.h>
#include <linux/usb/typec.h>
#include <linux/usb/typec/maxim/max77729_usbc.h>
#include <linux/usb/typec/maxim/max77729_alternate.h>

extern void stop_usb_host(void *data);
extern void stop_usb_peripheral(void *data);
extern void start_usb_host(void *data, bool ss);
extern void start_usb_peripheral(void *data);

extern struct max77729_usbc_platform_data *g_usbc_data;
#ifdef CONFIG_TOUCHSCREEN_USB_CHECK
int usb_flag_focal;
#endif /* CONFIG_TOUCHSCREEN_USB_CHECK */
#ifdef CONFIG_QC_Z350
extern bool z350_probe_done;
extern void z350_request_smb_dpdm(bool enable);   
void max77729_set_Z350_reset_status(int enable)
{

      union power_supply_propval val = {0,};
      if (!g_usbc_data->z350_psy)
		  g_usbc_data->z350_psy = power_supply_get_by_name("qc_z350");

      val.intval = enable;
	
      if (g_usbc_data->z350_psy)
	        power_supply_set_property(g_usbc_data->z350_psy,
                           POWER_SUPPLY_PROP_STATUS, &val);
        pr_err("set z350 status :%d\n", val.intval);
}
void max77729_cancel_apsd_check_work(void)
{
      msg_maxim(" %s:\n",__func__);
	cancel_delayed_work_sync(&g_usbc_data->apsd_recheck_work);
}

void max77729_notify_apsd_complete(void)
{

    msg_maxim(" %s:\n",__func__);

    complete(&g_usbc_data->apsd_done_complete);
}
EXPORT_SYMBOL(max77729_notify_apsd_complete);

static void max77729_apsd_recheck_work(struct work_struct *work)
{
	struct max77729_usbc_platform_data *usbc_data = container_of(work, struct max77729_usbc_platform_data,
							apsd_recheck_work.work);
		struct max77729_cc_data *cc_data = usbc_data->cc_data;
    union power_supply_propval val = {0};
    static u8 check_cnt = 0;
    int ret = 0;


    pr_err("77729 %s: sourceOrSink:%d,  check_cnt:%d\n",
                    __func__, cc_data->ccstat ,check_cnt);

    if (cc_data->ccstat == cc_SINK) {
        msg_maxim("77729 %s wait for APSD complete\n", __func__);
        ret = wait_for_completion_timeout(&usbc_data->apsd_done_complete, msecs_to_jiffies(500));
         if (!usbc_data->z350_psy)
		usbc_data->z350_psy = power_supply_get_by_name("qc_z350");
         if (usbc_data->z350_psy)
	          power_supply_get_property(usbc_data->z350_psy,
                           POWER_SUPPLY_PROP_TYPE, &val);
        pr_err("z350 %s:Charger type:%d\n", __func__, val.intval);

        if(!ret && check_cnt <= 2) {
            pr_err("77729 %s wait APSD timeout, schedule re-check\n", __func__);
            schedule_delayed_work(&usbc_data->apsd_recheck_work, msecs_to_jiffies(200));
            check_cnt++;
            return;
        } else {

            if(val.intval == Z350_SDP || val.intval == Z350_CDP) 
		{
               	max77729_vbus_turn_on_ctrl(usbc_data, OFF, true);
			z350_request_smb_dpdm(false);
			start_usb_peripheral(usbc_data);
			max77729_notify_rp_current_level(usbc_data);
                   pr_info("77729 %s start_usb_peripheral\n", __func__);
                
            }

        }
    }
    check_cnt = 0;
}
static void max77729_start_device_work(struct work_struct *work)
{
      struct max77729_usbc_platform_data *usbc_data = container_of(work, struct max77729_usbc_platform_data,
							start_device_work.work);
      z350_request_smb_dpdm(true);
      max77729_set_Z350_reset_status(2);
      max77729_cancel_apsd_check_work();
	schedule_delayed_work(&usbc_data->apsd_recheck_work, 0);
}
#endif
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
extern bool max77729_charger_probe_done;
static void max77729_start_host_work(struct work_struct *work)
{
      struct max77729_usbc_platform_data *usbc_data = container_of(work, struct max77729_usbc_platform_data,
							start_host_work.work);
       max77729_vbus_turn_on_ctrl(usbc_data, ON, false);
	start_usb_host(usbc_data, true);
}
#endif /* CONFIG_HS_CHARGE_FG_FUNCTION */
int max77729_process_check_accessory(void *data){
	//to do something.
	struct max77729_usbc_platform_data *usbc_data = data;
	if (!usbc_data->usb_psy){
		usbc_data->usb_psy = power_supply_get_by_name("usb");
		pr_err("%s try get usb psy\n", __func__);
	}
	if (usbc_data->usb_psy) {
           power_supply_changed(usbc_data->usb_psy);
		pr_err("%s power supply changed usb psy.\n", __func__);
	}

	return 0;
}


void max77729_dp_detach(void *data)
{
	struct max77729_usbc_platform_data *usbpd_data = data;
	pr_info("%s: dp_is_connect %d\n", __func__, usbpd_data->dp_is_connect);
	usbpd_data->dp_is_connect = 0;
	usbpd_data->dp_hs_connect = 0;
	usbpd_data->is_sent_pin_configuration = 0;
}

static irqreturn_t max77729_vconncop_irq(int irq, void *data)
{
	struct max77729_usbc_platform_data *usbc_data = data;
	struct max77729_cc_data *cc_data = usbc_data->cc_data;
	max77729_read_reg(usbc_data->muic, REG_CC_STATUS1, &cc_data->cc_status1);
	cc_data->vconnocp = (cc_data->cc_status1 & BIT_VCONNOCPI)
			>> FFS(BIT_VCONNOCPI);
	msg_maxim("New VCONNOCP Status Interrupt (%d)",
		cc_data->vconnocp);
	return IRQ_HANDLED;
}

static irqreturn_t max77729_vsafe0v_irq(int irq, void *data)
{
	struct max77729_usbc_platform_data *usbc_data = data;
	struct max77729_cc_data *cc_data = usbc_data->cc_data;
	u8 ccpinstat = 0;
	/* pr_debug("%s: IRQ(%d)_IN\n", __func__, irq); */
	max77729_read_reg(usbc_data->muic, REG_BC_STATUS, &cc_data->bc_status);
	max77729_read_reg(usbc_data->muic, REG_CC_STATUS0, &cc_data->cc_status0);
	max77729_read_reg(usbc_data->muic, REG_CC_STATUS1, &cc_data->cc_status1);
	ccpinstat = (cc_data->cc_status0 & BIT_CCPinStat)
				>> FFS(BIT_CCPinStat);
	cc_data->vsafe0v = (cc_data->cc_status1 & BIT_VSAFE0V)
				>> FFS(BIT_VSAFE0V);

	msg_maxim("New VSAFE0V Status Interrupt (%d)",
		cc_data->vsafe0v);
	/* pr_debug("%s: IRQ(%d)_OUT\n", __func__, irq); */

	return IRQ_HANDLED;
}


static irqreturn_t max77729_ccpinstat_irq(int irq, void *data)
{
	struct max77729_usbc_platform_data *usbc_data = data;
	struct max77729_cc_data *cc_data = usbc_data->cc_data;
	/* union power_supply_propval val; */
	u8 ccpinstat = 0;

	max77729_read_reg(usbc_data->muic, REG_CC_STATUS0, &cc_data->cc_status0);

	/* pr_debug("%s: IRQ(%d)_IN\n", __func__, irq); */
	ccpinstat = (cc_data->cc_status0 & BIT_CCPinStat)
		>> FFS(BIT_CCPinStat);

	switch (ccpinstat) {
	case NO_DETERMINATION:
			msg_maxim("CCPINSTAT (NO_DETERMINATION)");
			break;
	case CC1_ACTIVE:
			msg_maxim("CCPINSTAT (CC1_ACTIVE)");
			break;

	case CC2_ACTVIE:
			msg_maxim("CCPINSTAT (CC2_ACTIVE)");
			break;

	default:
			msg_maxim("CCPINSTAT [%d]", ccpinstat);
			break;

	}
	cc_data->ccpinstat = ccpinstat;
	usbc_data->cc_pin_status  = ccpinstat;
	return IRQ_HANDLED;
}

static irqreturn_t max77729_ccistat_irq(int irq, void *data)
{
	struct max77729_usbc_platform_data *usbc_data = data;
	struct max77729_cc_data *cc_data = usbc_data->cc_data;
#if defined CONFIG_EXTCON_QC__
	union extcon_property_value eval;
#endif
	u8 ccistat = 0;

	max77729_read_reg(usbc_data->muic, REG_CC_STATUS0, &cc_data->cc_status0);
	pr_debug("%s: IRQ(%d)_IN\n", __func__, irq);
	ccistat = (cc_data->cc_status0 & BIT_CCIStat) >> FFS(BIT_CCIStat);
	switch (ccistat) {
	case NOT_IN_UFP_MODE:
		msg_maxim("Not in UFP");
		usbc_data->typec_accessory_enter_mode = QTI_POWER_SUPPLY_TYPEC_SINK;
		break;

	case CCI_500mA:
		msg_maxim("Vbus Current is 500mA!");
		usbc_data->typec_accessory_enter_mode = QTI_POWER_SUPPLY_TYPEC_SOURCE_DEFAULT;
		break;

	case CCI_1_5A:
		msg_maxim("Vbus Current is 1.5A!");
		usbc_data->typec_accessory_enter_mode = QTI_POWER_SUPPLY_TYPEC_SOURCE_MEDIUM;
		break;

	case CCI_3_0A:
		msg_maxim("Vbus Current is 3.0A!");
		usbc_data->typec_accessory_enter_mode = QTI_POWER_SUPPLY_TYPEC_SOURCE_HIGH;
		break;

	default:
		msg_maxim("CCINSTAT(Never Call this routine) !");
		break;

	}
	cc_data->ccistat = ccistat;
	pr_debug("%s: IRQ(%d)_OUT cc_data->ccistat %d\n", __func__, irq,cc_data->ccistat);

#if defined CONFIG_EXTCON_QC__
	eval.intval = cc_data->ccistat > CCI_500mA ? 1 : 0;
	extcon_set_property(usbc_data->extcon, EXTCON_USB, EXTCON_PROP_USB_TYPEC_MED_HIGH_CURRENT, eval);
#endif	
	max77729_notify_rp_current_level(usbc_data);

	return IRQ_HANDLED;
}


static irqreturn_t max77729_ccvnstat_irq(int irq, void *data)
{
	struct max77729_usbc_platform_data *usbc_data = data;
	struct max77729_cc_data *cc_data = usbc_data->cc_data;
	u8 ccvcnstat = 0;

	max77729_read_reg(usbc_data->muic, REG_CC_STATUS0, &cc_data->cc_status0);

	pr_debug("%s: IRQ(%d)_IN\n", __func__, irq);
	ccvcnstat = (cc_data->cc_status0 & BIT_CCVcnStat) >> FFS(BIT_CCVcnStat);

	switch (ccvcnstat) {
	case 0:
		msg_maxim("Vconn Disabled");
		if (cc_data->current_vcon != OFF) {
			cc_data->previous_vcon = cc_data->current_vcon;
			cc_data->current_vcon = OFF;
		}
		break;

	case 1:
		msg_maxim("Vconn Enabled");
		if (cc_data->current_vcon != ON) {
			cc_data->previous_vcon = cc_data->current_vcon;
			cc_data->current_vcon = ON;
		}
		break;

	default:
		msg_maxim("ccvnstat(Never Call this routine) !");
		break;

	}
	cc_data->ccvcnstat = ccvcnstat;
	pr_debug("%s: IRQ(%d)_OUT\n", __func__, irq);


	return IRQ_HANDLED;
}

static void max77729_ccstat_irq_handler(void *data, int irq)
{
	struct max77729_usbc_platform_data *usbc_data = data;
	struct max77729_cc_data *cc_data = usbc_data->cc_data;
	u8 ccstat = 0;

	/* int prev_power_role = usbc_data->typec_power_role; */
	/* union power_supply_propval val; */

	max77729_read_reg(usbc_data->muic, REG_CC_STATUS0, &cc_data->cc_status0);
	ccstat =  (cc_data->cc_status0 & BIT_CCStat) >> FFS(BIT_CCStat);
	msg_maxim("ccstat %d\n",ccstat);
	if (ccstat == cc_RFU)
		ccstat = cc_SINK;
	if (irq == CCIC_IRQ_INIT_DETECT) {
		if (ccstat == cc_SINK)
			msg_maxim("initial time : SNK");
		else
			return;
	}
	cc_data->ccstat = ccstat;
	if (ccstat == cc_No_Connection)
		usbc_data->pd_state = max77729_State_PE_Initial_detach;
	else if (ccstat == cc_SOURCE)
		usbc_data->pd_state = max77729_State_PE_SRC_Send_Capabilities;
	else if (ccstat == cc_SINK)
		usbc_data->pd_state = max77729_State_PE_SNK_Wait_for_Capabilities;


	if (!ccstat) {
		if (usbc_data->plug_attach_done) {
			pr_err("PLUG_DETACHED ---");
				usbc_data->typec_power_role = TYPEC_SINK;
				usbc_data->typec_data_role = TYPEC_DEVICE;
				usbc_data->pwr_opmode = TYPEC_PWR_MODE_USB;
			if (usbc_data->typec_try_state_change == TRY_ROLE_SWAP_PR ||
				usbc_data->typec_try_state_change == TRY_ROLE_SWAP_DR) {
				/* Role change try and new mode detected */
				pr_err("typec_reverse_completion, detached while pd_swap");
				usbc_data->typec_try_state_change = TRY_ROLE_SWAP_NONE;
				complete(&usbc_data->typec_reverse_completion);
			}

			if (usbc_data->pd_data->current_dr == UFP)
				stop_usb_peripheral(usbc_data);
			else if (usbc_data->pd_data->current_dr == DFP)
				stop_usb_host(usbc_data);

			usbc_data->plug_attach_done = 0;
			usbc_data->is_hvdcp = false;
			usbc_data->cc_data->current_pr = 0xFF;
			usbc_data->pd_data->current_dr = 0xFF;
			usbc_data->cc_data->current_vcon = 0xFF;
			usbc_data->detach_done_wait = 1;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			typec_set_pwr_role(usbc_data->port, TYPEC_SINK);
			typec_set_data_role(usbc_data->port, TYPEC_DEVICE);
#endif
		}
	} else {
		if (!usbc_data->plug_attach_done) {
			pr_err("PLUG_ATTACHED +++");
			usbc_data->plug_attach_done = 1;
		}
	}

	switch (ccstat) {
	case cc_No_Connection:
			pr_err("ccstat : cc_No_Connection");
			usbc_data->adapter_svid	= 0x0;
			usbc_data->adapter_id	= 0x0;
			usbc_data->xid	= 0x0;
			usbc_data->send_vdm_identity = 0;
			usbc_data->sink_Ready = false;
			usbc_data->source_Ready = false;
			if (usbc_data->typec_try_pps_enable == TRY_PPS_ENABLE){
				usbc_data->typec_try_pps_enable = TRY_PPS_NONE;
				complete(&usbc_data->pps_in_wait);
			}

			usbc_data->src_cap_flag = 0x0;
			usbc_data->pd_data->cc_status = CC_NO_CONN;
			usbc_data->typec_accessory_enter_mode = QTI_POWER_SUPPLY_TYPEC_NONE;
			usbc_data->pn_flag = false;
			usbc_data->pd_support = false;
			usbc_data->srcccap_request_retry = false;
			usbc_data->acc_type = 0;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			usbc_data->cc_sink = false;
#endif
			if (!usbc_data->typec_try_state_change)
				max77729_usbc_clear_queue(usbc_data);

			usbc_data->typec_power_role = TYPEC_SINK;
#ifdef CONFIG_QC_Z350
                   max77729_cancel_apsd_check_work();
                   pr_err("cc out ,then set the z350 reset into normal work!\n");
                   z350_request_smb_dpdm(false);
		      max77729_set_Z350_reset_status(0);
#endif
			max77729_detach_pd(usbc_data);
			usbc_data->pd_pr_swap = cc_No_Connection;
			max77729_vbus_turn_on_ctrl(usbc_data, OFF, false);
			cancel_delayed_work(&usbc_data->vbus_hard_reset_work);
			max77729_process_check_accessory(usbc_data);
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			if (usbc_data->partner) {
				typec_unregister_partner(usbc_data->partner);
				usbc_data->partner=NULL;
			}
#endif
			break;
	case cc_SINK:
			pr_err("ccstat : cc_SINK");
			usbc_data->pd_data->cc_status = CC_SNK;
			usbc_data->pn_flag = false;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
			usbc_data->cc_sink = true;
#endif
			usbc_data->typec_power_role = TYPEC_SINK;
			if (cc_data->current_pr != SNK) {
				cc_data->previous_pr = cc_data->current_pr;
				cc_data->current_pr = SNK;
				/* if (prev_power_role == TYPEC_SOURCE) */

			}
#ifdef CONFIG_QC_Z350
                   if (z350_probe_done) {
			      pr_err("cc sink in ,then set the z350 hard reset!\n");
                         z350_request_smb_dpdm(true);
                         max77729_set_Z350_reset_status(2);
                         max77729_cancel_apsd_check_work();
			      schedule_delayed_work(&usbc_data->apsd_recheck_work, 0);
		       } else {
                          pr_err("cc sink in , z350 not ready , schedule work\n");
				 schedule_delayed_work(&usbc_data->start_device_work,msecs_to_jiffies(1500));
			 }
#else
			max77729_vbus_turn_on_ctrl(usbc_data, OFF, true);
			start_usb_peripheral(usbc_data);
			max77729_notify_rp_current_level(usbc_data);
#endif
			break;
	case cc_SOURCE:
			pr_err("ccstat : cc_SOURCE");
			usbc_data->pd_data->cc_status = CC_SRC;
			usbc_data->pn_flag = false;
			usbc_data->srcccap_request_retry = false;

			usbc_data->typec_power_role = TYPEC_SOURCE;
			if (cc_data->current_pr != SRC) {
				cc_data->previous_pr = cc_data->current_pr;
				cc_data->current_pr = SRC;

				/* if (prev_power_role == TYPEC_SINK) */
			}
#ifdef CONFIG_QC_Z350
                   pr_err("cc source in ,then the z350 can not work!\n");
                   max77729_set_Z350_reset_status(1);
#endif
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
                   if (max77729_charger_probe_done)
			      schedule_delayed_work(&usbc_data->start_host_work,msecs_to_jiffies(10));
		      else
                         schedule_delayed_work(&usbc_data->start_host_work,msecs_to_jiffies(1500));
#else /*CONFIG_HS_CHARGE_FG_FUNCTION*/
			max77729_vbus_turn_on_ctrl(usbc_data, ON, false);
			start_usb_host(usbc_data, true);
#endif /*CONFIG_HS_CHARGE_FG_FUNCTION*/

			break;
	case cc_Audio_Accessory:
			pr_err("ccstat : cc_Audio_Accessory");
			usbc_data->acc_type = 1;
			usbc_data->typec_accessory_enter_mode =QTI_POWER_SUPPLY_TYPEC_SINK_AUDIO_ADAPTER;
			max77729_process_check_accessory(usbc_data);
			break;
	case cc_Debug_Accessory:
			pr_err("ccstat : cc_Debug_Accessory");
			usbc_data->typec_accessory_enter_mode =QTI_POWER_SUPPLY_TYPEC_SINK_DEBUG_ACCESSORY;
			break;
	case cc_Error:
			pr_err("ccstat : cc_Error");
			break;
	case cc_Disabled:
			pr_err("ccstat : cc_Disabled");
			break;
	case cc_RFU:
			pr_err("ccstat : cc_RFU");
			break;
	default:
			break;
	}
#ifdef CONFIG_TOUCHSCREEN_USB_CHECK
		usb_flag_focal = ccstat;
		pr_err("%s:Touchscreen usb check usb_flag_focal = %d\n", __func__, usb_flag_focal);
		schedule_work(&usbc_data->ctp_work);
#endif /* CONFIG_TOUCHSCREEN_USB_CHECK */

}
#ifdef CONFIG_TOUCHSCREEN_USB_CHECK
#ifdef CONFIG_TOUCHSCREEN_FTS_FH
extern int ctp_work_with_ac_usb_plugin_ftp(int);
#endif
static void smb_ctp_work(struct work_struct *work)
{
#ifdef CONFIG_TOUCHSCREEN_FTS_FH
	ctp_work_with_ac_usb_plugin_ftp((usb_flag_focal ? 1 : 0));
#endif
}
#endif /* CONFIG_TOUCHSCREEN_USB_CHECK */

static irqreturn_t max77729_ccstat_irq(int irq, void *data)
{
	pr_debug("%s: IRQ(%d)_IN\n", __func__, irq);
	max77729_ccstat_irq_handler(data, irq);
	pr_debug("%s: IRQ(%d)_OUT\n", __func__, irq);
	return IRQ_HANDLED;
}

int max77729_cc_init(struct max77729_usbc_platform_data *usbc_data)
{
	struct max77729_cc_data *cc_data = NULL;
	int ret;

	msg_maxim("IN");

	cc_data = usbc_data->cc_data;
#ifdef CONFIG_QC_Z350
      if (!usbc_data->z350_psy)
		usbc_data->z350_psy = power_supply_get_by_name("qc_z350");
	init_completion(&usbc_data->apsd_done_complete);
	INIT_DELAYED_WORK(&usbc_data->apsd_recheck_work, max77729_apsd_recheck_work);
	INIT_DELAYED_WORK(&usbc_data->start_device_work, max77729_start_device_work);
#endif
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	INIT_DELAYED_WORK(&usbc_data->start_host_work, max77729_start_host_work);
#endif /* CONFIG_HS_CHARGE_FG_FUNCTION */
	cc_data->irq_vconncop = usbc_data->irq_base + MAX77729_CC_IRQ_VCONNCOP_INT;
	if (cc_data->irq_vconncop) {
		ret = request_threaded_irq(cc_data->irq_vconncop,
			   NULL, max77729_vconncop_irq,
			   0,
			   "cc-vconncop-irq", usbc_data);
		if (ret) {
			pr_err("%s: Failed to Request IRQ (%d)\n", __func__, ret);
			goto err_irq;
		}
	}

	cc_data->irq_vsafe0v = usbc_data->irq_base + MAX77729_CC_IRQ_VSAFE0V_INT;
	if (cc_data->irq_vsafe0v) {
		ret = request_threaded_irq(cc_data->irq_vsafe0v,
			   NULL, max77729_vsafe0v_irq,
			   0,
			   "cc-vsafe0v-irq", usbc_data);
		if (ret) {
			pr_err("%s: Failed to Request IRQ (%d)\n", __func__, ret);
			goto err_irq;
		}
	}

	cc_data->irq_ccpinstat = usbc_data->irq_base + MAX77729_CC_IRQ_CCPINSTAT_INT;
	if (cc_data->irq_ccpinstat) {
		ret = request_threaded_irq(cc_data->irq_ccpinstat,
			   NULL, max77729_ccpinstat_irq,
			   0,
			   "cc-ccpinstat-irq", usbc_data);
		if (ret) {
			pr_err("%s: Failed to Request IRQ (%d)\n", __func__, ret);
			goto err_irq;
		}
	}
	cc_data->irq_ccistat = usbc_data->irq_base + MAX77729_CC_IRQ_CCISTAT_INT;
	if (cc_data->irq_ccistat) {
		ret = request_threaded_irq(cc_data->irq_ccistat,
			   NULL, max77729_ccistat_irq,
			   0,
			   "cc-ccistat-irq", usbc_data);
		if (ret) {
			pr_err("%s: Failed to Request IRQ (%d)\n", __func__, ret);
			goto err_irq;
		}
	}
	cc_data->irq_ccvcnstat = usbc_data->irq_base + MAX77729_CC_IRQ_CCVCNSTAT_INT;
	if (cc_data->irq_ccvcnstat) {
		ret = request_threaded_irq(cc_data->irq_ccvcnstat,
			   NULL, max77729_ccvnstat_irq,
			   0,
			   "cc-ccvcnstat-irq", usbc_data);
		if (ret) {
			pr_err("%s: Failed to Request IRQ (%d)\n", __func__, ret);
			goto err_irq;
		}
	}
	cc_data->irq_ccstat = usbc_data->irq_base + MAX77729_CC_IRQ_CCSTAT_INT;
	if (cc_data->irq_ccstat) {
		ret = request_threaded_irq(cc_data->irq_ccstat,
			   NULL, max77729_ccstat_irq,
			   0,
			   "cc-ccstat-irq", usbc_data);
		if (ret) {
			pr_err("%s: Failed to Request IRQ (%d)\n", __func__, ret);
			goto err_irq;
		}
	}
	/* check CC Pin state for cable attach booting scenario */
	max77729_ccstat_irq_handler(usbc_data, CCIC_IRQ_INIT_DETECT);
	msg_maxim("OUT");
#ifdef CONFIG_TOUCHSCREEN_USB_CHECK
		INIT_WORK(&usbc_data->ctp_work, smb_ctp_work);
#endif /* CONFIG_TOUCHSCREEN_USB_CHECK */

	return 0;

err_irq:
	kfree(cc_data);
	return ret;

}
