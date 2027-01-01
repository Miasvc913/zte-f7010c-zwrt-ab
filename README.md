# 中兴 ZXHN F7010C V1.0 — ZWRT（OpenWrt）A/B 双槽共存与无人值守冷启动方案

面向中国电信版 **ZTE ZXHN F7010C V1.0**（`VID=165`，无 Wi-Fi）的 **零破签、零变砖** ZWRT（OpenWrt `25.12-SNAPSHOT` / Linux `7.3.10`）移植与 A/B 双槽持久化引导方案。

> **合规说明**：本开源包仅包含原创源码、脚本、设备树（DTS）与通用自编译 ZWRT 镜像，**不包含任何原厂固件、分区镜像、专有二进制或个人设备信息**。

---

## 1. 适配硬件与当前状态

| 项目 | 规格 / 状态 |
|---|---|
| 机型 / 版本 | 中国电信 ZTE ZXHN F7010C V1.0（`VID=165`） |
| SoC | 中兴 `ZX279131`（双核 Cortex-A53 @ 1.2 GHz，aarch64） |
| 内存 | 512 MiB DDR |
| 闪存 | 256 MiB Micron SPI-NAND（`MT29F2G01ABAGDWB`，128 KiB PEB / 2 KiB page） |
| 网络接口 | 4× 千兆电口（`lan1`–`lan4`），无 Wi-Fi |
| 当前已启用功能 | 4× 千兆电口、`br-lan`、Dropbear SSH、uHTTPd + LuCI 中文界面、A/B 双槽升级与 60s 硬件看门狗容灾 |
| 当前未启用外设 | USB 3.0 / USB 2.0、XG-PON 光口 + I2C0（`GN28L95`）默认在 DTS 中保持 `disabled` |

---

## 2. 核心设计亮点（零破签、三级容灾）

1. **完全不碰原厂引导与签名分区**
   - `mtd0..mtd10` 与 `mtd12`（含 RSA 验签 `u-boot`、原厂 `kernel1` / `kernel2`、参数分区等）全程保持只读且**零修改**。
   - 仅在 `mtd11`（`plugin_data`，125 MiB = 1000 PEBs / 956 可用 LEBs）上就地（`ubirmvol` + `ubimkvol`，保留 EC）划分为 **4 个 UBI 卷**：

   | 卷设备 | 卷名 | 大小 | 用途 |
   |---|---|---|---|
   | `ubi0_0` | `plugin_ubifs` | 128 LEBs | 原厂 4.19 共存与自启触发（`S01userconfig` 校验通过，不触发格式化） |
   | `ubi0_1` | `rootfs_a` | 288 LEBs | ZWRT Slot A（`Image` + `board.dtb` + `rootfs.squashfs`） |
   | `ubi0_2` | `rootfs_b` | 288 LEBs | ZWRT Slot B（`Image` + `board.dtb` + `rootfs.squashfs`） |
   | `ubi0_3` | `rootfs_data` | 208 LEBs | 引导状态机（`/ab/state.env`、`host_boot.sh`、`mini_kexec`）及双槽独立 `overlay_a` / `overlay_b` |

2. **全自动无人值守冷启动链**
   ```text
   Boot SPI NAND → 原厂 RSA U-Boot → 原厂 Linux 4.19.136
     → saf LXC /opt/upt/apps/apps/etc/rc.local
     → /usr/bin/zwrt-trigger (共享 netns 连宿主机 192.168.1.1:23)
     → ubi0_3:/ab/host_boot.sh (校验 4 卷与 SHA-256，布防 60s HW WDT)
     → mini_kexec --load/--exec
     → Linux 7.3.10 (ZWRT Slot A/B) → /init switch_root
     → S15zwrt-wdt-kick (刷新 60s 窗口) → S99zwrt-slot-confirm (确认并撤防双路 WDT)
   ```

3. **60 秒双路硬件看门狗 + 三级自动容灾**
   - 启动前通过原厂 `/proc/watchdog/ctrl` 布防 60s 硬件看门狗（实机验证 `t = 59.75s` 硬复位）。
   - 若 ZWRT 启动健康检查失败（或内核崩溃），自动执行三级回退：
     **待测新槽位 → 上一个已确认槽位 → 安全停留在原厂 Linux 4.19**（均已真机实测通过）。
   - 正常启动后由 `zwrt-wdt` 操作 `WDT0@0x14f09000` 与 `WDT1@0x14f0a000` 撤防（`lock=0x00000000`）。

4. **无需拆壳的原厂 4.19 带外救援**
   - 每次冷启动均先经过原厂 4.19（可连永久 Telnet），遇到错误配置时可直接挂载 `ubi0_3` 离线修改 `overlay_a` / `overlay_b`，也可放置 `ZWRT_DISABLE` / `DISABLE` 旁路标记安全停留在原厂系统。

---

## 3. 目录结构

```text
F7010C_ZWRT_OpenSource/
├── LICENSE                                  # GPL-2.0-only 许可声明
├── README.md                                # 本说明文档
├── dts/
│   ├── zx279131-zte-f7010c-ab.dts           # 实机验证版 A/B DTB 反编译源码（来自 board_a.dtb）
│   ├── zx279131-zte-f7010c-draft.dts        # 初始全外设草稿 DTS（含 USB/PON 引脚参考）
│   └── zte_f7010c.mk                        # OpenWrt/ZWRT 机型 Makefile 参考
├── src/
│   ├── zwrt-wdt.c                           # ZX279131 双路硬件看门狗控制工具源码
│   └── zwrt-trigger.c                       # saf LXC 容器触发宿主机 kexec 的静态小工具源码
├── initramfs/
│   └── init                                 # 内嵌 initramfs 启动与 switch_root 脚本
├── rootfs-overlay/
│   ├── etc/init.d/zwrt-wdt-kick             # S15 早期喂狗脚本（保障空 overlay 首次启动裕量）
│   ├── etc/init.d/zwrt-slot-confirm         # S99 健康检查、原子确认与撤防 WDT 脚本
│   ├── etc/uci-defaults/99-zwrt-ab-init     # 首次启动初始化脚本（默认密码 zwrt2026）
│   └── sbin/zwrt-ab-upgrade                 # 安全 A/B 跨槽升级脚本
├── stock-hooks/
│   ├── rc.local                             # 放入原厂 /opt/upt/apps/apps/etc/rc.local
│   └── host_boot.sh                         # 放入 ubi0_3:/ab/host_boot.sh
└── release/
    ├── f7010c-ab-bundle.tar.gz              # 通用已验证 A/B 升级包（含 S15zwrt-wdt-kick）
    ├── zwrt-wdt                             # 静态编译 AArch64 二进制
    ├── zwrt-trigger                         # 静态编译 AArch64 二进制
    └── SHA256SUMS                           # 发布产物校验表
```

---

## 4. 实机踩坑与关键技术笔记

1. **原厂 4.19 禁忌**
   - 切勿在 `kexec` 前 `rmmod switch.ko`（会直接 kernel panic）。
   - 切勿通过 sysfs `unbind` `zx_wdt`（会崩溃）；控制看门狗必须写入 `/proc/watchdog/ctrl`（`timeout=60` + `feeddog=disable`）。
2. **原厂 `curl` 输出污染**
   - 中兴原厂 4.19 自带的 `curl` 会往 stdout 打印 `szRoute=.`，下载文件时**务必使用 `curl -o /tmp/file` 并校验 SHA-256**，切勿直接将 stdout 管道给 `tar`。
3. **`host_boot.sh` 兼容性与防中断**
   - 原厂 4.19 静态 `/dev` 下没有 `/dev/ubi0_*` 节点，判断 4 卷存在必须检查 `/sys/class/ubi/ubi0_0..3`（但 `mount -t ubifs ubi0_3 ...` 可直接用）。
   - `zwrt-trigger` 退出关闭 Telnet pty 时会发 `SIGHUP`，因此 `host_boot.sh` 顶部必须加 `trap "" HUP INT`。
4. **SquashFS 压缩与对齐**
   - OpenWrt `mksquashfs4` 默认使用 `-Xbcj arm64`，Linux `7.3.10` 内核必须开启 `CONFIG_XZ_DEC_ARM64=y` 与 `CONFIG_XZ_DEC_BCJ=y`。
   - `rootfs.squashfs` **必须填充对齐到 4096 字节边界**，否则 `loop0` 截断尾部字节会导致挂载报 `EINVAL`。
5. **空 `overlay` 首次启动看门狗竞态**
   - 实测 `zwrt-ab-upgrade` 清空目标槽位 `overlay` 后，首次初始化至 `lan4 link up` 约需 **56s**，接近 60s 硬件 WDT 阈值。
   - 在 `rootfs` 中加入 `S15zwrt-wdt-kick`（本仓库已包含）后，可刷新一次完整 60s 窗口，确保 `S99zwrt-slot-confirm` 稳定撤防。
6. **单臂旁路由防火墙注意事项**
   - 实机测试发现：在单臂 `br-lan` 旁路由模式下，**同时开启 `firewall.@zone[0].masq='1'` 与全局 `firewall.@defaults[0].fullcone='1'` 会导致 TCP 连接全部超时**（仅 ICMP 可通）。配置旁路由前请务必先将 `fullcone` 设为 `'0'`。

---

## 5. 快速使用与日常升级

### 默认登录信息（镜像出厂状态）
- 管理地址：`http://192.168.1.1`（SSH：`ssh root@192.168.1.1`）
- 镜像默认 `root` 密码：`zwrt2026`（首次登录后请立即执行 `passwd` 修改）

### 常用维护命令
```sh
# 查看当前运行槽位与状态机
cat /proc/cmdline
cat /mnt/rootfs_data/ab/state.env

# 查看双路硬件看门狗状态（lock=0x00000000 表示已撤防）
/sbin/zwrt-wdt status

# 安全 A/B 升级（只写入非当前槽位并回读校验 SHA-256）
/sbin/zwrt-ab-upgrade /tmp/f7010c-ab-bundle.tar.gz && reboot
```

### 紧急旁路（启动后停留在原厂 4.19）
- 在 ZWRT 中：`touch /mnt/rootfs_data/ab/DISABLE && sync && reboot`
- 在原厂 4.19 中：`touch /opt/upt/apps/ZWRT_DISABLE`
- 删除对应文件即可恢复自动引导 ZWRT。

### 初次部署概要
1. 先完整备份原厂闪存（特别是 `mtd0` 整片与 `/opt/upt/apps`）。
2. 在原厂 4.19 停止 `pc`/`saf`、卸载 `/opt/upt/apps` 后，使用 `ubirmvol` + `ubimkvol` 就地将 `mtd11`（`ubi0`）改为 4 卷（保留 `ubi0_0` 128 LEBs，恢复 `/opt/upt/apps` 备份）。
3. 将 `release/f7010c-ab-bundle.tar.gz` 内的 `Image`、`board_a.dtb`/`board_b.dtb`、`rootfs.squashfs` 分别写入 `ubi0_1` 与 `ubi0_2`（注意重命名为 `board.dtb` 并生成对应 `SHA256SUMS`）。
4. 将 `mini_kexec`、`stock-hooks/host_boot.sh`、`state.env` 放入 `ubi0_3:/ab/`，将 `release/zwrt-trigger` 与 `stock-hooks/rc.local` 放入原厂 `/opt/upt/apps/apps/`。
5. 重启验证冷启动进入 ZWRT、`S99zwrt-slot-confirm` 撤防看门狗且双槽校验通过。

---

## 6. 免责声明

- 本项目仅供技术研究与学习交流使用，请仅在自己拥有所有权的设备上操作。
- 刷机与分区调整存在风险，操作前请务必做好原厂全闪存与关键配置备份；作者不对任何数据丢失或设备损坏承担责任。
- 本仓库不包含 `mini_kexec` 或任何原厂固件/专有组件；请遵循对应上游项目（Linux / OpenWrt / ZWRT）的开源协议。
