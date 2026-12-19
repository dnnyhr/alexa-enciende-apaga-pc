#!/bin/sh
# Se ejecuta EN EL ROUTER, dentro de la carpeta alexa-wol:  sh instalar_router.sh
D=$(cd "$(dirname "$0")" && pwd)
cd "$D" || exit 1
sed -i 's/\r$//' iniciar.sh alexa-wol.conf 2>/dev/null   # por si se copiaron desde Windows
chmod 755 alexa-wol iniciar.sh
if [ -f alexa-wol.clave ]; then
  sed -i 's/\r$//' alexa-wol.clave; chmod 600 alexa-wol.clave
  echo "Clave encontrada: Alexa podrá APAGAR la computadora."
else
  echo "AVISO: falta alexa-wol.clave. Alexa podrá encender, pero no apagar."
fi
for p in $(ps w | grep "[i]niciar.sh" | awk '{print $1}'); do kill $p; done
killall alexa-wol 2>/dev/null; sleep 1
sh "$D/iniciar.sh"; sleep 2
if pidof alexa-wol >/dev/null; then echo "OK: alexa-wol está funcionando."; else echo "ERROR: no arrancó. Mira: grep alexa-wol /var/log/messages"; fi
echo
echo "Falta un paso: que arranque solo cuando se reinicie el router."
echo "En la web del router: USB and NAS > USB Support > Run after mounting, agrega:"
echo "    sh $D/iniciar.sh"
