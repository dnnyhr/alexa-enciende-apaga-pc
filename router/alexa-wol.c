/*
 * alexa-wol: enciende computadoras por Wake-on-LAN cuando Alexa lo pide.
 *
 * Se hace pasar por uno o varios enchufes Belkin WeMo en la red local
 * (descubrimiento SSDP + SOAP basicevent). Alexa los detecta sola, sin nube
 * ni skills. "Alexa, enciende <nombre>" -> paquete mágico al MAC configurado.
 *
 * Pensado para routers viejos (FreshTomato MIPS, kernel 2.6): un solo hilo,
 * sin dependencias, binario estático.
 *
 * Uso: alexa-wol -c archivo.conf -a IP_DEL_ROUTER [-i br0] [-p puerto_base] [-f]
 * Formato del .conf (una computadora por línea):
 *     Nombre_Que_Dices  AA:BB:CC:DD:EE:FF
 * Los guiones bajos del nombre se convierten en espacios.
 *
 * Apagar (opcional, -k archivo_clave): la computadora abre ella misma una
 * conexión TCP al router (puerto base-1) y envía "HOLA <clave>". El router
 * comprueba la clave y que la conexión venga de la MAC configurada; cuando
 * Alexa pide apagar, manda "APAGAR" por esa conexión. Así la computadora no
 * abre ningún puerto.
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <syslog.h>
#include <time.h>
#include <unistd.h>

#define MAX_DEV 8
#define SSDP_PORT 1900
#define SSDP_GROUP "239.255.255.250"
#define REQ_MAX 8192
#define GRACE_ON 180  /* s que reportamos "encendida" tras despertarla */
#define GRACE_OFF 240 /* s que reportamos "apagada" tras pedirlo */

struct device {
    char name[64];
    char mac_txt[18];
    unsigned char mac[6];
    char serial[16];
    int port;
    int listen_fd;
    time_t forced_until;
    int forced_state;
    int ctl_fd;  /* conexión de control abierta por la computadora, -1 si no hay */
};

static struct device devs[MAX_DEV];
static int ndev;
static char ip_txt[32] = "";
static char ifname[16] = "br0";
static int foreground;
static int verbose;
static char secret[128] = "";
static int ctl_listen = -1;

static void logmsg(int prio, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    if (foreground) {
        vfprintf(stderr, fmt, ap);
        fputc('\n', stderr);
    } else {
        vsyslog(prio, fmt, ap);
    }
    va_end(ap);
}

static int parse_mac(const char *s, unsigned char *out) {
    unsigned v[6];
    if (sscanf(s, "%x%*[:-]%x%*[:-]%x%*[:-]%x%*[:-]%x%*[:-]%x",
               &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return -1;
    for (int i = 0; i < 6; i++) {
        if (v[i] > 255) return -1;
        out[i] = (unsigned char)v[i];
    }
    return 0;
}

static void make_serial(struct device *d) {
    /* FNV-1a del nombre: estable entre reinicios, así Alexa no lo duplica */
    unsigned long h = 2166136261UL;
    for (const char *p = d->name; *p; p++) {
        h ^= (unsigned char)tolower((unsigned char)*p);
        h *= 16777619UL;
    }
    snprintf(d->serial, sizeof d->serial, "AW%08lX", h & 0xFFFFFFFFUL);
}

static int load_config(const char *path, int base_port) {
    FILE *f = fopen(path, "r");
    if (!f) {
        logmsg(LOG_ERR, "no puedo abrir %s: %s", path, strerror(errno));
        return -1;
    }
    char line[256];
    while (fgets(line, sizeof line, f) && ndev < MAX_DEV) {
        char *p = line;
        while (isspace((unsigned char)*p)) p++;
        if (*p == '#' || *p == '\0') continue;
        char name[64], mac[32];
        if (sscanf(p, "%63s %31s", name, mac) != 2) continue;
        struct device *d = &devs[ndev];
        memset(d, 0, sizeof *d);
        for (char *q = name; *q; q++)
            if (*q == '_') *q = ' ';
        if (strpbrk(name, "<>&\"'")) {
            logmsg(LOG_ERR, "nombre con caracteres no permitidos: %s", name);
            continue;
        }
        if (parse_mac(mac, d->mac) < 0) {
            logmsg(LOG_ERR, "MAC inválida: %s", mac);
            continue;
        }
        snprintf(d->name, sizeof d->name, "%s", name);
        snprintf(d->mac_txt, sizeof d->mac_txt, "%02X:%02X:%02X:%02X:%02X:%02X",
                 d->mac[0], d->mac[1], d->mac[2], d->mac[3], d->mac[4], d->mac[5]);
        d->port = base_port + ndev;
        d->ctl_fd = -1;
        make_serial(d);
        ndev++;
    }
    fclose(f);
    return ndev > 0 ? 0 : -1;
}

/* ---------- Wake-on-LAN ---------- */

static void wake(struct device *d) {
    /* 1) ether-wake del router: trama Ethernet directa, la más fiable */
    char cmd[96];
    snprintf(cmd, sizeof cmd, "ether-wake -i %s %s >/dev/null 2>&1", ifname, d->mac_txt);
    int rc = system(cmd);

    /* 2) además, UDP broadcast al puerto 9 */
    unsigned char pkt[102];
    memset(pkt, 0xFF, 6);
    for (int i = 0; i < 16; i++) memcpy(pkt + 6 + i * 6, d->mac, 6);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s >= 0) {
        int on = 1;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, &on, sizeof on);
        struct sockaddr_in a = {0};
        a.sin_family = AF_INET;
        a.sin_port = htons(9);
        a.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        sendto(s, pkt, sizeof pkt, 0, (struct sockaddr *)&a, sizeof a);
        close(s);
    }
    logmsg(LOG_INFO, "encender '%s' (%s): paquete mágico enviado (ether-wake=%d)",
           d->name, d->mac_txt, rc);
}

/* ---------- Apagar ---------- */

static int load_secret(const char *path) {
    FILE *f = fopen(path, "r");
    if (!f) {
        logmsg(LOG_ERR, "no puedo abrir la clave %s: %s", path, strerror(errno));
        return -1;
    }
    if (!fgets(secret, sizeof secret, f)) secret[0] = 0;
    fclose(f);
    secret[strcspn(secret, "\r\n \t")] = 0;
    if (strlen(secret) < 24) {
        logmsg(LOG_ERR, "clave demasiado corta en %s", path);
        secret[0] = 0;
        return -1;
    }
    return 0;
}

/* MAC (en mayúsculas) de una IP según la tabla ARP; "" si no está. */
static void mac_of_ip(const char *ip, char *out, size_t n) {
    out[0] = 0;
    FILE *f = fopen("/proc/net/arp", "r");
    if (!f) return;
    char line[256];
    fgets(line, sizeof line, f);
    while (fgets(line, sizeof line, f)) {
        char a[64], hw[32], flags[16];
        if (sscanf(line, "%63s %*s %15s %31s", a, flags, hw) != 3) continue;
        if (strcmp(a, ip) == 0 && strcmp(flags, "0x0") != 0) {
            for (char *p = hw; *p; p++) *p = (char)toupper((unsigned char)*p);
            snprintf(out, n, "%s", hw);
            break;
        }
    }
    fclose(f);
}

static int same_secret(const char *a, const char *b) {
    size_t la = strlen(a), lb = strlen(b);
    unsigned char diff = (unsigned char)(la != lb);
    for (size_t i = 0; i < la && i < lb; i++) diff |= (unsigned char)(a[i] ^ b[i]);
    return diff == 0;
}

static void ctl_accept(void) {
    struct sockaddr_in peer;
    socklen_t pl = sizeof peer;
    int fd = accept(ctl_listen, (struct sockaddr *)&peer, &pl);
    if (fd < 0) return;
    char ip[32], mac[32], buf[256];
    snprintf(ip, sizeof ip, "%s", inet_ntoa(peer.sin_addr));
    struct timeval tv = {2, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    ssize_t n = recv(fd, buf, sizeof buf - 1, 0);
    buf[n > 0 ? n : 0] = 0;
    buf[strcspn(buf, "\r\n")] = 0;
    if (n <= 0 || strncmp(buf, "HOLA ", 5) != 0 || !same_secret(buf + 5, secret)) {
        logmsg(LOG_WARNING, "conexión de control rechazada desde %s (clave incorrecta)", ip);
        close(fd);
        return;
    }
    mac_of_ip(ip, mac, sizeof mac);
    for (int i = 0; i < ndev; i++) {
        if (strcmp(devs[i].mac_txt, mac) != 0) continue;
        if (devs[i].ctl_fd >= 0) close(devs[i].ctl_fd);
        devs[i].ctl_fd = fd;
        tv.tv_sec = 0;
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        struct timeval to = {3, 0};
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to);
        send(fd, "OK\n", 3, MSG_NOSIGNAL);
        if (verbose) logmsg(LOG_INFO, "'%s' conectada para poder apagarla (%s)", devs[i].name, ip);
        return;
    }
    logmsg(LOG_WARNING, "conexión de control de %s (%s): no es ninguna computadora configurada", ip, mac);
    close(fd);
}

/* La computadora manda "VIVO" cada poco; si cierra, se olvida la conexión. */
static void ctl_read(struct device *d) {
    char buf[128];
    ssize_t n = recv(d->ctl_fd, buf, sizeof buf, MSG_DONTWAIT);
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) {
        close(d->ctl_fd);
        d->ctl_fd = -1;
    }
}

static int shutdown_pc(struct device *d) {
    if (d->ctl_fd < 0) {
        logmsg(LOG_WARNING, "apagar '%s': no está conectada al router, no se puede", d->name);
        return -1;
    }
    if (send(d->ctl_fd, "APAGAR\n", 7, MSG_NOSIGNAL) != 7) {
        logmsg(LOG_WARNING, "apagar '%s': falló el envío", d->name);
        close(d->ctl_fd);
        d->ctl_fd = -1;
        return -1;
    }
    logmsg(LOG_INFO, "apagar '%s': orden enviada", d->name);
    return 0;
}

/* ¿Está encendida? Busca su IP en la tabla ARP y comprueba que conteste. */
static int is_alive(struct device *d) {
    FILE *f = fopen("/proc/net/arp", "r");
    if (!f) return 0;
    char line[256], ip[64] = "";
    fgets(line, sizeof line, f); /* cabecera */
    while (fgets(line, sizeof line, f)) {
        char a[64], hw[32], flags[16];
        if (sscanf(line, "%63s %*s %15s %31s", a, flags, hw) != 3) continue;
        if (strcasecmp(hw, d->mac_txt) == 0 && strcmp(flags, "0x0") != 0) {
            snprintf(ip, sizeof ip, "%s", a);
            break;
        }
    }
    fclose(f);
    struct in_addr chk;
    if (!ip[0] || inet_aton(ip, &chk) == 0) return 0;
    /* arping: Windows bloquea el ping, pero siempre contesta ARP */
    char cmd[128];
    snprintf(cmd, sizeof cmd, "arping -q -f -c 2 -w 1 -I %s %s >/dev/null 2>&1", ifname, ip);
    int rc = system(cmd);
    return rc != -1 && WIFEXITED(rc) && WEXITSTATUS(rc) == 0;
}

static int current_state(struct device *d) {
    if (time(NULL) < d->forced_until) return d->forced_state;
    return is_alive(d);
}

/* ---------- SSDP ---------- */

static void http_date(char *buf, size_t n) {
    time_t t = time(NULL);
    struct tm tm;
    gmtime_r(&t, &tm);
    strftime(buf, n, "%a, %d %b %Y %H:%M:%S GMT", &tm);
}

static int ssdp_open(void) {
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -1;
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(SSDP_PORT);
    a.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0) {
        logmsg(LOG_ERR, "bind udp/1900: %s", strerror(errno));
        close(s);
        return -1;
    }
    struct ip_mreq m;
    m.imr_multiaddr.s_addr = inet_addr(SSDP_GROUP);
    m.imr_interface.s_addr = inet_addr(ip_txt);
    if (setsockopt(s, IPPROTO_IP, IP_ADD_MEMBERSHIP, &m, sizeof m) < 0) {
        logmsg(LOG_ERR, "multicast: %s", strerror(errno));
        close(s);
        return -1;
    }
    return s;
}

static int contains_ci(const char *hay, const char *needle) {
    size_t n = strlen(needle);
    for (; *hay; hay++)
        if (strncasecmp(hay, needle, n) == 0) return 1;
    return 0;
}

static void ssdp_handle(int s) {
    char buf[2048];
    struct sockaddr_in from;
    socklen_t fl = sizeof from;
    ssize_t n = recvfrom(s, buf, sizeof buf - 1, 0, (struct sockaddr *)&from, &fl);
    if (n <= 0) return;
    buf[n] = 0;
    if (verbose && strncmp(buf, "M-SEARCH", 8) == 0) {
        const char *stl = strcasestr(buf, "\nST:");
        char stv[96] = "?";
        if (stl) sscanf(stl + 4, " %95[^\r\n]", stv);
        logmsg(LOG_INFO, "busqueda de %s: %s", inet_ntoa(from.sin_addr), stv);
    }
    if (strncmp(buf, "M-SEARCH", 8) != 0 || !contains_ci(buf, "ssdp:discover")) return;

    const char *st;
    if (contains_ci(buf, "urn:Belkin:device:**")) st = "urn:Belkin:device:**";
    else if (contains_ci(buf, "upnp:rootdevice")) st = "upnp:rootdevice";
    else if (contains_ci(buf, "ssdp:all")) st = "urn:Belkin:device:**";
    else return;

    char date[64];
    http_date(date, sizeof date);
    for (int i = 0; i < ndev; i++) {
        char r[768];
        int len = snprintf(r, sizeof r,
            "HTTP/1.1 200 OK\r\n"
            "CACHE-CONTROL: max-age=86400\r\n"
            "DATE: %s\r\n"
            "EXT:\r\n"
            "LOCATION: http://%s:%d/setup.xml\r\n"
            "OPT: \"http://schemas.upnp.org/upnp/1/0/\"; ns=01\r\n"
            "01-NLS: %s-%ld\r\n"
            "SERVER: Unspecified, UPnP/1.0, Unspecified\r\n"
            "ST: %s\r\n"
            "USN: uuid:Socket-1_0-%s::%s\r\n"
            "\r\n",
            date, ip_txt, devs[i].port, devs[i].serial, (long)time(NULL),
            st, devs[i].serial, st);
        sendto(s, r, len, 0, (struct sockaddr *)&from, fl);
    }
}

/* ---------- HTTP / SOAP ---------- */

static const char *SETUP_XML =
    "<?xml version=\"1.0\"?>\n"
    "<root xmlns=\"urn:Belkin:device-1-0\">\n"
    "<specVersion><major>1</major><minor>0</minor></specVersion>\n"
    "<device>\n"
    "<deviceType>urn:Belkin:device:controllee:1</deviceType>\n"
    "<friendlyName>%s</friendlyName>\n"
    "<manufacturer>Belkin International Inc.</manufacturer>\n"
    "<modelName>Socket</modelName>\n"
    "<modelNumber>3.1415</modelNumber>\n"
    "<modelDescription>Belkin Plugin Socket 1.0</modelDescription>\n"
    "<UDN>uuid:Socket-1_0-%s</UDN>\n"
    "<serialNumber>%s</serialNumber>\n"
    "<binaryState>%d</binaryState>\n"
    "<serviceList>\n"
    "<service>\n"
    "<serviceType>urn:Belkin:service:basicevent:1</serviceType>\n"
    "<serviceId>urn:Belkin:serviceId:basicevent1</serviceId>\n"
    "<controlURL>/upnp/control/basicevent1</controlURL>\n"
    "<eventSubURL>/upnp/event/basicevent1</eventSubURL>\n"
    "<SCPDURL>/eventservice.xml</SCPDURL>\n"
    "</service>\n"
    "</serviceList>\n"
    "</device>\n"
    "</root>\n";

static const char *EVENT_XML =
    "<scpd xmlns=\"urn:Belkin:service-1-0\">\n"
    "<specVersion><major>1</major><minor>0</minor></specVersion>\n"
    "<actionList>\n"
    "<action><name>SetBinaryState</name><argumentList><argument>"
    "<retval/><name>BinaryState</name><relatedStateVariable>BinaryState</relatedStateVariable>"
    "<direction>in</direction></argument></argumentList></action>\n"
    "<action><name>GetBinaryState</name><argumentList><argument>"
    "<retval/><name>BinaryState</name><relatedStateVariable>BinaryState</relatedStateVariable>"
    "<direction>out</direction></argument></argumentList></action>\n"
    "</actionList>\n"
    "<serviceStateTable>\n"
    "<stateVariable sendEvents=\"yes\"><name>BinaryState</name><dataType>Boolean</dataType>"
    "<defaultValue>0</defaultValue></stateVariable>\n"
    "</serviceStateTable>\n"
    "</scpd>\n";

static const char *SOAP_XML =
    "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
    "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body>\n"
    "<u:%sBinaryStateResponse xmlns:u=\"urn:Belkin:service:basicevent:1\">\n"
    "<BinaryState>%d</BinaryState>\n"
    "</u:%sBinaryStateResponse>\n"
    "</s:Body>\n"
    "</s:Envelope>\n";

static void send_all(int fd, const char *p, size_t n) {
    while (n > 0) {
        ssize_t w = send(fd, p, n, 0);
        if (w <= 0) {
            if (w < 0 && errno == EINTR) continue;
            return;
        }
        p += w;
        n -= (size_t)w;
    }
}

static void respond(int fd, int code, const char *body) {
    char date[64], head[512];
    http_date(date, sizeof date);
    int hl = snprintf(head, sizeof head,
        "HTTP/1.1 %d %s\r\n"
        "CONTENT-LENGTH: %u\r\n"
        "CONTENT-TYPE: text/xml\r\n"
        "DATE: %s\r\n"
        "LAST-MODIFIED: Sat, 01 Jan 2000 00:01:15 GMT\r\n"
        "SERVER: Unspecified, UPnP/1.0, Unspecified\r\n"
        "X-User-Agent: alexa-wol\r\n"
        "CONNECTION: close\r\n"
        "\r\n",
        code, code == 200 ? "OK" : code == 404 ? "Not Found" : "Internal Server Error", (unsigned)strlen(body), date);
    send_all(fd, head, hl);
    send_all(fd, body, strlen(body));
}

/* Lee la petición completa (cabeceras + cuerpo según Content-Length). */
static int read_request(int fd, char *buf, size_t cap) {
    struct timeval tv = {3, 0};
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    size_t got = 0;
    long need = -1;
    while (got < cap - 1) {
        ssize_t n = recv(fd, buf + got, cap - 1 - got, 0);
        if (n <= 0) break;
        got += (size_t)n;
        buf[got] = 0;
        char *end = strstr(buf, "\r\n\r\n");
        if (!end) continue;
        if (need < 0) {
            long cl = 0;
            for (char *p = buf; p < end; p++) {
                if ((p == buf || p[-1] == '\n') && strncasecmp(p, "content-length:", 15) == 0) {
                    cl = strtol(p + 15, NULL, 10);
                    break;
                }
            }
            if (cl < 0 || cl > (long)cap) cl = 0;
            need = (long)(end + 4 - buf) + cl;
        }
        if ((long)got >= need) break;
    }
    buf[got] = 0;
    return (int)got;
}

static void http_handle(struct device *d) {
    struct sockaddr_in peer;
    socklen_t pl = sizeof peer;
    int fd = accept(d->listen_fd, (struct sockaddr *)&peer, &pl);
    if (fd < 0) return;
    static char req[REQ_MAX];
    if (read_request(fd, req, sizeof req) <= 0) {
        close(fd);
        return;
    }
    if (verbose) {
        char first[80];
        sscanf(req, "%79[^\r\n]", first);
        logmsg(LOG_INFO, "peticion de %s: %s%s", inet_ntoa(peer.sin_addr), first,
               strstr(req, "SetBinaryState") ? " [Set]" :
               strstr(req, "GetBinaryState") ? " [Get]" : "");
    }
    char body[2048];
    if (strncmp(req, "GET /setup.xml", 14) == 0) {
        snprintf(body, sizeof body, SETUP_XML, d->name, d->serial, d->serial,
                 current_state(d));
        respond(fd, 200, body);
    } else if (strncmp(req, "GET /eventservice.xml", 21) == 0) {
        respond(fd, 200, EVENT_XML);
    } else if (strncmp(req, "POST /upnp/control/basicevent1", 30) == 0) {
        if (strstr(req, "SetBinaryState")) {
            int want = strstr(req, "<BinaryState>1</BinaryState>") ? 1 : 0;
            if (want) {
                wake(d);
                d->forced_state = 1;
                d->forced_until = time(NULL) + GRACE_ON;
            } else if (shutdown_pc(d) == 0) {
                d->forced_state = 0;
                d->forced_until = time(NULL) + GRACE_OFF;
            } else {
                /* error: Alexa dirá que la computadora no responde */
                respond(fd, 500, "");
                close(fd);
                return;
            }
            snprintf(body, sizeof body, SOAP_XML, "Set", want, "Set");
        } else {
            int st = current_state(d);
            snprintf(body, sizeof body, SOAP_XML, "Get", st, "Get");
        }
        respond(fd, 200, body);
    } else {
        respond(fd, 404, "");
    }
    close(fd);
}

static int tcp_listen(int port) {
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    int on = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &on, sizeof on);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = inet_addr(ip_txt); /* solo LAN */
    if (bind(s, (struct sockaddr *)&a, sizeof a) < 0 || listen(s, 8) < 0) {
        logmsg(LOG_ERR, "puerto %d: %s", port, strerror(errno));
        close(s);
        return -1;
    }
    return s;
}

int main(int argc, char **argv) {
    const char *conf = NULL;
    int base_port = 49915, opt;
    const char *keyfile = NULL;
    while ((opt = getopt(argc, argv, "c:a:i:p:k:fv")) != -1) {
        switch (opt) {
        case 'v': verbose = 1; break;
        case 'c': conf = optarg; break;
        case 'k': keyfile = optarg; break;
        case 'a': snprintf(ip_txt, sizeof ip_txt, "%s", optarg); break;
        case 'i': snprintf(ifname, sizeof ifname, "%s", optarg); break;
        case 'p': base_port = atoi(optarg); break;
        case 'f': foreground = 1; break;
        default: goto usage;
        }
    }
    struct in_addr chk;
    if (!conf || !ip_txt[0] || inet_aton(ip_txt, &chk) == 0) {
usage:
        fprintf(stderr, "uso: %s -c archivo.conf -a IP_LAN [-i br0] [-p 49915] [-k clave] [-f]\n", argv[0]);
        return 2;
    }
    for (char *p = ifname; *p; p++)
        if (!isalnum((unsigned char)*p) && *p != '.' && *p != '_') goto usage;

    openlog("alexa-wol", LOG_PID, LOG_DAEMON);
    signal(SIGPIPE, SIG_IGN);
    if (load_config(conf, base_port) < 0) {
        logmsg(LOG_ERR, "sin computadoras configuradas en %s", conf);
        return 1;
    }
    int ss = ssdp_open();
    if (ss < 0) return 1;
    if (keyfile && load_secret(keyfile) == 0) {
        ctl_listen = tcp_listen(base_port - 1);
        if (ctl_listen >= 0)
            logmsg(LOG_INFO, "apagado por Alexa activo (puerto %d)", base_port - 1);
    }
    for (int i = 0; i < ndev; i++) {
        devs[i].listen_fd = tcp_listen(devs[i].port);
        if (devs[i].listen_fd < 0) return 1;
        logmsg(LOG_INFO, "'%s' (%s) en http://%s:%d/setup.xml",
               devs[i].name, devs[i].mac_txt, ip_txt, devs[i].port);
    }

    for (;;) {
        fd_set rf;
        FD_ZERO(&rf);
        FD_SET(ss, &rf);
        int mx = ss;
        if (ctl_listen >= 0) {
            FD_SET(ctl_listen, &rf);
            if (ctl_listen > mx) mx = ctl_listen;
        }
        for (int i = 0; i < ndev; i++) {
            FD_SET(devs[i].listen_fd, &rf);
            if (devs[i].listen_fd > mx) mx = devs[i].listen_fd;
            if (devs[i].ctl_fd >= 0) {
                FD_SET(devs[i].ctl_fd, &rf);
                if (devs[i].ctl_fd > mx) mx = devs[i].ctl_fd;
            }
        }
        if (select(mx + 1, &rf, NULL, NULL, NULL) < 0) {
            if (errno == EINTR) continue;
            logmsg(LOG_ERR, "select: %s", strerror(errno));
            return 1;
        }
        if (FD_ISSET(ss, &rf)) ssdp_handle(ss);
        if (ctl_listen >= 0 && FD_ISSET(ctl_listen, &rf)) ctl_accept();
        for (int i = 0; i < ndev; i++) {
            if (devs[i].ctl_fd >= 0 && FD_ISSET(devs[i].ctl_fd, &rf)) ctl_read(&devs[i]);
            if (FD_ISSET(devs[i].listen_fd, &rf)) http_handle(&devs[i]);
        }
    }
}
