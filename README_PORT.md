# k39tv1_64_bsp 开源内核移植说明

## 背景

本仓库（`xh-1` 分支）用于将闭源内核以同源开源源码重建，替换设备上的 boot.img。

分析表明闭源内核与 fork 源码**同源同版本**：

| 项目 | 闭源内核 (boot.bin) | 本源码 |
|---|---|---|
| 内核版本 | 4.4.146 | 4.4.146 |
| 平台 | MT6739 / k39tv1_64_bsp | 相同 |
| 编译器 | Android clang 6.0.2 (r316199) | clang 8.0.2 (NDK r19c) |
| 编译日期 | 2022-07-04 | — |

boot.img 结构：header v1 / page 2048 / 无 ramdisk / `gzip(Image) + DTB` 追加。

## 关键决策

1. **配置**：`arch/arm64/configs/k39tv1_64_bsp_stock_defconfig` 从原 boot.img
   内嵌 IKCONFIG（1329 项）提取，保留硬件定制（jd9365 LCM、480x854、270° 旋转、
   摄像头 sensor 列表）。与仓库 defconfig 共有 369 项仅 7 项差异。

2. **vermagic / modversions**：所有 vendor ko 的 vermagic 为
   `4.4.146 SMP preempt mod_unload modversions aarch64`。配置中保留
   `CONFIG_SMP / CONFIG_PREEMPT / CONFIG_MODULES / CONFIG_MODVERSIONS /
   CONFIG_LOCALVERSION=""`。编译器版本的字符串不参与 vermagic/CRC 校验，
   只要源码与配置同源，预编译 ko 即可加载。

3. **摄像头**：设备无摄像头硬件，故 `CONFIG_CUSTOM_KERNEL_IMGSENSOR=""`、
   `CONFIG_MTK_IMGSENSOR=n`。这让闭源专有的 sensor 源码缺失不再成为障碍。

4. **DTB**：使用从原 boot.img 提取的**原始 DTB**，不重新生成，避免 python2 版
   DrvGen.py 与 sensor DTS 依赖问题。

5. **打包**：必须以原厂 boot.img 为模板，只替换内核区，保留 header / ramdisk /
   签名区原样（`pack_from_template.py`）。从零重建 header（旧 `pack_bootimg.py`）
   会丢掉签名尾段，设备会忽略刷入的镜像、继续跑旧内核。

## 目录

- `arch/arm64/configs/k39tv1_64_bsp_stock_defconfig` — 从闭源内核提取的完整配置
- `scripts/packaging/pack_from_template.py` — **推荐**：基于原厂模板替换内核（保留签名/ramdisk）
- `scripts/packaging/pack_bootimg.py` — 旧版：从零构造 header（会丢签名，不推荐）
- `scripts/packaging/boot_template.img` — 原厂 boot.img 模板（含签名区，24MB）
- `scripts/packaging/dtb_blob.bin` — 从原 boot.img 提取的 DTB（67910 字节）
- `scripts/packaging/missing_dirs.txt` — 编译所需的额外 include 路径
- `.github/workflows/build-bootimg.yml` — CI 自动编译 + 打包

## 本地编译

```
export ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu-
cp arch/arm64/configs/k39tv1_64_bsp_stock_defconfig .config
make olddefconfig
# missing_dirs.txt 每行一个裸路径，需加 -I 前缀
INCS=$(while read -r d; do printf -- '-I%s ' "$d"; done < scripts/packaging/missing_dirs.txt)
TC=/path/to/android-ndk-r19c/toolchains/llvm/prebuilt/linux-x86_64/bin
# LOCALVERSION= 防止 dirty 树产生 '+' 后缀，保证 vermagic 与 vendor ko 一致
make -j$(nproc) LOCALVERSION= CC="$TC/clang --target=aarch64-linux-gnu" \
  KCFLAGS="-Wno-error -Wno-unknown-warning-option $INCS" Image.gz
python3 scripts/packaging/pack_from_template.py \
  --template scripts/packaging/boot_template.img \
  --kernel arch/arm64/boot/Image.gz --out boot.img
```

GitHub Actions（`.github/workflows/build-bootimg.yml`）在 push 到 `xh-1` 或
手动 dispatch 时自动执行上述流程，并把 boot.img 作为 artifact 上传。
产出的 boot.img 约 25MB（与原厂同构，含签名尾段），**不要用旧的 8.4MB 版本**。

## 刷入注意事项

- **签名/校验**：原 boot 尾部有 MTK 签名区，cmdline 含 `veritykeyid=id:7e4333...`。
  `pack_from_template.py` 会保留签名区原样。若设备仍拒绝（回退旧内核），
  说明 bootloader 验签了新内核——已 root 的设备可直接 dd 写 boot 分区绕过 fastboot：
  `adb shell su -c 'dd if=/sdcard/boot.img of=/dev/block/by-name/boot'`。
  真机已 Magisk root 表明验签已绕过，保留签名区通常用于满足格式检查。

- **ko 模块**：vendor 分区中的 `wmt_drv/wlan/bt/gps/fpsgo/met` 等 ko
  与原内核同源，加载前请确认 vermagic 一致：
  `modinfo <module>.ko | grep vermagic`

- **备份**：刷入前务必备份原 boot 分区（`dd if=/dev/block/bootdevice/by-name/boot ...`）。
