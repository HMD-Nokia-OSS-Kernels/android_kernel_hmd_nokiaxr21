/*
 * Z350 QC driver
 *
 * Version: v1.0.0
 *
 * Copyright (C) 2021 Hisense Corporation, All rights reserved
 *
 *  Author: ZHAOTINGFA <zhaotingfa@hisense.com>
 *
 * This program is free software; you can redistribute  it and/or modify it
 * under  the terms of  the GNU General  Public License as published by the
 * Free Software Foundation;  either version 2 of the  License, or (at your
 * option) any later version.
 */

#define pr_fmt(fmt) "--PM-z350: %s: " fmt, __func__

#include <linux/interrupt.h>
#include <linux/i2c.h>
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/of_platform.h>
#include <linux/platform_device.h>
#include <linux/power_supply.h>
#include <linux/regmap.h>
#include <linux/gpio.h>
#include <linux/of_gpio.h>
#include <linux/device.h>
#include <linux/of_device.h>
#include <linux/of_irq.h>
#include <linux/workqueue.h>
#include <linux/pmic-voter.h>
#include <linux/string.h>
#include <linux/extcon.h>
//#include <linux/extcon-provider.h>
#include <linux/regulator/driver.h>
#include <linux/regulator/consumer.h>

#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
#define I2C_RETRY_CNT	3
#endif
extern void max77729_notify_apsd_complete(void);

#define z350_REG_0				0x0
#define z350_REG_1				0x1
#define z350_REG_2				0x2
#define z350_REG_3				0x3
#define z350_REG_4				0x4
#define z350_REG_5			      0x5  //enable hvdcp detect

#define z350_REG_11				0x11 //  charger_type
#define z350_REG_12				0x12 // vbus voltage ---16bit ADC value
#define z350_REG_73				0x73 // QC3 pulse mode ,200mv step ---16bit ADC value

enum z350_charger_type {
	NO_INPUT = 0,
	SDP_TYPE = 1,
	CDP_TYPE = 2,
	DCP_TYPE = 3,
	UNKNOWN_TYPE = 5,
	NON_STANDARD_TYPE = 6,
	OTG_TYPE = 7,
};

enum Z350_Charge_Type
{ 
     Z350_VBUS_Drop,    //0x00
     Z350_OCP,          //0x01
	Z350_Float,        //0x02
	Z350_SDP,          //0x03
	Z350_CDP,          //0x04
	Z350_DCP,          //0x05
	Z350_QC20,         //0x06
	Z350_QC30,         //0x07
	Z350_QC35_18W,     //0x08
	Z350_QC35_27W,     //0x09
	Z350_HVDCP = 0x10, //0x10,V1.1 revise
	Z350_Unknown,      //0x11,note:Z350 will not report this type
	Z350_QC35_40W,     //0x12
};

enum Z350_Charge_Status
{ 
    Z350_NO_Err,       //0x00
	Z350_QC30_Err,     //0x01,note:Z350 will not report this error
	Z350_QC20_Err,     //0x02
	Z350_QC35_Cap_Err, //0x03
	Z350_QC35_Det_Ok,  //0x04
};
enum z350_state {
	CHARGER_DISABLE = 0,
	CHARGER_PRE_CHARGE = 1,
	CHARGER_FAST_CHARGING = 2,
	CHARGER_TERMINATED = 3,
};


struct z350_info {
	struct i2c_client *client;
	struct device *dev;
	struct mutex lock;
	struct mutex dpdm_lock;
	struct extcon_dev *extcon;
	struct power_supply *psy_z350;
	struct power_supply *batt_psy;
	struct work_struct qc_detect_work;
	struct regulator	*dpdm_reg;
	bool dpdm_enabled;
	bool good_vbus_detected;
	bool charging;
	bool usb_mode;
	u32 limit;
	u32 charger_type;
	u32 charger_status;
	u32 batt_health_status;
	bool therm_status;
	bool vsys_status;
	u32 reset_gpio;
	u32 int_gpio;
	int int_irq;
	int voltage_max_microvolt;
};

struct z350_info *g_info=NULL;
bool z350_probe_done = false;
extern void max77729_notify_apsd_complete(void);
extern void max77729_cancel_apsd_check_work(void);
extern void max77729_reschedule_adapter_changed_work(void);
/*
static int z350_read(struct z350_info *info, u8 reg, u8 *data)
{
	int ret;

	ret = i2c_smbus_read_byte_data(info->client, reg);
	if (ret < 0)
		return ret;

	*data = ret;
	return 0;
}
*/

static int z350_write(struct z350_info *info, u8 reg, u8 data)
{
	return i2c_smbus_write_byte_data(info->client, reg, data);
}
/*

static int z350_update_bits(struct z350_info *info, u8 reg,
			       u8 mask, u8 data)
{
	u8 v;
	int ret;

	ret = z350_read(info, reg, &v);
	if (ret < 0)
		return ret;

	v &= ~mask;
	v |= (data & mask);

	return z350_write(info, reg, v);
}
*/

/*
static int z350_update_charger_status(struct z350_info *info)
{
	u8 reg_val;
	int ret;

	ret = z350_read(info, z350_REG_0, &reg_val);
	if (ret < 0)
		return ret;

	return ret;
}

static int z350_update_fault_status(struct z350_info *info)
{
	int ret =0;

	

	return ret;
}
*/

static int smblib_request_dpdm(struct z350_info *info, bool enable)
{
	int rc = 0;

	//if (chg->pr_swap_in_progress)
	//	return 0;

	/* fetch the DPDM regulator */
	if (!info->dpdm_reg && of_get_property(info->dev->of_node,
				"dpdm-supply", NULL)) {
		info->dpdm_reg = devm_regulator_get(info->dev, "dpdm");
		if (IS_ERR(info->dpdm_reg)) {
			rc = PTR_ERR(info->dpdm_reg);
			pr_err( "Couldn't get dpdm regulator rc=%d\n",
					rc);
			info->dpdm_reg = NULL;
			return rc;
		}
	}

	mutex_lock(&info->dpdm_lock);
	if (enable) {
		if (info->dpdm_reg && !info->dpdm_enabled) {
			pr_err("enabling DPDM regulator\n");
			rc = regulator_enable(info->dpdm_reg);
			if (rc < 0)
				pr_err(
					"Couldn't enable dpdm regulator rc=%d\n",
					rc);
			else
				info->dpdm_enabled = true;
		}
	} else {
		if (info->dpdm_reg && info->dpdm_enabled) {
			pr_err("disabling DPDM regulator\n");
			rc = regulator_disable(info->dpdm_reg);
			if (rc < 0)
				pr_err(
					"Couldn't disable dpdm regulator rc=%d\n",
					rc);
			else
				info->dpdm_enabled = false;
		}
	}
      mutex_unlock(&info->dpdm_lock);

	return rc;
}

void z350_request_smb_dpdm(bool enable)
{
     
      pr_err("z350_request_smb_dpdm = %d \n", enable);
      if (g_info != NULL)
	  	smblib_request_dpdm(g_info,enable); 
}


/*******************************************************************************
* Function Name  : Z350_Set_QC30_Vol
* Description    : QC3.0 voltage regulation function,200mV/step
                   Voltage regulation voltage instruction.
* Input            mode: 0x00 add pluse  0x01: decrease pluse
				   times: pluse number
* Return         : None
* Attention      : None

eg: Z350_Set_QC30_Vol(1,10);//…˝—π2V£¨10*200mV = 2V
    Z350_Set_QC30_Vol(0,10);//Ωµ—π2V£¨10*200mV = 2V
*******************************************************************************/
static int z350_set_qc30_voltage(struct z350_info *info, u8 mode ,u64 times)
{
	s32 ret = 0;
      u16 vbus_data=0;
      
	vbus_data = ((times & 0xff)<< 8) |((mode << 7) &0xff);// mode is bit 15, times is bit0-14,but the z350 is little edition
      pr_info("z350_set_qc30_voltage mode=%d  time = %d vbus_data =%d \n", mode, times,vbus_data );
	ret = i2c_smbus_write_word_data(info->client,z350_REG_73,vbus_data);
	if (ret < 0)
	{
           pr_info("z350_set_qc30_voltage error ret = %x \n", ret);     
	}

      return ret;   



}

/*******************************************************************************
* Function Name  : Z350_Set_QC35_Vol
* Description    : QC3.5(QC3+) voltage regulation function,20mV/step
                   Voltage regulation voltage instruction.
* Input            mode: 0x00 add pluse  0x01: decrease pluse
				   times: pluse number
* Return         : None
* Attention      : None

eg: Z350_Set_QC30_Vol(1,100);//…˝—π2V£¨100*20mV = 2V
    Z350_Set_QC30_Vol(0,100);//Ωµ—π2V£¨100*20mV = 2V
*******************************************************************************/
static void z350_set_qc35_vol(struct z350_info *info, uint8_t mode,uint16_t times)
{
	s32 ret = 0;
	u16 data;

	data = ((times & 0xff)<< 8) |((mode << 7) &0xff);// mode is bit 15, times is bit0-14,but the z350 is little edition
	pr_info("%s,Z350 write QC3.5 votage is %x ,mode %d, time  %d\n",__func__,data,mode,times);
	ret = i2c_smbus_write_word_data(info->client,0x83,data);
	if (ret < 0)
	{
           pr_info("z350_set_qc35_voltage error ret = %x \n", ret);
	}
}
//EXPORT_SYMBOL(z350_set_qc35_vol);
static int z350_charger_get_status(struct z350_info *info,
				      u32 *status)
{
	int ret= 0;
        // gpio =1 mean the z350 is not working 
        //gpio = 0 mean the z350 is working
       *status = gpio_get_value(info->reset_gpio);

	 pr_err("z350_charger_get_status= %d \n", *status);
	
	return ret;
}

static int z350_get_vbus_voltage(struct z350_info *info,
				      u64 *voltage)
{
	s32 ret = 0;
      u8 adc_high =0,adc_low=0;
      u64 vbus_vol;
	ret = i2c_smbus_read_word_data(info->client,z350_REG_12);
	if (ret < 0)
	{
           pr_info("z350_get_vbus_voltage error ret = %x \n", ret);
	     return ret;  
	}
      vbus_vol = ret;
      
	/*the vbus adc of the z350 is 10bit value and is little edition mode*/
	adc_high = ret & 0x0003;
	adc_low = (ret >> 8) & 0x00ff;
	
	*voltage = ((adc_high << 8) + adc_low)*2400>>7;  //(ADC_val*2400/2^10)*8 mV, µÁ◊Ë∑÷—π±» µº …œ «£®220+220+62£©/62 = 8.096±∂
      pr_info("z350_get_vbus_voltage adc val=%x  vol = %d \n", ret, *voltage );

	return 0;

}


static int z350_get_charger_type(struct z350_info *info,
				      u8 *charger_type, u8* status)
{
	s32 ret = 0;
      u8 z350_chg_type =0, z350_status=0;
#ifdef CONFIG_HS_CHARGE_FG_FUNCTION
	int i = 0;
	  
	for (i = 0; i < I2C_RETRY_CNT; ++i) {
		ret = i2c_smbus_read_word_data(info->client,z350_REG_11);
		if (ret >= 0)
			break;
		pr_info("z350_get_vbus_voltage error ret = %x,i2c_retry_cnt=%d\n",
			ret, i);
	}
#else
	ret = i2c_smbus_read_word_data(info->client,z350_REG_11);
#endif
	if (ret < 0)
	{
           pr_info("z350_get_charger_type error ret = %x \n", ret);
	     return ret;  
	}
      
	z350_status = (ret & 0xff00) >> 8;
	z350_chg_type = (ret ) & 0x00ff;

	if (0==z350_chg_type)
	{
	    pr_info(" charger type is 0, read again \n");
	    ret = i2c_smbus_read_word_data(info->client,z350_REG_11);
	    if (ret < 0)
	     {
                 pr_info("z350_get_vbus_voltage error ret = %x \n", ret);
	          return ret;  
	     }
	     z350_status = (ret & 0xff00) >> 8;
	     z350_chg_type = (ret ) & 0x00ff;
	}

	
	* charger_type = z350_chg_type;
	* status = z350_status;
 
      pr_info("z350_get_charger_type charger_type=%d  z350_status= %d \n", z350_chg_type, z350_status );

	return 0;

}




//static void qc_charger_detect_work(struct z350_info *info)
/*-----------------------------------------------*/
/*DO NOT USE POWE-Z WHEN WE TEST THE QC3 DETECT*/
/* when the z350 do the qc charger type detect ,we do not use powe-z */
/* becase POWE-Z will cause the qc detect faild*/
/*-----------------------------------------------*/
static void qc_charger_detect_work(struct work_struct *data)
{
	struct z350_info *info = container_of(data, struct z350_info, qc_detect_work);
	int ret;
	u64 vbus_voltage;
      static bool z350rerun_flag = false;
      u8 chg_type, chg_status;
	pr_info("qc_charger_detect_work\n");
	mutex_lock(&info->lock);
	ret = z350_get_vbus_voltage(info , &vbus_voltage);

      //ret = z350_read(info,z350_REG_11,&reg_val);

	 ret = z350_get_charger_type(info, &chg_type,&chg_status);
       /* if(chg_type == 0)
	      smblib_request_dpdm(info,false);
	 if((chg_type>0)&&(chg_type<6))
	 	{
	 	smblib_request_dpdm(info,true); 
	       max77729_notify_apsd_complete();
	 	}
	 if(chg_type == 16)
	 	//ret = z350_write(info,z350_REG_5,0x1); //enable hvdcp detect
        */
	  
	   switch(chg_type) {
	 	case Z350_VBUS_Drop:
			//smblib_request_dpdm(info,false);
			/*here we can not use concel work sync ,it will cause mutex dead lock*/
			//max77729_cancel_apsd_check_work();
			break;
		case Z350_OCP:
		case Z350_Float :
		case Z350_SDP :
		case Z350_CDP :
			max77729_notify_apsd_complete();
	             max77729_reschedule_adapter_changed_work();
		       break;
		case Z350_DCP :
			/*as the qualcom said ,request the dpdm will enable the regulator of the usbphy and set the dpdm as HIGH-Z status*/
			//smblib_request_dpdm(info,true); 
			max77729_notify_apsd_complete();
			max77729_reschedule_adapter_changed_work();
			break;
		case Z350_HVDCP :
			ret = z350_write(info,z350_REG_5,0x1); //enable hvdcp detect
			break;
		case Z350_QC20 :
			/*DO NOT USE POWE-Z WHEN WE TEST THE QC3 DETECT*/
	             max77729_reschedule_adapter_changed_work();
		      /*the z350 will default set the qc2 as 9v , no need to set the voltage of the qc2*/
			break;
		case Z350_QC30 :
			/*DO NOT USE POWE-Z WHEN WE TEST THE QC3 DETECT*/
	             max77729_reschedule_adapter_changed_work();
		       z350_set_qc30_voltage(info,1,10);//QC3 raise voltage to 7V
			break;
		case Z350_QC35_27W:
			max77729_reschedule_adapter_changed_work();
		       z350_set_qc35_vol(info,1,100);//QC35 raise voltage to 7V
	 	}

	    //if ( (chg_status == 0) || (z350rerun_flag == true)) 
	    //{
	    //    z350rerun_flag = false;
	    // } else {
	    if (chg_status != 0) {
		    if (true == z350rerun_flag)
		         z350rerun_flag = false;
		    else {
                      pr_info("z350 rerun\n");
		         ret = z350_write(info,z350_REG_4,0x1); //z350 soft reset
		         z350rerun_flag = true; //just rerun 1 time
		    }
	   }

	  info->charger_type = chg_type;
        mutex_unlock(&info->lock);
	  pr_info("qc_charger_type : %d \n", chg_type);
	
 
}
static irqreturn_t z350_irq_handler(int irq, void *data)
{
	struct z350_info *info = data;

	pr_info("z350_irq_handler\n");
	//delay 300ms to make sure charger type detected.
	schedule_work(&info->qc_detect_work);
      //qc_charger_detect_work(info);
	return IRQ_HANDLED;
}
static int z350_hw_init(struct z350_info *info)
{
	int ret = 0;

	pr_info("z350_hw_init\n");
       /*do the  Z350 reset */ 
	gpio_direction_output(info->reset_gpio, 1);

	msleep (50);

	gpio_direction_output(info->reset_gpio, 0);

	return ret;
}
static int qc_z350_usb_get_property(struct power_supply *psy,
					    enum power_supply_property psp,
					    union power_supply_propval *val)
{
	struct z350_info *info = power_supply_get_drvdata(psy);
	u32  status;
	int ret = 0;

	mutex_lock(&info->lock);

	switch (psp) {

	case POWER_SUPPLY_PROP_STATUS:
		ret = z350_charger_get_status(info, &status);
		if (ret)
			goto out;

		val->intval = status;
		break;

	case POWER_SUPPLY_PROP_TYPE:
		val->intval = info->charger_type;
		break;

	default:
		ret = -EINVAL;
	}

out:
	mutex_unlock(&info->lock);
	return ret;
}

static int qc_z350_usb_set_property(struct power_supply *psy,
				enum power_supply_property psp,
				const union power_supply_propval *val)
{
	struct z350_info *info = power_supply_get_drvdata(psy);
	int ret=0;

	mutex_lock(&info->lock);

	switch (psp) {

	case POWER_SUPPLY_PROP_STATUS:
		    if (val->intval == 2)    //when the value =2 ,the do the z350 hardreset
			ret = z350_hw_init(info);
		    else if (val->intval == 1) {
			pr_err("z350 stop work!\n");      //set the reset pin as 1 ,then the z350 stop work
			gpio_direction_output(info->reset_gpio, 1);
		    }
		    else if (val->intval == 0) {
			pr_err("z350 back to work!\n");      //set the reset pin as 0 ,then the z350 start back to work
			gpio_direction_output(info->reset_gpio, 0);
		    }
		    else 
		   	 ret = -EINVAL;
             
		break;

	default:
		ret = -EINVAL;
	}

	mutex_unlock(&info->lock);
	return ret;
}

static int qc_z350_property_is_writeable(struct power_supply *psy,
						 enum power_supply_property psp)
{
	int ret;

	switch (psp) {

	case POWER_SUPPLY_PROP_STATUS:

		ret = 1;
		break;

	default:
		ret = 0;
	}

	return ret;
}

static enum power_supply_property qcz350_usb_props[] = {
	POWER_SUPPLY_PROP_STATUS,
	POWER_SUPPLY_PROP_TYPE,
};

static const struct power_supply_desc qc_z350_desc = {
	.name			= "qc_z350",
	.type			= POWER_SUPPLY_TYPE_USB,
	.properties		= qcz350_usb_props,
	.num_properties		= ARRAY_SIZE(qcz350_usb_props),
	.get_property		= qc_z350_usb_get_property,
	.set_property		= qc_z350_usb_set_property,
	.property_is_writeable	= qc_z350_property_is_writeable,
};
/*
static void z350_determine_initial_status(struct z350_info *info)
{


	//delay work to make sure smb driver registered.
	schedule_delayed_work(&info->qc_detect_work, msecs_to_jiffies(5500));
}
*/


static int z350_parse_dt(struct device *dev,
		struct z350_info *info)
{
	struct device_node *np = dev->of_node;
	int ret = 0;

      pr_info("z350_parse_dt \n");
	/*z350_reset_gpio*/
	ret = of_get_named_gpio(np, "qc,reset-gpio", 0);
	info->reset_gpio = ret;
	if(!gpio_is_valid(info->reset_gpio)) {
		dev_err(dev, "invalid z350_reset_gpio gpio: %d\n", ret);
		return ret;
	}
	ret = gpio_request(info->reset_gpio, "z350_reset_gpio");
	if (ret < 0) {
		dev_err(dev,
			"gpio %d request failed. ret=%d\n", info->reset_gpio, ret);
		return ret;
	}

	/*z350_int_gpio*/
	ret = of_get_named_gpio(np, "qc,int-gpio", 0);
	info->int_gpio = ret;
	if(!gpio_is_valid(info->int_gpio)) {
		dev_err(dev, "invalid z350_int_gpio. ret=%d\n", ret);
		return ret;
	}
	ret = gpio_request(info->int_gpio, "z350_int_gpio");
	if (ret < 0) {
		dev_err(dev,
			"gpio %d request failed. ret=%d\n", info->int_gpio, ret);
		return ret;
	}
	return ret;
}
/*
static const unsigned int usb_phy_extcon_cable[] = {
	EXTCON_USB,
	EXTCON_USB_HOST,
	EXTCON_NONE,
};

static int z350_usb_extcon_register(struct sgm41512_charger_info *info)
{
	int ret;

	//Register extcon to notify USB driver 
	info->extcon = devm_extcon_dev_allocate(info->dev, usb_phy_extcon_cable);
	if (IS_ERR(info->extcon)) {
		dev_err(info->dev, "failed to allocate extcon device\n");
		return PTR_ERR(info->extcon);
	}

	ret = devm_extcon_dev_register(info->dev, info->extcon);
	if (ret) {
		dev_err(info->dev, "failed to register extcon device\n");
		return ret;
	}

	extcon_set_property_capability(info->extcon, EXTCON_USB,
			EXTCON_PROP_USB_TYPEC_POLARITY);
	extcon_set_property_capability(info->extcon, EXTCON_USB,
			EXTCON_PROP_USB_SS);
	extcon_set_property_capability(info->extcon, EXTCON_USB_HOST,
			EXTCON_PROP_USB_TYPEC_POLARITY);
	extcon_set_property_capability(info->extcon, EXTCON_USB_HOST,
			EXTCON_PROP_USB_SS);

	return 0;
}
*/
static int z350_probe(struct i2c_client *client,
		const struct i2c_device_id *id)
{
	struct i2c_adapter *adapter = to_i2c_adapter(client->dev.parent);
	struct device *dev = &client->dev;
	struct power_supply_config z350_cfg = { };
	struct z350_info *info;
	int ret;

	if (!i2c_check_functionality(adapter, I2C_FUNC_SMBUS_BYTE_DATA)) {
		dev_err(dev, "No support for SMBUS_BYTE_DATA\n");
		return -ENODEV;
	}

	info = devm_kzalloc(dev, sizeof(*info), GFP_KERNEL);
	if (!info)
		return -ENOMEM;
	info->client = client;
	info->dev = dev;
	info->dpdm_enabled=false;

	ret = z350_parse_dt(dev, info);
	if (ret) {
		dev_err(dev,"z350_parse_dt() err\n");
		goto err_parse_dt;
	}

	mutex_init(&info->dpdm_lock);
	mutex_init(&info->lock);
	INIT_WORK(&info->qc_detect_work, qc_charger_detect_work);

	info->int_irq = gpio_to_irq(info->int_gpio);
	ret = request_threaded_irq(info->int_irq,
			NULL,
			z350_irq_handler,
			IRQF_TRIGGER_FALLING | IRQF_ONESHOT,
			 "z350_irq", info);
	if (ret) {
		dev_err(dev, "request z350_irq failed\n");
		goto err_parse_dt;
	}

	z350_cfg.drv_data = info;
	z350_cfg.of_node = dev->of_node;
	info->psy_z350 = devm_power_supply_register(dev,
						   &qc_z350_desc,
						   &z350_cfg);
	if (IS_ERR(info->psy_z350)) {
		dev_err(dev, "failed to register power supply\n");
		goto err_parse_dt;
	}
      /*
	ret = z350_usb_extcon_register(info);
	if (ret) {
		dev_err(dev, "request sgm41512_usb_extcon_register failed\n");
		goto err_parse_dt;
	}
      */
	ret = z350_hw_init(info);
	if (ret) {
		dev_err(dev, "z350_hw_init failed\n");
		goto err_parse_dt;
	}

	//z350_determine_initial_status(info);

	enable_irq_wake(info->int_irq);
	
      g_info= info;
	z350_probe_done = true;
	pr_info("z350_probe success\n");
	return 0;

err_parse_dt:
	devm_kfree(dev, info);

	return ret;
}

static int z350_remove(struct i2c_client *client)
{
	struct z350_info *info = i2c_get_clientdata(client);

	if (!IS_ERR_OR_NULL(info)) {
		cancel_work_sync(&info->qc_detect_work);
		devm_kfree(&client->dev, info);
	}

	return 0;
}

static const struct i2c_device_id z350_i2c_id[] = {
	{"qc_z350", 0},
	{}
};

static const struct of_device_id qc_z350_of_match[] = {
	{ .compatible = "qc,z350", },
	{ }
};

MODULE_DEVICE_TABLE(of, qc_z350_of_match);

static struct i2c_driver qc_z350_driver = {
	.driver = {
		.name = "qc_z350",
		.of_match_table = qc_z350_of_match,
	},
	.probe = z350_probe,
	.remove = z350_remove,
	.id_table = z350_i2c_id,
};
static int __init z350_i2c_init(void)
{
	pr_info("%s\n" , __func__);
	return i2c_add_driver(&qc_z350_driver);
}
/* init early so consumer devices can complete system boot */
//subsys_initcall(max77729_i2c_init);
late_initcall_sync(z350_i2c_init);
static void __exit z350_i2c_exit(void)
{
	i2c_del_driver(&qc_z350_driver);
}
module_exit(z350_i2c_exit);
//module_i2c_driver(qc_z350_driver);

MODULE_DESCRIPTION("Z350 QC Driver");
MODULE_AUTHOR("zhaotingfa@hisense.com");
MODULE_LICENSE("GPL v2");
