#!/bin/sh
# PetaLinux / BusyBox. Requires the standalone UAN1 FPGA image.
set -eu
read32() { devmem "$1" 32; }
ctrl() { devmem 0x43d40004 32 "$1"; usleep 20000; }
status() {
 echo "ctrl=$(read32 0x43d40004) status=$(read32 0x43d40008) id=$(read32 0x43d4000c) count=$(read32 0x43d40010) live=$(read32 0x43d40014)"
}
[ "$(read32 0x43d40000)" = 0x55414E31 ] || { echo "Wrong image"; exit 1; }
[ ! -d /sys/module/dwc2 ] || { echo "Driver active"; exit 1; }
mode=$(read32 0x43d40004)
case ${1:-status} in
 status) ;;
 stop) ctrl $((mode & 3)) ;;
 hs|fs|ls)
  case "$1" in hs) s=0 ;; fs) s=1 ;; ls) s=2 ;; esac
  ctrl $((mode & 3))
  ctrl "$s"
  ctrl $((8+s))
  ctrl "$s"
  a=$(read32 0x43d40014)
  usleep 20000
  b=$(read32 0x43d40014)
  [ "$a" != "$b" ] && [ "$(read32 0x43d4000c)" = 0x00040424 ] &&
   [ "$(read32 0x43d40010)" = 0x00000000 ] &&
   [ $(($(read32 0x43d40008))) -eq $((0x00488801+65536*s+16*s)) ] ||
   { status; echo "Listener not ready"; exit 1; }
  ctrl $((20+s))
  [ $(( $(read32 0x43d40008) & 3 )) = 3 ] || { status; exit 1; }
  ;;
 *) echo "analyzer.sh status|stop|hs|fs|ls"; exit 1 ;;
esac
status
