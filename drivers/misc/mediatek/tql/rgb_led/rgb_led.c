/*
 * Copyright (C) 2017 MediaTek Inc.
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License version 2 as
 * published by the Free Software Foundation.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU General Public License for more details.
 */

/*
 * TQL RGB LED driver (t960_39_P / k39tv1_64_bsp).
 *
 * The stock kernel exposes one sysfs node, "rgb_led", under the
 * "led_mode" platform device (DT compatible "mediatek,led_mode").
 * User space writes a small mode number, the driver selects the
 * matching pre-defined pin state. States are described in the device
 * tree as pinctrl states "led_mode0_en0" / "led_mode0_en1"; boards
 * that reuse the camera power-down pin provide "cam0_pnd_h" instead.
 */

#include <linux/module.h>
#include <linux/kernel.h>
#include <linux/init.h>
#include <linux/platform_device.h>
#include <linux/of.h>
#include <linux/of_gpio.h>
#include <linux/gpio.h>
#include <linux/pinctrl/consumer.h>
#include <linux/device.h>
#include <linux/slab.h>
#include <linux/err.h>

#define RGB_LED_TAG			"[RGB-LED]"
#define RGB_LED_DEV_NAME		"led_mode"
#define RGB_LED_ATTR_NAME		"rgb_led"
#define RGB_LED_MAX_MODE		2

struct rgb_led_data {
	struct device		*dev;
	struct pinctrl		*pinctrl;
	struct pinctrl_state	*state_en0;
	struct pinctrl_state	*state_en1;
	int			gpio;
	unsigned int		current_led_mode;
	struct mutex		lock;
};

static struct rgb_led_data *g_rgb_led;

static int rgb_led_apply_mode(struct rgb_led_data *drv, unsigned int mode)
{
	int ret = 0;

	if (drv->pinctrl && drv->state_en0 && drv->state_en1) {
		if (mode == 0)
			ret = pinctrl_select_state(drv->pinctrl, drv->state_en0);
		else
			ret = pinctrl_select_state(drv->pinctrl, drv->state_en1);
		if (ret)
			pr_notice(RGB_LED_TAG" %s : pinctrl select err %d\n",
				  __func__, ret);
		return ret;
	}

	if (gpio_is_valid(drv->gpio)) {
		ret = gpio_direction_output(drv->gpio, mode ? 1 : 0);
		if (ret)
			pr_notice(RGB_LED_TAG" %s : gpio err %d\n",
				  __func__, ret);
		return ret;
	}

	return -ENODEV;
}

static ssize_t custom_led_show(struct device *dev,
			       struct device_attribute *attr, char *buf)
{
	struct rgb_led_data *drv = g_rgb_led;

	if (!drv)
		return -ENODEV;

	return snprintf(buf, PAGE_SIZE, "%u\n", drv->current_led_mode);
}

static ssize_t set_rgb_led_mode(struct device *dev,
				struct device_attribute *attr,
				const char *buf, size_t count)
{
	struct rgb_led_data *drv = g_rgb_led;
	unsigned int mode = 0;
	int ret;

	if (!drv)
		return -ENODEV;

	ret = kstrtouint(buf, 0, &mode);
	if (ret)
		return ret;

	if (mode > RGB_LED_MAX_MODE) {
		pr_notice(RGB_LED_TAG" %s : Invalid values %u\n", __func__, mode);
		return -EINVAL;
	}

	mutex_lock(&drv->lock);
	rgb_led_apply_mode(drv, mode);
	drv->current_led_mode = mode;
	mutex_unlock(&drv->lock);

	pr_notice(RGB_LED_TAG" %s : mode=%u\n", __func__, mode);
	return count;
}

static DEVICE_ATTR(rgb_led, S_IRUGO | S_IWUSR,
		   custom_led_show, set_rgb_led_mode);

static int led_mode_gpio_init(struct rgb_led_data *drv)
{
	struct device_node *np = drv->dev->of_node;
	int ret;

	drv->gpio = -EINVAL;

	if (np)
		drv->gpio = of_get_named_gpio(np, "led_mode_gpio", 0);

	if (gpio_is_valid(drv->gpio)) {
		ret = devm_gpio_request_one(drv->dev, drv->gpio,
					    GPIOF_OUT_INIT_LOW, "rgb_led_en");
		if (ret) {
			pr_notice(RGB_LED_TAG" %s : gpio request err %d\n",
				  __func__, ret);
			return ret;
		}
	}

	drv->pinctrl = devm_pinctrl_get(drv->dev);
	if (IS_ERR(drv->pinctrl)) {
		/* No pinctrl is not fatal: single-pin boards use the gpio. */
		drv->pinctrl = NULL;
		return 0;
	}

	drv->state_en0 = pinctrl_lookup_state(drv->pinctrl, "led_mode0_en0");
	if (IS_ERR(drv->state_en0)) {
		drv->state_en0 = pinctrl_lookup_state(drv->pinctrl, "cam0_pnd_h");
		if (IS_ERR(drv->state_en0)) {
			pr_notice(RGB_LED_TAG" %s : pinctrl err, led_mode0_en0\n",
				  __func__);
			drv->state_en0 = NULL;
		}
	}

	drv->state_en1 = pinctrl_lookup_state(drv->pinctrl, "led_mode0_en1");
	if (IS_ERR(drv->state_en1)) {
		pr_notice(RGB_LED_TAG" %s : pinctrl err, led_mode0_en1\n",
			  __func__);
		drv->state_en1 = NULL;
	}

	return 0;
}

static int led_mode_probe(struct platform_device *pdev)
{
	struct rgb_led_data *drv;
	int ret;

	drv = devm_kzalloc(&pdev->dev, sizeof(*drv), GFP_KERNEL);
	if (!drv)
		return -ENOMEM;

	drv->dev = &pdev->dev;
	mutex_init(&drv->lock);
	platform_set_drvdata(pdev, drv);

	ret = led_mode_gpio_init(drv);
	if (ret)
		return ret;

	ret = device_create_file(&pdev->dev, &dev_attr_rgb_led);
	if (ret) {
		pr_notice(RGB_LED_TAG" %s : create sysfs err %d\n",
			  __func__, ret);
		return ret;
	}

	g_rgb_led = drv;

	pr_notice(RGB_LED_TAG" %s\n", __func__);
	return 0;
}

static int led_mode_remove(struct platform_device *pdev)
{
	struct rgb_led_data *drv = platform_get_drvdata(pdev);

	device_remove_file(&pdev->dev, &dev_attr_rgb_led);
	g_rgb_led = NULL;

	if (drv)
		pr_notice(RGB_LED_TAG" %s : current_led_mode=%u\n",
			  __func__, drv->current_led_mode);

	return 0;
}

static const struct of_device_id led_mode_of_match[] = {
	{ .compatible = "mediatek,led_mode" },
	{ /* sentinel */ }
};
MODULE_DEVICE_TABLE(of, led_mode_of_match);

static struct platform_driver led_mode_driver = {
	.probe = led_mode_probe,
	.remove = led_mode_remove,
	.driver = {
		.name = RGB_LED_DEV_NAME,
		.owner = THIS_MODULE,
		.of_match_table = led_mode_of_match,
	},
};

static int __init rgb_led_init(void)
{
	int ret;

	ret = platform_driver_register(&led_mode_driver);
	if (ret) {
		pr_notice(RGB_LED_TAG" tql : register failed %d\n", ret);
		return ret;
	}

	return 0;
}

static void __exit rgb_led_exit(void)
{
	platform_driver_unregister(&led_mode_driver);
}

module_init(rgb_led_init);
module_exit(rgb_led_exit);

MODULE_AUTHOR("TQL");
MODULE_DESCRIPTION("TQL RGB LED driver");
MODULE_LICENSE("GPL");
