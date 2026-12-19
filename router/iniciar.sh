#!/bin/sh
# Arranca alexa-wol y lo reinicia si se cae.
# Ponlo en el arranque del router:  sh /tmp/mnt/<MEMORIA>/alexa-wol/iniciar.sh
D=$(cd "$(dirname "$0")" && pwd)
[ -x "$D/alexa-wol" ] || exit 0
pidof alexa-wol >/dev/null && exit 0
IP=$(nvram get lan_ipaddr)
# con clave, Alexa también puede apagar la computadora
K=""
[ -s "$D/alexa-wol.clave" ] && K="-k $D/alexa-wol.clave"
(
  while :; do
    "$D/alexa-wol" -c "$D/alexa-wol.conf" -a "$IP" -i br0 $K "$@"
    logger -t alexa-wol "se detuvo (codigo $?), reinicio en 10 s"
    sleep 10
  done
) </dev/null >/dev/null 2>&1 &
