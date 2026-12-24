#!/bin/sh
# Turn a flash image into a "factory" unit with formatted /var/backup and /var/data.
#   provision.sh <image.bin> <out.bin>      needs run/prov.img (tools/mkcard.py)
# All formatting and copying is done by the firmware's own tools inside the emulator.
cd "$(dirname "$0")/.."; IMG=$1; OUT=$2; T=$OUT.tmp
FW=$IMG sh tools/r.sh 25 -t 4.5 -o $T -k '1.2:flashctl -p/dev/fs0p2 -l4M -efmv -n/var/backup\n' > $OUT.log 2>/dev/null
D='mkdir -p hercules/poi hercules/center_data hercules/env apollon kronos notos nymph typhon vulcan gaia/data gaia/picture'
E='mkdir -p etc/system/config pegasus/.ph/picture pegasus/.ph/voyager pegasus/.ph/vserver'
FW=$T sh tools/r.sh 45 -t 12 -o $OUT -c run/prov.img \
 -k '1.1:flashctl -p/dev/fs0p3 -efmv -n/var/data\n' -k '2.4:devb-eide eide ioport=0x10800000:0x10c00030,stride=4,irq=10,udma=6 blk &\n' \
 -k "4:cd /var/data; $D\n" -k "4.4:$E\n" -k '4.8:mount -t dos /dev/hd0t11 /fs; cp -R /tg/backup/etc /tg/backup/gaia /tg/backup/typhon /tg/backup/vulcan .\n' \
 -k '6:cp -Rv /fs/data/. /var/data/; mkdir -p /var/backup/hercules/poi; cp -R /fs/data/. /var/backup/; echo COPY DONE; ls /var/data /var/backup; mount\n' >> $OUT.log 2>/dev/null
rm -f $T; grep -a -A14 '^COPY DONE' $OUT.log
