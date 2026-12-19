# Solución de problemas

## "El dispositivo no responde" en la app de Alexa

Casi siempre **el Echo no está en la red del router**.

1. En la app: Dispositivos → tu Echo → ⚙️ → **Red WiFi**. Debe ser el WiFi del router donde corre `alexa-wol`.
2. Ojo: la app a veces muestra el nombre de la red **anterior**. Compruébalo en el router:
   `wl -i eth1 assoclist; wl -i eth2 assoclist; grep -i <MAC-del-echo> /proc/net/arp`
3. Si tienes **otro router** en casa con WiFi (el del proveedor), el Echo puede saltar a él tras un corte de luz.
   Cámbialo con *Red WiFi → Cambiar* y borra la otra red en amazon.com → *Contenido y dispositivos → Preferencias → Contraseñas Wi-Fi guardadas*.
4. Tras un reinicio del router, una de las bandas WiFi puede quedar "encendida" pero sin pasar datos.
   Si ningún aparato se conecta a ella, reinicia solo esa radio: `wl -i eth2 down; wl -i eth2 up`.

## Alexa no lo encuentra al buscar dispositivos

- `python router/probar.py` desde una PC de la misma red: si nadie responde, revisa en el router `ps w | grep alexa-wol` y `grep alexa-wol /var/log/messages`.
- El Echo y el router deben estar en la misma red (mismo `192.168.x`).
- Arranca `alexa-wol` con `-v` para ver cada búsqueda del Echo en el registro.

## No enciende

- `probar.py encender` y mira el registro del router: debe decir "paquete mágico enviado".
- Revisa BIOS (Wake on LAN), la tarjeta de red en Windows y el **Inicio rápido** (ver README).
- La PC debe estar **por cable** y con el cable conectado al apagarse (la luz de la tarjeta de red debe quedar encendida).

## No apaga

- Registro de la PC: `%USERPROFILE%\AlexaApagado\apagado.log`.
  - `sin conexión con el router`: falta `alexa-wol.clave` en el router, o es distinta a la de `apagado.json`.
  - `conectado al router` y aun así no apaga: mira `grep alexa-wol /var/log/messages` en el router.
- Registro del router con "conexión de control rechazada (clave incorrecta)": vuelve a copiar `alexa-wol.clave` y ejecuta `sh instalar_router.sh`.
- Apareció el aviso pero no se apagó: algún programa tenía algo sin guardar y Windows preguntó. Es a propósito.
- No arranca al iniciar sesión: revisa que exista *Alexa - apagar la computadora* en `shell:startup` y ejecuta `instalar.ps1` de nuevo.
