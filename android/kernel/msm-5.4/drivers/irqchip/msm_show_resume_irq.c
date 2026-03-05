// SPDX-License-Identifier: GPL-2.0-only
/*
 * Copyright (c) 2011, 2014-2016, 2018, 2020, The Linux Foundation. All rights reserved.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>

#ifdef CONFIG_HS_PM_DEBUG
int msm_show_resume_irq_mask = 1;
#else  /* CONFIG_HISENSE_PM_DEBUG */
int msm_show_resume_irq_mask;
#endif /* CONFIG_HISENSE_PM_DEBUG */
module_param_named(
	debug_mask, msm_show_resume_irq_mask, int, 0664);
