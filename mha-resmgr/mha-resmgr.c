/*
 * mha-resmgr - QNX resource manager that exposes a running openMHA as /dev/mha.
 *
 *   echo "mha.sine.lev=70" > /dev/mha     change a setting
 *   echo "mha.sine.lev?"   > /dev/mha     ask for a value; the reply is read back:
 *   cat /dev/mha                          last reply for this open, or the manager's status
 *
 * Every line written is checked against limit rules before it reaches openMHA. A rule caps every number in
 * a variable's value (scalar, vector or matrix), so an output gain above the fitted maximum is refused at the
 * OS interface, whoever the writer is. Lines starting with a denied prefix are refused too. Queries
 * ("name?", "name?val") always pass, so a locked setting stays readable; "?read" and "?save" never pass,
 * because ?read would load a whole configuration past the rules. If any line of a write is refused, none
 * of it is sent, and write() fails with EPERM.
 *
 * The manager talks to openMHA over openMHA's own TCP control port. It is a separate process: killing or
 * restarting it never touches the audio path.
 *
 * Usage: mha-resmgr [-p path] [-H host] [-P port] [-l var:min:max]... [-x prefix]... [-m mode] [-d]
 *   -p  pathname to register (default /dev/mha)
 *   -H  openMHA host (default 127.0.0.1), -P port (default 33337)
 *   -l  limit rule, e.g. -l mha.gain.gains:-20:20 (repeatable, up to 32)
 *   -x  denied line prefix, e.g. -x cmd=quit (repeatable, up to 32)
 *   -m  permission bits of the path in octal (default 0660)
 *   -d  stay in the foreground (default: also foreground; kept for scripts)
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later (same licence as openMHA)
 */
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/time.h>

struct mha_ocb;
#define IOFUNC_OCB_T struct mha_ocb
#include <sys/iofunc.h>
#include <sys/dispatch.h>

#define REPLY_MAX 16384
#define LINE_MAX_LEN 4096
#define MAX_RULES 32

struct mha_ocb {
    iofunc_ocb_t hdr;
    char reply[REPLY_MAX];
    size_t len;
};

struct rule { char var[256]; double min, max; };

static struct rule rules[MAX_RULES];
static int nrules;
static const char *deny[MAX_RULES];
static int ndeny;
static const char *mha_host = "127.0.0.1";
static int mha_port = 33337;
static int mha_fd = -1;
static unsigned long n_sent, n_refused, n_errors, n_reconnects;
static char last_reply[REPLY_MAX];
static size_t last_len;

/* ---------- openMHA TCP client ---------- */

static void mha_close(void)
{
    if (mha_fd >= 0)
        close(mha_fd);
    mha_fd = -1;
}

static int mha_connect(void)
{
    if (mha_fd >= 0)
        return 0;
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0)
        return -1;
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(mha_port) };
    struct timeval tv = { .tv_sec = 5 };
    int one = 1;
    inet_pton(AF_INET, mha_host, &sa.sin_addr);
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) != 0) {
        close(fd);
        return -1;
    }
    mha_fd = fd;
    ++n_reconnects;
    return 0;
}

/* Sends one command line and appends openMHA's reply (up to and including "(MHA:...)") to out.
 * Returns 1 for (MHA:success), 0 for (MHA:failure), -1 if openMHA could not be reached. */
static int mha_command(const char *line, char *out, size_t *len, size_t cap)
{
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (mha_connect() != 0)
            return -1;
        size_t n = strlen(line);
        if (write(mha_fd, line, n) != (ssize_t)n || write(mha_fd, "\n", 1) != 1) {
            mha_close();
            continue;
        }
        char buf[1024], cur[LINE_MAX_LEN];
        size_t curlen = 0;
        for (;;) {
            ssize_t r = read(mha_fd, buf, sizeof buf);
            if (r <= 0) {
                mha_close();
                break;
            }
            for (ssize_t i = 0; i < r; ++i) {
                char c = buf[i];
                if (c == '\r')
                    continue;
                if (c != '\n') {
                    if (curlen < sizeof cur - 1)
                        cur[curlen++] = c;
                    continue;
                }
                cur[curlen] = '\0';
                if (*len + curlen + 2 < cap) {
                    memcpy(out + *len, cur, curlen);
                    *len += curlen;
                    out[(*len)++] = '\n';
                    out[*len] = '\0';
                }
                if (strncmp(cur, "(MHA:", 5) == 0)
                    return strncmp(cur, "(MHA:success)", 13) == 0;
                curlen = 0;
            }
        }
    }
    return -1;
}

/* ---------- policy ---------- */

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = '\0';
    size_t i = strspn(s, " \t");
    if (i)
        memmove(s, s + i, strlen(s + i) + 1);
}

/* Returns NULL if the line may be sent, else a static message saying why not. */
static const char *check_line(const char *line)
{
    static char why[512];
    /* "name?cmd" is a parser command. Queries (name?, name?val, ?type, ...)
     * only read, so they pass even under a denied prefix: a locked setting
     * stays readable. ?read loads a configuration file into any parser node
     * and so would bypass every rule below; ?save writes files on the
     * device. Both are refused. */
    const char *qm = strchr(line, '?');
    const char *eq0 = strchr(line, '=');
    if (qm && (!eq0 || qm < eq0)) {
        if (strncmp(qm + 1, "read", 4) == 0 || strncmp(qm + 1, "save", 4) == 0) {
            snprintf(why, sizeof why, "refused: ?read and ?save are not allowed here");
            return why;
        }
        return NULL;
    }
    for (int i = 0; i < ndeny; ++i)
        if (strncmp(line, deny[i], strlen(deny[i])) == 0) {
            snprintf(why, sizeof why, "refused: lines starting with \"%s\" are not allowed here", deny[i]);
            return why;
        }
    const char *eq = strchr(line, '=');
    if (!eq)
        return NULL; /* queries ("name?") and other commands carry no value */
    char var[256];
    size_t vn = (size_t)(eq - line);
    if (vn >= sizeof var)
        vn = sizeof var - 1;
    memcpy(var, line, vn);
    var[vn] = '\0';
    trim(var);
    for (int i = 0; i < nrules; ++i) {
        if (strcmp(var, rules[i].var) != 0)
            continue;
        const char *p = eq + 1;
        int numbers = 0;
        while (*p) {
            if (strchr("0123456789+-.", *p)) {
                char *end;
                double v = strtod(p, &end);
                if (end == p) {
                    ++p;
                    continue;
                }
                ++numbers;
                if (!(v >= rules[i].min && v <= rules[i].max)) {
                    snprintf(why, sizeof why, "refused: %s = %g is outside the allowed range [%g, %g]",
                             var, v, rules[i].min, rules[i].max);
                    return why;
                }
                p = end;
            } else if (strchr(" \t[];,", *p)) {
                ++p;
            } else {
                snprintf(why, sizeof why, "refused: %s takes numbers only (limit rule)", var);
                return why;
            }
        }
        if (!numbers) {
            snprintf(why, sizeof why, "refused: %s needs a value (limit rule)", var);
            return why;
        }
    }
    return NULL;
}

static void status_text(struct mha_ocb *ocb)
{
    int n = snprintf(ocb->reply, sizeof ocb->reply,
                     "mha-resmgr: openMHA at %s:%d (%s)\n"
                     "lines sent %lu, refused %lu, openMHA errors %lu, connections %lu\n",
                     mha_host, mha_port, mha_fd >= 0 ? "connected" : "not connected",
                     n_sent, n_refused, n_errors, n_reconnects);
    for (int i = 0; i < nrules && n < (int)sizeof ocb->reply; ++i)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "limit %s [%g, %g]\n",
                      rules[i].var, rules[i].min, rules[i].max);
    for (int i = 0; i < ndeny && n < (int)sizeof ocb->reply; ++i)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "deny %s*\n", deny[i]);
    if (last_len && n < (int)sizeof ocb->reply)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "last reply:\n%s", last_reply);
    ocb->len = (size_t)n < sizeof ocb->reply ? (size_t)n : sizeof ocb->reply - 1;
}

/* Keeps the most recent reply, so `echo cmd > /dev/mha; cat /dev/mha` (two opens) shows it. */
static void remember(const struct mha_ocb *ocb)
{
    last_len = ocb->len < sizeof last_reply ? ocb->len : sizeof last_reply - 1;
    memcpy(last_reply, ocb->reply, last_len);
    last_reply[last_len] = '\0';
}

/* ---------- resource manager ---------- */

static resmgr_connect_funcs_t connect_funcs;
static resmgr_io_funcs_t io_funcs;
static iofunc_attr_t attr;

static IOFUNC_OCB_T *ocb_calloc(resmgr_context_t *ctp, IOFUNC_ATTR_T *a)
{
    (void)ctp;
    (void)a;
    struct mha_ocb *ocb = calloc(1, sizeof *ocb);
    if (ocb)
        status_text(ocb);
    return ocb;
}

static void ocb_free(IOFUNC_OCB_T *ocb)
{
    free(ocb);
}

static iofunc_funcs_t ocb_funcs = { .nfuncs = _IOFUNC_NFUNCS, .ocb_calloc = ocb_calloc, .ocb_free = ocb_free };
static iofunc_mount_t mountpoint = { .funcs = &ocb_funcs };

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_read_verify(ctp, msg, &ocb->hdr, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t off = (size_t)ocb->hdr.offset;
    size_t left = off < ocb->len ? ocb->len - off : 0;
    size_t want = _IO_READ_GET_NBYTES(msg);
    size_t n = left < want ? left : want;
    MsgReply(ctp->rcvid, (long)n, ocb->reply + off, n);
    ocb->hdr.offset += n;
    if (n)
        ocb->hdr.attr->flags |= IOFUNC_ATTR_ATIME;
    return _RESMGR_NOREPLY;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_write_verify(ctp, msg, &ocb->hdr, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    size_t nbytes = _IO_WRITE_GET_NBYTES(msg);
    if (nbytes >= LINE_MAX_LEN * 4)
        return EFBIG;
    char *text = malloc(nbytes + 1);
    if (!text)
        return ENOMEM;
    if (resmgr_msgread(ctp, text, nbytes, sizeof msg->i) != (ssize_t)nbytes) {
        free(text);
        return EFAULT;
    }
    text[nbytes] = '\0';

    /* Pass 1: check every line, so a refused line means nothing is sent. */
    ocb->len = 0;
    ocb->reply[0] = '\0';
    char *save = NULL, *copy = strdup(text);
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        trim(line);
        if (!*line || *line == '#')
            continue;
        const char *why = check_line(line);
        if (why) {
            ++n_refused;
            ocb->len = (size_t)snprintf(ocb->reply, sizeof ocb->reply, "%s\n(line: %s)\n", why, line);
            ocb->hdr.offset = 0;
            remember(ocb);
            free(copy);
            free(text);
            return EPERM;
        }
    }
    free(copy);

    /* Pass 2: send, collecting openMHA's replies for the next read() on this open. */
    int result = EOK;
    save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        trim(line);
        if (!*line || *line == '#')
            continue;
        int ok = mha_command(line, ocb->reply, &ocb->len, sizeof ocb->reply);
        if (ok < 0) {
            ++n_errors;
            ocb->len += (size_t)snprintf(ocb->reply + ocb->len, sizeof ocb->reply - ocb->len,
                                         "openMHA not reachable at %s:%d\n", mha_host, mha_port);
            result = EHOSTUNREACH;
            break;
        }
        ++n_sent;
        if (!ok) {
            ++n_errors;
            result = EINVAL;
            break;
        }
    }
    free(text);
    ocb->hdr.offset = 0;
    remember(ocb);
    if (result != EOK)
        return result;
    _IO_SET_WRITE_NBYTES(ctp, (long)nbytes);
    if (nbytes)
        ocb->hdr.attr->flags |= IOFUNC_ATTR_MTIME | IOFUNC_ATTR_CTIME;
    return EOK;
}

int main(int argc, char **argv)
{
    const char *path = "/dev/mha";
    mode_t mode = 0660;
    int c;
    while ((c = getopt(argc, argv, "p:H:P:l:x:m:d")) != -1) {
        switch (c) {
        case 'p': path = optarg; break;
        case 'H': mha_host = optarg; break;
        case 'P': mha_port = atoi(optarg); break;
        case 'm': mode = (mode_t)strtol(optarg, NULL, 8); break;
        case 'd': break;
        case 'x':
            if (ndeny < MAX_RULES)
                deny[ndeny++] = optarg;
            break;
        case 'l': {
            char *a = strchr(optarg, ':'), *b = a ? strchr(a + 1, ':') : NULL;
            if (!a || !b || nrules >= MAX_RULES || (size_t)(a - optarg) >= sizeof rules[0].var) {
                fprintf(stderr, "mha-resmgr: bad rule \"%s\" (want var:min:max)\n", optarg);
                return 1;
            }
            memcpy(rules[nrules].var, optarg, (size_t)(a - optarg));
            rules[nrules].var[a - optarg] = '\0';
            rules[nrules].min = strtod(a + 1, NULL);
            rules[nrules].max = strtod(b + 1, NULL);
            ++nrules;
            break;
        }
        default:
            fprintf(stderr, "usage: %s [-p path] [-H host] [-P port] [-l var:min:max]... [-x prefix]... [-m mode]\n",
                    argv[0]);
            return 1;
        }
    }

    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("dispatch_create");
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    iofunc_attr_init(&attr, S_IFNAM | mode, NULL, NULL);
    attr.mount = &mountpoint;

    resmgr_attr_t rattr = { .nparts_max = 1, .msg_max_size = LINE_MAX_LEN * 4 + 256 };
    if (resmgr_attach(dpp, &rattr, path, _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1) {
        perror("resmgr_attach");
        return 1;
    }
    fprintf(stderr, "mha-resmgr: %s -> openMHA %s:%d, %d limit rule(s), %d denied prefix(es)\n", path, mha_host,
            mha_port, nrules, ndeny);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        dispatch_context_t *next = dispatch_block(ctp);
        if (!next) {
            if (errno == EINTR)
                continue;
            perror("dispatch_block");
            return 1;
        }
        ctp = next;
        dispatch_handler(ctp);
    }
}
