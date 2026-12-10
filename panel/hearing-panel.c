/*
 * hearing-panel - the wearer's and the fitter's control panel, served by the QNX target itself.
 *
 * A small HTTP server (one connection at a time, priority below everything in the audio path) that
 * serves panel/index.html and a JSON API. It has no authority of its own:
 *   - it reads what the chain publishes: /tmp/hearing-guard.status, /tmp/hearing-scene.status, the tail
 *     of /tmp/hearing-guard.log, and openMHA's values through /dev/mha ("var?val", on one open);
 *   - every change it makes is one line written to /dev/mha, where mha-resmgr applies the same rules as
 *     for any other writer, and the manager's reply (or refusal) goes back to the page word for word.
 * So the panel is just another client of /dev/mha: it runs as its own user (1504) and, on the
 * SECPOL=secure image, its own type (panel_t), which cannot open the sound card or signal anything.
 *
 *   GET  /                 the page (-w file, /data/panel.html in the image)
 *   GET  /api/state        JSON: guard, scene, openMHA values, recent guard log, the chain's processes
 *   POST /api/volume       body "db=-12"           -> mha.mhachain.volume.gains=[-12 -12]
 *   POST /api/program      body "name=noisy"       -> the program's gain table
 *   POST /api/auto         body "on=1" or "on=0"   -> the scene classifier on or off
 *   POST /api/unsafe       a 40 dB gain table, as a corrupted client would send: /dev/mha refuses it
 *   POST /api/fit          body "t=20,25,45,60,25,30,50,65" (a hearing test: dB HL at 500, 1000, 2000 and
 *                          4000 Hz, left then right) -> a starting gain table (fit.h), held to the limits
 *
 * Another web site open in the same browser must not be able to use the panel: every POST needs the
 * header "X-Hearing-Panel: 1" (a cross-site page cannot send it without a CORS preflight, which this
 * server never answers), and the Host header must be an IP address or localhost (against DNS rebinding).
 *
 * Usage: hearing-panel [-p port] [-w page] [-d /dev/mha]
 * Build: qcc -Vgcc_ntox86_64 -std=gnu11 -O2 -Wall -Wextra -o hearing-panel hearing-panel.c -lsocket
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#include "fit.h"

#define VOLUME "mha.mhachain.volume.gains"
#define GTDATA "mha.mhachain.overlapadd.mhachain.dc.gtdata"
#define GUARD_STATUS "/tmp/hearing-guard.status"
#define GUARD_LOG "/tmp/hearing-guard.log"
#define SCENE_STATUS "/tmp/hearing-scene.status"
#define SCENE_OFF "/tmp/hearing-scene.off"
#define FIT_LO (-10) /* the gain range /dev/mha allows in the gain table (target/mha-rules.args) */
#define FIT_HI 30

/* The same programs as target/hearing (dB gain at 0, 40 and 80 dB input; low band, high band; L then R). */
static const struct {
    const char *name, *table, *what;
} programs[] = {
    { "everyday", "[[15 10 0];[25 15 5];[15 10 0];[25 15 5]]", "Balanced: soft sounds lifted, loud sounds left alone" },
    { "quiet", "[[20 14 4];[30 20 8];[20 14 4];[30 20 8]]", "Quiet rooms: more lift for soft speech" },
    { "noisy", "[[5 0 -6];[20 10 0];[5 0 -6];[20 10 0]]", "Noisy places: less low-frequency gain" },
    { "music", "[[10 8 4];[12 10 6];[10 8 4];[12 10 6]]", "Music: gentler compression, flatter" },
};
#define NPROG (int)(sizeof programs / sizeof *programs)

static const char *dev = "/dev/mha", *page = "/data/panel.html";

/* --- a growing output buffer --- */
struct buf {
    char *p;
    size_t n, cap;
};
static void put(struct buf *b, const char *fmt, ...)
{
    for (;;) {
        va_list ap;
        va_start(ap, fmt);
        int k = vsnprintf(b->p ? b->p + b->n : NULL, b->p ? b->cap - b->n : 0, fmt, ap);
        va_end(ap);
        if (k < 0)
            return;
        if (b->p && b->n + (size_t)k < b->cap) {
            b->n += (size_t)k;
            return;
        }
        size_t cap = (b->cap ? b->cap * 2 : 8192) + (size_t)k;
        char *np = realloc(b->p, cap);
        if (!np)
            return;
        b->p = np;
        b->cap = cap;
    }
}
/* a JSON string, escaped */
static void putstr(struct buf *b, const char *s)
{
    put(b, "\"");
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\')
            put(b, "\\%c", c);
        else if (c < 0x20)
            put(b, c == '\n' ? "\\n" : " ");
        else
            put(b, "%c", c);
    }
    put(b, "\"");
}

/* One line to /dev/mha and its reply, on one open (a second open would show the manager's last reply to
 * anyone). Returns 0 or the errno of the write (EPERM: refused by the rules). */
static int mha_line(const char *line, char *reply, size_t n)
{
    reply[0] = '\0';
    int fd = open(dev, O_RDWR);
    if (fd == -1)
        return errno;
    size_t len = strlen(line);
    int err = write(fd, line, len) == (ssize_t)len ? 0 : errno;
    ssize_t r = read(fd, reply, n - 1);
    reply[r > 0 ? r : 0] = '\0';
    close(fd);
    return err;
}
/* An openMHA value: the last non-empty line of the reply that is not openMHA's "(MHA:...)" status. */
static int mha_get(const char *var, char *val, size_t n)
{
    char q[256], reply[2048];
    snprintf(q, sizeof q, "%s?val\n", var);
    val[0] = '\0';
    if (mha_line(q, reply, sizeof reply) != 0)
        return -1;
    for (char *l = strtok(reply, "\n"); l; l = strtok(NULL, "\n"))
        if (*l && strncmp(l, "(MHA", 4) != 0)
            snprintf(val, n, "%s", l);
    return val[0] ? 0 : -1;
}

/* "key value" lines of a status file as JSON string members */
static void status_object(struct buf *b, const char *path)
{
    FILE *f = fopen(path, "r");
    put(b, "{");
    if (f) {
        char line[512];
        int first = 1;
        struct stat st;
        if (fstat(fileno(f), &st) == 0) {
            put(b, "\"_age_s\":%ld", (long)(time(NULL) - st.st_mtime));
            first = 0;
        }
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = '\0';
            char *sp = strchr(line, ' ');
            if (!sp)
                continue;
            *sp = '\0';
            put(b, first ? "" : ",");
            first = 0;
            putstr(b, line);
            put(b, ":");
            putstr(b, sp + 1);
        }
        fclose(f);
    }
    put(b, "}");
}

/* last n lines of a file, as a JSON array */
static void tail_array(struct buf *b, const char *path, int n)
{
    put(b, "[");
    FILE *f = fopen(path, "r");
    if (f) {
        if (fseek(f, -6000, SEEK_END) != 0)
            rewind(f);
        static char lines[64][300];
        int k = 0;
        char line[300];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = '\0';
            snprintf(lines[k % 64], sizeof lines[0], "%s", line);
            ++k;
        }
        fclose(f);
        int from = k > n ? k - n : 0;
        if (k > 0 && from == 0 && k >= 64)
            from = k - 64;
        for (int i = from; i < k; ++i) {
            put(b, i > from ? "," : "");
            putstr(b, lines[i % 64]);
        }
    }
    put(b, "]");
}

/* The chain's processes, from /proc: pid and user. The panel's own user may stat /proc/<pid> but not read
 * another user's /proc/<pid>/exefile, so names come from the users (each component runs as its own: 1500
 * openMHA, 1501 guard, 1502 /dev/mha, 1503 scene, 1504 this panel) and from the guard's status, which says
 * which openMHA pid is played. Root's processes (slm, io-snd) are counted, not named. */
static void processes(struct buf *b)
{
    put(b, "[");
    DIR *d = opendir("/proc");
    int first = 1;
    long root = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            char *end;
            long pid = strtol(e->d_name, &end, 10);
            if (*end || pid <= 0)
                continue;
            char p[64];
            struct stat st;
            snprintf(p, sizeof p, "/proc/%ld", pid);
            if (stat(p, &st) != 0)
                continue;
            if (st.st_uid == 0) {
                ++root;
                continue;
            }
            if (st.st_uid < 1500 || st.st_uid > 1504)
                continue;
            put(b, "%s{\"pid\":%ld,\"uid\":%ld}", first ? "" : ",", pid, (long)st.st_uid);
            first = 0;
        }
        closedir(d);
    }
    put(b, "],\"root_processes\":%ld", root);
}

static void state(struct buf *b)
{
    char v[1024];
    put(b, "{\"guard\":");
    status_object(b, GUARD_STATUS);
    put(b, ",\"scene\":");
    status_object(b, SCENE_STATUS);
    put(b, ",\"auto\":%s", access(SCENE_OFF, F_OK) == 0 ? "false" : "true");
    put(b, ",\"mha\":{");
    const char *vars[][2] = { { "volume", VOLUME },
                              { "gtdata", GTDATA },
                              { "in_db", "mha.mhachain.in.level_db" },
                              { "out_db", "mha.mhachain.out.level_db" },
                              { "ceiling", "mha.calib_out.softclip.hardlimit" } };
    int ok = 0;
    for (unsigned i = 0; i < sizeof vars / sizeof *vars; ++i) {
        put(b, i ? "," : "");
        putstr(b, vars[i][0]);
        put(b, ":");
        if (mha_get(vars[i][1], v, sizeof v) == 0) {
            putstr(b, v);
            ++ok;
        } else {
            put(b, "null");
        }
    }
    put(b, "},\"mha_reachable\":%s", ok ? "true" : "false");
    put(b, ",\"programs\":[");
    for (int i = 0; i < NPROG; ++i) {
        put(b, i ? ",{\"name\":" : "{\"name\":");
        putstr(b, programs[i].name);
        put(b, ",\"table\":");
        putstr(b, programs[i].table);
        put(b, ",\"what\":");
        putstr(b, programs[i].what);
        put(b, "}");
    }
    put(b, "],\"log\":");
    tail_array(b, GUARD_LOG, 8);
    put(b, ",\"processes\":");
    processes(b);
    struct timeval tv;
    gettimeofday(&tv, NULL);
    put(b, ",\"time\":%.3f}", (double)tv.tv_sec + tv.tv_usec / 1e6);
}

/* A header's value (case-insensitive name), or NULL. Only the request head is searched. */
static const char *header(const char *req, const char *head_end, const char *name, char *out, size_t n)
{
    size_t nl = strlen(name);
    for (const char *l = strstr(req, "\r\n"); l && l < head_end; l = strstr(l + 2, "\r\n")) {
        const char *h = l + 2;
        if (strncasecmp(h, name, nl) == 0 && h[nl] == ':') {
            h += nl + 1;
            while (*h == ' ')
                ++h;
            size_t k = strcspn(h, "\r\n");
            if (k >= n)
                k = n - 1;
            memcpy(out, h, k);
            out[k] = '\0';
            return out;
        }
    }
    return NULL;
}

/* The Host header names this panel by address (an IP literal, IPv4 or [IPv6], or localhost), not by some
 * other site's name that was made to resolve here. */
static int host_ok(const char *host)
{
    char h[128];
    snprintf(h, sizeof h, "%s", host);
    if (h[0] == '[')
        return strchr(h, ']') != NULL;
    h[strcspn(h, ":")] = '\0';
    if (!strcmp(h, "localhost"))
        return 1;
    return h[0] && strspn(h, "0123456789.") == strlen(h);
}

/* value of key in an "a=1&b=2" body */
static int form(const char *body, const char *key, char *out, size_t n)
{
    size_t kl = strlen(key);
    for (const char *s = body; s && *s; s = strchr(s, '&') ? strchr(s, '&') + 1 : NULL) {
        if (strncmp(s, key, kl) == 0 && s[kl] == '=') {
            size_t l = strcspn(s + kl + 1, "&");
            if (l >= n)
                l = n - 1;
            memcpy(out, s + kl + 1, l);
            out[l] = '\0';
            return 0;
        }
    }
    return -1;
}

/* one change through /dev/mha; the reply as JSON */
static void change(struct buf *b, const char *line)
{
    char reply[2048];
    int err = mha_line(line, reply, sizeof reply);
    reply[strcspn(reply, "\n")] = '\0';
    put(b, "{\"ok\":%s,\"error\":", err ? "false" : "true");
    putstr(b, err ? strerror(err) : "");
    put(b, ",\"sent\":");
    char shown[512];
    snprintf(shown, sizeof shown, "%s", line);
    shown[strcspn(shown, "\n")] = '\0';
    putstr(b, shown);
    put(b, ",\"reply\":");
    putstr(b, reply);
    put(b, "}");
}

static void respond(int fd, int code, const char *type, const char *body, size_t n)
{
    char h[256];
    int k = snprintf(h, sizeof h,
                     "HTTP/1.0 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\n"
                     "X-Content-Type-Options: nosniff\r\nConnection: close\r\n\r\n",
                     code, code == 200 ? "OK" : code == 404 ? "Not Found" : "Bad Request", type, n);
    if (write(fd, h, (size_t)k) != k)
        return;
    for (size_t off = 0; off < n;) {
        ssize_t w = write(fd, body + off, n - off);
        if (w <= 0)
            return;
        off += (size_t)w;
    }
}

static void serve_file(int fd, const char *path, const char *type)
{
    FILE *f = fopen(path, "rb");
    if (!f) {
        respond(fd, 404, "text/plain", "not found\n", 10);
        return;
    }
    struct buf b = { 0 };
    char chunk[4096];
    size_t r;
    while ((r = fread(chunk, 1, sizeof chunk, f)) > 0)
        put(&b, "%.*s", (int)r, chunk);
    fclose(f);
    respond(fd, 200, type, b.p ? b.p : "", b.n);
    free(b.p);
}

static void handle(int fd)
{
    char req[8192];
    size_t got = 0;
    char *body = NULL;
    while (got < sizeof req - 1) {
        ssize_t r = read(fd, req + got, sizeof req - 1 - got);
        if (r <= 0)
            break;
        got += (size_t)r;
        req[got] = '\0';
        if ((body = strstr(req, "\r\n\r\n"))) {
            body += 4;
            char *cl = strstr(req, "Content-Length:");
            size_t want = cl ? (size_t)atol(cl + 15) : 0;
            if ((size_t)(req + got - body) >= want)
                break;
        }
    }
    req[got] = '\0';
    char method[8] = "", path[256] = "";
    if (sscanf(req, "%7s %255s", method, path) != 2) {
        respond(fd, 400, "text/plain", "bad request\n", 12);
        return;
    }
    char hv[128];
    const char *head_end = body ? body : req + got;
    if (!header(req, head_end, "Host", hv, sizeof hv) || !host_ok(hv)) {
        respond(fd, 400, "text/plain", "host\n", 5);
        return;
    }
    if (!strcmp(method, "POST") && (!header(req, head_end, "X-Hearing-Panel", hv, sizeof hv) || strcmp(hv, "1"))) {
        respond(fd, 400, "text/plain", "missing X-Hearing-Panel header\n", 31);
        return;
    }
    struct buf b = { 0 };
    char arg[64], line[512];
    if (!strcmp(method, "GET") && (!strcmp(path, "/") || !strcmp(path, "/index.html"))) {
        serve_file(fd, page, "text/html; charset=utf-8");
        return;
    } else if (!strcmp(method, "GET") && !strcmp(path, "/api/state")) {
        state(&b);
    } else if (!strcmp(method, "POST") && body && !strcmp(path, "/api/volume") && !form(body, "db", arg, sizeof arg)) {
        char *end;
        long db = strtol(arg, &end, 10);
        if (*end || db < -200 || db > 200) {
            respond(fd, 400, "text/plain", "db\n", 3);
            return;
        }
        snprintf(line, sizeof line, "%s=[%ld %ld]\n", VOLUME, db, db); /* /dev/mha decides what is allowed */
        change(&b, line);
    } else if (!strcmp(method, "POST") && body && !strcmp(path, "/api/program") && !form(body, "name", arg, sizeof arg)) {
        int k = -1;
        for (int i = 0; i < NPROG; ++i)
            if (!strcmp(arg, programs[i].name))
                k = i;
        if (k < 0) {
            respond(fd, 400, "text/plain", "program\n", 8);
            return;
        }
        snprintf(line, sizeof line, "%s=%s\n", GTDATA, programs[k].table);
        change(&b, line);
    } else if (!strcmp(method, "POST") && body && !strcmp(path, "/api/auto") && !form(body, "on", arg, sizeof arg)) {
        int on = !strcmp(arg, "1");
        if (on)
            unlink(SCENE_OFF);
        else
            close(open(SCENE_OFF, O_WRONLY | O_CREAT, 0644));
        put(&b, "{\"ok\":%s,\"auto\":%s}", (access(SCENE_OFF, F_OK) == 0) != on ? "true" : "false",
            on ? "true" : "false");
    } else if (!strcmp(method, "POST") && body && !strcmp(path, "/api/fit") && !form(body, "t", arg, sizeof arg)) {
        int thr[2][FIT_FREQS], g[4][3];
        char table[128];
        if (fit_parse(arg, thr) != 0) {
            respond(fd, 400, "text/plain", "hearing test\n", 13);
            return;
        }
        const int capped = fit_table(thr, FIT_LO, FIT_HI, g);
        fit_format(g, table, sizeof table);
        snprintf(line, sizeof line, "%s=%s\n", GTDATA, table);
        put(&b, "{\"capped\":%d,\"table\":", capped);
        putstr(&b, table);
        put(&b, ",\"result\":");
        change(&b, line);
        put(&b, "}");
    } else if (!strcmp(method, "POST") && !strcmp(path, "/api/unsafe")) {
        snprintf(line, sizeof line, "%s=[[40 30 20];[40 30 20];[40 30 20];[40 30 20]]\n", GTDATA);
        change(&b, line);
    } else {
        respond(fd, 404, "text/plain", "not found\n", 10);
        return;
    }
    respond(fd, 200, "application/json", b.p ? b.p : "{}", b.p ? b.n : 2);
    free(b.p);
}

int main(int argc, char **argv)
{
    int port = 8080, c;
    while ((c = getopt(argc, argv, "p:w:d:")) != -1) {
        switch (c) {
        case 'p': port = atoi(optarg); break;
        case 'w': page = optarg; break;
        case 'd': dev = optarg; break;
        default: fprintf(stderr, "usage: %s [-p port] [-w page] [-d /dev/mha]\n", argv[0]); return 1;
        }
    }
    signal(SIGPIPE, SIG_IGN);
    /* The chain starts early in the boot, before the network stack (target/early-hearing.sh): until the
     * socket can be made and bound, try again every 200 ms for up to 60 s. */
    int s = -1;
    for (int tries = 0;; ++tries) {
        s = socket(AF_INET, SOCK_STREAM, 0);
        int one = 1;
        if (s != -1)
            setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        struct sockaddr_in a = { 0 };
        a.sin_family = AF_INET;
        a.sin_port = htons((unsigned short)port);
        a.sin_addr.s_addr = htonl(INADDR_ANY);
        if (s != -1 && bind(s, (struct sockaddr *)&a, sizeof a) == 0 && listen(s, 8) == 0)
            break;
        if (tries >= 300) {
            fprintf(stderr, "hearing-panel: port %d: %s\n", port, strerror(errno));
            return 1;
        }
        if (s != -1)
            close(s);
        nanosleep(&(struct timespec){ 0, 200000000 }, NULL);
    }
    fprintf(stderr, "hearing-panel: serving %s on port %d as uid %d; every change goes through %s\n", page, port,
            (int)geteuid(), dev);
    for (;;) {
        int fd = accept(s, NULL, NULL);
        if (fd == -1)
            continue;
        struct timeval to = { 2, 0 }; /* a slow client cannot hold the panel */
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &to, sizeof to);
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &to, sizeof to);
        handle(fd);
        close(fd);
    }
}
