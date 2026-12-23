#!/usr/bin/env bash
# CyberTank 一键烧录脚本（预编译整包固件）
# 用法：./tools/flash.sh /dev/cu.usbmodem1101   (macOS)
#       ./tools/flash.sh /dev/ttyACM0           (Linux)
set -e

PORT="${1:-}"
if [ -z "$PORT" ]; then
  echo "用法: $0 <串口设备>"
  echo "  macOS: /dev/cu.usbmodem*"
  echo "  Linux: /dev/ttyACM0"
  echo "  Windows 请直接用 esptool 命令，端口形如 COM3"
  exit 1
fi

BIN="$(dirname "$0")/../firmware/prebuilt/cybertank-merged.bin"
if [ ! -f "$BIN" ]; then
  echo "找不到预编译固件: $BIN"
  exit 1
fi

command -v esptool.py >/dev/null 2>&1 || command -v esptool >/dev/null 2>&1 || {
  echo "未找到 esptool，请先运行: pip install esptool"
  exit 1
}

ESPTOOL=$(command -v esptool.py || command -v esptool)
echo "使用 $ESPTOOL 烧录到 $PORT ..."
"$ESPTOOL" --chip esp32s3 -p "$PORT" -b 460800 write_flash 0x0 "$BIN"
echo "烧录完成，开发板会自动重启进入鱼缸。"
