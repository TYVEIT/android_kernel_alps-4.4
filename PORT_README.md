# k39tv1 / MT6739 开源内核移植说明（xh-1 分支）

基于 TYVEIT/android_kernel_alps-4.4（Linux 4.4.146）恢复到设备原厂状态，
并补齐开源 drop 缺失的驱动。

## 本分支改动

### 面板驱动
- `drivers/misc/mediatek/lcm/jd9365_boe_vdo_wxga_hnh/`
  - 参数从原厂 boot.img 反汇编还原：480x854、BURST VDO、2-lane、PLL 200
  - 36 条 init 表逐字节还原自厂商内核（记录 0xAC=delay / 0xAD=end）
  - 编译产物中的表与厂商内核精确匹配（偏移 0x1561358）
  - 已注册进 mt65xx_lcm_list；port defconfig 的 CUSTOM_KERNEL_LCM 指向它

### 加速度计（mir3da）
- 新增 `drivers/misc/mediatek/sensors-1.0/accelerometer/mir3da/`
  - `mir3da_core.c/.h` — MiraMEMS GPL v2 核心（经 general_op_s 回调访问总线）
  - `mir3da_mtk.c` — MTK sensors-1.0 适配层（i2c probe + acc_register_*）
  - 反汇编确认原厂是 mir3da（Kconfig 符号虽叫 STK3X3X），i2c 0x26/0x27
- 已修复的 bug：
  - 核心错误日志曾被空 `printf` 回调吞掉 → 现用 vprintk 转发到 `[MIR3DA]` 日志
  - 原只探测 i2c-0 → 现遍历 i2c-0..7 全部总线
- defconfig: `CONFIG_MIR3DA_ACCELEROMETER=y`

### 内核日志（无 recovery / 无串口调试）
- `init/main.c` start_kernel() 最前面加 `[PORT]` 启动标识（分支/面板/传感器/编译时间）
- 面板、加速度计 probe 处加 `[PORT/LCM]` / `[PORT/GSENSOR]` 日志
- 日志进 MTK ram_console + pstore（`/proc/last_kmsg`、`/sys/fs/pstore/`），断电不丢
- `port_tools/dump_bootlog.sh`：把持久日志导出到 `/cache/port_bootlog.txt`

**卡开机时取日志**：长按电源重启 → 进能开机的系统 → `sh dump_bootlog.sh`
→ `adb pull /cache/port_bootlog.txt`，看 `[PORT]` 标识和最后几行判断卡在哪。

### 打包
- `scripts/pack_from_template.py`：只替换 kernel 区，保留 header/ramdisk/签名尾
- 自测：原 kernel 回灌逐字节复现模板

## 编译

```
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
cp arch/arm64/configs/k39tv1_64_bsp_port_defconfig .config
make olddefconfig
# 用 NDK r19c clang 8.0.2（见 .github/workflows/build-bootimg.yml）
make -j$(nproc) LOCALVERSION= CC="$TC/clang --target=aarch64-linux-gnu" \
  KCFLAGS="-Wno-error -Wno-unknown-warning-option $INCS" Image.gz
```

`LOCALVERSION=` 必须保留，否则 vermagic 带 `+`，vendor ko 加载不了。

## 已知限制
- 摄像头：设备无摄像头，port defconfig 已关闭 IMGSENSOR
- 加速度计校准数据仅在内存（芯片上电自校准），不持久化
