# Instrucciones para asistentes de IA

Lee primero `README.md`. Este archivo resume lo que necesitas para instalar, depurar o modificar el proyecto sin romperlo.

## Arquitectura en 4 líneas
1. `router/alexa-wol.c` emula un enchufe Belkin WeMo: SSDP (UDP 1900, multicast 239.255.255.250) + HTTP/SOAP `basicevent1` en `IP_LAN:49915` (+1 por cada computadora extra).
2. `SetBinaryState 1` → `ether-wake` + paquete mágico UDP broadcast al puerto 9. `GetBinaryState` → la MAC está en `/proc/net/arp` y responde a `arping`.
3. `SetBinaryState 0` → manda `APAGAR\n` por la conexión de control. Si no hay conexión responde **HTTP 500** (Alexa dirá "no responde"); no mientas a Alexa.
4. Conexión de control: la PC (`windows/apagar_por_alexa.py`) conecta a `IP_LAN:49914` (puerto base − 1), envía `HOLA <clave>\n`, recibe `OK\n`, y manda `VIVO\n` cada 30 s (así detecta reinicios del router). El router valida la clave (`-k archivo`) **y** que la MAC del que conecta sea la configurada.

## Reglas
- **Nunca** apagues una PC para "probar" sin permiso explícito del usuario: usa `apagar_por_alexa.py --simular` y `probar.py apagar` con el modo simulado corriendo.
- El apagado es `shutdown /s /t 0` **sin `/f`** a propósito (no perder trabajo sin guardar). No cambies a `/t N` con N>0: implica `/f`.
- No subas ni imprimas `*.clave` ni `apagado.json`.
- No abras puertos en la PC ni en la WAN del router; el diseño evita reglas de firewall y permisos de administrador.
- El binario es estático y de un solo hilo para routers viejos (kernel 2.6, poca RAM). No añadas dependencias ni hilos.
- Los `.sh` y `.conf` deben tener finales de línea LF (`.gitattributes` lo asegura; `instalar_router.sh` limpia CRLF).

## Compilar
`router/compilar.ps1 -Destino mipsel|arm|aarch64` (necesita `zig` en el PATH). Equivalente manual:
`zig cc -target mipsel-linux-musleabi -mcpu=mips32r2 -Os -static -s -Wall -o alexa-wol alexa-wol.c`
Para saber la arquitectura del router: `uname -m` y `cat /proc/cpuinfo`.

## Diagnóstico rápido
- Router: `grep alexa-wol /var/log/messages`, `netstat -ltn | grep 4991`, `ps w | grep alexa-wol`.
- Con `-v` registra cada búsqueda SSDP y petición HTTP (útil para ver si el Echo llega).
- ¿El Echo está en la misma red? Busca su MAC en `wl -i eth1 assoclist`, `wl -i eth2 assoclist` y `/proc/net/arp` (interfaz `br0`). Si aparece en la interfaz WAN, está en el WiFi de otro router: es la causa más común de "el dispositivo no responde".
- PC: `%USERPROFILE%\AlexaApagado\apagado.log`.
