"""
"Alexa, apaga la computadora".

Este programa abre una conexión con el router (el que se hace pasar por el
interruptor "Computadora") y espera. Cuando Alexa pide apagar, el router manda
"APAGAR" por esa conexión y aquí aparece un aviso con cuenta atrás y botón
Cancelar; al terminar, Windows se apaga normalmente (sin forzar: si hay
documentos sin guardar, Windows pregunta y no se pierde nada).

La computadora no abre ningún puerto: es ella la que se conecta al router.

Uso:  pythonw apagar_por_alexa.py            (queda esperando; arranca con Windows)
      python  apagar_por_alexa.py --probar   (muestra el aviso, sin apagar)
      python  apagar_por_alexa.py --simular  (se conecta al router y hace todo, menos apagar)
"""
import ctypes
import json
import logging
import logging.handlers
import os
import select
import socket
import subprocess
import sys
import threading
import time

AQUI = os.path.dirname(os.path.abspath(__file__))
CONFIG = os.path.join(AQUI, "apagado.json")
SEGUNDOS = 60
SIMULAR = "--simular" in sys.argv
log = logging.getLogger("apagado")


def aviso(segundos=SEGUNDOS, probar=False):
    """Ventana siempre visible con cuenta atrás. Devuelve True si hay que apagar."""
    import tkinter as tk
    decision = {"apagar": True}
    raiz = tk.Tk()
    raiz.title("Alexa: apagar la computadora")
    raiz.attributes("-topmost", True)
    raiz.resizable(False, False)
    raiz.configure(bg="#1f2937", padx=28, pady=22)
    tk.Label(raiz, text="Alexa pidió apagar la computadora", font=("Segoe UI", 15, "bold"),
             fg="white", bg="#1f2937").pack()
    tk.Label(raiz, text="Guarda lo que tengas abierto. Nada se cierra a la fuerza.",
             font=("Segoe UI", 10), fg="#d1d5db", bg="#1f2937").pack(pady=(4, 10))
    cuenta = tk.Label(raiz, font=("Segoe UI", 30, "bold"), fg="#fbbf24", bg="#1f2937")
    cuenta.pack()
    botones = tk.Frame(raiz, bg="#1f2937")
    botones.pack(pady=(14, 0))

    def terminar(apagar):
        decision["apagar"] = apagar
        raiz.destroy()

    tk.Button(botones, text="Cancelar", width=14, font=("Segoe UI", 11, "bold"),
              command=lambda: terminar(False)).pack(side="left", padx=6)
    tk.Button(botones, text="Apagar ya", width=14, font=("Segoe UI", 11),
              command=lambda: terminar(True)).pack(side="left", padx=6)
    raiz.protocol("WM_DELETE_WINDOW", lambda: terminar(False))  # cerrar la ventana = cancelar
    fin = time.monotonic() + segundos

    def tic():
        falta = int(fin - time.monotonic() + 0.999)
        if falta <= 0:
            terminar(True)
            return
        cuenta.config(text=f"Se apaga en {falta} s" + (" (prueba)" if probar else ""))
        raiz.after(250, tic)

    raiz.update_idletasks()
    w, h = raiz.winfo_width(), raiz.winfo_height()
    raiz.geometry(f"+{(raiz.winfo_screenwidth() - w) // 2}+{(raiz.winfo_screenheight() - h) // 3}")
    raiz.after(300, lambda: (raiz.lift(), raiz.focus_force()))
    tic()
    raiz.mainloop()
    return decision["apagar"]


en_curso = threading.Lock()


def apagar():
    if not en_curso.acquire(blocking=False):
        return  # ya hay un aviso en pantalla
    try:
        log.info("Alexa pidió apagar: aviso en pantalla")
        try:
            seguir = aviso(10 if SIMULAR else SEGUNDOS, probar=SIMULAR)
        except Exception:
            log.exception("no se pudo mostrar el aviso; se apaga igual, sin forzar")
            seguir = True
        if not seguir:
            log.info("cancelado desde la pantalla")
            return
        if SIMULAR:
            log.info("SIMULACIÓN: aquí se apagaría")
            return
        log.info("apagando")
        # /t 0 sin /f: Windows pide a cada programa que cierre; si alguno tiene
        # algo sin guardar, se detiene y pregunta. No se pierde trabajo.
        subprocess.run(["shutdown", "/s", "/t", "0"], creationflags=0x08000000)
    finally:
        en_curso.release()


def conectar_siempre(cfg):
    espera = 2
    while True:
        try:
            with socket.create_connection((cfg["router"], cfg["puerto"]), timeout=10) as s:
                s.sendall(f"HOLA {cfg['clave']}\n".encode())
                s.settimeout(10)
                if not s.recv(16).startswith(b"OK"):
                    raise ConnectionError("el router no aceptó la clave")
                log.info("conectado al router")
                espera = 2
                s.setblocking(False)
                ultimo = 0.0
                pendiente = b""
                while True:
                    if time.monotonic() - ultimo >= 30:
                        # si el router se reinició, esto falla y se reconecta
                        s.sendall(b"VIVO\n")
                        ultimo = time.monotonic()
                    listo, _, _ = select.select([s], [], [], 30)
                    if not listo:
                        continue
                    datos = s.recv(256)
                    if not datos:
                        raise ConnectionError("el router cerró la conexión")
                    pendiente += datos
                    while b"\n" in pendiente:
                        linea, pendiente = pendiente.split(b"\n", 1)
                        if linea.strip() == b"APAGAR":
                            threading.Thread(target=apagar, daemon=True).start()
        except (OSError, ConnectionError) as e:
            log.warning("sin conexión con el router: %s", e)
        except Exception:
            log.exception("error inesperado")
        time.sleep(espera)
        espera = min(espera * 2, 60)


def main():
    if SIMULAR:
        log.addHandler(logging.StreamHandler())
    if "--probar" in sys.argv:
        print("apagaría" if aviso(15, probar=True) else "cancelado")
        return
    log.setLevel(logging.INFO)
    h = logging.handlers.RotatingFileHandler(os.path.join(AQUI, "apagado.log"), maxBytes=200_000,
                                             backupCount=1, encoding="utf-8")
    h.setFormatter(logging.Formatter("%(asctime)s %(message)s"))
    log.addHandler(h)
    try:
        k = ctypes.WinDLL("kernel32", use_last_error=True)
        main.mutex = k.CreateMutexW(None, False, "Local\\AlexaApagarComputadora" + ("-prueba" if SIMULAR else ""))
        if ctypes.get_last_error() == 183:
            return  # ya hay una copia funcionando
        with open(CONFIG, encoding="utf-8") as f:
            cfg = json.load(f)
        log.info("iniciando")
        conectar_siempre(cfg)
    except Exception:
        log.exception("el programa se detuvo")
        raise


if __name__ == "__main__":
    main()
