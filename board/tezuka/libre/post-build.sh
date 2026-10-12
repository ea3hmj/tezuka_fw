#!/bin/sh
# Ensure executable permissions even when the source checkout is on Windows.
set -eu
chmod 0755 "$1/usr/sbin/libresdr-tx-nco" "$1/etc/init.d/S95tx-nco"

# EA3HMJ: servicios que no usa el radiometro. Se mueven (no se borran) a
# /etc/init.d.disabled/; para reactivar uno: mv /etc/init.d.disabled/SXX... /etc/init.d/
mkdir -p "$1/etc/init.d.disabled"
for s in S95bgcript S96plutostream S50mosquitto S50maia-kmod S50maia-sdr-certificates \
         S60maia-httpd S50gpsd S51wireguard S60nfs S91nfs-mount S30rpcbind \
         S61classifier S59bandplan; do
	if [ -e "$1/etc/init.d/$s" ]; then
		mv -f "$1/etc/init.d/$s" "$1/etc/init.d.disabled/"
	fi
done

# EA3HMJ: sin disco USB (MSD) ni audio USB en el gadget OTG; se mantienen
# red USB (RNDIS), consola ACM e IIO por USB. Configuracion por SSH (fw_setenv).
sed -i -e 's|^\(\s*\)ln -s $GADGET/functions/mass_storage.0|\1#EA3HMJ ln -s $GADGET/functions/mass_storage.0|' \
       -e 's|^\(\s*\)ln -s $GADGET/functions/uac2.usb0|\1#EA3HMJ ln -s $GADGET/functions/uac2.usb0|' \
       "$1/etc/init.d/S23udc"
if [ -e "$1/etc/init.d/S45msd" ]; then
	mv -f "$1/etc/init.d/S45msd" "$1/etc/init.d.disabled/"
fi
