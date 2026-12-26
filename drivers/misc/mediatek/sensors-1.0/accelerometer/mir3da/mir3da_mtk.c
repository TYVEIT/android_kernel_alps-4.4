/* MTK sensors-1.0 adapter for the MiraMEMS mir3da (DA380-class) accelerometer.
 *
 * The vendor kernel for k39tv1_64_bsp (t960_39_P) enables this part with
 * CONFIG_CUSTOM_KERNEL_ACCELEROMETER=y and CONFIG_MTK_STK3X3X=y; the part is
 * actually a mir3da (MIR3DA_LOG strings confirmed in the vendor Image), probed
 * over I2C at 0x26/0x27.  The open-source ALPS drop has neither the STK3X3X
 * Kconfig symbol nor a mir3da driver, so this file re-adds it.
 *
 * Chip access is delegated to the GPL mir3da_core.c through general_op_s;
 * this layer only supplies the bus callbacks and wires the device into the
 * MTK sensors-1.0 framework (acc_register_control_path / acc_register_data_path
 * / acc_driver_add) exactly like mc3433/bmi160 in the same directory.
 *
 * No device-tree node is required: MTK's accelerometer framework probes the
 * driver from gsensor_init_list, and the direction conversion uses the
 * default layout (0) because the vendor DTB carries no mediatek,gsensor node.
 *
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2.
 */

#include <linux/module.h>
#include <linux/init.h>
#include <linux/slab.h>
#include <linux/i2c.h>
#include <linux/mutex.h>
#include <linux/delay.h>
#include <linux/err.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <stdarg.h>

#include "mir3da_core.h"
#include "mir3da_cust.h"
#include "../inc/accel.h"
#include "../../hwmon/include/hwmsen_helper.h"

#define MIR3DA_TAG                  "[MIR3DA] "

struct mir3da_mtk_data {
	struct i2c_client       *client;
	struct mutex             mutex;
	struct hwmsen_convert    cvt;
	MIR_HANDLE               handle;
	int                      enabled;
};

static struct mir3da_mtk_data *mir3da_obj;

/* ------------------------------------------------------------------------- */
/* general_op_s SMI callbacks (PLAT_HANDLE == i2c_client)                    */
/* ------------------------------------------------------------------------- */
static int mir3da_smi_read(PLAT_HANDLE handle, unsigned char addr,
			   unsigned char *data)
{
	struct i2c_client *client = (struct i2c_client *)handle;

	if (i2c_master_send(client, (const char *)&addr, 1) != 1)
		return 1;
	if (i2c_master_recv(client, (char *)data, 1) != 1)
		return 1;
	return 0;
}

static int mir3da_smi_write(PLAT_HANDLE handle, unsigned char addr,
			    unsigned char data)
{
	struct i2c_client *client = (struct i2c_client *)handle;
	char buf[2] = { addr, data };

	return (i2c_master_send(client, buf, 2) == 2) ? 0 : 1;
}

static int mir3da_smi_read_block(PLAT_HANDLE handle, unsigned char base_addr,
				 unsigned char count, unsigned char *data)
{
	struct i2c_client *client = (struct i2c_client *)handle;

	if (i2c_master_send(client, (const char *)&base_addr, 1) != 1)
		return 0;
	if (i2c_master_recv(client, (char *)data, count) != count)
		return 0;
	return count;
}

/* Calibration persistence is optional; keep it in-memory.  The vendor part
 * self-calibrates on init, so returning fixed values is sufficient here. */
static int mir3da_data_save(unsigned char *data)
{
	return 0;
}

static int mir3da_data_get(unsigned char *data)
{
	return 0;
}

static void mir3da_msdelay(int ms)
{
	mdelay(ms);
}

/* [PORT] BUGFIX: the core reports every error (chip not found, i2c failures,
 * init failures) through myprintf.  The original empty stubs swallowed all of
 * them, so dmesg showed nothing when the sensor failed to probe.  Forward to
 * the kernel log with a [PORT/GSENSOR] tag. */
static int mir3da_printf(const char *fmt, ...)
{
	va_list args;
	int ret;

	/* core format strings already carry the "[MIR3DA] " MI_TAG prefix */
	va_start(args, fmt);
	ret = vprintk(fmt, args);
	va_end(args);
	return ret;
}

static int mir3da_sprintf(char *buf, const char *fmt, ...)
{
	va_list args;
	int ret;

	va_start(args, fmt);
	ret = vsnprintf(buf, MIR3DA_BUFSIZE, fmt, args);
	va_end(args);
	return ret;
}

MIR_GENERAL_OPS_DECLARE(mir3da_ops,
	mir3da_smi_read, mir3da_smi_read_block, mir3da_smi_write,
	mir3da_data_save, mir3da_data_get, mir3da_msdelay,
	mir3da_printf, mir3da_sprintf);

/* ------------------------------------------------------------------------- */
/* acc_control_path / acc_data_path                                          */
/* ------------------------------------------------------------------------- */
static int mir3da_open_report_data(int open)
{
	return 0;
}

static int mir3da_enable_nodata(int en)
{
	if (!mir3da_obj)
		return -EINVAL;
	mir3da_set_enable(mir3da_obj->handle, en ? 1 : 0);
	mir3da_obj->enabled = en;
	return 0;
}

static int mir3da_set_delay(u64 delay)
{
	return 0;
}

static int mir3da_batch(int flag, int64_t samplingPeriodNs,
			int64_t maxBatchReportLatencyNs)
{
	return 0;
}

static int mir3da_flush(void)
{
	return 0;
}

static int mir3da_get_data(int *x, int *y, int *z, int *status)
{
	short rx = 0, ry = 0, rz = 0;
	int err;

	if (!mir3da_obj)
		return -EINVAL;

	err = mir3da_read_data(mir3da_obj->handle, &rx, &ry, &rz);
	if (err)
		return err;

	/* Apply hardware mounting direction (default layout 0). */
	*x =  rx * mir3da_obj->cvt.sign[0];
	*y =  ry * mir3da_obj->cvt.sign[1];
	*z =  rz * mir3da_obj->cvt.sign[2];
	*status = 1;
	return 0;
}

static int mir3da_get_raw_data(int *x, int *y, int *z)
{
	int status;
	return mir3da_get_data(x, y, z, &status);
}

/* ------------------------------------------------------------------------- */
/* i2c driver                                                                */
/* ------------------------------------------------------------------------- */
static int mir3da_i2c_probe(struct i2c_client *client,
			    const struct i2c_device_id *id)
{
	struct mir3da_mtk_data *obj;
	struct acc_control_path ctl = {0};
	struct acc_data_path data = {0};
	int err = 0;

	obj = kzalloc(sizeof(*obj), GFP_KERNEL);
	if (!obj)
		return -ENOMEM;

	mutex_init(&obj->mutex);
	obj->client = client;
	i2c_set_clientdata(client, obj);
	mir3da_obj = obj;

	/* Default mounting layout; no DTB node on this device. */
	hwmsen_get_convert(0, &obj->cvt);

	err = mir3da_install_general_ops(&mir3da_ops);
	if (err) {
		pr_err(MIR3DA_TAG "install general ops failed\n");
		goto err_free;
	}

	obj->handle = mir3da_core_init((PLAT_HANDLE)client);
	if (!obj->handle) {
		pr_err(MIR3DA_TAG "core init failed (no chip found)\n");
		err = -ENODEV;
		goto err_free;
	}

	ctl.open_report_data = mir3da_open_report_data;
	ctl.enable_nodata = mir3da_enable_nodata;
	ctl.set_delay = mir3da_set_delay;
	ctl.batch = mir3da_batch;
	ctl.flush = mir3da_flush;
	ctl.is_report_input_direct = false;
	ctl.is_support_batch = false;
	ctl.is_use_common_factory = false;
	err = acc_register_control_path(&ctl);
	if (err) {
		pr_err(MIR3DA_TAG "register control path failed\n");
		goto err_free;
	}

	data.get_data = mir3da_get_data;
	data.get_raw_data = mir3da_get_raw_data;
	data.vender_div = 1000;
	err = acc_register_data_path(&data);
	if (err) {
		pr_err(MIR3DA_TAG "register data path failed\n");
		goto err_free;
	}

	pr_info(MIR3DA_TAG "probe ok at i2c 0x%02x\n", client->addr);
	return 0;

err_free:
	mir3da_obj = NULL;
	kfree(obj);
	return err;
}

static int mir3da_i2c_remove(struct i2c_client *client)
{
	struct mir3da_mtk_data *obj = i2c_get_clientdata(client);

	if (obj) {
		mir3da_set_enable(obj->handle, 0);
		mir3da_obj = NULL;
		kfree(obj);
	}
	return 0;
}

static const struct i2c_device_id mir3da_i2c_id[] = {
	{ MIR3DA_DRV_NAME, 0 },
	{ },
};
MODULE_DEVICE_TABLE(i2c, mir3da_i2c_id);

static struct i2c_driver mir3da_i2c_driver = {
	.driver = {
		.name = MIR3DA_DRV_NAME,
	},
	.probe = mir3da_i2c_probe,
	.remove = mir3da_i2c_remove,
	.id_table = mir3da_i2c_id,
};

static int mir3da_local_init(void)
{
	struct i2c_adapter *adap;
	struct i2c_board_info info;
	struct i2c_client *client;
	unsigned short addr_list[] = { 0x18, I2C_CLIENT_END };
	int err;

	pr_notice("[PORT/GSENSOR] mir3da_local_init: registering "
		  "MIR3DA accelerometer (dt gsensor@18 on i2c-1)\n");

	/* [PORT] The device dtbo declares the accelerometer as gsensor@18
	 * under i2c@11008000 (bus 1).  Scanning all 6 i2c buses x 4
	 * addresses makes mt-i2c time out (~2 s per absent address, plus a
	 * verbose register dump): ~26 s inside late_initcall acc_init(),
	 * which exceeds the 30 s hardware watchdog and resets the board
	 * (WDT reboot at 31.28 s, androidboot.bootreason=watchdog).
	 * Probe only the DT bus/address so acc_init finishes in <= ~2 s.
	 *
	 * Also note: 4.4's i2c_new_probed_device() walks addr_list[0..]
	 * until I2C_CLIENT_END and does NOT accept NULL; the old NULL
	 * argument caused a data abort at address 0x0 in acc_init.
	 */
	adap = i2c_get_adapter(1);
	if (adap) {
		memset(&info, 0, sizeof(info));
		strlcpy(info.type, MIR3DA_DRV_NAME, sizeof(info.type));

		client = i2c_new_probed_device(adap, &info, addr_list, NULL);
		if (!IS_ERR_OR_NULL(client))
			pr_notice(MIR3DA_TAG "probed on i2c-1 @0x%02x\n",
				  client->addr);
		else
			pr_warn(MIR3DA_TAG "no device at i2c-1 @0x18\n");
		i2c_put_adapter(adap);
	} else {
		pr_warn(MIR3DA_TAG "i2c-1 adapter not available\n");
	}

	err = i2c_add_driver(&mir3da_i2c_driver);
	if (err) {
		pr_err(MIR3DA_TAG "i2c_add_driver failed\n");
		return err;
	}
	return 0;
}

static int mir3da_remove(void)
{
	i2c_del_driver(&mir3da_i2c_driver);
	return 0;
}

static struct acc_init_info mir3da_init_info = {
	.name = MIR3DA_DRV_NAME,
	.init = mir3da_local_init,
	.uninit = mir3da_remove,
};

static int __init mir3da_mtk_init(void)
{
	return acc_driver_add(&mir3da_init_info);
}

static void __exit mir3da_mtk_exit(void)
{
}

module_init(mir3da_mtk_init);
module_exit(mir3da_mtk_exit);

MODULE_DESCRIPTION("MiraMEMS mir3da accelerometer - MTK sensors-1.0 port");
MODULE_LICENSE("GPL v2");
