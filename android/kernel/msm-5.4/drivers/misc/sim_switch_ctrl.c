/*
 * Copyright (C) 2016-2018 Hisense, Inc.
 *
 *
 * This software is licensed under the terms of the GNU General Public
 * License version 2, as published by the Free Software Foundation, and
 * may be copied, distributed, and modified under those terms.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/fs.h>
#include <linux/string.h>
#include <linux/pm.h>
#include <linux/delay.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/regulator/consumer.h>
#include <linux/his_debug_base.h>
#ifdef CONFIG_SDCARD_REPORT
#include <linux/interrupt.h>
extern void sdcard_input(void);
extern void sdcard_output(void);
#endif /* CONFIG_SDCARD_REPORT */

#define OEMINFO_PARTITION       "/dev/block/bootdevice/by-name/oemowninfo"
#define ESIM_OFFSET       (1025*1024)+96

struct sim_switch_driver_data {
	int sim_switch_pin;
      int sim_num;
	int sim_switch_val;
	int sd_tray_pin;

};
static struct sim_switch_driver_data sim_switch_pdata={0};

int __init boot_esim_flag_init(char *s)
{
      if (!strcmp(s, "SP"))
		sim_switch_pdata.sim_switch_val= 0;
	else if (!strcmp(s, "SE"))
		sim_switch_pdata.sim_switch_val= 1;
	else if (!strcmp(s, "PP"))
		sim_switch_pdata.sim_switch_val= 0;
	else if (!strcmp(s, "PE"))
		sim_switch_pdata.sim_switch_val= 1;
	else
		sim_switch_pdata.sim_switch_val= 0;

	pr_err("%s: buffer = %s   ,  esim value=%d\n", __func__, s, sim_switch_pdata.sim_switch_val);

	return 1;
}
__setup("androidboot.esimflag=", boot_esim_flag_init);

int __init boot_simcard_flag_init(char *s)
{
	if (!strncmp(s, "SS",2))
		sim_switch_pdata.sim_num= 1;
	else if (!strncmp(s, "DS",2))
		sim_switch_pdata.sim_num= 2;
	else
		sim_switch_pdata.sim_num= 0;

	pr_err("%s: buffer= %s   ,  sim num= %d\n", __func__, s, sim_switch_pdata.sim_num);

	return 0;
}
__setup("androidboot.simslot=", boot_simcard_flag_init);

static ssize_t hw_sd_tray_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n",gpio_get_value(sim_switch_pdata.sd_tray_pin ) );
}

static struct kobj_attribute hw_sd_tray_attr = __ATTR(hw_sd_tray, 0644, hw_sd_tray_show, NULL);



static struct attribute *hw_sd_tray_attrs[] = {
	&hw_sd_tray_attr.attr,
	NULL
};

static const struct attribute_group hw_sd_tray_group = {
	.attrs = hw_sd_tray_attrs,
};

static ssize_t sim_switch_show(struct kobject *kobj,
		struct kobj_attribute *attr, char *buf)
{
	return sprintf(buf, "%d\n", sim_switch_pdata.sim_switch_val);
}

static ssize_t sim_switch_store(struct kobject *kobj,
		struct kobj_attribute *attr, const char *buf, size_t len)
{
	int ret=0;
	long value;
      char buff[32] = {0};
	ret = kstrtol(buf, 10, &value);
	if (ret) {
		pr_err("%s: sscanf is wrong!\n", __func__);
		return -EINVAL;
	}

	pr_info("%s: sim switch %ld\n", __func__, value);

	if (!!value) {
		if (gpio_is_valid(sim_switch_pdata.sim_switch_pin))
		{
		      gpio_set_value(sim_switch_pdata.sim_switch_pin, 1);
		      sim_switch_pdata.sim_switch_val = 1;
		}

		pr_err("%s write oeminfo esim flag %d \n",  __func__, sim_switch_pdata.sim_switch_val);

		if (sim_switch_pdata.sim_num == 1 )
			strcpy(buff,"SE");
		else if (sim_switch_pdata.sim_num == 2 )
			strcpy(buff,"PE");
		else 
			pr_err("%s: sim num is %d ,and it is wrong!\n", __func__, sim_switch_pdata.sim_num );

		 
	
			
	}else {
	      if (gpio_is_valid(sim_switch_pdata.sim_switch_pin))
	      	{
			gpio_set_value(sim_switch_pdata.sim_switch_pin, 0);
			sim_switch_pdata.sim_switch_val = 0;
	      	}

            pr_err("%s write oeminfo esim flag %d \n",  __func__, sim_switch_pdata.sim_switch_val);

		if (sim_switch_pdata.sim_num == 1 )
			strcpy(buff,"SP");
		else if (sim_switch_pdata.sim_num == 2 )
			strcpy(buff,"PP");
		else 
			pr_err("%s: sim num is %d ,and it is wrong!\n", __func__, sim_switch_pdata.sim_num );
		  
       }


      ret = his_write_file(OEMINFO_PARTITION, ESIM_OFFSET, buff, 32);

	if (ret < 0) {
		pr_err("%s oeminfo partition write file failed!\n",__func__ );
		return -EINVAL;
	}

	pr_err("%s oeminfo partition write file SUCCESS!\n",__func__ );

	
	return len;
}
static struct kobj_attribute sim_switch_attr = __ATTR_RW(sim_switch);



static struct attribute *sim_switch_attrs[] = {
	&sim_switch_attr.attr,
	NULL
};

static const struct attribute_group sim_switch_group = {
	.attrs = sim_switch_attrs,
};

#ifdef CONFIG_SDCARD_REPORT
static irqreturn_t sd_sim_det_irq(int irq, void *data)
{
	int value = 0;
	value = !!gpio_get_value(sim_switch_pdata.sd_tray_pin);
	pr_info("%s value =%d \n", __func__, value);
	if(1 == value)
		sdcard_input();
	else
		sdcard_output();
       return IRQ_HANDLED;
}
#endif

static int sim_switch_probe(struct platform_device *pdev)
{
	int err = 0;
	int val=0;
        struct gpio_desc *gpiod;

	struct sim_switch_driver_data *pdata = &sim_switch_pdata;
	enum of_gpio_flags gpio_flags;
	struct device_node *np = pdev->dev.of_node;
	struct kobject *root_kobjs;

	pr_info("%s enter\n", __func__);
	pdata->sim_switch_pin = -1;

	
	pdata->sim_switch_pin = of_get_named_gpio_flags(np, "hmd,sim-switch-pin",
				0, &gpio_flags);
	if (gpio_is_valid(pdata->sim_switch_pin)) {
		err = gpio_request_one(pdata->sim_switch_pin, GPIOF_DIR_OUT,
				"sim_switch");
		if (err)
			pr_err("sim_switch_pin: sim_switch_pin gpio request failed %d\n", err);
		
             pr_err("%s sim default val =%d \n", __func__, sim_switch_pdata.sim_switch_val );
		if (sim_switch_pdata.sim_switch_val == 1) 
		     gpio_set_value(pdata->sim_switch_pin, 1);
		else 
		     gpio_set_value(pdata->sim_switch_pin, 0); 
		     
	} else {
		pr_err("sim_switch_pin: no sim_switch_pin define in dts\n");
	}


	/* create ctrl node */
	root_kobjs = kobject_create_and_add("sim_switch", NULL);
	err = sysfs_create_group(root_kobjs, &sim_switch_group);
	if (err < 0)
		pr_err("Error create sim_switch on/if sysfs %d\n", err);



	pdata->sd_tray_pin = of_get_named_gpio_flags(np, "hmd,sd-tray-pin",
				0, &gpio_flags);
	if (gpio_is_valid(pdata->sd_tray_pin)) {
		err = gpio_request_one(pdata->sd_tray_pin, GPIOF_DIR_IN,
				"sd_tray");
		if (err) {
			pr_err("sd_tray_pin: sd_tray_pin gpio request failed %d\n", err);
		} else {
		       gpiod=gpio_to_desc(pdata->sd_tray_pin);
                   gpiod_set_debounce(gpiod,50 * 1000); //set 50ms debounce time

		      val = gpio_get_value(pdata->sd_tray_pin );
		      pr_err("%s sd_tray_pin %d default val =%d \n", __func__, pdata->sd_tray_pin,val );
		}

#ifdef CONFIG_SDCARD_REPORT
		err = request_threaded_irq(gpio_to_irq(pdata->sd_tray_pin),NULL,
                                         sd_sim_det_irq,
                                         IRQF_TRIGGER_FALLING |
                                         IRQF_TRIGGER_RISING |
                                         IRQF_ONESHOT,
                                         "sd_sim_det", &pdev->dev);
             enable_irq_wake(gpio_to_irq(pdata->sd_tray_pin));
		if (1 == val)
			sdcard_input();
		else
			sdcard_output();
#endif
	} else {
		pr_err("sd_tray_pin: no sd_tray_pin define in dts\n");
	}


	/* create ctrl node */
	root_kobjs = kobject_create_and_add("ontim_bootinfo", NULL);
	err = sysfs_create_group(root_kobjs, &hw_sd_tray_group);
	if (err < 0)
		pr_err("Error create ontim_bootinfo on/if sysfs %d\n", err);

	return err;
}

static int sim_switch_remove(struct platform_device *pdev)
{
	//struct sim_switch_driver_data *pdata = &sim_switch_pdata;


	return 0;
}

#ifdef CONFIG_OF
static const struct of_device_id sim_switch_of_match[] = {
	{ .compatible = "hmd,sim-switch", },
	{},
};
MODULE_DEVICE_TABLE(of, bd_gps_of_match);
#endif

static struct platform_driver sim_switch_driver = {
	.probe = sim_switch_probe,
	.remove = sim_switch_remove,
	.driver = {
		.name = "sim_switch_driver",
#ifdef CONFIG_OF
		.of_match_table	= of_match_ptr(sim_switch_of_match),
#endif
	}
};

static int __init sim_switch_init(void)
{
	int ret = 0;

	ret = platform_driver_register(&sim_switch_driver);
	return ret;
}

static void __exit sim_switch_exit(void)
{
	platform_driver_unregister(&sim_switch_driver);
	return;
}

late_initcall_sync(sim_switch_init);
module_exit(sim_switch_exit);
