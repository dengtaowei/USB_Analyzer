#!/bin/bash
# In the 2020.2 arm-check container. Only produces volatile boot artifacts.
set -euo pipefail
cd "$(dirname "$0")"
project=${UBA_PETALINUX:-/work/nav7020-audio}
base="$project/images/linux"
src="$project/build/tmp/work-shared/zynq-generic/kernel-source/drivers/usb/gadget"
builds=("$project"/build/tmp/work/zynq_generic-xilinx-linux-gnueabi/linux-xlnx/*/linux-*-build)
[[ ${#builds[@]} == 1 && -d ${builds[0]} ]] || { echo "Expected one prepared kernel build tree"; exit 1; }
k=${builds[0]}
mkdir -p function out
cp "$src"/function/{f_fs.c,u_fs.h} function/
printf '%s\n' 'ccflags-y := -I$(srctree)/drivers/usb/gadget/ -I$(srctree)/drivers/usb/gadget/udc/' 'obj-m := usb_f_fs.o' 'usb_f_fs-y := f_fs.o' >function/Makefile
make -C "$k" M="$PWD/function" ARCH=arm CROSS_COMPILE=arm-linux-gnueabihf- \
    EXTRA_CFLAGS="-DCONFIG_USB_F_FS_MODULE=1 -DCONFIG_USB_CONFIGFS_F_FS=1" modules
arm-linux-gnueabihf-strip --strip-debug -o out/usb_f_fs.ko function/usb_f_fs.ko
dt=out/system.dtb
cp "${UBA_DTB:-$base/system.dtb}" "$dt"
# Disable components left over from the reference audio/OTG designs.
for node in /sound /amba/i2s@43c00000 /amba/i2c@e0004000/codec@10 /amba/usb@43d00000; do
    if fdtget -p "$dt" "$node" >/dev/null 2>&1; then
        fdtput -t s "$dt" "$node" status disabled
    fi
done
fdtput -t s "$dt" / model "Navigator Z7020 USB Analyzer"
usb=/amba/usb@e0002000
fdtput -t s "$dt" "$usb" status okay
fdtput -t s "$dt" "$usb" dr_mode peripheral
fdtput -c "$dt" /usb-phy
fdtput -t s "$dt" /usb-phy compatible usb-nop-xceiv
fdtput -t x "$dt" /usb-phy '#phy-cells' 0
fdtput -t x "$dt" /usb-phy phandle 7e0
fdtput -t x "$dt" /usb-phy reset-gpios "$(fdtget -t x "$dt" /amba/gpio@e000a000 phandle)" 9 1
fdtput -t x "$dt" "$usb" usb-phy 7e0
if [[ ${1:-} == module ]]; then exit; fi
extra=()
if [[ ${1:-} == dma ]]; then
    [[ $(fdtget -t x "$dt" /memory reg) == '0 40000000' ]]
    fdtput -c "$dt" /reserved-memory
    for n in '#address-cells' '#size-cells'; do fdtput -t x "$dt" /reserved-memory "$n" 1; done
    fdtput "$dt" /reserved-memory ranges
    fdtput -c "$dt" /reserved-memory/uba@38000000
    fdtput -t x "$dt" /reserved-memory/uba@38000000 reg 38000000 04000000
    fdtput "$dt" /reserved-memory/uba@38000000 no-map
    extra=(-DUBA_DMA uba_live.c uba_policy.c uba_window.c uba_stats.c uba_pages.c uba_capture.c)
fi
arm-linux-gnueabihf-gcc -std=c11 -I. -O2 -Wall -Wextra -Werror -static -s upload.c uba_tx.c "${extra[@]}" -o uba-usb0
arm-linux-gnueabihf-gcc -std=c11 -Os -I. -Wall -Wextra -Werror -s uan_snapshot.c -o uan-snapshot
cp "$base/zImage" "$base/u-boot.elf" out/
cp fit.its out/fit.its
install -D -m 755 usb0-init out/add/etc/init.d/usb0-upload
install -D -m 755 uba-usb0 out/add/usr/bin/uba-usb0
install -D -m 755 uan-snapshot out/add/usr/bin/uan-snapshot
install -D -m 755 uan-publish out/add/usr/bin/uan-publish
install -D -m 755 analyzer.sh out/add/usr/bin/uan-listen
install -D -m 644 out/usb_f_fs.ko out/add/usr/lib/uba/usb_f_fs.ko
install -D -m 444 demo.uba out/add/usr/share/capture.uba
mkdir -p out/add/etc/rc5.d
ln -sfn ../init.d/usb0-upload out/add/etc/rc5.d/S85usb0-upload
echo nav7020-uba >out/add/etc/hostname
(cd out/add && printf '%s\n' etc/hostname etc/init.d/usb0-upload etc/rc5.d/S85usb0-upload usr/bin/uba-usb0 \
    usr/bin/uan-snapshot usr/bin/uan-publish usr/bin/uan-listen usr/lib/uba usr/lib/uba/usb_f_fs.ko \
    usr/share/capture.uba | cpio -o -H newc -R 0:0 > ../extra.cpio)
cpio -it <out/extra.cpio >out/manifest
grep -Fxq usr/lib/uba out/manifest
grep -Fxq usr/lib/uba/usb_f_fs.ko out/manifest
(zcat "$base/rootfs.cpio.gz"; cat out/extra.cpio) | gzip -n -5 >out/rootfs.cpio.gz
(cd out && mkimage -f fit.its image.ub && sha256sum system.dtb image.ub u-boot.elf)
