/*
 * hearing-guard - owns the sound device and keeps the wearer hearing, whatever openMHA does.
 *
 * openMHA (its MHAIOqnxmsg IO library) gets each input block from this process and sends back the
 * processed block, over QNX message passing (guard_msg.h). Up to two openMHA processes may be clients
 * at once, both processing every block (hot standby): one is "active" and is played, the other is the
 * standby. For every block the guard plays:
 *   - the active openMHA's output, if it arrived before the deadline;
 *   - else the standby's output for the same block, if that arrived in time (and the standby becomes
 *     the active one), so a crash or hang of one openMHA costs no processing at all;
 *   - otherwise the input itself at a fixed gain (the fallback), in that same block.
 * When both answered, the guard compares the two outputs sample by sample: it reports how long a
 * restarted openMHA takes to match the running one, and any later disagreement between them.
 * Either way the block is limited to the output ceiling here, in a process openMHA cannot configure.
 * If openMHA stops answering for longer than the watchdog time, the guard asks the kernel why
 * (guard_watch.h): a stopped, blocked or livelocked openMHA is killed and SLM starts a new one; an
 * openMHA that is only starved of CPU by higher-priority work is left alone, since a new one would
 * starve too. A crash of openMHA therefore costs no silence: the wearer hears unprocessed, limited
 * sound until the restarted openMHA delivers its first block.
 *
 * The channel has a fixed priority (_NTO_CHF_FIXED_PRIORITY): a message from openMHA does not lower
 * the guard's thread to openMHA's priority. Only a client with the configured user ID (-u) is served.
 *
 * Started as root with -U, the guard becomes that user before it does anything else, keeping two
 * abilities, locked (procmgr_ability): reading another user's thread state from /proc
 * (PROCMGR_AID_XPROCESS_QUERY) and sending another user SIGKILL and no other signal
 * (PROCMGR_AID_SIGNAL, subrange SIGKILL..SIGKILL). Everything else it does (SCHED_FIFO below 64, its
 * channel and name, the sound device) any user may do. openMHA's user cannot signal the guard.
 *
 * The audio thread (SCHED_FIFO, -p) does no file I/O: log lines, the status and the per-block level
 * record go through lock-free buffers to a second thread at normal priority, which writes them.
 *
 * Usage: hearing-guard [-n name] [-c ceiling] [-g fallback gain maximum dB] [-d deadline ms] [-w watchdog ms]
 *                      [-u client uid] [-p priority] [-s status file] [-l log file] [-D device]
 *                      [-t tone[:dB] | click[:dB]] [-r level record file] [-U run as uid]
 *                      [-k threshold dB[:ratio]]
 *   -k compresses the fallback (guard_dsp.h: 5 ms attack, 100 ms release, default ratio 3), so a fault
 *      does not also take the protection from loud sounds away; off by default.
 *   -t replaces the microphone with a test signal (guard_dsp.h), to check the output for gaps and to
 *      measure the delay when the real input is silent; -t file:PATH plays a raw 48 kHz stereo 16-bit
 *      file (loaded at start, looped) in place of the microphone; -r writes one line per block: time,
 *      block, what was played, input and output level.
 *   -a UID accepts safety alerts (guard_msg.h GUARD_MSG_ALERT) from that user only: the guard plays a
 *      chime itself (guard_dsp.h), mixed into whatever block it plays, before the output ceiling, so the
 *      alert sounds whether openMHA is processing, hung or gone. openMHA's user can never send one.
 *   -o PATH records every block played, as it was sent to io-snd (time, block, source, samples; see
 *      host/listen.py), so what the wearer heard can be listened to afterwards.
 * Every input block is also copied, as mono, into the shared memory object /hearing-input (mode 0644,
 * ../scene/scene_ring.h), which hearing-scene maps read-only to classify the acoustic scene. The guard
 * never waits for a reader; the cost is one 3 KB copy per block.
 * Defaults: hearing-guard, 0.2, 0 dB, 12 ms, 500 ms, 0, SCHED_FIFO 53, none, none, "default", none, none,
 *           stay as started.
 * What it sees goes three ways: a status file every 500 ms (counters, timing, and the CPU use of the guard
 * and of each openMHA, read from the kernel), a log file, and the QNX system log (slog2, buffer set
 * "hearing-guard": slog2info -b hearing-guard), each line at a severity: refusals, fallbacks and kills are
 * warnings, sound-device failures errors.
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -I../codelab/src -o hearing-guard hearing-guard.c -lasound -lm -lslog2
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"
#include "guard_dsp.h"
#include "guard_msg.h"
#include "guard_watch.h"
#include "guard_priv.h"
#include "../scene/scene_ring.h"

#include <devctl.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/procmgr.h>
#include <sys/slog2.h>
#include <sys/states.h>
#include <unistd.h>

#define N (LAB_PERIOD * LAB_CHANNELS)
#define BLOCK_MS (1000.0 * LAB_PERIOD / LAB_RATE)

static const char *name = "hearing-guard", *status_path, *log_path, *record_path, *dev = "default";
static float ceiling = 0.2f, fb_gain_db = 0.0f;
static double deadline_ms = 12.0, watchdog_ms = 500.0;
static uid_t client_uid = 0, run_uid = (uid_t)-1, alert_uid = (uid_t)-1;
static struct guard_chime chime; /* -a: a safety alert being played */
static float chime_note[LAB_PERIOD]; /* the chime's own samples in the block being played */
#define CHIME_DB -20.0f          /* the chime's peak, under any ceiling the guard accepts above 0.1 */
static int prio = 53;
static struct guard_test test;
static const char *file_path, *out_path;
static float *file_in; /* -t file: the whole file, interleaved samples */
static long file_len, file_pos;
static struct guard_comp comp; /* -k: the fallback's compressor */
static struct guard_match match; /* the wearer's loudness while openMHA plays (guard_dsp.h) */
static float comp_thr_db = -20.0f, comp_ratio = 1.0f;

static int chid;
static struct scene_ring *ring; /* /hearing-input, for hearing-scene; NULL if it could not be made */

/* Created after root is dropped, so it belongs to the guard's user: others may only map it read-only. */
static void ring_open(void)
{
    int fd = shm_open(SCENE_RING_NAME, O_RDWR | O_CREAT, 0644);
    struct stat sb;
    if (fd != -1 && (fstat(fd, &sb) != 0 || sb.st_uid != geteuid())) {
        /* Another user made it first: it could write what hearing-scene reads. Not used. */
        fprintf(stderr, "hearing-guard: %s belongs to uid %d, not this guard: not used\n", SCENE_RING_NAME,
                (int)sb.st_uid);
        close(fd);
        return;
    }
    if (fd == -1 || fchmod(fd, 0644) != 0 || ftruncate(fd, sizeof *ring) != 0) {
        fprintf(stderr, "hearing-guard: no %s for hearing-scene: %s\n", SCENE_RING_NAME, strerror(errno));
        if (fd != -1)
            close(fd);
        return;
    }
    void *p = mmap(NULL, sizeof *ring, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED) {
        fprintf(stderr, "hearing-guard: cannot map %s: %s\n", SCENE_RING_NAME, strerror(errno));
        return;
    }
    ring = p;
    /* An object kept from a guard that crashed is reused: seq carries on, so a reader just continues. */
    ring->frames = SCENE_RING_FRAMES;
    ring->slots = SCENE_RING_SLOTS;
    ring->rate = LAB_RATE;
    ring->magic = SCENE_RING_MAGIC;
}

static void ring_put(const float *x)
{
    if (!ring)
        return;
    uint64_t k = atomic_load_explicit(&ring->seq, memory_order_relaxed);
    float *b = ring->block[k % SCENE_RING_SLOTS];
    for (int i = 0; i < LAB_PERIOD; ++i)
        b[i] = 0.5f * (x[i * LAB_CHANNELS] + x[i * LAB_CHANNELS + LAB_CHANNELS - 1]);
    atomic_store_explicit(&ring->seq, k + 1, memory_order_release);
}
/* A new client's first output blocks are mostly silence (its filterbank fills; openMHA's delay is 21 ms at
 * 16 ms blocks), so the guard does not play them. */
#define WARMUP_BLOCKS 2
#define TIMING_EVERY 8 /* blocks between measurements of the capture and playback queues */
/* Two outputs "match" when no sample differs by more than this (-80 dB re full scale). */
#define MATCH_TOL 1e-4f
#define MAXC 2 /* openMHA processes served at once: the active one and a hot standby */
struct client {
    int scoid;          /* 0: free slot */
    pid_t pid;
    int tid;
    int ctl;            /* /proc/<pid>/ctl, for the watchdog */
    int pending;        /* rcvid, reply-blocked until it is given an input block */
    int awaiting;       /* holds input block await_seq and its output is due */
    uint32_t await_seq;
    int got;            /* its output for the current block arrived in time */
    int warmup;
    double replied_at;  /* when it was last given an input block (0: not waiting for it) */
    double watch_at;    /* when the watchdog last looked at its thread */
    uint64_t watch_cpu; /* its thread's CPU time then */
    uint64_t cpu_ns;    /* its process's CPU time at the last CPU sample (0: none yet) */
    float cpu_pct;      /* its CPU use over the last half second, % of one CPU (-1: not known) */
    int starved_said;
    long since;         /* block at which it connected */
    int matched;        /* its output has matched the other client's since it connected */
    float out[N];
};
static struct client cl[MAXC];
static int active; /* the slot that is played when it answers in time */
/* The last block played from openMHA, kept so that the other client's answer to it can be compared
 * even when it comes after the block was played. */
static float played_out[N];
static uint32_t played_seq;
static int played_slot = -1;
static void compare(const float *x, const float *y, struct client *cx, struct client *cy);

static union {
    uint16_t type;
    struct _pulse pulse;
    struct {
        struct guard_hdr h;
        float data[N];
    } m;
} rx;

static float in_f[N], out_f[N];
static int16_t s16_in[N], s16_out[N];

/* Everything the status file shows. The audio thread owns `st`; it publishes a copy each block through a
 * sequence lock, and the writer thread reads the copy without ever blocking the audio thread. */
struct stats {
    long blocks, processed, fallback, late, clamped, kills, starved, dev_restarts, clients, silent, log_lost;
    int processing; /* mode of the last block: 1 openMHA's output, 0 fallback */
    pid_t client_pid;
    long fb_blocks; /* blocks in the current (or last) fallback episode */
    double last_fb_ms, longest_fb_ms;
    long timed;     /* blocks in the averages below */
    double backlog_ms, answer_ms, queue_ms; /* sums: capture backlog, read-to-write time, playback queue */
    long delays;    /* click delays measured through openMHA */
    double delay_ms, delay_min_ms, delay_max_ms;
    int connected;            /* openMHA clients connected now (0-2) */
    pid_t standby_pid;        /* the other client, 0 if none */
    long covered;             /* blocks the active client missed and the standby's output was played */
    long switches;            /* times the standby became the active client */
    long compared, matching;  /* blocks both answered in time; of those, outputs matching sample for sample */
    long mismatch_episodes;   /* times two matched clients stopped matching */
    double max_diff_db;       /* largest sample difference seen between matched clients, dB re full scale */
    double last_match_ms;     /* how long the last new client took to match the running one */
    float fb_gain_now_db;     /* the fallback gain now: matched to the wearer's loudness, at most -g */
    long broken;              /* blocks from openMHA not played: NaN, infinity or beyond full scale */
    long alerts, alerts_refused; /* safety alerts accepted, and refused (wrong user or malformed) */
    long alert_blocks, alert_fallback_blocks; /* blocks played with the chime in them; of those, in the fallback */
    long alert_blocks_replayed; /* blocks with the chime that the device did not take: the chime was put back */
    /* The latest alert, as played: the least clearance of its notes over the rest of a block (dB, blocks
     * with at least half a block of note), the largest sample played under a note, and blocks measured */
    float last_alert_clear_db, last_alert_peak;
    long last_alert_clear_blocks;
    float last_alert_rest_db; /* the loudest block (RMS, dB re full scale) the latest alert was mixed into */
    double first_block_s, first_processed_s; /* CLOCK_MONOTONIC (on QNX: since the kernel started) at this
                                              * guard's first block played, and first openMHA block played */
    float cpu_guard_pct, cpu_active_pct, cpu_standby_pct; /* CPU use over the last half second, % of one CPU
                                                           * (-1: not known, or no such openMHA) */
};
static struct stats st, pub;
static atomic_uint pub_seq;

static void publish(void)
{
    unsigned s = atomic_load_explicit(&pub_seq, memory_order_relaxed);
    atomic_store_explicit(&pub_seq, s + 1, memory_order_relaxed);
    atomic_thread_fence(memory_order_release);
    memcpy(&pub, &st, sizeof pub);
    atomic_store_explicit(&pub_seq, s + 2, memory_order_release);
}

static void snapshot(struct stats *out)
{
    for (;;) {
        unsigned a = atomic_load_explicit(&pub_seq, memory_order_acquire);
        if (a & 1)
            continue;
        memcpy(out, &pub, sizeof *out);
        atomic_thread_fence(memory_order_acquire);
        if (atomic_load_explicit(&pub_seq, memory_order_relaxed) == a)
            return;
    }
}

/* Single-producer (audio thread), single-consumer (writer thread) rings. */
#define LOG_SLOTS 128
static struct {
    struct timespec t;
    unsigned char sev; /* slog2 severity */
    char text[232];
} logq[LOG_SLOTS];
static atomic_uint log_head, log_tail;

#define LEVEL_SLOTS 4096 /* 65 s of blocks */
static struct {
    double t;
    long block;
    int mode; /* 'P' openMHA's output, 'F' fallback */
    float in_db, out_db;
} levq[LEVEL_SLOTS];
static atomic_uint lev_head, lev_tail;
static atomic_int status_now; /* ask the writer for a status file at once (mode changes) */

/* -o: every block played, for the writer thread to append to the file. mode: 'P' the active openMHA's
 * output, 'S' the standby's (the active one missed the block), 'F' the guard's fallback. */
#define OUT_SLOTS 256 /* 4 s of blocks */
struct out_block {
    double t;      /* wall-clock time (CLOCK_REALTIME) the block was written to io-snd */
    int64_t block;
    char mode;
    char pad[7];
    int16_t pcm[N];
};
static struct out_block outq[OUT_SLOTS];
static atomic_uint out_head, out_tail;

static void record_out(char mode, const int16_t *pcm)
{
    if (!out_path)
        return;
    unsigned h = atomic_load_explicit(&out_head, memory_order_relaxed);
    if (h - atomic_load_explicit(&out_tail, memory_order_acquire) >= OUT_SLOTS)
        return;
    struct out_block *o = &outq[h % OUT_SLOTS];
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    o->t = (double)rt.tv_sec + (double)rt.tv_nsec / 1e9;
    o->block = st.blocks;
    o->mode = mode;
    memcpy(o->pcm, pcm, sizeof o->pcm);
    atomic_store_explicit(&out_head, h + 1, memory_order_release);
}

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Queues a log line; never blocks. A full queue drops the line and counts it. The writer thread puts it
 * in the log file and in the system log (slog2, read with slog2info) at the given severity. */
static void vsay(unsigned char sev, const char *fmt, va_list ap)
{
    unsigned h = atomic_load_explicit(&log_head, memory_order_relaxed);
    if (h - atomic_load_explicit(&log_tail, memory_order_acquire) >= LOG_SLOTS) {
        ++st.log_lost;
        return;
    }
    unsigned i = h % LOG_SLOTS;
    clock_gettime(CLOCK_REALTIME, &logq[i].t);
    logq[i].sev = sev;
    vsnprintf(logq[i].text, sizeof logq[i].text, fmt, ap);
    atomic_store_explicit(&log_head, h + 1, memory_order_release);
}
#define SAY_AT(fn, sev)                 \
    static void fn(const char *fmt, ...) \
    {                                    \
        va_list ap;                      \
        va_start(ap, fmt);               \
        vsay(sev, fmt, ap);              \
        va_end(ap);                      \
    }
SAY_AT(say, SLOG2_INFO)       /* what happened */
SAY_AT(notice, SLOG2_NOTICE)  /* the guard covered for something: standby played, starved openMHA waited for */
SAY_AT(warn, SLOG2_WARNING)   /* something was refused or stopped, or the wearer heard the fallback */
SAY_AT(fault, SLOG2_ERROR)    /* the sound device failed */

static void record_level(int mode, float in_db, float out_db)
{
    if (!record_path)
        return;
    struct timespec rt; /* wall-clock time, so test scripts can mark their faults on the same axis */
    clock_gettime(CLOCK_REALTIME, &rt);
    double t = (double)rt.tv_sec + (double)rt.tv_nsec / 1e9;
    unsigned h = atomic_load_explicit(&lev_head, memory_order_relaxed);
    if (h - atomic_load_explicit(&lev_tail, memory_order_acquire) >= LEVEL_SLOTS)
        return;
    unsigned i = h % LEVEL_SLOTS;
    levq[i].t = t;
    levq[i].block = st.blocks;
    levq[i].mode = mode;
    levq[i].in_db = in_db;
    levq[i].out_db = out_db;
    atomic_store_explicit(&lev_head, h + 1, memory_order_release);
}

/* Written to a temporary file and renamed, so a reader never sees half a file. Writer thread only. */
static void write_status(const struct stats *s)
{
    if (!status_path)
        return;
    char tmp[PATH_MAX];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", status_path) >= (int)sizeof tmp)
        return;
    /* Not through a symbolic link someone left in /tmp, and never writable by another user: the panel
     * and the tests believe what this file says. */
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0644);
    FILE *f = fd == -1 ? NULL : fdopen(fd, "w");
    if (!f) {
        if (fd != -1)
            close(fd);
        return;
    }
    fchmod(fd, 0644);
    double n = s->timed > 0 ? (double)s->timed : 1;
    double delay = s->delays ? s->delay_ms : 0;
    fprintf(f,
            "mode %s\nclient_pid %d\nblocks %ld\nprocessed %ld\nfallback %ld\nlate %ld\nclamped_samples %ld\n"
            "watchdog_kills %ld\nstarved_waits %ld\ndevice_restarts %ld\nclients %ld\nsilent_blocks %ld\n"
            "log_lines_lost %ld\nlast_fallback_ms %.0f\nlongest_fallback_ms %.0f\nceiling %g\n"
            "fallback_gain_db %.1f\nfallback_compression %.0f:%.1f\ndeadline_ms %.1f\nwatchdog_ms %.0f\n"
            "block_ms %.1f\ntest_signal %s\n"
            "capture_backlog_ms %.1f\nanswer_ms %.1f\nplayback_queue_ms %.1f\nopenmha_delay_ms %.1f\n"
            "openmha_delay_range_ms %.1f-%.1f\ndelay_measurements %ld\nend_to_end_ms %.1f\n"
            "openmha_connected %d\nstandby_pid %d\ncovered_by_standby %ld\nswitches %ld\n"
            "compared_blocks %ld\nmatching_blocks %ld\nmismatch_episodes %ld\nmax_diff_db %.1f\n"
            "last_match_ms %.0f\nfallback_gain_max_db %.1f\nbroken_blocks %ld\n"
            "alerts %ld\nalerts_refused %ld\nalert_blocks %ld\nalert_fallback_blocks %ld\nalert_blocks_replayed %ld\n"
            "last_alert_clear_db %.1f\nlast_alert_peak_db %.1f\nlast_alert_clear_blocks %ld\nlast_alert_rest_db %.1f\n"
            "first_block_s %.3f\nfirst_processed_s %.3f\n"
            "cpu_guard_pct %.1f\ncpu_openmha_pct %.1f\ncpu_standby_pct %.1f\n",
            s->processing ? "processing" : "fallback", (int)s->client_pid, s->blocks, s->processed, s->fallback,
            s->late, s->clamped, s->kills, s->starved, s->dev_restarts, s->clients, s->silent, s->log_lost,
            s->last_fb_ms, s->longest_fb_ms, (double)ceiling, (double)s->fb_gain_now_db,
            (double)comp_thr_db, (double)comp_ratio, deadline_ms, watchdog_ms,
            BLOCK_MS, file_in ? "file" : test.kind == GUARD_TEST_TONE ? "tone" : test.kind == GUARD_TEST_CLICK ? "click" : "none",
            s->backlog_ms / n, s->answer_ms / n, s->queue_ms / n, delay, s->delays ? s->delay_min_ms : 0,
            s->delays ? s->delay_max_ms : 0, s->delays,
            s->backlog_ms / n + s->answer_ms / n + s->queue_ms / n + delay, s->connected, (int)s->standby_pid,
            s->covered, s->switches, s->compared, s->matching, s->mismatch_episodes, s->max_diff_db,
            s->last_match_ms, (double)fb_gain_db, s->broken, s->alerts, s->alerts_refused, s->alert_blocks,
            s->alert_fallback_blocks, s->alert_blocks_replayed, (double)s->last_alert_clear_db,
            s->last_alert_peak > 0.0f ? 20.0 * log10((double)s->last_alert_peak) : -99.0, s->last_alert_clear_blocks,
            (double)s->last_alert_rest_db, s->first_block_s, s->first_processed_s, (double)s->cpu_guard_pct,
            (double)s->cpu_active_pct, (double)s->cpu_standby_pct);
    fclose(f);
    rename(tmp, status_path);
}

/* The writer thread: log lines to stderr and the log file, the level record, and the status file
 * every 500 ms (at once after a change of mode). Runs at normal priority. */
static void *writer(void *arg)
{
    (void)arg;
    int log_fd = log_path ? open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644) : -1;
    FILE *rec = record_path ? fopen(record_path, "a") : NULL; /* a restarted guard adds to the record */
    FILE *outf = out_path ? fopen(out_path, "ab") : NULL;
    if (rec && ftell(rec) == 0)
        fprintf(rec, "# time_s block played(P=openMHA,F=fallback) input_dBFS output_dBFS\n");
    /* The system log: one buffer set named after the guard, 4 pages. If slogger2 is not there, the guard
     * carries on with its own log file. */
    slog2_buffer_set_config_t slc = { .num_buffers = 1, .buffer_set_name = name, .verbosity_level = SLOG2_INFO,
                                      .buffer_config = { { .buffer_name = "events", .num_pages = 4 } } };
    slog2_buffer_t slb = NULL;
    if (slog2_register(&slc, &slb, 0) != 0)
        slb = NULL;
    const struct timespec tick = { 0, 20000000 };
    double next_status = 0;
    struct stats s;
    for (;;) {
        unsigned t = atomic_load_explicit(&log_tail, memory_order_relaxed);
        while (t != atomic_load_explicit(&log_head, memory_order_acquire)) {
            unsigned i = t % LOG_SLOTS;
            struct tm tm;
            char line[300];
            localtime_r(&logq[i].t.tv_sec, &tm);
            int n = snprintf(line, sizeof line, "%02d:%02d:%02d.%03ld hearing-guard: %s\n", tm.tm_hour, tm.tm_min,
                             tm.tm_sec, logq[i].t.tv_nsec / 1000000, logq[i].text);
            const unsigned char sev = logq[i].sev;
            char msg[sizeof logq[0].text];
            memcpy(msg, logq[i].text, sizeof msg);
            atomic_store_explicit(&log_tail, ++t, memory_order_release); /* the slot is the audio thread's again */
            if (n > (int)sizeof line - 1)
                n = (int)sizeof line - 1;
            fputs(line, stderr);
            if (slb)
                slog2c(slb, 0, sev, msg);
            if (log_fd >= 0) {
                ssize_t w = write(log_fd, line, (size_t)n);
                (void)w;
            }
        }
        if (rec) {
            unsigned r = atomic_load_explicit(&lev_tail, memory_order_relaxed);
            while (r != atomic_load_explicit(&lev_head, memory_order_acquire)) {
                unsigned i = r % LEVEL_SLOTS;
                fprintf(rec, "%.4f %ld %c %.1f %.1f\n", levq[i].t, levq[i].block, levq[i].mode,
                        (double)levq[i].in_db, (double)levq[i].out_db);
                atomic_store_explicit(&lev_tail, ++r, memory_order_release);
            }
            fflush(rec);
        }
        if (outf) {
            unsigned r = atomic_load_explicit(&out_tail, memory_order_relaxed);
            while (r != atomic_load_explicit(&out_head, memory_order_acquire)) {
                size_t w = fwrite(&outq[r % OUT_SLOTS], sizeof outq[0], 1, outf);
                (void)w;
                atomic_store_explicit(&out_tail, ++r, memory_order_release);
            }
            fflush(outf);
        }
        double t_now = now();
        if (atomic_exchange(&status_now, 0) || t_now >= next_status) {
            snapshot(&s);
            write_status(&s);
            next_status = t_now + 0.5;
        }
        nanosleep(&tick, NULL);
    }
    return NULL;
}

static int slot_of(int scoid)
{
    for (int i = 0; i < MAXC; ++i)
        if (scoid && cl[i].scoid == scoid)
            return i;
    return -1;
}

static int other(int i)
{
    return (i + 1) % MAXC;
}

static void count_clients(void)
{
    int n = 0;
    for (int i = 0; i < MAXC; ++i)
        n += cl[i].scoid != 0;
    st.connected = n;
    st.client_pid = cl[active].scoid ? cl[active].pid : 0;
    st.standby_pid = cl[other(active)].scoid ? cl[other(active)].pid : 0;
}

static void drop_client(int i, const char *why)
{
    struct client *c = &cl[i];
    if (!c->scoid)
        return;
    say("openMHA (pid %d) %s", (int)c->pid, why);
    if (c->ctl != -1)
        close(c->ctl);
    memset(c, 0, sizeof *c);
    c->ctl = -1;
    if (i == active && cl[other(i)].scoid)
        active = other(i); /* the standby is the active one from now on */
    count_clients();
}

/* A new message from a client while an older one still waits for its reply: let the older one go
 * (EBUSY) rather than leave its sender reply-blocked for ever. */
static void set_pending(struct client *c, int rcvid)
{
    if (c->pending && c->pending != rcvid)
        MsgError(c->pending, EBUSY);
    c->pending = rcvid;
}

/* Handles one message or pulse. Returns 1 if it was an output block the guard is waiting for. */
static int handle(int rcvid, const struct _msg_info *info)
{
    if (rcvid == 0) {
        if (rx.pulse.code == _PULSE_CODE_DISCONNECT) {
            int i = slot_of(rx.pulse.scoid);
            if (i >= 0)
                drop_client(i, "disconnected");
            ConnectDetach(rx.pulse.scoid);
        } else if (rx.pulse.code == _PULSE_CODE_UNBLOCK) {
            /* A client reply-blocked on us got a signal (or is being killed): let it go. */
            for (int i = 0; i < MAXC; ++i)
                if (cl[i].pending && rx.pulse.value.sival_int == cl[i].pending)
                    cl[i].pending = 0;
            MsgError(rx.pulse.value.sival_int, EINTR);
        }
        return 0;
    }
    if (rx.type == _IO_CONNECT) { /* name_open(): only openMHA's user and the alert user get a connection */
        struct _client_info ci;
        if (ConnectClientInfo(info->scoid, &ci, 0) == -1 ||
            (ci.cred.euid != client_uid && (alert_uid == (uid_t)-1 || ci.cred.euid != alert_uid))) {
            MsgError(rcvid, EPERM);
            return 0;
        }
        MsgReply(rcvid, EOK, NULL, 0);
        return 0;
    }
    if ((rx.type >= _IO_BASE && rx.type <= _IO_MAX) || info->msglen < (ssize_t)sizeof(struct guard_hdr) ||
        rx.m.h.magic != GUARD_MAGIC) {
        MsgError(rcvid, ENOSYS);
        return 0;
    }
    if (rx.type == GUARD_MSG_ALERT) {
        struct _client_info ci;
        if (alert_uid == (uid_t)-1 || ConnectClientInfo(info->scoid, &ci, 0) == -1 || ci.cred.euid != alert_uid) {
            ++st.alerts_refused;
            warn("refused an alert (pid %d): only user %d may sound one", (int)info->pid, (int)alert_uid);
            MsgError(rcvid, EPERM);
            return 0;
        }
        if (guard_chime_start(&chime, (int)rx.m.h.frames, CHIME_DB, LAB_RATE) != 0) {
            ++st.alerts_refused;
            MsgError(rcvid, EINVAL);
            return 0;
        }
        ++st.alerts;
        st.last_alert_clear_db = 99.0f;
        st.last_alert_peak = 0.0f;
        st.last_alert_clear_blocks = 0;
        st.last_alert_rest_db = -99.0f;
        MsgReply(rcvid, EOK, NULL, 0);
        notice("alert from pid %d: chime x%u, while %s", (int)info->pid, rx.m.h.frames,
            st.processing ? "openMHA is played" : "the fallback is played");
        return 0;
    }
    if (rx.type == GUARD_MSG_HELLO) {
        struct _client_info ci;
        if (ConnectClientInfo(info->scoid, &ci, 0) == -1 || ci.cred.euid != client_uid) {
            warn("refused a client (pid %d): only user %d may feed the speaker", (int)info->pid, (int)client_uid);
            MsgError(rcvid, EPERM);
            return 0;
        }
        if (rx.m.h.channels != LAB_CHANNELS || rx.m.h.frames != LAB_PERIOD) {
            warn("refused a client (pid %d): %u channels of %u frames, need %d of %d", (int)info->pid,
                rx.m.h.channels, rx.m.h.frames, LAB_CHANNELS, LAB_PERIOD);
            MsgError(rcvid, EINVAL);
            return 0;
        }
        int i = slot_of(info->scoid);
        if (i < 0) {
            for (int j = 0; j < MAXC && i < 0; ++j)
                if (!cl[j].scoid)
                    i = j;
            if (i < 0) {
                MsgError(rcvid, EBUSY); /* two are served already */
                return 0;
            }
            struct client *c = &cl[i];
            char path[64];
            snprintf(path, sizeof path, "/proc/%d/ctl", (int)info->pid);
            c->ctl = open(path, O_RDONLY);
            c->scoid = info->scoid;
            c->pid = info->pid;
            c->tid = info->tid;
            c->warmup = WARMUP_BLOCKS;
            c->since = st.blocks;
            c->matched = 0;
            c->cpu_ns = 0;
            c->cpu_pct = -1;
            ++st.clients;
            if (!cl[active].scoid)
                active = i;
            count_clients();
            say("openMHA connected (pid %d, thread %d) as the %s", (int)info->pid, (int)info->tid,
                i == active ? "active one" : "standby");
        }
        cl[i].tid = info->tid;
        set_pending(&cl[i], rcvid);
        cl[i].awaiting = 0;
        return 0;
    }
    if (rx.type == GUARD_MSG_BLOCK) {
        int i = slot_of(info->scoid);
        if (i < 0) {
            MsgError(rcvid, EPERM);
            return 0;
        }
        struct client *c = &cl[i];
        if (info->srcmsglen != (ssize_t)sizeof rx.m || info->msglen != (ssize_t)sizeof rx.m ||
            rx.m.h.channels != LAB_CHANNELS || rx.m.h.frames != LAB_PERIOD) {
            MsgError(rcvid, EINVAL);
            drop_client(i, "sent a malformed block");
            return 0;
        }
        set_pending(c, rcvid);
        c->replied_at = 0;
        c->starved_said = 0;
        if (c->awaiting && rx.m.h.seq == c->await_seq) {
            c->awaiting = 0;
            if (guard_block_broken(rx.m.data, LAB_PERIOD * LAB_CHANNELS)) {
                /* Not played: the other openMHA's block or the fallback is (guard_dsp.h). */
                if (st.broken++ % 64 == 0)
                    warn("openMHA pid %d sent a broken block (NaN, infinity or beyond full scale): not played "
                        "(%ld so far)", (int)c->pid, st.broken);
                return 1;
            }
            memcpy(c->out, rx.m.data, sizeof c->out);
            c->got = 1;
            return 1;
        }
        if (i == active)
            ++st.late; /* too late for its block, which was already played from something else */
        else if (played_slot >= 0 && played_slot != i && rx.m.h.seq == played_seq && !c->warmup &&
                 cl[played_slot].scoid)
            compare(played_out, rx.m.data, &cl[played_slot], c); /* the standby's answer, after the fact */
        return 0;
    }
    MsgError(rcvid, ENOSYS);
    return 0;
}

/* The block's wait is over when the active client answered, or no client still owes an answer. */
static int block_done(void)
{
    if (cl[active].got)
        return 1;
    for (int i = 0; i < MAXC; ++i)
        if (cl[i].awaiting)
            return 0;
    return 1;
}

/* Receives until the block's wait is over (block_done) or timeout_ms passes; 0 handles what is queued,
 * but at most POLL_MAX messages, so a sender that keeps the queue full cannot hold the audio thread: a
 * wait ends at its deadline, a poll after POLL_MAX messages, and the block is played either way. */
#define POLL_MAX 16
static void receive(double timeout_ms)
{
    int waiting = timeout_ms > 0, polled = 0;
    double end = now() + timeout_ms / 1000.0;
    for (;;) {
        if (waiting && block_done())
            return;
        if (!waiting && polled++ >= POLL_MAX)
            return;
        double left = end - now();
        uint64_t ns = left > 0 ? (uint64_t)(left * 1e9) : 0;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &ns, NULL);
        struct _msg_info info;
        int rcvid = MsgReceive(chid, &rx, sizeof rx, &info);
        if (rcvid == -1) {
            if (errno == EINTR)
                continue;
            return; /* ETIMEDOUT */
        }
        handle(rcvid, &info);
    }
}

static void give_input(struct client *c)
{
    struct guard_hdr h = { GUARD_MSG_BLOCK, LAB_CHANNELS, LAB_PERIOD, (uint32_t)st.blocks, GUARD_MAGIC };
    iov_t iov[2];
    SETIOV(&iov[0], &h, sizeof h);
    SETIOV(&iov[1], in_f, sizeof in_f);
    int rcvid = c->pending;
    c->pending = 0;
    if (MsgReplyv(rcvid, EOK, iov, 2) == -1)
        return; /* the client is gone; its disconnect pulse follows */
    c->awaiting = 1;
    c->await_seq = (uint32_t)st.blocks;
    c->replied_at = now();
    c->watch_at = 0;
}

/* Both clients answered this block: compare their outputs. A new client "matches" once no sample
 * differs by more than MATCH_TOL; after that, a block that does not match starts a mismatch episode. */
static int was_matching = 1;
static void compare(const float *x, const float *y, struct client *a, struct client *b)
{
    float d = 0;
    for (int k = 0; k < N; ++k) {
        float e = fabsf(x[k] - y[k]);
        if (e > d)
            d = e;
    }
    ++st.compared;
    int match = d <= MATCH_TOL;
    if (match)
        ++st.matching;
    for (int i = 0; i < 2; ++i) {
        struct client *c = i ? b : a, *o = i ? a : b;
        if (match && !c->matched && c->since >= o->since) { /* the newer one has caught up */
            c->matched = o->matched = 1;
            st.last_match_ms = (double)(st.blocks - c->since) * BLOCK_MS;
            say("openMHA pid %d matches pid %d sample for sample, %.0f ms after it connected", (int)c->pid,
                (int)o->pid, st.last_match_ms);
            was_matching = 1;
        }
    }
    if (a->matched && b->matched) {
        double db = d > 0 ? 20.0 * log10((double)d) : -200.0;
        if (!match && db > st.max_diff_db)
            st.max_diff_db = db;
        if (!match && was_matching) {
            ++st.mismatch_episodes;
            warn("openMHA pids %d and %d no longer match (largest difference %.1f dB re full scale)", (int)a->pid,
                (int)b->pid, db);
        } else if (match && !was_matching)
            say("openMHA pids %d and %d match again", (int)a->pid, (int)b->pid);
        was_matching = match;
    }
}

/* Picks what to play for this block: the active client's output, else the standby's. Returns the slot,
 * or -1 for the fallback. */
static int choose(void)
{
    for (int i = 0; i < MAXC; ++i)
        if (cl[i].got && cl[i].warmup > 0) {
            --cl[i].warmup; /* in time, but still the new client's start-up silence */
            cl[i].got = 0;
        }
    if (cl[0].got && cl[1].got)
        compare(cl[0].out, cl[1].out, &cl[0], &cl[1]);
    if (cl[active].got)
        return active;
    int o = other(active);
    if (cl[o].got) {
        ++st.covered;
        /* A late block of a running client is only counted (under load that is every few seconds);
         * a client that is gone or hung is worth a line. */
        if (!cl[active].scoid || (cl[active].replied_at > 0 && (now() - cl[active].replied_at) * 1000.0 > 4 * BLOCK_MS))
            notice("openMHA pid %d is not answering; pid %d's output is played from block %ld, in the same block",
                (int)cl[active].pid, (int)cl[o].pid, st.blocks);
        active = o;
        ++st.switches;
        count_clients();
        atomic_store(&status_now, 1);
        return o;
    }
    return -1;
}

static void set_mode(int got)
{
    if (got && !st.processing) {
        st.last_fb_ms = (double)st.fb_blocks * BLOCK_MS;
        if (st.last_fb_ms > st.longest_fb_ms)
            st.longest_fb_ms = st.last_fb_ms;
        say("openMHA output again after %.0f ms of fallback (%ld blocks); no block was silent", st.last_fb_ms,
            st.fb_blocks);
        st.processing = 1;
        atomic_store(&status_now, 1);
    } else if (!got && st.processing) {
        warn("no output from openMHA for block %ld: playing the input at %.1f dB (the wearer's loudness), limited to %g",
            st.blocks, (double)st.fb_gain_now_db, (double)ceiling);
        st.processing = 0;
        st.fb_blocks = 0;
        atomic_store(&status_now, 1);
    }
    if (!got)
        ++st.fb_blocks;
}

/* Is another thread of the client's process ready to run, but not running? DCMD_PROC_TIDSTATUS gives
 * the first thread whose id is at least the one asked for, so this walks all of them. */
static int sibling_starved(const struct client *c)
{
    procfs_status ts;
    for (pthread_t tid = 1;; tid = ts.tid + 1) {
        memset(&ts, 0, sizeof ts);
        ts.tid = tid;
        if (devctl(c->ctl, DCMD_PROC_TIDSTATUS, &ts, sizeof ts, NULL) != EOK || ts.tid < tid)
            return 0;
        if (ts.tid != c->tid && ts.state == STATE_READY)
            return 1;
    }
}

/* A client thread's state and CPU time, from the kernel (procfs). */
static enum guard_thread_state client_state(const struct client *c, uint64_t *cpu_ns)
{
    procfs_status ts;
    memset(&ts, 0, sizeof ts);
    ts.tid = c->tid;
    if (c->ctl == -1 || devctl(c->ctl, DCMD_PROC_TIDSTATUS, &ts, sizeof ts, NULL) != EOK || ts.tid != c->tid)
        return GUARD_TH_GONE;
    *cpu_ns = ts.sutime;
    switch (ts.state) {
    case STATE_RUNNING: return GUARD_TH_RUNNING;
    case STATE_READY: return GUARD_TH_READY;
    case STATE_STOPPED: return GUARD_TH_STOPPED;
    case STATE_DEAD: return GUARD_TH_GONE;
    case STATE_SEND:
    case STATE_REPLY:
        if (ts.blocked.connect.pid == getpid())
            return GUARD_TH_ON_GUARD; /* its block is waiting for us, or it waits for our reply */
        /* fall through */
    default: return sibling_starved(c) ? GUARD_TH_ON_STARVED : GUARD_TH_BLOCKED;
    }
}

/* CPU use, from the kernel, every half second: this guard's own (its process CPU-time clock) and each
 * openMHA's (user plus system time of its whole process, DCMD_PROC_INFO on the /proc entry the watchdog
 * already holds), as % of one CPU. Audio thread; one devctl() per openMHA each half second. */
static void cpu_sample(void)
{
    static double at;
    static uint64_t guard_ns;
    const double t = now();
    if (t - at < 0.5)
        return;
    struct timespec ts;
    if (clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts) == 0) {
        const uint64_t ns = (uint64_t)ts.tv_sec * 1000000000u + (uint64_t)ts.tv_nsec;
        st.cpu_guard_pct = at > 0 ? (float)(100.0 * (double)(ns - guard_ns) / 1e9 / (t - at)) : -1.0f;
        guard_ns = ns;
    }
    for (int i = 0; i < MAXC; ++i) {
        struct client *c = &cl[i];
        debug_process_t info;
        memset(&info, 0, sizeof info);
        if (!c->scoid || c->ctl == -1 || devctl(c->ctl, DCMD_PROC_INFO, &info, sizeof info, NULL) != EOK) {
            c->cpu_ns = 0;
            c->cpu_pct = -1;
            continue;
        }
        const uint64_t ns = info.utime + info.stime;
        c->cpu_pct = at > 0 && c->cpu_ns && ns >= c->cpu_ns ? (float)(100.0 * (double)(ns - c->cpu_ns) / 1e9 / (t - at))
                                                             : -1.0f;
        c->cpu_ns = ns;
    }
    st.cpu_active_pct = cl[active].scoid ? cl[active].cpu_pct : -1.0f;
    st.cpu_standby_pct = cl[other(active)].scoid ? cl[other(active)].cpu_pct : -1.0f;
    at = t;
}

static void watchdog(struct client *c)
{
    if (!c->scoid || c->pid <= 0 || c->replied_at <= 0)
        return;
    double t = now();
    if ((t - c->replied_at) * 1000.0 <= watchdog_ms || (c->watch_at > 0 && (t - c->watch_at) * 1000.0 < watchdog_ms))
        return;
    uint64_t cpu = 0;
    enum guard_thread_state s = client_state(c, &cpu);
    uint64_t interval = c->watch_at > 0 ? (uint64_t)((t - c->watch_at) * 1e9) : (uint64_t)((t - c->replied_at) * 1e9);
    uint64_t used = c->watch_at > 0 && cpu >= c->watch_cpu ? cpu - c->watch_cpu : 0;
    if (c->watch_at == 0 && (s == GUARD_TH_READY || s == GUARD_TH_RUNNING)) {
        /* First look at a runnable client: measure its CPU use over the next interval before judging. */
        c->watch_at = t;
        c->watch_cpu = cpu;
        return;
    }
    c->watch_at = t;
    c->watch_cpu = cpu;
    enum guard_verdict v = guard_judge(s, used, interval);
    if (v == GUARD_STARVED) {
        ++st.starved;
        if (!c->starved_said)
            notice("openMHA (pid %d) is ready to run but gets no CPU (higher-priority work): starved, not hung; "
                "waiting for it", (int)c->pid);
        c->starved_said = 1;
        return;
    }
    if (v == GUARD_WAIT)
        return;
    warn("openMHA (pid %d) has not answered for %.0f ms and is %s: stopping it so SLM starts a new one",
        (int)c->pid, (t - c->replied_at) * 1000.0,
        v == GUARD_LIVELOCK ? "running without answering" : s == GUARD_TH_STOPPED ? "stopped" : "blocked");
    kill(c->pid, SIGKILL);
    ++st.kills;
    c->replied_at = 0; /* its disconnect pulse follows */
    atomic_store(&status_now, 1);
}

/* Start (or restart) both directions, playback primed with silence. */
static void start(snd_pcm_t *in, snd_pcm_t *out)
{
    static int16_t silence[N];
    snd_pcm_drop(in);
    snd_pcm_drop(out);
    snd_pcm_prepare(in);
    snd_pcm_prepare(out);
    for (int i = 0; i < LAB_PERIODS; ++i)
        lab_xfer(out, silence, 0);
    snd_pcm_start(in);
}

/* The click delay through openMHA: from a click at the start of input block click_block to the
 * largest sample of openMHA's output in that block or the next few. */
static long click_block = -1, click_best_frame;
static float click_best;

static void measure_click(int got, int clicked)
{
    if (clicked) {
        click_block = got ? st.blocks : -1; /* only clicks that openMHA processed */
        click_best = 0;
        click_best_frame = 0;
    }
    if (click_block < 0)
        return;
    if (!got) { /* a fallback block in the window: no measurement */
        click_block = -1;
        return;
    }
    float peak;
    long at = guard_peak(out_f, LAB_PERIOD, LAB_CHANNELS, &peak);
    if (peak > click_best) {
        click_best = peak;
        click_best_frame = (st.blocks - click_block) * LAB_PERIOD + at;
    }
    if (st.blocks - click_block >= 4) {
        if (click_best > 1e-4f) {
            double d = 1000.0 * (double)click_best_frame / LAB_RATE;
            st.delay_ms = d;
            if (st.delays == 0 || d < st.delay_min_ms)
                st.delay_min_ms = d;
            if (st.delays == 0 || d > st.delay_max_ms)
                st.delay_max_ms = d;
            ++st.delays;
        }
        click_block = -1;
    }
}

int main(int argc, char **argv)
{
    int c;
    /* SLM starts components with whatever umask the boot had (0 at early boot): the files this process
     * makes are its own to write and everyone else's only to read. */
    umask(022);
    while ((c = getopt(argc, argv, "n:c:g:k:d:w:u:p:s:l:D:t:r:U:o:a:")) != -1) {
        switch (c) {
        case 'n': name = optarg; break;
        case 'c': ceiling = strtof(optarg, NULL); break;
        case 'g': fb_gain_db = strtof(optarg, NULL); break;
        case 'k': {
            char *colon = strchr(optarg, ':');
            comp_thr_db = strtof(optarg, NULL);
            comp_ratio = colon ? strtof(colon + 1, NULL) : 3.0f;
            break;
        }
        case 'd': deadline_ms = atof(optarg); break;
        case 'w': watchdog_ms = atof(optarg); break;
        case 'u': client_uid = (uid_t)atoi(optarg); break;
        case 'a': alert_uid = (uid_t)atoi(optarg); break;
        case 'p': prio = atoi(optarg); break;
        case 's': status_path = optarg; break;
        case 'l': log_path = optarg; break;
        case 'D': dev = optarg; break;
        case 'r': record_path = optarg; break;
        case 'o': out_path = optarg; break;
        case 'U': run_uid = (uid_t)atoi(optarg); break;
        case 't': {
            const char *colon = strchr(optarg, ':');
            if (!strncmp(optarg, "tone", 4))
                guard_test_init(&test, GUARD_TEST_TONE, colon ? strtof(colon + 1, NULL) : -20.0f, LAB_RATE);
            else if (!strncmp(optarg, "file:", 5))
                file_path = optarg + 5;
            else if (!strncmp(optarg, "click", 5))
                guard_test_init(&test, GUARD_TEST_CLICK, colon ? strtof(colon + 1, NULL) : -6.0f, LAB_RATE);
            else {
                fprintf(stderr, "hearing-guard: -t tone[:dB], click[:dB] or file:PATH\n");
                return 1;
            }
            break;
        }
        default:
            fprintf(stderr, "usage: %s [-n name] [-c ceiling] [-g fallback dB] [-d deadline ms] [-w watchdog ms] "
                            "[-u uid] [-p priority] [-s status] [-l log] [-D device] [-t tone|click[:dB]] "
                            "[-r level record] [-U run as uid] [-k threshold:ratio] [-o output record] [-a alert uid]\n", argv[0]);
            return 1;
        }
    }
    /* The fallback gain may be positive (a wearer's fitted gain); the ceiling still limits every sample. */
    if (!(ceiling > 0.0f && ceiling <= 1.0f) || !(fb_gain_db >= -40.0f && fb_gain_db <= 30.0f) ||
        !(deadline_ms > 0 && deadline_ms < BLOCK_MS) || !(watchdog_ms >= BLOCK_MS)) {
        fprintf(stderr, "hearing-guard: need 0 < ceiling <= 1, -40 <= fallback gain <= 30 dB, "
                        "0 < deadline < one block, watchdog >= one block\n");
        return 1;
    }
    if (alert_uid != (uid_t)-1 && alert_uid == client_uid) {
        fprintf(stderr, "hearing-guard: -a must be a user other than openMHA's (-u)\n");
        return 1;
    }
    st.fb_gain_now_db = fb_gain_db; /* until openMHA's loudness has been seen */
    if (!(comp_thr_db >= -60.0f && comp_thr_db <= 0.0f) || !(comp_ratio >= 1.0f && comp_ratio <= 20.0f)) {
        fprintf(stderr, "hearing-guard: -k threshold:ratio needs -60 <= threshold <= 0 dB, 1 <= ratio <= 20\n");
        return 1;
    }
    guard_comp_init(&comp, comp_thr_db, comp_ratio, LAB_RATE);
    if (file_path) { /* loaded now, so the audio thread never reads a file */
        FILE *f = fopen(file_path, "rb");
        long bytes = f && fseek(f, 0, SEEK_END) == 0 ? ftell(f) : -1;
        file_len = bytes / 2 / N * N; /* whole blocks */
        int16_t *raw = file_len > 0 ? malloc((size_t)file_len * 2) : NULL;
        file_in = raw ? malloc((size_t)file_len * sizeof *file_in) : NULL;
        if (!file_in || fseek(f, 0, SEEK_SET) != 0 || fread(raw, 2, (size_t)file_len, f) != (size_t)file_len) {
            fprintf(stderr, "hearing-guard: cannot load %s (raw 48 kHz stereo 16-bit)\n", file_path);
            return 1;
        }
        guard_from_s16(raw, file_in, file_len);
        free(raw);
        fclose(f);
    }
    signal(SIGPIPE, SIG_IGN);
    if (run_uid != (uid_t)-1) {
        /* openMHA's user must not be able to signal the guard: never the same user, never root. */
        if (run_uid == 0 || run_uid == client_uid || (alert_uid != (uid_t)-1 && run_uid == alert_uid)) {
            fprintf(stderr, "hearing-guard: -U must be a user other than root, the client (-u) and the alert user (-a)\n");
            return 1;
        }
        if (guard_drop_root("hearing-guard", run_uid) != 0)
            return 1;
    }

    ring_open();

    /* The writer thread first, at normal priority, before this thread raises its own. */
    pthread_t wt;
    pthread_attr_t wa;
    pthread_attr_init(&wa);
    pthread_attr_setdetachstate(&wa, PTHREAD_CREATE_DETACHED);
    pthread_attr_setinheritsched(&wa, PTHREAD_EXPLICIT_SCHED);
    pthread_attr_setschedpolicy(&wa, SCHED_RR);
    struct sched_param wp = { .sched_priority = 10 };
    pthread_attr_setschedparam(&wa, &wp);
    if (pthread_create(&wt, &wa, writer, NULL) != 0) {
        fprintf(stderr, "hearing-guard: cannot start the writer thread\n");
        return 1;
    }

    if (prio > 0) {
        struct sched_param sp = { .sched_priority = prio };
        int err = pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
        if (err) {
            fprintf(stderr, "hearing-guard: cannot set SCHED_FIFO %d: %s\n", prio, strerror(err));
            return 1;
        }
    }

    /* Our own channel, so it can have a fixed priority, published under a name for name_open(). */
    chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_UNBLOCK | _NTO_CHF_DISCONNECT);
    dispatch_t *dpp = chid == -1 ? NULL : dispatch_create_channel(chid, DISPATCH_FLAG_NOLOCK);
    name_attach_t *att = dpp ? name_attach(dpp, name, 0) : NULL;
    if (!att) {
        fprintf(stderr, "hearing-guard: cannot attach /dev/name/local/%s: %s\n", name, strerror(errno));
        return 1;
    }

    snd_pcm_t *in = lab_open(dev, SND_PCM_STREAM_CAPTURE);
    snd_pcm_t *out = in ? lab_open(dev, SND_PCM_STREAM_PLAYBACK) : NULL;
    if (!out)
        return 1;
    say("pid %d: %d-frame blocks, deadline %.1f ms, watchdog %.0f ms, ceiling %g, fallback %.1f dB, "
        "SCHED_FIFO %d, client uid %d, alert uid %d, running as uid %d%s", getpid(), LAB_PERIOD, deadline_ms, watchdog_ms,
        (double)ceiling, (double)fb_gain_db, prio, (int)client_uid, (int)alert_uid, (int)geteuid(),
        test.kind == GUARD_TEST_TONE ? ", test signal: tone in place of the microphone"
        : test.kind == GUARD_TEST_CLICK ? ", test signal: clicks in place of the microphone"
        : file_in ? ", test signal: a file in place of the microphone" : "");
    for (int i = 0; i < MAXC; ++i)
        cl[i].ctl = -1;
    st.max_diff_db = -200.0; /* none seen yet */
    publish();
    atomic_store(&status_now, 1);

    int failed = 0;
    const struct timespec pause = { 0, 10000000 };
    start(in, out);
    for (;;) {
        int err = lab_xfer(in, s16_in, 1);
        if (err == 0) {
            double t0 = now();
            ++st.blocks;
            guard_from_s16(s16_in, in_f, N);
            int clicked = test.kind != GUARD_TEST_NONE
                              ? guard_test_block(&test, in_f, LAB_PERIOD, LAB_CHANNELS, st.blocks) : 0;
            if (file_in) {
                memcpy(in_f, file_in + file_pos, sizeof in_f);
                file_pos = (file_pos + N) % file_len;
            }
            ring_put(in_f);
            receive(0); /* connects, pulses, hellos and late answers that are already queued */
            for (int i = 0; i < MAXC; ++i)
                cl[i].got = 0;
            if (cl[active].pending) /* the active client first: its answer is the one played */
                give_input(&cl[active]);
            if (cl[other(active)].pending)
                give_input(&cl[other(active)]);
            /* Audio captured but not yet read, asked every 8th block while openMHA works, so the
             * question to io-snd is never between the microphone and openMHA. (QNX's libasound
             * has snd_pcm_delay, not snd_pcm_avail.) */
            snd_pcm_sframes_t backlog = -1;
            if (st.blocks % TIMING_EVERY == 0 && snd_pcm_delay(in, &backlog) != 0)
                backlog = -1;
            if (cl[0].awaiting || cl[1].awaiting)
                receive(deadline_ms - (now() - t0) * 1000.0);
            long covered0 = st.covered;
            int use = choose();
            int got = use >= 0;
            for (int i = 0; i < MAXC; ++i)
                cl[i].awaiting = 0; /* an answer for this block from now on is late */
            played_slot = -1;
            if (got) {
                memcpy(out_f, cl[use].out, sizeof out_f);
                ++st.processed;
                if (!cl[other(use)].got) { /* keep it for the other client's late answer */
                    memcpy(played_out, out_f, sizeof played_out);
                    played_seq = (uint32_t)st.blocks;
                    played_slot = use;
                }
            } else {
                /* At the loudness the wearer had just before, not a fixed gain (guard_dsp.h). */
                guard_fallback(in_f, out_f, N, powf(10.0f, st.fb_gain_now_db / 20.0f));
                guard_compress(&comp, out_f, LAB_PERIOD, LAB_CHANNELS);
                ++st.fallback;
            }
            set_mode(got);
            /* The chime as it was before this block: if the block never reaches the device (an underrun:
             * the device is prepared again and drops what it held), the chime is put back, so that part
             * of it plays in the next block, late rather than lost. If some frames had gone out before
             * the error, at most that much of the chime is heard twice. */
            const struct guard_chime chime_before = chime;
            const float rest_db = guard_chime_active(&chime) ? guard_rms_db(out_f, N) : -99.0f;
            const int chimed = guard_chime_mix(&chime, out_f, LAB_PERIOD, LAB_CHANNELS, chime_note); /* after the source, before the ceiling */
            st.clamped += guard_limit_block(out_f, N, ceiling);
            float clear_db = 99.0f, peak = 0.0f; /* what the chime's notes were heard over, after the ceiling */
            const long note_frames = chimed ? guard_chime_clearance(&chime, out_f, chime_note, LAB_PERIOD, LAB_CHANNELS,
                                                                    &clear_db, &peak) : 0;
            if (test.kind == GUARD_TEST_CLICK)
                measure_click(got, clicked);
            float in_db = guard_rms_db(in_f, N), out_db = guard_rms_db(out_f, N);
            if (got) {
                guard_match_update(&match, in_db, out_db);
                st.fb_gain_now_db = guard_match_gain_db(&match, fb_gain_db);
            }
            if (in_db > -50.0f && out_db < in_db - 40.0f)
                ++st.silent; /* the input was not silent, but what is played is */
            guard_to_s16(out_f, s16_out, N);
            err = lab_xfer(out, s16_out, 0);
            if (err != 0 && (chimed || chime.duck < 1.0f)) {
                chime = chime_before;
                ++st.alert_blocks_replayed;
            }
            if (err == 0 && chimed) { /* counted once the block is with the device */
                ++st.alert_blocks;
                st.alert_fallback_blocks += !got;
                if (rest_db > st.last_alert_rest_db)
                    st.last_alert_rest_db = rest_db;
                if (note_frames >= LAB_PERIOD / 2) {
                    ++st.last_alert_clear_blocks;
                    if (clear_db < st.last_alert_clear_db)
                        st.last_alert_clear_db = clear_db;
                }
                if (peak > st.last_alert_peak)
                    st.last_alert_peak = peak;
            }
            if (err == 0) {
                double t1 = now();
                snd_pcm_sframes_t queued = 0;
                if (backlog >= 0 && snd_pcm_delay(out, &queued) == 0 && queued >= 0) {
                    st.backlog_ms += 1000.0 * (double)backlog / LAB_RATE;
                    st.answer_ms += (t1 - t0) * 1000.0;
                    st.queue_ms += 1000.0 * (double)queued / LAB_RATE;
                    ++st.timed;
                }
                if (st.first_block_s == 0)
                    st.first_block_s = t1;
                if (got && st.first_processed_s == 0)
                    st.first_processed_s = t1;
                record_level(got ? 'P' : 'F', in_db, out_db);
                record_out(!got ? 'F' : st.covered > covered0 ? 'S' : 'P', s16_out);
            }
            for (int i = 0; i < MAXC; ++i)
                watchdog(&cl[i]);
            cpu_sample();
            publish();
        }
        if (err) {
            ++st.dev_restarts;
            if (err != -EPIPE)
                fault("sound device: %s, restarting it", snd_strerror(err));
            if (++failed > 50) { /* io-snd is gone: exit, and SLM restarts us with it */
                fault("no sound device after 50 tries, exiting");
                publish();
                atomic_store(&status_now, 1);
                nanosleep(&(struct timespec){ 0, 300000000 }, NULL); /* let the writer write it */
                return 2;
            }
            publish();
            nanosleep(&pause, NULL);
            start(in, out);
            continue;
        }
        failed = 0;
    }
}
