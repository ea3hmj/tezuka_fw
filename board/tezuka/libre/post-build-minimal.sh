#!/bin/sh
# EA3HMJ - variante MINIMAL de la LibreSDR (board libre-min).
# Desactiva los servicios que no usa un SDR dedicado por red (radiometro,
# correlador) y quita el disco y el audio del gadget USB.
# Los servicios se mueven (no se borran) a /etc/init.d.disabled/;
# para reactivar uno: mv /etc/init.d.disabled/SXX... /etc/init.d/
set -eu
mkdir -p "$1/etc/init.d.disabled"
for s in S95bgcript S96plutostream S50mosquitto S50maia-kmod S50maia-sdr-certificates \
         S60maia-httpd S61maia-httpd-rx2 S50gpsd S51wireguard S60nfs S91nfs-mount S30rpcbind \
         S61classifier S59bandplan S45msd; do
	if [ -e "$1/etc/init.d/$s" ]; then
		mv -f "$1/etc/init.d/$s" "$1/etc/init.d.disabled/"
	fi
done
# Gadget USB: sin disco (MSD) ni audio; quedan red (RNDIS), consola ACM e IIO por USB.
sed -i -e 's|^\(\s*\)ln -s $GADGET/functions/mass_storage.0|\1#EA3HMJ ln -s $GADGET/functions/mass_storage.0|' \
       -e 's|^\(\s*\)ln -s $GADGET/functions/uac2.usb0|\1#EA3HMJ ln -s $GADGET/functions/uac2.usb0|' \
       "$1/etc/init.d/S23udc"
sed -i 's/^Variante: full/Variante: minimal/' "$1/etc/libresdr-mod"
