#!/bin/sh
# Load the capture module. usage: load.sh [arm_only: Y or N] [other=parameter]
word() { echo 0x$(dd if=/sys/bus/nvmem/devices/mtk-devinfo/nvmem bs=4 skip=$1 count=1 2>/dev/null | od -An -tx4 | tr -d ' '); }
insmod /root/camera/tb375fc-camera-capture.ko csi_trim=$(word 117),$(word 118) arm_only=${1:-Y} $2
