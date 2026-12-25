#!/bin/bash
# Run in the ARM build container after build.sh dma. Keep RAM artifacts intact.
set -euo pipefail
cd "$(dirname "$0")"
mkdir -p sd/overlay/etc/{init.d,rc5.d,udev/rules.d}
cp out/zImage out/system.dtb out/fit.its sd/
install -m 755 sd-listen sd/overlay/etc/init.d/uba-listen
ln -sfn ../init.d/uba-listen sd/overlay/etc/rc5.d/S84uba-listen
# FIT boots from RAM. The SD boot partition need not be mounted writable.
# Leave the handling of other removable media unchanged.
gzip -dc out/rootfs.cpio.gz >sd/ram.cpio
for rule in 11-sd-cards-auto-mount.rules automount.rules; do
    path=etc/udev/rules.d/$rule
    cpio -i --to-stdout "$path" <sd/ram.cpio > "sd/$rule"
    test -s "sd/$rule"
    {
        echo 'KERNEL=="mmcblk0p1", GOTO="uba_boot_end"'
        cat "sd/$rule"
        echo
        echo 'LABEL="uba_boot_end"'
    } > "sd/overlay/$path"
done
(cd sd/overlay && find etc -type f -o -type l | LC_ALL=C sort | cpio -o -H newc -R 0:0 >../sd.cpio)
cat sd/ram.cpio sd/sd.cpio | gzip -n -5 >sd/rootfs.cpio.gz
(cd sd && mkimage -f fit.its image.ub && sha256sum image.ub)
