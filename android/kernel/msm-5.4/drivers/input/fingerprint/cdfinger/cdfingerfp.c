#include <linux/init.h>
#include <linux/module.h>
#include <linux/device.h>
#include <linux/ioport.h>
#include <linux/spi/spi.h>
#include <linux/dma-mapping.h>
#include <linux/platform_device.h>
#include <linux/interrupt.h>
#include <linux/irqreturn.h>
#include <linux/delay.h>
#include <linux/clk.h>
#include <linux/spinlock.h>
#include <linux/sched.h>
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
#include <linux/pm_wakeup.h>
#else
#include <linux/wakelock.h>
#endif
#include <linux/kthread.h>
#include <linux/cdev.h>
#include <asm/uaccess.h>
#include <linux/spi/spidev.h>
#include <linux/semaphore.h>
#include <linux/poll.h>
#include <linux/list.h>
#include <linux/mutex.h>
#include <linux/slab.h>
#include <linux/wait.h>
#include <linux/input.h>
#include <linux/signal.h>
#include <linux/gpio.h>
#include <linux/mm.h>
#include <linux/of_gpio.h>
#include <linux/miscdevice.h>
#include <linux/of_irq.h>
#include <linux/regulator/consumer.h>
#include <linux/fb.h>
#include <linux/notifier.h>
#include <drm/drm_panel.h>
#include "cdfingerfp.h"
#ifdef CONFIG_HS_PRODUCT_DEVINFO
#include <linux/productinfo.h>
#endif
//#include <linux/hardware_info.h>

//void __attribute__ ((weak)) get_hardware_info_data(enum hardware_id id, const void *data) {(void)id;(void)data; }

static int isInKeyMode = 0; // key mode
static int screen_status = 1; // screen on
static u8 cdfinger_debug = 0x00;//0x01: enable debug log
static int isInit = 0;

#define CDFINGER_DBG(fmt, args...) \
	do{ \
		if(cdfinger_debug & 0x01) \
		printk( "[DBG][cdfinger]:%5d: <%s>" fmt, __LINE__,__func__,##args ); \
	}while(0)

#define CDFINGER_ERR(fmt, args...) \
	do{ \
		printk( "[DBG][cdfinger]:%5d: <%s>" fmt, __LINE__,__func__,##args ); \
	}while(0)

#define MODULE_NAME "cdfinger"
#define xprintk(level, fmt, args...) printk(level MODULE_NAME": "fmt, ##args)
//static char device_name_pirntfinger[30] = {"cdfinger-FPS980SFM-A"};

static struct cdfinger_key_map maps[] = {
	{ EV_KEY, CF_KEY_INPUT_HOME },
	{ EV_KEY, CF_KEY_INPUT_MENU },
	{ EV_KEY, CF_KEY_INPUT_BACK },
	{ EV_KEY, CF_KEY_INPUT_POWER },

	{ EV_KEY, CF_NAV_INPUT_UP },
	{ EV_KEY, CF_NAV_INPUT_DOWN },
	{ EV_KEY, CF_NAV_INPUT_RIGHT },
	{ EV_KEY, CF_NAV_INPUT_LEFT },
	{ EV_KEY, CF_KEY_INPUT_CAMERA },
	{ EV_KEY, CF_NAV_INPUT_CLICK },
	{ EV_KEY, CF_NAV_INPUT_DOUBLE_CLICK },
	{ EV_KEY, CF_NAV_INPUT_LONG_PRESS },
};

#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
static inline void wakeup_source_prepare(struct wakeup_source *ws, const char *name)
{
    if (ws) {
        memset(ws, 0, sizeof(*ws));
        ws->name = name;
    }
}

static inline void wakeup_source_drop(struct wakeup_source *ws)
{
    if (!ws)
        return;
    __pm_relax(ws);
}

static inline void wakeup_source_init(struct wakeup_source *ws,
                      const char *name)
{
    wakeup_source_prepare(ws, name);
    wakeup_source_add(ws);
}

static inline void wakeup_source_trash(struct wakeup_source *ws)
{
    wakeup_source_remove(ws);
    wakeup_source_drop(ws);
}
#endif

static int cdfinger_init_gpio(struct cdfingerfp_data *cdfinger)
{
	int err = 0;

	CDFINGER_DBG("enter\n");
#ifdef POWER_GPIO
	if (gpio_is_valid(cdfinger->pwr_num)) {
		err = gpio_request(cdfinger->pwr_num, "cdfinger-pwr");
		if (err) {
			gpio_free(cdfinger->pwr_num);
			err = gpio_request(cdfinger->pwr_num, "cdfinger-pwr");
			if (err) {
				CDFINGER_ERR("Could not request pwr gpio.\n");
				return err;
			}
		}
	}
	else {
		CDFINGER_ERR("not valid pwr gpio\n");
		return -EIO;
	}
#endif

	if (gpio_is_valid(cdfinger->reset_num)) {
		err = gpio_request(cdfinger->reset_num, "cdfinger-reset");
		if (err) {
			gpio_free(cdfinger->reset_num);
			err = gpio_request(cdfinger->reset_num, "cdfinger-reset");
			if (err) {
				CDFINGER_ERR("Could not request reset gpio.\n");
#ifdef POWER_GPIO
				gpio_free(cdfinger->pwr_num);
#endif
				return err;
			}
		}
		gpio_direction_output(cdfinger->reset_num, 0);
	}
	else {
		CDFINGER_ERR("not valid reset gpio\n");
#ifdef POWER_GPIO
		gpio_free(cdfinger->pwr_num);
#endif
		return -EIO;
	}

	if (gpio_is_valid(cdfinger->irq_num)) {
		err = gpio_request(cdfinger->irq_num, "cdfinger-irq");
		if (err) {
            gpio_free(cdfinger->irq_num);
            err = gpio_request(cdfinger->irq_num, "cdfinger-irq");
			if (err) {
				CDFINGER_ERR("Could not request irq gpio.\n");
				gpio_free(cdfinger->reset_num);
#ifdef POWER_GPIO
				gpio_free(cdfinger->pwr_num);
#endif
				return err;
			}
		}
		gpio_direction_input(cdfinger->irq_num);
	}
	else {
		CDFINGER_ERR(KERN_ERR "not valid irq gpio\n");
		gpio_free(cdfinger->reset_num);
#ifdef POWER_GPIO
		gpio_free(cdfinger->pwr_num);
#endif
		return -EIO;
	}

	return err;
}

static int cdfinger_free_gpio(struct cdfingerfp_data *cdfinger)
{
	int err = 0;

	CDFINGER_DBG("enter\n");

	if (gpio_is_valid(cdfinger->irq_num)) {
		gpio_free(cdfinger->irq_num);
		if (isInit == 1) {
		    free_irq(gpio_to_irq(cdfinger->irq_num), (void*)cdfinger);
		    isInit = 0;
		}
	}

	if (gpio_is_valid(cdfinger->reset_num)) {
		gpio_free(cdfinger->reset_num);
	}
#ifdef POWER_GPIO
	if (gpio_is_valid(cdfinger->pwr_num)) {
		gpio_free(cdfinger->pwr_num);
	}
#endif
	return err;
}

static void cdfinger_reset(struct cdfingerfp_data *pdata, int ms)
{
	gpio_set_value(pdata->reset_num, 1);
	mdelay(ms);
	gpio_set_value(pdata->reset_num, 0);
	mdelay(ms);
	gpio_set_value(pdata->reset_num, 1);
	mdelay(ms);
}

static int cdfinger_parse_dts(struct device *dev, struct cdfingerfp_data *cdfinger)
{
	int err = 0;

	CDFINGER_DBG("enter\n");
#ifdef POWER_GPIO
	cdfinger->pwr_num = of_get_named_gpio(dev->of_node, "cdfinger,pwr_gpio", 0);
#endif
	cdfinger->reset_num = of_get_named_gpio(dev->of_node, "cdfinger,reset_gpio", 0);
	cdfinger->irq_num = of_get_named_gpio(dev->of_node, "cdfinger,irq_gpio", 0);
#ifdef POWER_REGULATOR
	cdfinger->vdd = regulator_get(dev, "vdd");
#endif

#ifdef SUPPORT_ID_NUM
	cdfinger->id_num = of_get_named_gpio(dev->of_node, "cdfinger,id_gpio", 0);
	//cdfinger->fps_pinctrl = devm_pinctrl_get(dev);
	//if (IS_ERR(cdfinger->fps_pinctrl))
	//{
	//	CDFINGER_ERR("pinctrl get failed!\n");
	//	err = -1;
	//}
#endif
	return err;
}

static int cdfinger_power_on(struct cdfingerfp_data *pdata)
{
	int ret = 0;
	if(pdata->power_enabled == 0)
	{
#ifdef POWER_GPIO
	gpio_direction_output(pdata->pwr_num, 1);
#endif
#ifdef POWER_REGULATOR
	regulator_set_voltage(pdata->vdd, 0, 3300000);
	ret = regulator_enable(pdata->vdd);
	if(ret)
	{
		CDFINGER_ERR("enable regulato fail\n");
		return ret;
	}
#endif
	pdata->power_enabled = 1;
	}
	mdelay(1);
	gpio_set_value(pdata->reset_num, 1);
	msleep(10);
	return ret;
}

static int cdfinger_power_off(struct cdfingerfp_data *pdata)
{
	if(pdata->power_enabled == 1)
	{
#ifdef POWER_GPIO
	gpio_direction_output(pdata->pwr_num, 0);
#endif
#ifdef POWER_REGULATOR
	regulator_disable(pdata->vdd);
#endif
	pdata->power_enabled = 0;
	}
	mdelay(1);
	return 0;
}

/* Added for overcurrent protect*/
#if IS_ENABLED(CONFIG_FP_LOGIC_PWR_CTRL)
#define OVERCURR_RECHECK_DELAY_MS		300 //300ms
fp_logic_pwr_t g_fp_logic_pwr = {0, {0}, NULL, NULL};

static int fp_logic_pwr_get_status(fp_logic_pwr_t *fp_logic_pwr)
{
	int logic_value = 0;

	xprintk(KERN_ERR, "%s(..) enter.\n", __func__);
	logic_value = gpio_get_value(fp_logic_pwr->logic_pwr_irq);

	if(1 == logic_value) {
		xprintk(KERN_ERR, "%s logic pwr GPIO keep high for 300ms\n", __func__);
		return 1;
	} else {
		xprintk(KERN_ERR, "%s logic pwr GPIO recheck is %d after 300ms\n", __func__, logic_value);
		return 0;
	}
}

static void fp_logic_pwr_update_power_ctrl(struct work_struct *ws)
{
	fp_logic_pwr_t *fp_logic_pwr = container_of(ws, fp_logic_pwr_t, dwork.work);

	if(1 == fp_logic_pwr_get_status(fp_logic_pwr)) {
		cdfinger_power_off(fp_logic_pwr->cdfinger);
		xprintk(KERN_ERR, "%s WARNING: overcurrent detect ---> power off fp\n", __func__);
	} else {
		xprintk(KERN_ERR, "%s long time overcurrent not detect\n", __func__);
	}
}

static irqreturn_t fp_logic_pwr_eint_handler(int irq, void *dev_id)
{
	(void)irq; (void)dev_id;
	xprintk(KERN_ERR, "%s >>\n", __func__);

	disable_irq_nosync(irq);

	if(cancel_delayed_work(&g_fp_logic_pwr.dwork))
		xprintk(KERN_ERR, "%s WARNING: Cancel existing queued, re-start a overcurrent work\n", __func__);
	else
		xprintk(KERN_ERR, "%s WARNING: start a overcurrnt work\n", __func__);

	schedule_delayed_work(&g_fp_logic_pwr.dwork, msecs_to_jiffies(OVERCURR_RECHECK_DELAY_MS));
	irq_set_irq_type(g_fp_logic_pwr.logic_pwr_irq, IRQF_TRIGGER_RISING | IRQF_NO_SUSPEND | IRQF_ONESHOT);
	enable_irq(irq);

	return IRQ_HANDLED;
}

static int fp_set_pinctrl_one(struct pinctrl *p, const char *name)
{
	int status = 0;
	struct pinctrl_state *pstate = NULL;

	pstate = pinctrl_lookup_state(p, name);
	if (IS_ERR(pstate)) {
		status = PTR_ERR(pstate);
		xprintk(KERN_ERR, "%s ERR: can't find pinctrl name: %s\n", __func__, name);
		return status;
	}

	if (pinctrl_select_state(p, pstate)) {
		xprintk(KERN_ERR, "%s ERR: select pinctrl state fail for %s\n", __func__, name);
		return status;
	}

	CDFINGER_ERR("%s: %s done\n", __func__, name);
	return status;
}

static int fp_set_pinctrl(fp_logic_pwr_t *fp_logic_pwr, char** pname_array, uint8_t pname_num)
{
	int status, i = 0;
	struct pinctrl* p = fp_logic_pwr->pinctrl;

	if(!pname_array || !*pname_array || !fp_logic_pwr)
		return -ENOMEM;

	xprintk(KERN_ERR, " %s : find node enter \n", __func__);

	if (fp_logic_pwr->cdfinger->cdfinger_dev) {
		p = devm_pinctrl_get(&fp_logic_pwr->cdfinger->cdfinger_dev->dev);
		if (IS_ERR(p)) {
			status = PTR_ERR(p);
			xprintk(KERN_ERR, "%s : can't find fingerprint pinctrl \n", __func__);
			goto fp_pinctrl_fail;
		}

		for(i=0; i<pname_num; i++) {
			status = fp_set_pinctrl_one(p, pname_array[i]);
			if(0 != status)
				break;
		}
	}
	return 0;

fp_pinctrl_fail:
	xprintk(KERN_ERR, "%s : devm_pinctrl_put \n", __func__);
	devm_pinctrl_put(p);
	p = NULL;
	return -EIO;
}

static int fp_logic_pwr_init(struct device *dev, struct cdfingerfp_data *cdfinger)
{
	int err = 0;
	int irq_num = 0;
	static char* pname_array[] = {"fp_irq_active", "fp_logic_pwr_irq_active"};

	xprintk(KERN_ERR, "%s >>\n", __func__);

	//1--parse dts
	g_fp_logic_pwr.cdfinger = cdfinger;
	g_fp_logic_pwr.logic_pwr_irq = of_get_named_gpio(dev->of_node, "cdfinger,fp_logic_pwr", 0);

	//2--init gpio
	if (!gpio_is_valid(g_fp_logic_pwr.logic_pwr_irq)) {
		xprintk(KERN_ERR, "ERR: not valid fp_logic_pwr irq gpio\n");
		return -EIO;
	}
	err = gpio_request_one(g_fp_logic_pwr.logic_pwr_irq, GPIOF_DIR_IN|GPIOF_OPEN_DRAIN, "fp_logic_pwr_irq");
	if (err) {
		gpio_free(g_fp_logic_pwr.logic_pwr_irq);
		xprintk(KERN_ERR, "ERR: gpio_request logic_pwr_irq fail, err=%d\n", err);
		return err;
	}

	//3--init interrupt wq
	INIT_DELAYED_WORK(&g_fp_logic_pwr.dwork, fp_logic_pwr_update_power_ctrl);

	//4--check gpio status wether need to set poweroff
	fp_logic_pwr_update_power_ctrl(&g_fp_logic_pwr.dwork.work);

	//5--init gpio ctrl reg by pinctrl
	err = fp_set_pinctrl(&g_fp_logic_pwr, pname_array, sizeof(pname_array)/sizeof(char*));
	if(err)	xprintk(KERN_ERR, "ERR: fp_set_pinctrl err=%d\n", err);

	//6--set irq
	if((irq_num = gpio_to_irq(g_fp_logic_pwr.logic_pwr_irq)) < 0) {
		xprintk(KERN_ERR, "ERR: gpio_to_irq fail, err=%d\n", irq_num);
		err = irq_num;
		return err;
	}
	err =request_irq(irq_num, fp_logic_pwr_eint_handler, IRQF_TRIGGER_RISING | IRQF_NO_SUSPEND | IRQF_ONESHOT, "fp_logic_pwr_eint", NULL);
	if (err < 0) {
		xprintk(KERN_ERR, "ERR: fail to request_irq, err=%d\n", err);
		return err;
	}
	enable_irq_wake(gpio_to_irq(g_fp_logic_pwr.logic_pwr_irq));

	return err;
}

#if IS_ENABLED(CONFIG_FP_LOGIC_PWR_CTRLx)
static void fp_logic_pwr_free_gpio(fp_logic_pwr_t *fp_logic_pwr)
{
	int irq_num = 0;

	xprintk(KERN_ERR, "%s >>\n", __func__);

	if (gpio_is_valid(fp_logic_pwr->logic_pwr_irq)) {
		gpio_free(fp_logic_pwr->logic_pwr_irq);
		if((irq_num = gpio_to_irq(g_fp_logic_pwr.logic_pwr_irq)) < 0) {
			xprintk(KERN_ERR, "ERR: gpio_to_irq fail, err=%d\n", irq_num);
			return;
		}
		free_irq(gpio_to_irq(fp_logic_pwr->logic_pwr_irq), (void*)fp_logic_pwr_eint_handler);
	}
}
#endif

#endif

static int cdfinger_open(struct inode *inode, struct file *file)
{
	CDFINGER_DBG("enter\n");

	file->private_data = g_cdfingerfp_data;
	return 0;
}

static int cdfinger_async_fasync(int fd, struct file *file,int mode)
{
	struct cdfingerfp_data *cdfingerfp = g_cdfingerfp_data;
	return fasync_helper(fd,file,mode,&cdfingerfp->async_queue);
}

static int cdfinger_release(struct inode *inode,struct file *file)
{
	struct cdfingerfp_data *cdfingerfp = file->private_data;
	CDFINGER_DBG("enter\n");

	if(NULL == cdfingerfp){
		return -EIO;
	}

#if IS_ENABLED(CONFIG_FP_LOGIC_PWR_CTRLx)
	fp_logic_pwr_free_gpio(cdfingerfp);
#endif

	file->private_data = NULL;
	return 0;
}

static void cdfinger_ws_timeout()
{
	struct cdfingerfp_data *cdfingerfp = g_cdfingerfp_data;
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
	__pm_wakeup_event(&cdfingerfp->cdfinger_ws, 1000);
#else
	wake_lock_timeout(&cdfingerfp->cdfinger_lock, msecs_to_jiffies(1000));
#endif
}

static void cdfinger_async_report(void)
{
	struct cdfingerfp_data *cdfingerfp = g_cdfingerfp_data;
	kill_fasync(&cdfingerfp->async_queue,SIGIO,POLL_IN);
}

static irqreturn_t cdfinger_eint_handler(int irq, void *dev_id)
{
	cdfinger_ws_timeout();
	cdfinger_async_report();
	return IRQ_HANDLED;
}

static int cdfinger_init_irq(struct cdfingerfp_data *pdata)
{
	int error = 0;

	CDFINGER_DBG("enter\n");

	if (isInit == 1)
		return 0;

	error =request_irq(gpio_to_irq(pdata->irq_num),cdfinger_eint_handler,IRQF_TRIGGER_RISING,"cdfinger_eint", NULL);
	if (error < 0)
	{
		CDFINGER_ERR("irq init err\n");
		return error;
	}
	enable_irq_wake(gpio_to_irq(pdata->irq_num));
	isInit = 1;
	return error;
}

static void cdfinger_wake_lock(struct cdfingerfp_data *pdata,int arg)
{
	if(arg == 1 && pdata->ws_enabled == 0)
	{
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
		__pm_stay_awake(&pdata->cdfinger_ws);
#else
		wake_lock(&pdata->cdfinger_lock);
#endif
	pdata->ws_enabled = 1;
	}
	if(arg == 0 && pdata->ws_enabled == 1)
	{
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
		__pm_relax(&pdata->cdfinger_ws);
#else
		wake_unlock(&pdata->cdfinger_lock);
#endif
	pdata->ws_enabled = 0;
	}
}

static int cdfinger_report_key(struct cdfingerfp_data *cdfinger, unsigned long arg)
{
	key_report_t report;
	if ( copy_from_user(&report, (key_report_t *)arg, sizeof(key_report_t)) )
	{
		CDFINGER_ERR("%s err\n", __func__);
		return -1;
	}
	
	switch(report.key)
	{
	case KEY_UP:
		report.key=CF_NAV_INPUT_UP;
		break;
	case KEY_DOWN:
		report.key=CF_NAV_INPUT_DOWN;
		break;
	case KEY_RIGHT:
		report.key=CF_NAV_INPUT_RIGHT;
		break;
	case KEY_LEFT:
		report.key=CF_NAV_INPUT_LEFT;
		break;
	case KEY_F11:
		report.key=CF_NAV_INPUT_CLICK;
		break;
	case KEY_F12:
		report.key=CF_NAV_INPUT_LONG_PRESS;
		break;
	default:
		break;
	}
	input_report_key(cdfinger->cdfinger_input, report.key, !!report.value);
	input_sync(cdfinger->cdfinger_input);

	return 0;
}

static long cdfinger_ioctl(struct file* filp, unsigned int cmd, unsigned long arg)
{
	int err = 0;
	unsigned char chip_id = 0;
	char dev_info[25]={"CDFinger "};
	struct cdfingerfp_data *cdfinger = filp->private_data;

	mutex_lock(&cdfinger->buf_lock);
	switch (cmd) {
		case CDFINGER_INIT_GPIO:
			err = cdfinger_init_gpio(cdfinger);
			break;

		case CDFINGER_INIT_IRQ:
			err = cdfinger_init_irq(cdfinger);
#ifdef SUPPORT_ID_NUM
			cdfinger->chip_id = 0x98;
#endif
			break;

		case CDFINGER_RELEASE_DEVICE:
			cdfinger_free_gpio(cdfinger);
#ifdef SUPPORT_ID_NUM
			cdfinger->chip_id = 0x00;
#endif
			misc_deregister(cdfinger->miscdev);
			break;

		case CDFINGER_WAKE_LOCK:
			cdfinger_wake_lock(cdfinger,arg);
			break;

		case CDFINGER_POWER_ON:
			err = cdfinger_power_on(cdfinger);
			break;

		case CDFINGER_POWER_OFF:
			err = cdfinger_power_off(cdfinger);
			break;
		case CDFINGER_RESET:
			cdfinger_reset(cdfinger,1);
			break;

		case CDFINGER_INITERRUPT_MODE:
			isInKeyMode = 1;  // not key mode
			cdfinger_reset(cdfinger,1);
			break;

		case CDFINGER_NEW_KEYMODE:
			isInKeyMode = 0;
			cdfinger_reset(cdfinger,1);
			break;

		case CDFINGER_HW_RESET:
			cdfinger_reset(cdfinger,arg);
			break;

		case CDFINGER_GET_STATUS:
			err = screen_status;
			break;

		case CDFINGER_REPORT_KEY:
			err = cdfinger_report_key(cdfinger, arg);
			break;

		case CDFINGER_GETID:
			chip_id = arg;
			CDFINGER_DBG("cdfinger chip_id: 0x%2x", chip_id);
			if (0x16 == chip_id) {
				strlcat(dev_info, SENSOR_ID_FPS1635SA2, sizeof(dev_info));
				CDFINGER_ERR(" %s : FP_SET_SENSOR_ID : %s \n", __func__, SENSOR_ID_FPS1635SA2);
			}
			else {
				strlcat(dev_info, "UNKNOWN!!", sizeof(dev_info));
				CDFINGER_ERR(" %s : SENSOR_ID : unknown \n", __func__);
			}
#ifdef CONFIG_HS_PRODUCT_DEVINFO
			if(NULL != dev_info && 0 != strlen(dev_info)) {
				productinfo_register(PRODUCTINFO_FINGERPRINT_ID, dev_info, NULL);
				CDFINGER_ERR("product info: %s added\n", dev_info);
			}
			else {
				CDFINGER_ERR("product_info: add fail, dev_info is Invalid!!!\n");
			}
#endif
			break;
		default:
			break;
	}
	mutex_unlock(&cdfinger->buf_lock);

	return err;
}

static const struct file_operations cdfinger_fops = {
	.owner	 = THIS_MODULE,
	.open	 = cdfinger_open,
	.unlocked_ioctl = cdfinger_ioctl,
	.release = cdfinger_release,
	.fasync  = cdfinger_async_fasync,
#if IS_ENABLED(CONFIG_COMPAT)
	.compat_ioctl = cdfinger_ioctl,
#endif
};

static struct miscdevice st_cdfinger_dev = {
	.minor = MISC_DYNAMIC_MINOR,
	.name = DEVICE_NAME,
	.fops = &cdfinger_fops,
};

#ifdef FB_NOTIFIER
static int cdfinger_fb_notifier_callback(struct notifier_block* self,
										unsigned long event, void* data)
{
	struct fb_event* evdata = data;
	unsigned int blank;
	int retval = 0;

	if (event != FB_EVENT_BLANK /* FB_EARLY_EVENT_BLANK */) {
		return 0;
	}

	blank = *(int*)evdata->data;

	switch (blank) {
		case FB_BLANK_UNBLANK:
			mutex_lock(&g_cdfingerfp_data->buf_lock);
			screen_status = 1;
			if (isInKeyMode == 0)
				cdfinger_async_report();
			mutex_unlock(&g_cdfingerfp_data->buf_lock);
			break;

		case FB_BLANK_POWERDOWN:
			mutex_lock(&g_cdfingerfp_data->buf_lock);
			screen_status = 0;
			if (isInKeyMode == 0)
				cdfinger_async_report();
			mutex_unlock(&g_cdfingerfp_data->buf_lock);
			break;

		default:
			break;
	}

	return retval;
}
#endif

#ifdef DRM_NOTIFIER
static struct drm_panel *cdfinger_active_panel = NULL;
static int cdfinger_drm_notifier_callback(struct notifier_block* self,
										unsigned long event, void* data)
{
	struct drm_panel_notifier* evdata = (struct drm_panel_notifier *)data;
	int *blank;

	if (event != DRM_PANEL_EVENT_BLANK /* FB_EARLY_EVENT_BLANK */) 
	{
		CDFINGER_DBG("event  is not DRM_PANEL_EVENT_BLANK.\n");
		return 0;
	}

	blank = evdata->data;
	CDFINGER_DBG("FB event:%lu,blank:%d", event, *blank);

	switch (*blank) {
		case DRM_PANEL_BLANK_UNBLANK: 
			mutex_lock(&g_cdfingerfp_data->buf_lock);
			screen_status = 1;
			if (isInKeyMode == 0)
				cdfinger_async_report();
			mutex_unlock(&g_cdfingerfp_data->buf_lock);
			break;

		case DRM_PANEL_BLANK_POWERDOWN:
			mutex_lock(&g_cdfingerfp_data->buf_lock);
			screen_status = 0;
			if (isInKeyMode == 0)
				cdfinger_async_report();
			mutex_unlock(&g_cdfingerfp_data->buf_lock);
			break;

		default:
			break;
	}

	CDFINGER_DBG("screen_status = %d\n", screen_status);

	return 0;
}

static int cdfinger_drm_get_pannel(struct device_node *np)
{
    int index, count;
    struct device_node *node = NULL;
    struct drm_panel *panel = NULL;

    count = of_count_phandle_with_args(np, "panel", NULL);
    if(count < 0)
	return count;

    for(index = 0; index < count; index ++)
    {
	node = of_parse_phandle(np, "panel", index);
	panel = of_drm_find_panel(node);
	of_node_put(node);
	if(!IS_ERR(panel))
	{
	    cdfinger_active_panel = panel;
	    return 0;
	}
    }
    return count;
}


static int cdfinger_init_drm_notifier(struct cdfingerfp_data *cdfinger)
{
    int ret = 0;
    CDFINGER_DBG("Init drm notifier");

    ret = cdfinger_drm_get_pannel(cdfinger->cdfinger_dev->dev.of_node);
    if(ret){
	CDFINGER_ERR("get pannel node error");
	return ret;
    }
    CDFINGER_DBG("register drm notify, active =%x\n",cdfinger_active_panel);
    cdfinger->notifier.notifier_call = cdfinger_drm_notifier_callback;

    ret = drm_panel_notifier_register(cdfinger_active_panel, &cdfinger->notifier);
    if(ret){
	CDFINGER_ERR("drm_panel_notifier_register error");
	return ret;
    }
	
    return ret;
}
#endif

#ifdef SUPPORT_ID_NUM
static int cdfinger_support_id(struct cdfingerfp_data *cdfinger)
{
	int err = 0;
	//cdfinger->fps_id_high = pinctrl_lookup_state(cdfinger->fps_pinctrl, "cdfinger_id_pin");
	//if (IS_ERR(cdfinger->fps_id_high)){
	//	CDFINGER_ERR("look up state err\n");
	//	return -1;
	//}
	//pinctrl_select_state(cdfinger->fps_pinctrl, cdfinger->fps_id_high);
	if (gpio_is_valid(cdfinger->id_num)) {
		err = gpio_request(cdfinger->id_num, "cdfinger-id");
		if (err) {
			gpio_free(cdfinger->id_num);
			err = gpio_request(cdfinger->id_num, "cdfinger-id");
			if (err) {
				CDFINGER_ERR("Could not request id gpio.\n");
				return err;
			}
		}
		gpio_direction_input(cdfinger->id_num);
	}
	else {
		CDFINGER_ERR(KERN_ERR "not valid irq gpio\n");
		return -EIO;
	}
	err = gpio_get_value(cdfinger->id_num);
	gpio_free(cdfinger->id_num);
	return err;
}
#endif

#ifdef FP_SENSOR_ID
static int fingerprint_id(void){
	int err = -1 ;
	if (gpio_is_valid(379)) {
		err = gpio_request(379, "finger-id");//gpio24
		if (err) {
			gpio_free(379);
			err = gpio_request(379,"finger-id");
			if (err) {
				CDFINGER_ERR("Could not request id gpio.\n");
				return err;
			}
		}
		gpio_direction_input(379);
	}
	else {
		CDFINGER_ERR(KERN_ERR "not valid irq gpio\n");
		return -EIO;
	}
	err = gpio_get_value(379);
	gpio_free(379);
	CDFINGER_ERR("fingerprint_id = %d.\n",err);
	return err;
}
#endif

static int cdfinger_probe(struct platform_device *pdev)
{
	struct cdfingerfp_data *cdfingerdev= NULL;
	int status = -ENODEV;
	int i;
	CDFINGER_DBG("enter\n");

#ifdef FP_SENSOR_ID
	if(fingerprint_id() == 0){
		CDFINGER_ERR("fingerprint is silead.\n");
		return -1;
	}
#endif

	cdfingerdev = kzalloc(sizeof(struct cdfingerfp_data),GFP_KERNEL);
	cdfingerdev->cdfinger_dev = pdev;

	status = cdfinger_parse_dts(&cdfingerdev->cdfinger_dev->dev, cdfingerdev);
	if(status){
		CDFINGER_ERR("cdfinger parse err %d\n",status);
		return -1;
	}

#ifdef SUPPORT_ID_NUM
	status = cdfinger_support_id(cdfingerdev);
	if (status != 1) {  // id pin is high , cdfinger
		CDFINGER_ERR("cdfinger support id error %d\n",status);
		return -1;
	}
#endif

	status = misc_register(&st_cdfinger_dev);
	if (status) {
		CDFINGER_ERR("cdfinger misc register err%d\n",status);
		return -1;
	}
	cdfingerdev->miscdev = &st_cdfinger_dev;
	mutex_init(&cdfingerdev->buf_lock);
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
       wakeup_source_init(&cdfingerdev->cdfinger_ws, "cdfinger wakelock");
#else
	wake_lock_init(&cdfingerdev->cdfinger_lock, WAKE_LOCK_SUSPEND, "cdfinger wakelock");
#endif
	cdfingerdev->cdfinger_input = input_allocate_device();
	if(!cdfingerdev->cdfinger_input){
		CDFINGER_ERR("crate cdfinger_input faile!\n");
		goto unregister_dev;
	}

	for (i = 0; i < ARRAY_SIZE(maps); i++)
		input_set_capability(cdfingerdev->cdfinger_input, maps[i].type, maps[i].code);

	cdfingerdev->cdfinger_input->name=INPUT_DEVICE_NAME;
	if(input_register_device(cdfingerdev->cdfinger_input))
	{
	  	input_free_device(cdfingerdev->cdfinger_input);
	  	cdfingerdev->cdfinger_input = NULL;
	  	goto unregister_dev;
	}

#ifdef FB_NOTIFIER
	cdfingerdev->notifier.notifier_call = cdfinger_fb_notifier_callback;
    fb_register_client(&cdfingerdev->notifier);
#endif

#ifdef DRM_NOTIFIER
	status = cdfinger_init_drm_notifier(cdfingerdev);
	if (status) {
		CDFINGER_ERR("Init drm notifier failed %d", status);
	}
#endif

	g_cdfingerfp_data = cdfingerdev;

#if IS_ENABLED(CONFIG_FP_LOGIC_PWR_CTRL)
	status = fp_logic_pwr_init(&cdfingerdev->cdfinger_dev->dev, g_cdfingerfp_data);
	if(status){
		CDFINGER_ERR("ERR: fp_logic_pwr_init fail, status=%d\n",status);
	}
#endif

	//get_hardware_info_data(HWID_FINGERPRINT, device_name_pirntfinger);
	return 0;

unregister_dev:
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
	wakeup_source_trash(&cdfingerdev->cdfinger_ws);
#else
	wake_lock_destroy(&cdfingerdev->cdfinger_lock);
#endif
	misc_deregister(&st_cdfinger_dev);
	kfree(cdfingerdev);
	return  status;
}


static const struct of_device_id cdfinger_of_match[] = {
	{ .compatible = "cdfinger,fps998e", },
	{ .compatible = "cdfinger,fingerprint", },
	{},
};

static const struct platform_device_id cdfinger_id[] = {
	{"cdfinger_fp", 0},
	{}
};

static struct platform_driver cdfinger_driver = {
	.driver = {
		.name = "cdfinger_fp",
		.of_match_table = cdfinger_of_match,
	},
	.id_table = cdfinger_id,
	.probe = cdfinger_probe,
};

static int __init cdfinger_fp_init(void)
{
	return platform_driver_register(&cdfinger_driver);
}

static void __exit cdfinger_fp_exit(void)
{
	platform_driver_unregister(&cdfinger_driver);
}

late_initcall(cdfinger_fp_init);

module_exit(cdfinger_fp_exit);

MODULE_DESCRIPTION("cdfinger Driver");
MODULE_AUTHOR("cdfinger@cdfinger.com");
MODULE_LICENSE("GPL");
MODULE_ALIAS("cdfinger");
