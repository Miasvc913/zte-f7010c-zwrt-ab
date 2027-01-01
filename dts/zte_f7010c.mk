# SPDX-License-Identifier: GPL-2.0-only
#
# ZTE ZXHN F7010C (China Telecom, ZX279131, 512 MiB DDR3, 256 MiB SPI-NAND,
# 4x GbE internal PHY, no Wi-Fi, USB 3.0 + USB 2.0, XG-PON BOSA)
#
# Initial bring-up produces an initramfs FIT image only (IMAGES :=) until
# SPI-NAND layout, U-Boot bootm behavior under SecBoot, and persistence are
# verified over TTL serial.

define Device/zte_f7010c
  $(Device/zx279131-onu)
  DEVICE_VENDOR := ZTE
  DEVICE_MODEL := ZXHN F7010C
  DEVICE_DTS := zx279131-zte-f7010c
  SUPPORTED_DEVICES += zte,f7010c
  DEVICE_PACKAGES += usbutils ethtool i2c-tools
  IMAGES :=
endef
TARGET_DEVICES += zte_f7010c
