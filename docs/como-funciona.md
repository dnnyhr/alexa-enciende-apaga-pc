# Cómo funciona

## Encender

1. El Echo busca dispositivos con SSDP (`M-SEARCH` a `239.255.255.250:1900`, `ST: urn:Belkin:device:**`).
2. `alexa-wol` responde con la dirección de su `setup.xml` (un enchufe WeMo "Socket").
3. Al decir "enciende", el Echo envía `SetBinaryState` con `1` por SOAP.
4. El router manda el **paquete mágico** dos veces: con `ether-wake` (trama Ethernet directa) y por UDP broadcast al puerto 9.
5. Durante 3 minutos responde "encendida" para que Alexa no diga que falló mientras la PC arranca.

## Estado

Para saber si la PC está encendida, el router busca su MAC en la tabla ARP y le hace `arping`
(Windows bloquea el ping, pero siempre contesta ARP).

## Apagar

```mermaid
sequenceDiagram
    participant PC as PC (apagar_por_alexa.py)
    participant R as Router (alexa-wol)
    participant E as Echo
    PC->>R: conecta a :49914 y envía HOLA <clave>
    R-->>PC: OK (clave y MAC correctas)
    loop cada 30 s
        PC->>R: VIVO
    end
    E->>R: SetBinaryState 0
    R->>PC: APAGAR
    R-->>E: 200 OK (o 500 si la PC no está conectada)
    PC->>PC: aviso 60 s (Cancelar / Apagar ya)
    PC->>PC: shutdown /s /t 0 (sin /f)
```

Por qué la PC se conecta al router y no al revés:
- No hay que abrir puertos ni crear reglas en el Firewall de Windows.
- No hace falta ser administrador para instalarlo.
- Si la PC está apagada o dormida, simplemente no hay conexión y Alexa lo sabe.

## Seguridad

- La clave son 24 bytes aleatorios (`RandomNumberGenerator`), en hexadecimal. Se compara en tiempo constante.
- Además de la clave, el router comprueba que la IP que conecta pertenezca a la MAC configurada (tabla ARP).
- La conexión no va cifrada: está pensada para la red local. Alguien que ya controle tu red podría ver la clave al conectarse la PC; con ella solo podría apagar la PC (con aviso visible y sin forzar).
- El servidor HTTP solo escucha en la IP de la LAN.

## Varias computadoras

Añade líneas a `alexa-wol.conf`. Cada una recibe su puerto (`49915`, `49916`, …) y su propio dispositivo en Alexa.
Todas comparten el puerto de control `49914` y la misma clave: copia el mismo `apagado.json` a cada PC
(o instala en una y copia su `apagado.json` a las demás antes de ejecutar `instalar.ps1`, que conserva la clave existente).
