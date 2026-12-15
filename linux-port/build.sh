#!/bin/bash
# Compila o userland do HomuraOS (SweetBliss UI) para Linux/glibc.
set -u
cd "$(dirname "$0")/.."
OUT=${OUT:-build-linux}; mkdir -p $OUT/obj $OUT/bin $OUT/lib
CF="-O2 -fPIC -w -fplan9-extensions -std=gnu11 -Dpw_comment=pw_gecos -DSIGWINEVENT=SIGUSR2 -D_GNU_SOURCE -include limits.h -include stdint.h -include linux-port/include/homura_linux.h -I. -Iapps -Ilinux-port/include -idirafter base/usr/include -idirafter base/usr/include/homura"
for f in lib/*.c linux-port/src/pex_linux.c linux-port/src/compat.c; do
  n=$(basename $f .c); [ "$n" = pex ] && continue; [ "$n" = rline_exp ] && continue; case "$n" in panel_*|decor-*) continue;; esac
  x=""; [ "$n" = graphics ] && x="-include linux-port/include/fbshim.h"
  gcc -c $CF $x $f -o $OUT/obj/$n.o 2>$OUT/obj/$n.err || echo "LIB FAIL $n"
done
rm -f $OUT/lib/libhomura.a; ar rcs $OUT/lib/libhomura.a $OUT/obj/*.o
gcc -O2 -o $OUT/bin/homura-input linux-port/src/homura-input.c
SKIP=" init login getty force-stop reboot sync ttysize kill strace dbg dhclient ifconfig homura-install msk fetch irc plasma cpuwidget calculator "
for f in apps/*.c; do
  n=$(basename $f .c); case "$SKIP" in *" $n "*) continue;; esac
  gcc $CF $f -o $OUT/bin/$n $OUT/lib/libhomura.a -lm -lpthread -lutil -ldl 2>$OUT/obj/app_$n.err || echo "APP FAIL $n: $(grep -m1 -E 'error|undefined' $OUT/obj/app_$n.err | cut -c1-120)"
done
# --- plugins dinâmicos (widgets do painel e temas de decoração) ---
mkdir -p $OUT/plugins
for f in lib/panel_*.c; do
  n=$(basename $f .c); w=${n#panel_}
  gcc -shared -fPIC $CF $f -o $OUT/plugins/libhomura_panel_$w.so $OUT/lib/libhomura.a -lm 2>$OUT/obj/plug_$n.err || echo "PLUGIN FAIL $n"
done
for f in lib/decor-*.c; do
  n=$(basename $f .c)
  gcc -shared -fPIC $CF $f -o $OUT/plugins/libhomura_$n.so $OUT/lib/libhomura.a -lm 2>$OUT/obj/plug_$n.err || echo "PLUGIN FAIL $n"
done
for n in png jpeg; do
  gcc -shared -fPIC $CF lib/$n.c -o $OUT/plugins/libhomura_$n.so $OUT/lib/libhomura.a -lm 2>$OUT/obj/plug_$n.err || echo "PLUGIN FAIL $n"
done
# painel/compositor/terminal exportam os símbolos da libhomura para os plugins
for n in panel compositor terminal file-browser; do
  gcc $CF apps/$n.c -o $OUT/bin/$n -rdynamic -Wl,--whole-archive $OUT/lib/libhomura.a -Wl,--no-whole-archive -lm -lpthread -lutil -ldl 2>>$OUT/obj/app_$n.err || echo "APP FAIL $n"
done
gcc $CF linux-port/src/xbridge.c -o $OUT/bin/xbridge -rdynamic -Wl,--whole-archive $OUT/lib/libhomura.a -Wl,--no-whole-archive -lX11 -lXtst -lm -lpthread -lutil -ldl 2>$OUT/obj/app_xbridge.err || echo "APP FAIL xbridge"
ls $OUT/bin | wc -l
