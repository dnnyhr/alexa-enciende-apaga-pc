# 🔌 Alexa, enciende (y apaga) la computadora

Enciende y apaga tu PC con Windows usando la voz, **sin skills, sin nube y sin abrir puertos**.
Un programa diminuto (≈135 KB) corre en tu router con FreshTomato y se hace pasar por un
**enchufe inteligente Belkin WeMo**. Alexa lo encuentra sola en tu red local.

> 🗣️ "Alexa, enciende la computadora" → el router manda **Wake-on-LAN** y la PC arranca.
> 🗣️ "Alexa, apaga la computadora" → aparece un **aviso de 60 s con botón Cancelar** y Windows se apaga.
> 🔒 Nada se cierra a la fuerza: si hay documentos sin guardar, Windows pregunta antes.

```mermaid
flowchart LR
    E[🔊 Echo] -- "WeMo / UPnP (red local)" --> R[📡 Router<br/>alexa-wol]
    R -- "Wake-on-LAN (encender)" --> PC[🖥️ PC Windows]
    PC -- "conexión saliente + clave" --> R
    R -- "APAGAR (por esa conexión)" --> PC
```

## ✨ Por qué así

| | Este proyecto | Skill / servicio en la nube |
|---|---|---|
| Cuentas o suscripciones | Ninguna | Sí |
| Funciona sin internet en la PC | ✅ (encender) | ❌ |
| Puertos abiertos en la PC | **Ninguno** (la PC se conecta al router) | Normalmente sí |
| Dependencias en el router | Ninguna (binario estático) | — |

## 📦 Qué hay aquí

```
router/                    lo que va en el router
  alexa-wol                programa ya compilado (MIPS little-endian, FreshTomato/Broadcom)
  alexa-wol.c              código fuente (C, sin dependencias)
  alexa-wol.conf           qué computadoras controla (nombre + MAC)
  iniciar.sh               lo arranca y lo reinicia si se cae
  instalar_router.sh       permisos + arranque, se ejecuta en el router
  compilar.ps1             recompilar con Zig (MIPS, ARM, ARM64)
  probar.py                imita a un Echo desde una PC: descubrir, encender, apagar
windows/                   lo que va en la PC
  apagar_por_alexa.py      espera la orden de apagar y muestra el aviso
  instalar.ps1             lo instala, crea la clave y lo pone en el arranque
  desinstalar.ps1          lo quita del arranque
docs/
  como-funciona.md         detalles técnicos y seguridad
  solucion-de-problemas.md lo que puede fallar y cómo arreglarlo
AGENTS.md                  instrucciones para asistentes de IA
```

## ✅ Requisitos

- **Router con FreshTomato** (o otro Linux con `ether-wake` y `arping`) y una **memoria USB** o JFFS donde guardar archivos. Acceso por **SSH** activado.
  El binario incluido es para routers **MIPS little-endian** (Broadcom: Belkin, Asus RT-N, Linksys E…). Para ARM, recompila con `router/compilar.ps1 -Destino arm`.
- **Echo** (cualquier Alexa con control de hogar) **en la misma red** que el router. ⚠️ Si el Echo está en el WiFi de otro router, no lo verá.
- **PC con Windows 10/11** conectada **por cable** al router (Wake-on-LAN casi nunca funciona por WiFi).
- **Python 3** de [python.org](https://www.python.org) en la PC (solo para *apagar*; trae tkinter).

## 🚀 Instalación

### 1. Preparar la PC para encender por red (una sola vez)

1. **BIOS/UEFI**: activa *Wake on LAN* (en Dell: *Power Management → Wake on LAN → LAN Only*). Desactiva *Deep Sleep Control*.
2. **Windows** → Administrador de dispositivos → tu tarjeta de red →
   - *Opciones avanzadas*: **Wake on Magic Packet = Habilitado**.
   - *Administración de energía*: marca **Permitir que este dispositivo reactive el equipo**.
3. Si no enciende desde *apagado*, desactiva el **Inicio rápido** (Panel de control → Opciones de energía → Elegir el comportamiento de los botones).
4. Apunta la **MAC** de la tarjeta por cable: `getmac /v` en una terminal.

### 2. Instalar en la PC (para poder apagarla)

```powershell
cd windows
powershell -ExecutionPolicy Bypass -File instalar.ps1
```

No necesita administrador. Crea `%USERPROFILE%\AlexaApagado\alexa-wol.clave`, que copiarás al router en el paso 3.
¿Solo quieres *encender*? Sáltate este paso.

### 3. Instalar en el router

1. Edita `router/alexa-wol.conf`: cambia `AA:BB:CC:DD:EE:FF` por la MAC de tu PC. El nombre es como lo dirás a Alexa (`_` = espacio).
2. Copia la carpeta `router` a la memoria USB del router, como `alexa-wol`, **junto con `alexa-wol.clave`**.
   Desde Windows: `scp -r router root@192.168.1.1:/tmp/mnt/<MEMORIA>/alexa-wol` y luego
   `scp %USERPROFILE%\AlexaApagado\alexa-wol.clave root@192.168.1.1:/tmp/mnt/<MEMORIA>/alexa-wol/`
   (o usa WinSCP).
3. Entra por SSH y ejecuta:
   ```sh
   cd /tmp/mnt/<MEMORIA>/alexa-wol && sh instalar_router.sh
   ```
4. Para que arranque solo: en la web del router, **USB and NAS → USB Support → Run after mounting**, añade
   `sh /tmp/mnt/<MEMORIA>/alexa-wol/iniciar.sh` y guarda.

### 4. Que Alexa lo encuentre

Di **"Alexa, busca dispositivos"** (o en la app: Dispositivos → ＋ → Agregar dispositivo → Otro → Descubrir).
Aparecerá un enchufe llamado **Computadora**.

### 5. Probar

```powershell
python router/probar.py            # ¿lo encuentra? ¿qué estado tiene?
python router/probar.py encender
python router/probar.py apagar     # ⚠️ apaga de verdad (con aviso de 60 s)
python windows/apagar_por_alexa.py --probar     # solo ver el aviso
python windows/apagar_por_alexa.py --simular    # todo el camino, sin apagar
```

## 🗣️ Frases

| Dices | Pasa |
|---|---|
| "Alexa, enciende la computadora" | Wake-on-LAN desde el router |
| "Alexa, apaga la computadora" | Aviso de 60 s en la PC (Cancelar / Apagar ya) y apagado normal |
| "Alexa, ¿está encendida la computadora?" | El router comprueba si la PC responde en la red |

También puedes usarlo en **rutinas** de Alexa, como cualquier enchufe.

## 🔒 Seguridad

- El router solo escucha en la **red local** (nunca en la WAN).
- La PC **no abre puertos**: ella se conecta al router y presenta una **clave aleatoria de 192 bits**; además el router exige que la conexión venga de la **MAC configurada**.
- Las claves están en `.gitignore`: **nunca** se suben al repositorio.
- Cualquiera en tu red local que pueda hablar con Alexa o simular un Echo puede encender/apagar la PC, igual que con un enchufe inteligente real.

Más detalles en [docs/como-funciona.md](docs/como-funciona.md). Si algo falla: [docs/solucion-de-problemas.md](docs/solucion-de-problemas.md).

## 🧹 Desinstalar

- PC: `powershell -ExecutionPolicy Bypass -File windows/desinstalar.ps1`
- Router: `killall alexa-wol`, borra la carpeta y la línea de *Run after mounting*.
- Alexa: en la app, borra el dispositivo "Computadora".

## 📄 Licencia

[MIT](LICENSE). Úsalo, cámbialo y compártelo.
