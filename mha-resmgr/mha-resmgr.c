/*
 * mha-resmgr - QNX resource manager that exposes a running openMHA as /dev/mha.
 *
 *   echo "mha.sine.lev=70" > /dev/mha     change a setting
 *   echo "mha.sine.lev?"   > /dev/mha     ask for a value; the reply is read back:
 *   cat /dev/mha                          last reply for this open, or the manager's status
 *
 * Every line written is checked (policy.c) before it reaches openMHA, in the canonical form openMHA's parser
 * will see, and that canonical form is what is sent. A limit rule caps every number in a variable's value
 * (scalar, vector or matrix), so an output gain above the fitted maximum is refused at the OS interface,
 * whoever the writer is. With -a, every setting not covered by a limit rule or an allow prefix is
 * read-only; -x prefixes are refused in any case. Read-only queries ("name?", "name?val", ...) pass, so a
 * locked setting stays readable; every other parser command (?read, ?save, ?addsubst, ...) is refused, and
 * so is '$', which openMHA would expand after the check. If any line of a write is refused, none of it
 * is sent, and write() fails with EPERM.
 *
 * The manager talks to openMHA over openMHA's own TCP control port, authenticated with a control token
 * that only openMHA's user and root can read (-t). It is a separate process: killing or restarting it
 * never touches the audio.
 *
 * Started as root with -U, it reads the token and registers its path as root, then becomes that user
 * with no abilities beyond an ordinary user's, and setuid locked off (procmgr_ability): from then on a
 * bug in the manager cannot do more than that user can.
 *
 * Two openMHA processes can run the same chain at once, the second a hot standby for the first
 * (hearing-guard plays whichever answers): give -P twice. A write is checked once, applied as a whole to
 * the first openMHA that answers (with the undo below), then sent line for line to the other. Whenever
 * the manager connects to an openMHA, which is again after that openMHA restarted, it first replays the
 * wearer's kept settings to it, so the two never run with different settings for longer than a restart.
 *
 * Usage: mha-resmgr [-p path] [-H host] [-P port [-P port]] [-t tokenfile] [-l var:min:max]... [-a prefix]...
 *                   [-x prefix]... [-m mode] [-s statefile] [-U uid] [-d]
 *   -p  pathname to register (default /dev/mha)
 *   -H  openMHA host (default 127.0.0.1), -P port (default 33337; twice for an active and a standby openMHA)
 *   -t  file holding openMHA's control token (openMHA --token-file, patch 0007)
 *   -l  limit rule, e.g. -l mha.gain.gains:-20:20 (repeatable, up to 32)
 *   -a  allowed prefix; once any is given, settings without a limit rule or allow prefix are read-only
 *   -x  denied prefix, e.g. -x cmd=quit (repeatable, up to 32)
 *   -m  permission bits of the path in octal (default 0660)
 *   -C  check only: print the lines of a kept-settings file that the rules accept, then exit
 *   -s  keep settings: save the last accepted value of every limit-rule variable in statefile and replay
 *       them (through the rules) at start-up, so a restarted openMHA comes back with the wearer's settings
 *   -U  run as this user (and group) once the path is registered; the state file's directory must be
 *       writable by it
 *   -d  stay in the foreground (default: also foreground; kept for scripts)
 *
 * Every change written, and every write refused, goes to the QNX system log with the writer's process and
 * user (slog2, buffer set "mha-resmgr": slog2info -b mha-resmgr), refusals as warnings: an audit trail of
 * who changed the wearer's settings, or tried to. Read-only queries are not logged.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later (same licence as openMHA)
 */
#include <errno.h>
#include <signal.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/procmgr.h>
#include <sys/neutrino.h>
#include <sys/slog2.h>

#include "policy.h"

struct mha_ocb;
#define IOFUNC_OCB_T struct mha_ocb
#include <sys/iofunc.h>
#include <sys/dispatch.h>

#define REPLY_MAX 16384
#define LINE_MAX_LEN 4096
#define MAX_RULES POLICY_MAX

struct mha_ocb {
    iofunc_ocb_t hdr;
    char reply[REPLY_MAX];
    size_t len;
};

static struct policy pol;
static const char *mha_host = "127.0.0.1";
#define MAX_MHA 2
static int mha_ports[MAX_MHA] = { 33337, 0 }, n_mha;
static int mha_fds[MAX_MHA] = { -1, -1 };
static int mi; /* the openMHA that the functions below talk to */
#define mha_port mha_ports[mi]
#define mha_fd mha_fds[mi]
static int resync_on_connect; /* set once the kept settings are loaded */
static unsigned long n_mirrored, n_mirror_errors, n_resyncs;
static void resync(void);
/* Control token (-t tokenfile): openMHA started with --token-file answers only connections whose first
 * line is this token (patch 0007). The file is readable by root only, so other users' processes cannot
 * use openMHA's TCP port and have to come through /dev/mha. */
static const char *token_path;
static char token[256];
static unsigned long n_sent, n_refused, n_errors, n_reconnects;
static char last_reply[REPLY_MAX];
static size_t last_len;

/* Kept settings (-s statefile): the last accepted value of every variable that has a limit rule,
 * i.e. the settings a wearer may change (volume, program). They are saved after each accepted write
 * and replayed into openMHA when the manager starts, through the same rule checks. SLM restarts the
 * manager whenever openMHA restarts, so a crash does not lose the wearer's settings. */
static const char *state_path;
static uid_t run_uid; /* -U */
static int have_run_uid;
static char kept[MAX_RULES][LINE_MAX_LEN];
static unsigned long n_replayed, n_replay_refused;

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
    if (token[0]) {
        /* First line: the token; openMHA answers "(MHA:success)" or closes the connection. */
        char reply[256];
        size_t n = strlen(token), got = 0;
        if (write(fd, token, n) != (ssize_t)n || write(fd, "\n", 1) != 1) {
            close(fd);
            return -1;
        }
        while (got < sizeof reply - 1) {
            ssize_t r = read(fd, reply + got, 1);
            if (r <= 0 || reply[got] == '\n')
                break;
            ++got;
        }
        reply[got] = '\0';
        if (strncmp(reply, "(MHA:success)", 13) != 0) {
            fprintf(stderr, "mha-resmgr: openMHA refused the control token (%s)\n", reply);
            close(fd);
            return -1;
        }
    }
    mha_fd = fd;
    ++n_reconnects;
    if (resync_on_connect)
        resync(); /* a new connection may be a restarted openMHA: give it the wearer's settings first */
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

/* ---------- policy (policy.c) ---------- */

static void trim(char *s)
{
    size_t n = strlen(s);
    while (n && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r'))
        s[--n] = '\0';
    size_t i = strspn(s, " \t");
    if (i)
        memmove(s, s + i, strlen(s + i) + 1);
}

/* Returns NULL if the line may be sent (canon then holds the form to send, *rule the governing limit
 * rule or -1), else a static message saying why not. */
static const char *check_line(const char *line, char *canon, int *rule)
{
    static char why[512];
    return policy_check(&pol, line, canon, rule, why, sizeof why);
}

/* For a checked assignment "name=value", fills undo with "name=<openMHA's current value>", so a write
 * whose later line openMHA rejects can be put back. Returns -1 if the current value cannot be read. */
static int undo_line(const char *canon, char *undo, size_t cap)
{
    size_t nl = strcspn(canon, "=?");
    if (canon[nl] != '=' || nl + 6 >= cap)
        return -1;
    char q[POLICY_LINE_MAX + 8], out[LINE_MAX_LEN * 2];
    size_t len = 0;
    memcpy(q, canon, nl);
    memcpy(q + nl, "?val", 5);
    out[0] = '\0';
    if (mha_command(q, out, &len, sizeof out) != 1)
        return -1;
    size_t vl = strcspn(out, "\n");
    if (strncmp(out, "(MHA:", 5) == 0 || nl + 1 + vl >= cap)
        return -1;
    memcpy(undo, canon, nl);
    undo[nl] = '=';
    memcpy(undo + nl + 1, out, vl);
    undo[nl + 1 + vl] = '\0';
    return 0;
}

/* ---------- kept settings ---------- */

/* Sends every kept setting to the current openMHA (connected just now). */
static void resync(void)
{
    resync_on_connect = 0; /* mha_command() below must not start another one */
    for (int i = 0; i < pol.nrules; ++i) {
        if (!kept[i][0])
            continue;
        char out[1024];
        size_t len = 0;
        if (mha_command(kept[i], out, &len, sizeof out) != 1) {
            ++n_replay_refused;
            fprintf(stderr, "mha-resmgr: openMHA at port %d did not accept: %s\n", mha_port, kept[i]);
        }
    }
    ++n_resyncs;
    resync_on_connect = 1;
}

/* Makes the first openMHA that answers the current one. Returns -1 if none does. */
static int connect_any(void)
{
    for (mi = 0; mi < n_mha; ++mi)
        if (mha_connect() == 0)
            return 0;
    mi = 0;
    return -1;
}

/* Writes the kept settings to a temporary file and renames it over the state file, so a crash or power
 * loss leaves either the old or the new file, never a partial one. */
static void save_state(void)
{
    if (!state_path)
        return;
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s.tmp", state_path);
    FILE *f = fopen(tmp, "w");
    if (!f) {
        perror("mha-resmgr: state file");
        return;
    }
    fprintf(f, "# mha-resmgr kept settings: replayed through the rules at start-up\n");
    for (int i = 0; i < pol.nrules; ++i)
        if (kept[i][0])
            fprintf(f, "%s\n", kept[i]);
    fflush(f);
    fsync(fileno(f));
    fclose(f);
    rename(tmp, state_path);
}

/* Replays the state file into openMHA. Each line passes check_line() first, so an edited state file
 * cannot carry a value the rules refuse. Waits up to 15 s for openMHA's control port. */
static void replay_state(void)
{
    /* Wait for an openMHA's control port even without a state file, so /dev/mha appears only once
     * openMHA answers (SLM starts the manager right after openMHA). 0.1 s steps, up to 15 s. */
    for (int t = 0; t < 150 && connect_any() != 0; ++t)
        usleep(100000);
    FILE *f = state_path ? fopen(state_path, "r") : NULL;
    if (f) {
        char line[LINE_MAX_LEN];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\n")] = '\0';
            trim(line);
            if (!*line || *line == '#')
                continue;
            int r;
            char canon[POLICY_LINE_MAX];
            const char *why = check_line(line, canon, &r);
            if (why || r < 0) {
                ++n_replay_refused;
                fprintf(stderr, "mha-resmgr: not replayed: %s (%s)\n", line, why ? why : "no limit rule");
                continue;
            }
            snprintf(kept[r], sizeof kept[r], "%s", canon);
            ++n_replayed;
        }
        fclose(f);
    }
    /* Every openMHA gets the kept settings: the ones connected now at once, the others when they are. */
    for (mi = 0; mi < n_mha; ++mi) {
        if (mha_fd >= 0)
            resync();
        else
            resync_on_connect = 1, mha_connect();
    }
    mi = 0;
    resync_on_connect = 1;
    fprintf(stderr, "mha-resmgr: replayed %lu kept setting(s) into %d openMHA(s), %lu refused\n", n_replayed, n_mha,
            n_replay_refused);
}

/* -C: prints the lines of a kept-settings file that the rules accept, in canonical form, and nothing
 * else. openmha-run.sh loads the result before cmd=start, so a restarted openMHA starts with the wearer's
 * settings instead of playing at the configuration's defaults until the manager is back. */
static int check_file(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return 0; /* no kept settings yet */
    char line[LINE_MAX_LEN];
    int ok = 0, refused = 0;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = '\0';
        trim(line);
        if (!*line || *line == '#')
            continue;
        int r;
        char canon[POLICY_LINE_MAX];
        const char *why = check_line(line, canon, &r);
        if (why || r < 0) {
            ++refused;
            fprintf(stderr, "mha-resmgr -C: not loaded: %s (%s)\n", line, why ? why : "no limit rule");
            continue;
        }
        printf("%s\n", canon);
        ++ok;
    }
    fclose(f);
    fprintf(stderr, "mha-resmgr -C: %d kept setting(s) passed the rules, %d refused\n", ok, refused);
    return 0;
}

static void status_text(struct mha_ocb *ocb)
{
    int n = snprintf(ocb->reply, sizeof ocb->reply,
                     "mha-resmgr: openMHA at %s:%d (%s)\n"
                     "lines sent %lu, refused %lu, openMHA errors %lu, connections %lu\n",
                     mha_host, mha_ports[0], mha_fds[0] >= 0 ? "connected" : "not connected",
                     n_sent, n_refused, n_errors, n_reconnects);
    for (int b = 1; b < n_mha && n < (int)sizeof ocb->reply; ++b)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n,
                      "standby openMHA at %s:%d (%s): lines mirrored %lu, refused %lu, settings replays %lu\n",
                      mha_host, mha_ports[b], mha_fds[b] >= 0 ? "connected" : "not connected", n_mirrored,
                      n_mirror_errors, n_resyncs);
    for (int i = 0; i < pol.nrules && n < (int)sizeof ocb->reply; ++i)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "limit %s [%g, %g]\n",
                      pol.rules[i].var, pol.rules[i].min, pol.rules[i].max);
    for (int i = 0; i < pol.nallow && n < (int)sizeof ocb->reply; ++i)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "allow %s*\n", pol.allow[i]);
    if (pol.nallow && n < (int)sizeof ocb->reply)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "every other setting is read-only here\n");
    for (int i = 0; i < pol.ndeny && n < (int)sizeof ocb->reply; ++i)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "deny %s*\n", pol.deny[i]);
    if (state_path && n < (int)sizeof ocb->reply)
        n += snprintf(ocb->reply + n, sizeof ocb->reply - n,
                      "kept settings in %s (replayed at start %lu, refused %lu):\n",
                      state_path, n_replayed, n_replay_refused);
    for (int i = 0; state_path && i < pol.nrules && n < (int)sizeof ocb->reply; ++i)
        if (kept[i][0])
            n += snprintf(ocb->reply + n, sizeof ocb->reply - n, "  %s\n", kept[i]);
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

/* The audit trail in the system log (NULL if slogger2 is not running: then nothing is logged there). */
static slog2_buffer_t audit;

static void audit_open(void)
{
    slog2_buffer_set_config_t c = { .num_buffers = 1, .buffer_set_name = "mha-resmgr", .verbosity_level = SLOG2_INFO,
                                    .buffer_config = { { .buffer_name = "audit", .num_pages = 2 } } };
    if (slog2_register(&c, &audit, 0) != 0)
        audit = NULL;
}

/* "pid 123 (uid 1504)": who sent the message being handled */
static const char *writer_of(resmgr_context_t *ctp)
{
    static char who[48];
    struct _client_info ci;
    if (ConnectClientInfo(ctp->info.scoid, &ci, 0) == 0)
        snprintf(who, sizeof who, "pid %d (uid %d)", (int)ctp->info.pid, (int)ci.cred.euid);
    else
        snprintf(who, sizeof who, "pid %d", (int)ctp->info.pid);
    return who;
}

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
    if (!copy) {
        free(text);
        return ENOMEM;
    }
    int nlines = 0, nassign = 0;
    char first[208] = "";
    for (char *line = strtok_r(copy, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        trim(line);
        if (!*line || *line == '#')
            continue;
        ++nlines;
        if (line[strcspn(line, "=?")] == '=' && !nassign++)
            snprintf(first, sizeof first, "%s", line);
        int r;
        char canon[POLICY_LINE_MAX];
        const char *why = check_line(line, canon, &r);
        if (why) {
            ++n_refused;
            if (audit)
                slog2f(audit, 0, SLOG2_WARNING, "%s %s (line: %.200s)", writer_of(ctp), why, line);
            ocb->len = (size_t)snprintf(ocb->reply, sizeof ocb->reply, "%s\n(line: %s)\n", why, line);
            ocb->hdr.offset = 0;
            remember(ocb);
            free(copy);
            free(text);
            return EPERM;
        }
    }
    free(copy);

    /* Pass 2: send, collecting openMHA's replies for the next read() on this open. Each assignment first
     * records openMHA's current value; if openMHA rejects a later line, the earlier ones are put back,
     * so a write is applied whole or not at all. Kept settings change only when the whole write did.
     * Everything a line needs for that (its old value, a copy for the kept settings) is in hand before
     * the line is sent: a line that could not be undone is not sent. If openMHA goes away part-way, SLM
     * restarts it with this manager, which replays the kept settings, so the partial write is gone too. */
    int result = EOK, nundo = 0, nkeep = 0;
    char **undo = calloc((size_t)nlines + 1, sizeof *undo);
    char **keep = calloc((size_t)nlines + 1, sizeof *keep);
    int *keep_rule = calloc((size_t)nlines + 1, sizeof *keep_rule);
    if (!undo || !keep || !keep_rule) {
        free(undo);
        free(keep);
        free(keep_rule);
        free(text);
        return ENOMEM;
    }
    char **mirror = calloc((size_t)nlines + 1, sizeof *mirror);
    int nmirror = 0;
    if (!mirror) {
        free(undo);
        free(keep);
        free(keep_rule);
        free(text);
        return ENOMEM;
    }
    connect_any(); /* the whole write goes to the first openMHA that answers */
    int primary = mi;
    save = NULL;
    for (char *line = strtok_r(text, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        trim(line);
        if (!*line || *line == '#')
            continue;
        /* Send the canonical form that was checked, not the raw text. */
        int r;
        char canon[POLICY_LINE_MAX];
        if (check_line(line, canon, &r)) {
            result = EPERM; /* cannot happen: pass 1 checked the same text */
            break;
        }
        size_t nl = strcspn(canon, "=?");
        char *before = NULL, *kc = NULL;
        if (canon[nl] == '=' && nlines > 1) {
            char b[POLICY_LINE_MAX];
            if (undo_line(canon, b, sizeof b) != 0 || !(before = strdup(b))) {
                ++n_errors;
                ocb->len += (size_t)snprintf(ocb->reply + ocb->len, sizeof ocb->reply - ocb->len,
                                             "cannot read the current value of %.*s, so it could not be put back: "
                                             "not sent\n", (int)nl, canon);
                result = EIO;
                break;
            }
        }
        if (r >= 0 && state_path && !(kc = strdup(canon))) {
            free(before);
            result = ENOMEM;
            break;
        }
        int ok = mha_command(canon, ocb->reply, &ocb->len, sizeof ocb->reply);
        if (ok == 1 && before)
            undo[nundo++] = before;
        else
            free(before);
        if (ok < 0) {
            free(kc);
            ++n_errors;
            ocb->len += (size_t)snprintf(ocb->reply + ocb->len, sizeof ocb->reply - ocb->len,
                                         "openMHA not reachable at %s:%d\n", mha_host, mha_port);
            result = EHOSTUNREACH;
            break;
        }
        ++n_sent;
        if (!ok) {
            free(kc);
            ++n_errors;
            result = EINVAL;
            break;
        }
        if (kc) {
            keep_rule[nkeep] = r;
            keep[nkeep++] = kc;
        }
        if (canon[nl] == '=')
            mirror[nmirror++] = strdup(canon);
    }
    if (result != EOK && result != EHOSTUNREACH && nundo) {
        /* The failed line was not applied (or not sent); undo the ones before it, newest first. */
        char scratch[LINE_MAX_LEN * 2];
        int restored = 0;
        for (int i = nundo - 1; i >= 0; --i) {
            size_t sl = 0;
            if (undo[i] && mha_command(undo[i], scratch, &sl, sizeof scratch) == 1)
                ++restored;
        }
        ocb->len += (size_t)snprintf(ocb->reply + ocb->len, sizeof ocb->reply - ocb->len,
                                     "nothing applied: %d earlier setting(s) put back\n", restored);
    }
    if (result == EOK && nkeep) {
        for (int i = 0; i < nkeep; ++i)
            if (keep[i])
                snprintf(kept[keep_rule[i]], sizeof kept[keep_rule[i]], "%s", keep[i]);
        save_state();
    }
    /* The whole write was applied: send the same lines to the other openMHA(s). One that cannot be
     * reached gets the kept settings when it is connected again. */
    for (int b = 0; result == EOK && b < n_mha; ++b) {
        if (b == primary)
            continue;
        mi = b;
        for (int i = 0; i < nmirror; ++i) {
            char scratch[LINE_MAX_LEN * 2];
            size_t sl = 0;
            int ok = mirror[i] ? mha_command(mirror[i], scratch, &sl, sizeof scratch) : -1;
            if (ok < 0)
                break;
            if (ok == 1)
                ++n_mirrored;
            else {
                ++n_mirror_errors;
                ocb->len += (size_t)snprintf(ocb->reply + ocb->len, sizeof ocb->reply - ocb->len,
                                             "the standby openMHA (port %d) refused: %s\n", mha_port, mirror[i]);
            }
        }
    }
    mi = primary;
    if (audit && nassign) {
        if (result == EOK)
            slog2f(audit, 0, SLOG2_INFO, "%s changed: %s%s", writer_of(ctp), first, nassign > 1 ? " (and more)" : "");
        else
            slog2f(audit, 0, SLOG2_WARNING, "%s: not applied (%s): %s", writer_of(ctp), strerror(result), first);
    }
    for (int i = 0; i < nlines; ++i) {
        free(undo[i]);
        free(keep[i]);
        free(mirror[i]);
    }
    free(mirror);
    free(undo);
    free(keep);
    free(keep_rule);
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

/* Become uid (and gid) `uid` for good: nothing kept from root, and no way back to it. */
static int drop_root(uid_t uid)
{
    int err = procmgr_ability(0, PROCMGR_ADN_NONROOT | PROCMGR_AOP_DENY | PROCMGR_AOP_LOCK | PROCMGR_AID_SETUID,
                              PROCMGR_AID_EOL);
    if (err != EOK) {
        fprintf(stderr, "mha-resmgr: procmgr_ability: %s\n", strerror(err));
        return -1;
    }
    if (setgroups(0, NULL) != 0 || setgid((gid_t)uid) != 0 || setuid(uid) != 0) {
        fprintf(stderr, "mha-resmgr: cannot become uid %d: %s\n", (int)uid, strerror(errno));
        return -1;
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *path = "/dev/mha";
    mode_t mode = 0660;
    int c;
    const char *check_path = NULL;
    umask(022); /* the wearer's kept settings: this user writes them, no other user may */
    while ((c = getopt(argc, argv, "p:H:P:l:x:a:m:s:t:C:U:d")) != -1) {
        switch (c) {
        case 'p': path = optarg; break;
        case 'H': mha_host = optarg; break;
        case 'P':
            if (n_mha >= MAX_MHA) {
                fprintf(stderr, "mha-resmgr: at most %d openMHA ports\n", MAX_MHA);
                return 1;
            }
            mha_ports[n_mha++] = atoi(optarg);
            break;
        case 'm': mode = (mode_t)strtol(optarg, NULL, 8); break;
        case 's': state_path = optarg; break;
        case 'd': break;
        case 't': token_path = optarg; break;
        case 'U': run_uid = (uid_t)atoi(optarg); have_run_uid = 1; break;
        case 'C': check_path = optarg; break;
        case 'x':
            if (pol.ndeny >= MAX_RULES) {
                fprintf(stderr, "mha-resmgr: too many -x prefixes\n");
                return 1;
            }
            pol.deny[pol.ndeny++] = optarg;
            break;
        case 'a':
            if (pol.nallow >= MAX_RULES) {
                fprintf(stderr, "mha-resmgr: too many -a prefixes\n");
                return 1;
            }
            pol.allow[pol.nallow++] = optarg;
            break;
        case 'l':
            if (policy_add_rule(&pol, optarg) != 0) {
                fprintf(stderr, "mha-resmgr: bad rule \"%s\" (want var:min:max, min <= max)\n", optarg);
                return 1;
            }
            break;
        default:
            fprintf(stderr,
                    "usage: %s [-p path] [-H host] [-P port] [-t tokenfile] [-l var:min:max]... [-a prefix]... "
                    "[-x prefix]... [-m mode] [-s statefile]\n",
                    argv[0]);
            return 1;
        }
    }

    if (check_path)
        return check_file(check_path);
    if (n_mha == 0)
        n_mha = 1; /* the default port */
    signal(SIGPIPE, SIG_IGN); /* an openMHA that went away is a failed write, not the end of the manager */

    if (token_path) {
        FILE *f = fopen(token_path, "r");
        if (!f || !fgets(token, sizeof token, f)) {
            fprintf(stderr, "mha-resmgr: cannot read the control token from %s\n", token_path);
            return 1;
        }
        fclose(f);
        token[strcspn(token, "\r\n")] = '\0';
    }

    /* Restore the wearer's settings before /dev/mha appears: whoever waits for the path (SLM) then
     * knows openMHA is back in its kept state. */
    replay_state();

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
    if (have_run_uid && (run_uid == 0 || drop_root(run_uid) != 0)) {
        fprintf(stderr, "mha-resmgr: -U needs a user other than root\n");
        return 1;
    }
    audit_open();
    if (audit)
        slog2f(audit, 0, SLOG2_INFO, "%s: %d limit rule(s), %d allowed and %d denied prefix(es), uid %d", path,
               pol.nrules, pol.nallow, pol.ndeny, (int)geteuid());
    fprintf(stderr, "mha-resmgr: %s -> openMHA %s:%d%s, %d limit rule(s), %d allowed and %d denied prefix(es)%s, "
            "uid %d\n", path, mha_host, mha_ports[0], n_mha > 1 ? " and a standby" : "", pol.nrules, pol.nallow, pol.ndeny,
            token[0] ? ", control token" : "", (int)geteuid());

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
