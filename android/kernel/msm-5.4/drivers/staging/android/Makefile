# SPDX-License-Identifier: GPL-2.0
ccflags-y += -I$(src)			# needed for trace events

obj-y					+= ion/

obj-$(CONFIG_ASHMEM)			+= ashmem.o
obj-$(CONFIG_ANDROID_VSOC)		+= vsoc.o

obj-$(CONFIG_HS_TIMED_GPIO)	+= timed_gpio_haptic.o
timed_gpio_haptic-objs = timed_output.o timed_gpio.o
