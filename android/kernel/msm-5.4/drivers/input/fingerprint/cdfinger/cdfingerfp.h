/*************************************************************************
  > File Name: cdfingerfp.h
  > Author: songanqi1
  > Mail: songanqi1@hisense.com
  > Created Time: Thursday, June 23, 2022 AM10:45:09 HKT
 ************************************************************************/
#ifndef __CDFINGER_FP_H__
#define __CDFINGER_FP_H__
#include <linux/io.h>
#include <linux/fcntl.h>
#include <linux/fs.h>
#include <linux/types.h>
#include <linux/errno.h>
#include <linux/err.h>
#include <linux/workqueue.h>


#define DEVICE_NAME "fpsdev0"
#define INPUT_DEVICE_NAME "cdfinger_input"
//#define SUPPORT_ID_NUM
#define POWER_GPIO
#define DRM_NOTIFIER
#undef FP_SENSOR_ID
//#define POWER_REGULATOR
#define SENSOR_ID_FPS1635SA2 "FPS1635SA2"

#define CDFINGER_IOCTL_MAGIC_NO				0xFB
#define CDFINGER_INIT						_IOW(CDFINGER_IOCTL_MAGIC_NO, 0, uint8_t)
#define CDFINGER_GETIMAGE					_IOW(CDFINGER_IOCTL_MAGIC_NO, 1, uint8_t)
#define CDFINGER_INITERRUPT_MODE			_IOW(CDFINGER_IOCTL_MAGIC_NO, 2, uint8_t)
#define CDFINGER_INITERRUPT_KEYMODE			_IOW(CDFINGER_IOCTL_MAGIC_NO, 3, uint8_t)
#define CDFINGER_INITERRUPT_FINGERUPMODE	_IOW(CDFINGER_IOCTL_MAGIC_NO, 4, uint8_t)
#define CDFINGER_RELEASE_WAKELOCK			_IO(CDFINGER_IOCTL_MAGIC_NO, 5)
#define CDFINGER_CHECK_INTERRUPT			_IO(CDFINGER_IOCTL_MAGIC_NO, 6)
#define CDFINGER_SET_SPI_SPEED				_IOW(CDFINGER_IOCTL_MAGIC_NO, 7, uint32_t)
#define CDFINGER_REPORT_KEY_LEGACY			_IOW(CDFINGER_IOCTL_MAGIC_NO, 10, uint8_t)
#define CDFINGER_POWERDOWN					_IO(CDFINGER_IOCTL_MAGIC_NO, 11)
#define CDFINGER_GETID						_IOW(CDFINGER_IOCTL_MAGIC_NO, 12, uint8_t)

#define CDFINGER_INIT_GPIO					_IO(CDFINGER_IOCTL_MAGIC_NO,20)
#define CDFINGER_INIT_IRQ					_IO(CDFINGER_IOCTL_MAGIC_NO,21)
#define CDFINGER_POWER_ON					_IO(CDFINGER_IOCTL_MAGIC_NO,22)
#define CDFINGER_RESET						_IO(CDFINGER_IOCTL_MAGIC_NO,23)
#define CDFINGER_POWER_OFF					_IO(CDFINGER_IOCTL_MAGIC_NO,24)
#define CDFINGER_RELEASE_DEVICE				_IO(CDFINGER_IOCTL_MAGIC_NO,25)

#define CDFINGER_DISABLE_IRQ				_IO(CDFINGER_IOCTL_MAGIC_NO, 13)
#define CDFINGER_HW_RESET					_IOW(CDFINGER_IOCTL_MAGIC_NO, 14, uint8_t)
#define CDFINGER_GET_STATUS					_IO(CDFINGER_IOCTL_MAGIC_NO, 15)
#define CDFINGER_REPORT_KEY					_IOW(CDFINGER_IOCTL_MAGIC_NO,19,key_report_t)
#define CDFINGER_NEW_KEYMODE				_IOW(CDFINGER_IOCTL_MAGIC_NO, 37, uint8_t)
#define CDFINGER_WAKE_LOCK					_IOW(CDFINGER_IOCTL_MAGIC_NO,26,uint8_t)

/*if want change key value for event , do it*/
#define CF_NAV_INPUT_UP						600
#define CF_NAV_INPUT_DOWN					601
#define CF_NAV_INPUT_LEFT					602
#define CF_NAV_INPUT_RIGHT					603
#define CF_NAV_INPUT_CLICK					584
#define CF_NAV_INPUT_DOUBLE_CLICK			KEY_VOLUMEUP
#define CF_NAV_INPUT_LONG_PRESS				605

#define CF_KEY_INPUT_HOME					KEY_HOME
#define CF_KEY_INPUT_MENU					KEY_MENU
#define CF_KEY_INPUT_BACK					KEY_BACK
#define CF_KEY_INPUT_POWER					KEY_POWER
#define CF_KEY_INPUT_CAMERA					KEY_CAMERA

typedef struct key_report {
	int key;
	int value;
}key_report_t;

struct cdfinger_key_map {
	unsigned int type;
	unsigned int code;
};

struct cdfingerfp_data {
	struct platform_device *cdfinger_dev;
	struct miscdevice *miscdev;
#ifdef SUPPORT_ID_NUM
	u32 id_num;
	u8 chip_id;
	//	struct pinctrl *fps_pinctrl;
	//	struct pinctrl_state *fps_id_high;
#endif
	u32 irq_num;
	u32 reset_num;
	int power_enabled;
	int ws_enabled;
#ifdef POWER_GPIO
	u32 pwr_num;
#endif
#ifdef POWER_REGULATOR
	struct regulator *vdd;
#endif	
	struct fasync_struct *async_queue;
#if IS_ENABLED(CONFIG_PM_WAKELOCKS)
	struct wakeup_source cdfinger_ws;
#else 
	struct wake_lock cdfinger_lock;
#endif
	struct notifier_block notifier;
	struct mutex buf_lock;
	struct input_dev* cdfinger_input;
}*g_cdfingerfp_data;


#if IS_ENABLED(CONFIG_FP_LOGIC_PWR_CTRL)
typedef struct{
	u32 logic_pwr_irq;
	struct delayed_work dwork;
	struct cdfingerfp_data* cdfinger;
	struct pinctrl *pinctrl;
}fp_logic_pwr_t;
#endif

#endif
