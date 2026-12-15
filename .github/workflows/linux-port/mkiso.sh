#!/bin/bash
# Gera homuraos-linux.iso (Ubuntu 24.04 + kernel Linux + SweetBliss UI). Rodar como root, após linux-port/build.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
ROOT=$PWD; W=${W:-/tmp/homura-iso}; R=$W/rootfs; OUT=${OUT:-$ROOT/homuraos-linux.iso}
rm -rf $W; mkdir -p $R $W/iso/casper $W/iso/boot/grub
debootstrap --variant=minbase --include=systemd-sysv,dbus,udev,casper,linux-image-generic,initramfs-tools,fonts-dejavu-core,fonts-liberation,xvfb,openbox,xterm,x11-utils,x11-xserver-utils,network-manager,sudo,locales,kbd,alsa-utils,ca-certificates,wget,gnupg \
  noble $R http://archive.ubuntu.com/ubuntu
# Homura
mkdir -p $R/opt/homura $R/usr/lib/homura $R/home/homura
cp -r build-linux/bin $R/opt/homura/bin
cp build-linux/plugins/*.so $R/usr/lib/homura/
cp linux-port/rootfs/homura-start $R/usr/lib/homura/ && chmod +x $R/usr/lib/homura/homura-start
cp -rn base/usr/share/. $R/usr/share/
for f in kbd.conf weather.json msk.conf; do [ -f base/etc/$f ] && cp base/etc/$f $R/etc/ || true; done
cp -a base/home/local/. $R/home/homura/
cp linux-port/rootfs/openbox-rc.xml $R/usr/lib/homura/
cat > $R/home/homura/Desktop/4_firefox.launcher <<'L'
run=exec xbridge -W 1000 -H 600 -t Firefox -i zaphoxbrowser -- firefox --no-remote
title=Firefox
icon=zaphoxbrowser
L
cp linux-port/rootfs/*.service $R/etc/systemd/system/
echo "homura" > $R/etc/hostname
printf 'NAME="HomuraOS"\nPRETTY_NAME="HomuraOS (Linux)"\nID=homuraos\nID_LIKE=ubuntu\n' > $R/etc/os-release
cp linux-port/gen-linux-menu.py $R/tmp/; cp base/etc/panel.menu $R/tmp/panel.menu.base
mount --bind /dev $R/dev; mount -t proc proc $R/proc; mount -t sysfs sys $R/sys
trap 'umount -l $R/dev $R/proc $R/sys 2>/dev/null || true' EXIT
cp /etc/resolv.conf $R/etc/resolv.conf
cat > $R/etc/apt/sources.list <<'S'
deb http://archive.ubuntu.com/ubuntu noble main universe
deb http://archive.ubuntu.com/ubuntu noble-updates main universe
deb http://security.ubuntu.com/ubuntu noble-security main universe
S
chroot $R /bin/bash -euxc '
 export DEBIAN_FRONTEND=noninteractive
 apt-get update
 install -d -m 0755 /etc/apt/keyrings
 wget -q https://packages.mozilla.org/apt/repo-signing-key.gpg -O /etc/apt/keyrings/packages.mozilla.org.asc
 echo "deb [signed-by=/etc/apt/keyrings/packages.mozilla.org.asc] https://packages.mozilla.org/apt mozilla main" > /etc/apt/sources.list.d/mozilla.list
 printf "Package: *\nPin: origin packages.mozilla.org\nPin-Priority: 1000\n" > /etc/apt/preferences.d/mozilla
 apt-get update
 apt-get install -y --no-install-recommends firefox firefox-l10n-pt-br mousepad pcmanfm file-roller evince mpv pulseaudio libgl1-mesa-dri
 python3 --version >/dev/null 2>&1 || apt-get install -y --no-install-recommends python3-minimal
 python3 /tmp/gen-linux-menu.py /tmp/panel.menu.base > /etc/panel.menu
 echo "/usr/lib/homura" > /etc/ld.so.conf.d/homura.conf && ldconfig
 useradd -m -s /bin/bash -G video,input,audio,tty,sudo homura 2>/dev/null || true
 echo "homura:homura" | chpasswd
 systemctl enable homura-input.service homura-session.service
 systemctl set-default multi-user.target
 apt-get clean'
cp $R/boot/vmlinuz-* $W/iso/casper/vmlinuz; cp $R/boot/initrd.img-* $W/iso/casper/initrd
umount -l $R/dev $R/proc $R/sys || true; trap - EXIT
rm -rf $R/var/lib/apt/lists/* $R/boot/*
mksquashfs $R $W/iso/casper/filesystem.squashfs -comp xz -noappend
cat > $W/iso/boot/grub/grub.cfg <<'G'
set timeout=3
menuentry "HomuraOS (Linux)" { linux /casper/vmlinuz boot=casper quiet video=1280x720 ; initrd /casper/initrd }
menuentry "HomuraOS (modo seguro)" { linux /casper/vmlinuz boot=casper nomodeset ; initrd /casper/initrd }
G
grub-mkrescue -o "$OUT" $W/iso -- -volid HOMURAOS
echo "ISO: $OUT"
