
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
#include <linux/kernel.h>
#include <linux/module.h>
#include <linux/i2c.h>
#include <linux/gpio.h>
#include <linux/slab.h>
#include <linux/interrupt.h>
#include <linux/init.h>
#include <linux/device.h>
#include <linux/platform_device.h>
#include <linux/leds.h>
#include <linux/of.h>
#include <linux/mfd/max77729.h>
#include <linux/mfd/max77729-private.h>
#include <linux/fs.h>
#include <linux/uaccess.h>
#include <linux/regmap.h>


/* Registers */

/* MAX77729_REG_LED0BRT */
#define MAX77729_LED0BRT	0xFF

/* MAX77729_REG_LED1BRT */
#define MAX77729_LED1BRT	0xFF

/* MAX77729_REG_LED2BRT */
#define MAX77729_LED2BRT	0xFF

/* MAX77729_REG_LED3BRT */
#define MAX77729_LED3BRT	0xFF

/* MAX77729_REG_LEDBLNK */
#define MAX77729_LEDBLINKD	0xF0
#define MAX77729_LEDBLINKP	0x0F

/* MAX77729_REG_LEDRMP */
#define MAX77729_RAMPUP		0xF0
#define MAX77729_RAMPDN		0x0F

#define LED_R_MASK		0x00FF0000
#define LED_G_MASK		0x0000FF00
#define LED_B_MASK		0x000000FF
#define LED_MAX_CURRENT		0xFF

/* MAX77729_STATE*/
#define LED_DISABLE				0x0
#define LED_ALWAYS_ON			0x1
#define LED_BLINK				0x2

#define LEDBLNK_ON(time)	((time < 100) ? 0 :			\
				(time < 500) ? time/100-1 :		\
				(time < 3250) ? (time-500)/250+4 : 15)

#define LEDBLNK_OFF(time)	((time < 1) ? 0x00 :			\
				(time < 500) ? 0x01 :			\
				(time < 5000) ? time/500 :		\
				(time < 8000) ? (time-5000)/1000+10 :	 \
				(time < 12000) ? (time-8000)/2000+13 : 15)

#define OCTA_LEN		4
#define RGB_BUFSIZE		30

static u8 led_dynamic_current = 0x14;
static u8 normal_powermode_current = 0x14;

/* led_device_type */
static unsigned int led_device_type;

static unsigned int brightness_ratio_r = 100;
static unsigned int brightness_ratio_g = 100;
static unsigned int brightness_ratio_b = 100;
static unsigned int brightness_ratio_r_low = 20;
static unsigned int brightness_ratio_g_low = 20;
static unsigned int brightness_ratio_b_low = 20;
static u8 led_lowpower_mode;

enum max77729_led_color {
	WHITE,
	RED,
	GREEN,
	BLUE,
};


struct max77729_rgb_platform_data {
	char *name[4];
};

struct max77729_rgb {
	struct led_classdev led[4];
	struct i2c_client *i2c;
	unsigned int delay_on_times_ms;
	unsigned int delay_off_times_ms;
};

static int max77729_rgb_number(struct led_classdev *led_cdev,
				struct max77729_rgb **p)
{
	const struct device *parent = led_cdev->dev->parent;
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(parent);
	int i;

	*p = max77729_rgb;

	for (i = 0; i < 4; i++) {
		if (led_cdev == &max77729_rgb->led[i]) {
			pr_info("leds-max77729-rgb: %s, %d\n", __func__, i);
			return i;
		}
	}

	return -ENODEV;
}

static void max77729_rgb_set(struct led_classdev *led_cdev,
				unsigned int brightness)
{
	const struct device *parent = led_cdev->dev->parent;
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(parent);
	struct device *dev;
	int n;
	int ret;

	ret = max77729_rgb_number(led_cdev, &max77729_rgb);
	if (ret < 0) {
		dev_err(led_cdev->dev,
			"max77729_rgb_number() returns %d.\n", ret);
		return;
	}

	dev = led_cdev->dev;
	n = ret;

	if (brightness == LED_OFF) {
		/* Flash OFF */
		ret = max77729_update_reg(max77729_rgb->i2c,
					MAX77729_RGBLED_REG_LEDEN, 0, 3 << (2*n));
		if (ret < 0) {
			dev_err(dev, "can't write LEDEN : %d\n", ret);
			return;
		}
	} else {
		/* Set current */
		ret = max77729_write_reg(max77729_rgb->i2c,
				MAX77729_RGBLED_REG_LED0BRT + n, brightness);
		if (ret < 0) {
			dev_err(dev, "can't write LEDxBRT : %d\n", ret);
			return;
		}
	}
}

static void max77729_rgb_set_state(struct led_classdev *led_cdev,
				unsigned int brightness, unsigned int led_state)
{
	const struct device *parent = led_cdev->dev->parent;
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(parent);
	struct device *dev;
	int n;
	int ret;

	pr_info("leds-max77729-rgb: %s\n", __func__);

	ret = max77729_rgb_number(led_cdev, &max77729_rgb);

	if (ret < 0) {
		dev_err(led_cdev->dev,
			"max77729_rgb_number() returns %d.\n", ret);
		return;
	}

	dev = led_cdev->dev;
	n = ret;

	if (brightness != 0) {
		/* apply brightness ratio for optimize each led brightness*/
		switch (n) {
		case RED:
			if (led_lowpower_mode == 1)
				brightness = brightness * brightness_ratio_r_low / 100;
			else
				brightness = brightness * brightness_ratio_r / 100;
			break;
		case GREEN:
			if (led_lowpower_mode == 1)
				brightness = brightness * brightness_ratio_g_low / 100;
			else
				brightness = brightness * brightness_ratio_g / 100;
			break;
		case BLUE:
			if (led_lowpower_mode == 1)
				brightness = brightness * brightness_ratio_b_low / 100;
			else
				brightness = brightness * brightness_ratio_b / 100;
			break;
		}

		/*
		 *	There is possibility that low_powermode_current is 0.
		 *	ex) low_powermode_current is 1 & brightness_ratio_r is 90
		 *	brightness = 1 * 90 / 100 = 0.9
		 *	brightness is inteager, so brightness is 0.
		 *	In this case, it is need to assign 1 of value.
		 */
		if (brightness == 0)
			brightness = 1;
	}
	max77729_rgb_set(led_cdev, brightness);

	pr_info("leds-max77729-rgb: %s, led_num = %d, brightness = %d\n", __func__, ret, brightness);

	ret = max77729_update_reg(max77729_rgb->i2c,
			MAX77729_RGBLED_REG_LEDEN, led_state << (2*n), 0x3 << 2*n);
	if (ret < 0) {
		dev_err(dev, "can't write FLASH_EN : %d\n", ret);
		return;
	}
}

static unsigned int max77729_rgb_get(struct led_classdev *led_cdev)
{
	const struct device *parent = led_cdev->dev->parent;
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(parent);
	struct device *dev;
	int n;
	int ret;
	u8 value;

	pr_info("leds-max77729-rgb: %s\n", __func__);

	ret = max77729_rgb_number(led_cdev, &max77729_rgb);
	if (ret < 0) {
		dev_err(led_cdev->dev,
			"max77729_rgb_number() returns %d.\n", ret);
		return 0;
	}
	n = ret;

	dev = led_cdev->dev;

	/* Get status */
	ret = max77729_read_reg(max77729_rgb->i2c,
				MAX77729_RGBLED_REG_LEDEN, &value);
	if (ret < 0) {
		dev_err(dev, "can't read LEDEN : %d\n", ret);
		return 0;
	}
	if (!(value & (1 << n)))
		return LED_OFF;

	/* Get current */
	ret = max77729_read_reg(max77729_rgb->i2c,
				MAX77729_RGBLED_REG_LED0BRT + n, &value);
	if (ret < 0) {
		dev_err(dev, "can't read LED0BRT : %d\n", ret);
		return 0;
	}

	return value;
}

static int max77729_rgb_ramp(struct device *dev, int ramp_up, int ramp_down)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);
	int value;
	int ret;

	pr_info("leds-max77729-rgb: %s\n", __func__);

	if (ramp_up <= 800) {
		ramp_up /= 100;
	} else {
		ramp_up = (ramp_up - 800) * 2 + 800;
		ramp_up /= 100;
	}

	if (ramp_down <= 800) {
		ramp_down /= 100;
	} else {
		ramp_down = (ramp_down - 800) * 2 + 800;
		ramp_down /= 100;
	}

	value = (ramp_down) | (ramp_up << 4);
	ret = max77729_write_reg(max77729_rgb->i2c,
					MAX77729_RGBLED_REG_LEDRMP, value);
	if (ret < 0) {
		dev_err(dev, "can't write REG_LEDRMP : %d\n", ret);
		return -ENODEV;
	}

	return 0;
}

static int max77729_rgb_blink(struct device *dev,
				unsigned int delay_on, unsigned int delay_off)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);
	int value;
	int ret = 0;

	pr_info("leds-max77729-rgb: %s\n", __func__);

	value = (LEDBLNK_ON(delay_on) << 4) | LEDBLNK_OFF(delay_off);
	ret = max77729_write_reg(max77729_rgb->i2c,
				MAX77729_RGBLED_REG_LEDBLNK, value);
	if (ret < 0) {
		dev_err(dev, "can't write REG_LEDBLNK : %d\n", ret);
		return -EINVAL;
	}

	return ret;
}

#ifdef CONFIG_OF
static struct max77729_rgb_platform_data
			*max77729_rgb_parse_dt(struct device *dev)
{
	struct max77729_rgb_platform_data *pdata;
	struct device_node *nproot = dev->parent->of_node;
	struct device_node *np;
	int i , ret;

	pr_info("leds-max77729-rgb: %s\n", __func__);

	pdata = devm_kzalloc(dev, sizeof(*pdata), GFP_KERNEL);
	if (unlikely(pdata == NULL))
		return ERR_PTR(-ENOMEM);

	np = of_find_node_by_name(nproot, "rgb");
	if (unlikely(np == NULL)) {
		dev_err(dev, "rgb node not found\n");
		devm_kfree(dev, pdata);
		return ERR_PTR(-EINVAL);
	}

	for (i = 0; i < 4; i++)	{
		ret = of_property_read_string_index(np, "rgb-name", i,
						(const char **)&pdata->name[i]);

		pr_info("leds-max77705-rgb: %s, %s\n", __func__, pdata->name[i]);

		if (ret < 0) {
			devm_kfree(dev, pdata);
			return ERR_PTR(ret);
		}
	}
	
	return pdata;
}
#endif

static void max77729_rgb_reset(struct device *dev)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);

	max77729_rgb_set_state(&max77729_rgb->led[RED], LED_OFF, LED_DISABLE);
	max77729_rgb_set_state(&max77729_rgb->led[GREEN], LED_OFF, LED_DISABLE);
	max77729_rgb_set_state(&max77729_rgb->led[BLUE], LED_OFF, LED_DISABLE);
	max77729_rgb_ramp(dev, 0, 0);
	max77729_rgb_blink(dev, 0, 0);
}

/* Added for led common class */
static ssize_t led_delay_on_show(struct device *dev,
			struct device_attribute *attr, char *buf)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);

	return snprintf(buf, RGB_BUFSIZE, "%d\n", max77729_rgb->delay_on_times_ms);
}

static ssize_t led_delay_on_store(struct device *dev,
			struct device_attribute *attr,
			const char *buf, size_t count)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);
	unsigned int time;

	if (kstrtouint(buf, 0, &time)) {
		dev_err(dev, "can not write led_delay_on\n");
		return count;
	}

	max77729_rgb->delay_on_times_ms = time;

	return count;
}

static ssize_t led_delay_off_show(struct device *dev,
			struct device_attribute *attr, char *buf)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);

	return snprintf(buf, RGB_BUFSIZE, "%d\n", max77729_rgb->delay_off_times_ms);
}

static ssize_t led_delay_off_store(struct device *dev,
			struct device_attribute *attr,
			const char *buf, size_t count)
{
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);
	unsigned int time;

	if (kstrtouint(buf, 0, &time)) {
		dev_err(dev, "can not write led_delay_off\n");
		return count;
	}

	max77729_rgb->delay_off_times_ms = time;

	return count;
}

static ssize_t led_blink_store(struct device *dev,
			struct device_attribute *attr,
			const char *buf, size_t count)
{
	const struct device *parent = dev->parent;
	struct max77729_rgb *max77729_rgb_num = dev_get_drvdata(parent);
	struct max77729_rgb *max77729_rgb = dev_get_drvdata(dev);
	unsigned int blink_set;
	int n = 0;
	int i;
	int ret;

	ret = sscanf(buf, "%1d", &blink_set);
	if (!ret) {
		dev_err(dev, "can not write led_blink\n");
		return count;
	}

	if (!blink_set) {
		max77729_rgb->delay_on_times_ms = LED_OFF;
		max77729_rgb->delay_off_times_ms = LED_OFF;
	}

	for (i = 0; i < 4; i++) {
		if (dev == max77729_rgb_num->led[i].dev)
			n = i;
	}

	max77729_rgb_blink(max77729_rgb_num->led[n].dev->parent,
		max77729_rgb->delay_on_times_ms,
		max77729_rgb->delay_off_times_ms);
	max77729_rgb_set_state(&max77729_rgb_num->led[n], led_dynamic_current, LED_BLINK);

	pr_info("leds-max77729-rgb: %s\n", __func__);
	return count;
}

/* permission for sysfs node */
static DEVICE_ATTR(delay_on, 0640, led_delay_on_show, led_delay_on_store);
static DEVICE_ATTR(delay_off, 0640, led_delay_off_show, led_delay_off_store);
static DEVICE_ATTR(blink, 0640, NULL, led_blink_store);

static struct attribute *led_class_attrs[] = {
	&dev_attr_delay_on.attr,
	&dev_attr_delay_off.attr,
	&dev_attr_blink.attr,
	NULL,
};

static struct attribute_group common_led_attr_group = {
	.attrs = led_class_attrs,
};

static int max77729_rgb_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct max77729_rgb_platform_data *pdata;
	struct max77729_rgb *max77729_rgb;
	struct max77729_dev *max77729_dev = dev_get_drvdata(dev->parent);
	char name[40] = {0,}, *p;
	int i, ret;
	pr_info("leds-max77729-rgb: %s\n", __func__);
	
#ifdef CONFIG_OF
	pdata = max77729_rgb_parse_dt(dev);
	if (unlikely(IS_ERR(pdata)))
		return PTR_ERR(pdata);

	led_dynamic_current = normal_powermode_current;
#else
	pdata = dev_get_platdata(dev);
#endif

	pr_info("leds-max77729-rgb: %s : led_device_type=%x\n",
		__func__, led_device_type);
	max77729_rgb = devm_kzalloc(dev, sizeof(struct max77729_rgb), GFP_KERNEL);
	if (unlikely(!max77729_rgb))
		return -ENOMEM;

	max77729_rgb->i2c = max77729_dev->i2c;

	for (i = 0; i < 4; i++) {
		ret = snprintf(name, RGB_BUFSIZE, "%s", pdata->name[i])+1;
		if (ret < 1)
			goto alloc_err_flash;

		p = devm_kzalloc(dev, ret, GFP_KERNEL);
		if (unlikely(!p))
			goto alloc_err_flash;

		strncpy(p, name, strlen(name));
		max77729_rgb->led[i].name = p;
		max77729_rgb->led[i].brightness_set = max77729_rgb_set;
		max77729_rgb->led[i].brightness_get = max77729_rgb_get;
		max77729_rgb->led[i].max_brightness = LED_MAX_CURRENT;

		ret = led_classdev_register(dev, &max77729_rgb->led[i]);
		if (ret < 0) {
			dev_err(dev, "unable to register RGB : %d\n", ret);
			goto alloc_err_flash_plus;
		}
		ret = sysfs_create_group(&max77729_rgb->led[i].dev->kobj,
						&common_led_attr_group);
		if (ret) {
			dev_err(dev, "can not register sysfs attribute\n");
			goto register_err_flash;
		}
	}
	
	platform_set_drvdata(pdev, max77729_rgb);

	pr_info("leds-max77729-rgb: %s done\n", __func__);

	return 0;

register_err_flash:
	led_classdev_unregister(&max77729_rgb->led[i]);
alloc_err_flash_plus:
alloc_err_flash:
	while (i--)
		led_classdev_unregister(&max77729_rgb->led[i]);

	devm_kfree(dev, max77729_rgb);
	return -ENOMEM;
}

static int max77729_rgb_remove(struct platform_device *pdev)
{
	struct max77729_rgb *max77729_rgb = platform_get_drvdata(pdev);
	int i;

	for (i = 0; i < 4; i++) {
		sysfs_remove_group(&max77729_rgb->led[i].dev->kobj,
						&common_led_attr_group);
		led_classdev_unregister(&max77729_rgb->led[i]);
	}

	return 0;
}

static void max77729_rgb_shutdown(struct platform_device *pdev)
{
	struct max77729_rgb *max77729_rgb = platform_get_drvdata(pdev);
	int i;

	if (!max77729_rgb->i2c)
		return;

	max77729_rgb_reset(&pdev->dev);

	for (i = 0; i < 4; i++) {
		sysfs_remove_group(&max77729_rgb->led[i].dev->kobj,
						&common_led_attr_group);
		led_classdev_unregister(&max77729_rgb->led[i]);
	}
	devm_kfree(&pdev->dev, max77729_rgb);
}

static struct platform_driver max77729_fled_driver = {
	.driver		= {
		.name	= "leds-max77729-rgb",
		.owner	= THIS_MODULE,
	},
	.probe		= max77729_rgb_probe,
	.remove		= max77729_rgb_remove,
	.shutdown	= max77729_rgb_shutdown,
};

static int __init max77729_rgb_init(void)
{
	pr_info("leds-max77729-rgb: %s\n", __func__);
	return platform_driver_register(&max77729_fled_driver);
}
module_init(max77729_rgb_init);

static void __exit max77729_rgb_exit(void)
{
	platform_driver_unregister(&max77729_fled_driver);
}
module_exit(max77729_rgb_exit);

MODULE_DESCRIPTION("leds-max77729-rgb driver");
MODULE_LICENSE("GPL");

