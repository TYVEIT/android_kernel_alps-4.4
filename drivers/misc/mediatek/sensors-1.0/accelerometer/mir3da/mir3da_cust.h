/* Platform macros required by mir3da_core.c.
 *
 * The core is platform-agnostic: it reaches the bus through the
 * general_op_s callbacks installed by the MTK adapter (mir3da_mtk.c).
 * This header only carries the few platform constants the core needs.
 *
 * Recovered from the vendor boot.img of k39tv1_64_bsp (t960_39_P):
 * the mir3da (MiraMEMS / DA380-class) 3-axis accelerometer is enabled by
 * CONFIG_CUSTOM_KERNEL_ACCELEROMETER=y and probed at I2C 0x26 / 0x27
 * (SA0 low/high).  GPL-licensed core, see mir3da_core.c.
 */

#ifndef __MIR3DA_CUST_H__
#define __MIR3DA_CUST_H__

#define MIR3DA_I2C_ADDR             0x27

#define MIR3DA_DRV_NAME             "mir3da"
#define MIR3DA_INPUT_DEV_NAME       MIR3DA_DRV_NAME
#define MIR3DA_MISC_NAME            MIR3DA_DRV_NAME

/* Sensor sensitivity: 1024 LSB/g (matches the 12-bit NSA / DA380 core). */
#define LSG                         1024

#define MIR3DA_AUTO_ADDR_SCAN        1

#endif /* __MIR3DA_CUST_H__ */
