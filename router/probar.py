"""Imita lo que hace un Echo: busca enchufes WeMo y les pregunta/manda estado.

Uso: python probar.py            -> descubrir + leer estado
     python probar.py encender   -> además manda "encender"
     python probar.py apagar     -> además manda "apagar" (¡la computadora se apagará!)
"""
import re
import socket
import sys
import time
import urllib.error
import urllib.request

MSEARCH = (
    "M-SEARCH * HTTP/1.1\r\n"
    "HOST: 239.255.255.250:1900\r\n"
    'MAN: "ssdp:discover"\r\n'
    "MX: 3\r\n"
    "ST: urn:Belkin:device:**\r\n\r\n"
)

SOAP = (
    '<?xml version="1.0" encoding="utf-8"?>'
    '<s:Envelope xmlns:s="http://schemas.xmlsoap.org/soap/envelope/" '
    's:encodingStyle="http://schemas.xmlsoap.org/soap/encoding/"><s:Body>'
    '<u:{a}BinaryState xmlns:u="urn:Belkin:service:basicevent:1">{arg}'
    "</u:{a}BinaryState></s:Body></s:Envelope>"
)


def soap(base, action, arg=""):
    body = SOAP.format(a=action, arg=arg).encode()
    req = urllib.request.Request(
        base + "/upnp/control/basicevent1",
        data=body,
        headers={
            "Content-Type": 'text/xml; charset="utf-8"',
            "SOAPACTION": f'"urn:Belkin:service:basicevent:1#{action}BinaryState"',
        },
    )
    t = time.time()
    out = urllib.request.urlopen(req, timeout=5).read().decode()
    st = re.search(r"<BinaryState>(\d)</BinaryState>", out).group(1)
    return st, time.time() - t


s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
s.settimeout(3)
s.sendto(MSEARCH.encode(), ("239.255.255.250", 1900))
found = []
try:
    while True:
        data, addr = s.recvfrom(2048)
        loc = re.search(r"LOCATION: (\S+)", data.decode(), re.I)
        if loc and "setup.xml" in loc.group(1):
            found.append(loc.group(1))
            print("respuesta SSDP de", addr[0], "->", loc.group(1))
except socket.timeout:
    pass
if not found:
    sys.exit("NADIE respondió al descubrimiento")

for loc in found:
    xml = urllib.request.urlopen(loc, timeout=5).read().decode()
    name = re.search(r"<friendlyName>(.*?)</friendlyName>", xml).group(1)
    base = loc.rsplit("/", 1)[0]
    print(f"dispositivo: {name!r}")
    st, dt = soap(base, "Get")
    print(f"  estado actual: {st}  ({dt:.2f}s)")
    if len(sys.argv) > 1 and sys.argv[1] == "encender":
        st, dt = soap(base, "Set", "<BinaryState>1</BinaryState>")
        print(f"  encender -> respuesta {st}  ({dt:.2f}s)")
    if len(sys.argv) > 1 and sys.argv[1] == "apagar":
        try:
            st, dt = soap(base, "Set", "<BinaryState>0</BinaryState>")
            print(f"  apagar -> respuesta {st}  ({dt:.2f}s)")
        except urllib.error.HTTPError as e:
            print(f"  apagar -> ERROR {e.code}: la computadora no está conectada al router")
