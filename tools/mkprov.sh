#!/bin/sh
# Build run/prov.img: a small FAT card with the files that provision.sh copies to /var/data and /var/backup.
# Everything comes from firmware/mts250a except the touch calibration line.
cd "$(dirname "$0")/.."; F=firmware/mts250a; T=run/prov.tmp; D=$T/data
[ -d $F ] || { echo "no $F"; exit 1; }
rm -rf $T; mkdir -p $D/etc/system/trap $D/hercules/aip $D/hermes $D/LCD
printf '0x0:399x233:57 3938 3971 247 0\n' > $D/etc/system/trap/calib.localhost
cp $F/module/adt.aip $F/module/cmr.aip $D/hercules/aip/; cp $F/250a/mof_conf/setup.ini $D/hermes/
cp $F/module/mof/lcd.ini $D/LCD/; cp -R $F/250a/mof_conf/mof $D/; [ -e $D/mof/log ] || : > $D/mof/log
python tools/mkcard.py $T run/prov.img; rm -rf $T
