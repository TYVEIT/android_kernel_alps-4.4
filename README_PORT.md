# k39tv1_64_bsp 开源内核移植说明

## 本轮复核结论（基于 boot-1version.zip）

`boot-1version.zip` 解出的 `boot.img` 与仓库里的 `scripts/packaging/boot_template.img`
**逐字节相同**（sha256 `246c887e…`），也就是上一次移植用的就是这份固件。这份镜像的
事实（`bootdiff.py` 可复现）：

| 项目 | 值 |
|---|---|
| 内核版本 | `Linux version 4.4.146 (root@localhost.localdomain)` |
| 编译器 | Android clang 6.0.2 (r316199 / LLVM 34361f19) |
| 编译时间 | **Wed Jun 1 01:15:46 CST 2022** |
| 厂商源码树 | `/data/t960_39_P/kernel-4.4/` |
| boot 头 | header v1 / page 2048 / ramdisk 0 |
| 布局 | 24MB，`gzip(Image) 8492458 + DTB 67910`，尾部 16.6MB 签名区 |
| cmdline | `bootopt=64S3,32N2,64N2 buildvariant=user veritykeyid=id:7e4333f9…` |
| IKCONFIG | 3522 个符号 |

（README 旧版写的「编译日期 2022-07-04、1329 项配置」与这份镜像不符，已更正。）

### 上次移植为什么会出问题

不是打包问题，是**源码包比固件旧**。这份开源 ALPS 4.4 drop 里根本没有固件用到的
三个组件，`make olddefconfig` 会把它们**静默丢掉**（不报错、不警告）：

| 符号 | 固件 | 本源码树 |
|---|---|---|
| `CONFIG_CUSTOM_KERNEL_LCM` | `"jd9365_boe_vdo_wxga_hnh"` | 无此驱动目录（只有 `jd9365_hd720_dsi`，720x1280） |
| `CONFIG_MTK_STK3X3X` | `y` | 无 Kconfig、无驱动 |
| `CONFIG_TQL_DRIVER_SUPPORT` | `y` | 无 `drivers/misc/mediatek/tql/` |
| `CONFIG_TQL_RGB_LED` | `y` | 同上 |
| `CONFIG_CUSTOM_KERNEL_IMGSENSOR` | 9 个 sensor | 只有 ov13870/ov8856/s5k2t7sp，全不在列表里 |

用**原厂配置**在这份源码里直接编译，会在 LCM 这一步硬失败：

```
drivers/misc/mediatek/lcm/mt65xx_lcm_list.c:1219:8:
  error: size of array 'assertion_failed_at_line_1219' is negative
LCM_COMPILE_ASSERT(sizeof(lcm_driver_list) / sizeof(LCM_DRIVER *) != 0);
```

因为 `lcm/Makefile` 用 `CONFIG_CUSTOM_KERNEL_LCM` 去 `obj-y += <名字>/`，目录不存在、
`lcm_driver_list[]` 变空。上一次移植的绕法是把配置改成 `jd9365_hd720_dsi`（720x1280）并关掉摄像头——
**设备真实面板（BOE，480x854，名字里带 wxga 只是参考设计遗留）的驱动从头到尾不在源码里**，
屏幕行为自然不对。

另一个可对照的证据：从闭源 Image 里能抽出厂商编译时的 1070 个源文件路径，其中 **9 个在
本 drop 里不存在**（见 `work/newboot/vendor_files_missing.txt`），包括
`tql/rgb_led/rgb_led.c` 和 9 个摄像头 sensor。

## 本轮已做的修改

1. **补上面板驱动** `drivers/misc/mediatek/lcm/jd9365_boe_vdo_wxga_hnh/`
   - 名字与固件一致（`jd9365_boe_vdo_wxga_hnh`），2-lane DSI burst video mode
   - **参数来自厂商内核反汇编，不是推测**：真实分辨率 **480x854**（"wxga" 是参考设计
     遗留命名），PLL 200MHz，vsa4/vbp25/vfp25、hsa10/hbp50/hfp50。
     `LCM_DRIVER` 对象定位在 `0xffffff80095fd830`（文件 `0x157d830`），
     init 表在 `0x157d948`（36 条，每条 72 字节，0xAC=delay / 0xAD=end）。
   - 注册进 `mt65xx_lcm_list.c` / `mt65xx_lcm_list.h`（`JD9365_BOE_VDO_WXGA_HNH`）
   - 已用交叉 gcc 实机编译通过：`make O=… drivers/misc/mediatek/lcm/` → 0 error
   - **字节级校验通过**：编译产物 `.data` 段中的 init 表与厂商内核原始表
     逐字节一致（`jd9365_boe_...o --only-section=.data` @offset 360，2592 字节精确匹配）。
     面板初始化序列 100% 还原，无需上机盲调时序。
2. **补上 TQL LED 驱动** `drivers/misc/mediatek/tql/rgb_led/rgb_led.c`
   - 依据固件里残留的字符串还原：sysfs `rgb_led`（`set_rgb_led_mode` /
     `custom_led_show` / `current_led_mode`）、pinctrl 状态 `led_mode0_en0`/`_en1`
     （缺失时回退 `cam0_pnd_h`）、compatible `mediatek,led_mode`
   - `drivers/misc/mediatek/{Kconfig,Makefile}` 已挂载，编译通过
3. **配置回归真值**：`arch/arm64/configs/k39tv1_64_bsp_stock_defconfig` 现在是从
   `boot.img` IKCONFIG 直接导出的 3522 行原样配置（不再手工改）。
   可编译版另存 `k39tv1_64_bsp_port_defconfig`（只多了「关摄像头」一处，因为 sensor 源码缺失）。
4. **新工具**
   - `scripts/packaging/bootdiff.py` — 两份 boot.img 逐项对比（版本串 / DTB / cmdline /
     签名尾 / 全量配置 diff）。拿到新版固件后一条命令就能定位差异
   - `scripts/packaging/check_config_gap.py` — 列出「配置文件里有、本源码树不认」的符号，
     防止再出现静默丢硬件；CI 已接入（允许清单 `config_gap_allowlist.txt`）
   - `pack_from_template.py` 改为按 gzip 流边界切分 DTB（不再用魔数搜，避免误切）

## 加速度计（已完成移植）

- 原厂 Kconfig 符号叫 `CONFIG_MTK_STK3X3X=y`，但反汇编厂商 Image 发现实际芯片是
  **MiraMEMS mir3da（DA380 类）**：`MIR3DA] %s is called` / `mir3da_probe` /
  `mir3da_SetPowerMode` 等字符串齐全，I2C 探测地址 0x26/0x27。
- 新增 `drivers/misc/mediatek/sensors-1.0/accelerometer/mir3da/`：
  - `mir3da_core.c/.h` — MiraMEMS GPL v2 芯片核心（纯逻辑，经 `general_op_s` 回调访问总线）
  - `mir3da_cust.h` — 平台宏（i2c 地址、LSG）
  - `mir3da_mtk.c` — 本轮新写的 MTK sensors-1.0 适配层：i2c probe + SMI 回调 +
    `acc_register_control_path` / `acc_register_data_path` / `acc_driver_add`
  - `Kconfig`/`Makefile` 已挂进 `accelerometer/`，`CONFIG_MIR3DA_ACCELEROMETER=y`
- 交叉编译通过（core + 适配层 + 链接，0 error）；不需要 DTB 节点（方向用默认布局 0）。
- 校准数据仅在内存中保存；芯片上电自校准，不依赖持久化。

## 仍然存在的缺口

- **摄像头**：9 个 sensor 源码全缺，`port_defconfig` 里关闭。用户确认该设备无摄像头，无影响。
- **`CONFIG_INTEGRITY_SIGNATURE`**：本树 `MTK_GROUP_ENABLE_VERITY` 会 `select` 它，
  固件里是 `n`，重建后必然是 `y`。`CONFIG_MODULE_SIG` 未开，不影响 vendor ko 加载。

## 编译与打包

```
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
cp arch/arm64/configs/k39tv1_64_bsp_port_defconfig .config
make olddefconfig
python3 scripts/packaging/check_config_gap.py arch/arm64/configs/k39tv1_64_bsp_port_defconfig
INCS=$(while read -r d; do printf -- '-I%s ' "$d"; done < scripts/packaging/missing_dirs.txt)
make -j$(nproc) LOCALVERSION= CC="$TC/clang --target=aarch64-linux-gnu" \
  KCFLAGS="-Wno-error -Wno-unknown-warning-option $INCS" Image.gz
python3 scripts/packaging/pack_from_template.py \
  --template scripts/packaging/boot_template.img \
  --kernel arch/arm64/boot/Image.gz --out boot.img
```

`LOCALVERSION=` 不能省：dirty 树会带 `+` 后缀，vermagic 变成 `4.4.146+`，vendor 的 ko
（`4.4.146 SMP preempt mod_unload modversions aarch64`）就加载不了。

## 拿到「厂商更新后的」boot.img 之后

直接对比，别再靠猜：

```
python3 scripts/packaging/bootdiff.py \
    scripts/packaging/boot_template.img /path/to/boot_v2.img --configs
```

会列出：内核版本/编译日期、DTB 是否变化、cmdline、签名尾、以及配置里新增/删除/改值的
每个符号（`CONFIG_CUSTOM_KERNEL_LCM`、sensor 列表这类硬件项一眼可见）。然后把新镜像
同时作为 `boot_template.img`（签名/ramdisk 必须来自目标固件）和 defconfig 来源重做一遍。

## 刷入注意

- 原 boot 尾部有 MTK 签名区，`pack_from_template.py` 原样保留；仍被拒的话用
  `dd if=/sdcard/boot.img of=/dev/block/by-name/boot`（需 root）。
- 刷前备份：`dd if=/dev/block/bootdevice/by-name/boot of=/sdcard/boot_backup.img`。
- 进不去系统时保留串口/last_kmsg：`/proc/last_kmsg`，或 `bootopt` 加 `kdrv=` 不用。
