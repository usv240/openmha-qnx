/*
 * hearing-guard - owns the sound device and keeps the wearer hearing, whatever openMHA does.
 *
 * openMHA (its MHAIOqnxmsg IO library) gets each input block from this process and sends back the
 * processed block, over QNX message passing (guard_msg.h). For every block the guard plays:
 *   - openMHA's output, if it arrived before the deadline;
 *   - otherwise the input itself at a fixed gain (the fallback), in that same block.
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
 * Usage: hearing-guard [-n name] [-c ceiling] [-g fallback gain dB] [-d deadline ms] [-w watchdog ms]
 *                      [-u client uid] [-p priority] [-s status file] [-l log file] [-D device]
 *                      [-t tone[:dB] | click[:dB]] [-r level record file] [-U run as uid]
 *                      [-k threshold dB[:ratio]]
 *   -k compresses the fallback (guard_dsp.h: 5 ms attack, 100 ms release, default ratio 3), so a fault
 *      does not also take the protection from loud sounds away; off by default.
 *   -t replaces the microphone with a test signal (guard_dsp.h), to check the output for gaps and to
 *      measure the delay when the real input is silent; -r writes one line per block: time, block,
 *      what was played, input and output level.
 * Defaults: hearing-guard, 0.2, 0 dB, 12 ms, 500 ms, 0, SCHED_FIFO 53, none, none, "default", none, none,
 *           stay as started.
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -I../codelab/src -o hearing-guard hearing-guard.c -lasound -lm
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"
#include "guard_dsp.h"
#include "guard_msg.h"
#include "guard_watch.h"
#include "guard_priv.h"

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
#include <sys/neutrino.h>
#include <sys/procfs.h>
#include <sys/procmgr.h>
#include <sys/states.h>
#include <unistd.h>

#define N (LAB_PERIOD * LAB_CHANNELS)
#define BLOCK_MS (1000.0 * LAB_PERIOD / LAB_RATE)

static const char *name = "hearing-guard", *status_path, *log_path, *record_path, *dev = "default";
static float ceiling = 0.2f, fb_gain = 1.0f, fb_gain_db = 0.0f;
static double deadline_ms = 12.0, watchdog_ms = 500.0;
static uid_t client_uid = 0, run_uid = (uid_t)-1;
static int prio = 53;
static struct guard_test test;
static struct guard_comp comp; /* -k: the fallback's compressor */
static float comp_thr_db = -20.0f, comp_ratio = 1.0f;

static int chid;
static int client_scoid; /* the one client (openMHA), 0 if none */
static pid_t client_pid;
static int client_tid;
static int client_ctl = -1; /* /proc/<pid>/ctl of the client, for the watchdog */
static int pending;         /* rcvid of the client, reply-blocked until it is given an input block */
static int awaiting;        /* the client holds input block await_seq and its output is due */
static uint32_t await_seq;
static double replied_at;   /* when the client was last given an input block (0: not waiting for it) */
static double watch_at;     /* when the watchdog last looked at the client thread */
static uint64_t watch_cpu;  /* the client thread's CPU time then */
static int starved_said;
/* A new client's first output blocks are mostly silence (its filterbank fills; openMHA's delay is 21 ms at
 * 16 ms blocks), so the guard keeps playing the fallback for that many of them. */
#define WARMUP_BLOCKS 2
#define TIMING_EVERY 8 /* blocks between measurements of the capture and playback queues */
static int warmup;

static union {
    uint16_t type;
    struct _pulse pulse;
    struct {
        struct guard_hdr h;
        float data[N];
    } m;
} rx;

static float in_f[N], out_f[N], proc_f[N];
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

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

/* Queues a log line; never blocks. A full queue drops the line and counts it. */
static void say(const char *fmt, ...)
{
    unsigned h = atomic_load_explicit(&log_head, memory_order_relaxed);
    if (h - atomic_load_explicit(&log_tail, memory_order_acquire) >= LOG_SLOTS) {
        ++st.log_lost;
        return;
    }
    unsigned i = h % LOG_SLOTS;
    clock_gettime(CLOCK_REALTIME, &logq[i].t);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(logq[i].text, sizeof logq[i].text, fmt, ap);
    va_end(ap);
    atomic_store_explicit(&log_head, h + 1, memory_order_release);
}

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
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    double n = s->timed > 0 ? (double)s->timed : 1;
    double delay = s->delays ? s->delay_ms : 0;
    fprintf(f,
            "mode %s\nclient_pid %d\nblocks %ld\nprocessed %ld\nfallback %ld\nlate %ld\nclamped_samples %ld\n"
            "watchdog_kills %ld\nstarved_waits %ld\ndevice_restarts %ld\nclients %ld\nsilent_blocks %ld\n"
            "log_lines_lost %ld\nlast_fallback_ms %.0f\nlongest_fallback_ms %.0f\nceiling %g\n"
            "fallback_gain_db %.1f\nfallback_compression %.0f:%.1f\ndeadline_ms %.1f\nwatchdog_ms %.0f\n"
            "block_ms %.1f\ntest_signal %s\n"
            "capture_backlog_ms %.1f\nanswer_ms %.1f\nplayback_queue_ms %.1f\nopenmha_delay_ms %.1f\n"
            "openmha_delay_range_ms %.1f-%.1f\ndelay_measurements %ld\nend_to_end_ms %.1f\n",
            s->processing ? "processing" : "fallback", (int)s->client_pid, s->blocks, s->processed, s->fallback,
            s->late, s->clamped, s->kills, s->starved, s->dev_restarts, s->clients, s->silent, s->log_lost,
            s->last_fb_ms, s->longest_fb_ms, (double)ceiling, (double)fb_gain_db,
            (double)comp_thr_db, (double)comp_ratio, deadline_ms, watchdog_ms,
            BLOCK_MS, test.kind == GUARD_TEST_TONE ? "tone" : test.kind == GUARD_TEST_CLICK ? "click" : "none",
            s->backlog_ms / n, s->answer_ms / n, s->queue_ms / n, delay, s->delays ? s->delay_min_ms : 0,
            s->delays ? s->delay_max_ms : 0, s->delays,
            s->backlog_ms / n + s->answer_ms / n + s->queue_ms / n + delay);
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
    if (rec && ftell(rec) == 0)
        fprintf(rec, "# time_s block played(P=openMHA,F=fallback) input_dBFS output_dBFS\n");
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
            atomic_store_explicit(&log_tail, ++t, memory_order_release);
            if (n > (int)sizeof line - 1)
                n = (int)sizeof line - 1;
            fputs(line, stderr);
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

static void drop_client(const char *why)
{
    if (!client_scoid)
        return;
    say("openMHA (pid %d) %s", (int)client_pid, why);
    client_scoid = 0;
    client_pid = 0;
    st.client_pid = 0;
    pending = 0;
    awaiting = 0;
    replied_at = 0;
    if (client_ctl != -1) {
        close(client_ctl);
        client_ctl = -1;
    }
}

/* A new message from the client while an older one still waits for its reply: let the older one go
 * (EBUSY) rather than leave its sender reply-blocked for ever. */
static void set_pending(int rcvid)
{
    if (pending && pending != rcvid)
        MsgError(pending, EBUSY);
    pending = rcvid;
}

/* Handles one message or pulse. Returns 1 if it was the output block the guard is waiting for. */
static int handle(int rcvid, const struct _msg_info *info)
{
    if (rcvid == 0) {
        if (rx.pulse.code == _PULSE_CODE_DISCONNECT) {
            if (rx.pulse.scoid == client_scoid)
                drop_client("disconnected");
            ConnectDetach(rx.pulse.scoid);
        } else if (rx.pulse.code == _PULSE_CODE_UNBLOCK) {
            /* A client reply-blocked on us got a signal (or is being killed): let it go. */
            if (rx.pulse.value.sival_int == pending)
                pending = 0;
            MsgError(rx.pulse.value.sival_int, EINTR);
        }
        return 0;
    }
    if (rx.type == _IO_CONNECT) { /* name_open(): only openMHA's user gets a connection at all */
        struct _client_info ci;
        if (ConnectClientInfo(info->scoid, &ci, 0) == -1 || ci.cred.euid != client_uid) {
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
    if (rx.type == GUARD_MSG_HELLO) {
        struct _client_info ci;
        if (ConnectClientInfo(info->scoid, &ci, 0) == -1 || ci.cred.euid != client_uid) {
            say("refused a client (pid %d): only user %d may feed the speaker", (int)info->pid, (int)client_uid);
            MsgError(rcvid, EPERM);
            return 0;
        }
        if (rx.m.h.channels != LAB_CHANNELS || rx.m.h.frames != LAB_PERIOD) {
            say("refused a client (pid %d): %u channels of %u frames, need %d of %d", (int)info->pid,
                rx.m.h.channels, rx.m.h.frames, LAB_CHANNELS, LAB_PERIOD);
            MsgError(rcvid, EINVAL);
            return 0;
        }
        if (client_scoid && client_scoid != info->scoid) {
            MsgError(rcvid, EBUSY);
            return 0;
        }
        if (client_scoid != info->scoid) {
            char path[64];
            snprintf(path, sizeof path, "/proc/%d/ctl", (int)info->pid);
            if (client_ctl != -1)
                close(client_ctl);
            client_ctl = open(path, O_RDONLY);
            ++st.clients;
            warmup = WARMUP_BLOCKS;
            say("openMHA connected (pid %d, thread %d)", (int)info->pid, (int)info->tid);
        }
        client_scoid = info->scoid;
        client_pid = info->pid;
        client_tid = info->tid;
        st.client_pid = client_pid;
        set_pending(rcvid);
        awaiting = 0;
        return 0;
    }
    if (rx.type == GUARD_MSG_BLOCK) {
        if (info->scoid != client_scoid) {
            MsgError(rcvid, EPERM);
            return 0;
        }
        if (info->srcmsglen != (ssize_t)sizeof rx.m || info->msglen != (ssize_t)sizeof rx.m ||
            rx.m.h.channels != LAB_CHANNELS || rx.m.h.frames != LAB_PERIOD) {
            MsgError(rcvid, EINVAL);
            drop_client("sent a malformed block");
            return 0;
        }
        set_pending(rcvid);
        replied_at = 0;
        starved_said = 0;
        if (awaiting && rx.m.h.seq == await_seq) {
            memcpy(proc_f, rx.m.data, sizeof proc_f);
            awaiting = 0;
            return 1;
        }
        ++st.late; /* too late for its block, which was already played from the fallback */
        return 0;
    }
    MsgError(rcvid, ENOSYS);
    return 0;
}

/* Receives until the awaited block arrives or timeout_ms passes; 0 handles what is queued, but at most
 * POLL_MAX messages, so a sender that keeps the queue full cannot hold the audio thread: a wait ends at
 * its deadline, a poll after POLL_MAX messages, and the block is played either way.
 * Returns early (0) if the client goes away while it waits: nothing more can arrive for this block. */
#define POLL_MAX 16
static int receive(double timeout_ms)
{
    int waiting = timeout_ms > 0, polled = 0;
    double end = now() + timeout_ms / 1000.0;
    for (;;) {
        if (!waiting && polled++ >= POLL_MAX)
            return 0;
        double left = end - now();
        uint64_t ns = left > 0 ? (uint64_t)(left * 1e9) : 0;
        TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &ns, NULL);
        struct _msg_info info;
        int rcvid = MsgReceive(chid, &rx, sizeof rx, &info);
        if (rcvid == -1) {
            if (errno == EINTR)
                continue;
            return 0; /* ETIMEDOUT */
        }
        if (handle(rcvid, &info))
            return 1;
        if (waiting && !awaiting)
            return 0;
    }
}

static void give_input(void)
{
    struct guard_hdr h = { GUARD_MSG_BLOCK, LAB_CHANNELS, LAB_PERIOD, (uint32_t)st.blocks, GUARD_MAGIC };
    iov_t iov[2];
    SETIOV(&iov[0], &h, sizeof h);
    SETIOV(&iov[1], in_f, sizeof in_f);
    int rcvid = pending;
    pending = 0;
    if (MsgReplyv(rcvid, EOK, iov, 2) == -1)
        return; /* the client is gone; its disconnect pulse follows */
    awaiting = 1;
    await_seq = (uint32_t)st.blocks;
    replied_at = now();
    watch_at = 0;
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
        say("no output from openMHA for block %ld: playing the input at %.1f dB, limited to %g", st.blocks,
            (double)fb_gain_db, (double)ceiling);
        st.processing = 0;
        st.fb_blocks = 0;
        atomic_store(&status_now, 1);
    }
    if (!got)
        ++st.fb_blocks;
}

/* The client thread's state and CPU time, from the kernel (procfs). */
static enum guard_thread_state client_state(uint64_t *cpu_ns)
{
    procfs_status ts;
    memset(&ts, 0, sizeof ts);
    ts.tid = client_tid;
    if (client_ctl == -1 || devctl(client_ctl, DCMD_PROC_TIDSTATUS, &ts, sizeof ts, NULL) != EOK)
        return GUARD_TH_GONE;
    *cpu_ns = ts.sutime;
    switch (ts.state) {
    case STATE_RUNNING: return GUARD_TH_RUNNING;
    case STATE_READY: return GUARD_TH_READY;
    case STATE_STOPPED: return GUARD_TH_STOPPED;
    case STATE_DEAD: return GUARD_TH_GONE;
    default: return GUARD_TH_BLOCKED;
    }
}

static void watchdog(void)
{
    if (client_pid <= 0 || replied_at <= 0)
        return;
    double t = now();
    if ((t - replied_at) * 1000.0 <= watchdog_ms || (watch_at > 0 && (t - watch_at) * 1000.0 < watchdog_ms))
        return;
    uint64_t cpu = 0;
    enum guard_thread_state s = client_state(&cpu);
    uint64_t interval = watch_at > 0 ? (uint64_t)((t - watch_at) * 1e9) : (uint64_t)((t - replied_at) * 1e9);
    uint64_t used = watch_at > 0 && cpu >= watch_cpu ? cpu - watch_cpu : 0;
    if (watch_at == 0 && (s == GUARD_TH_READY || s == GUARD_TH_RUNNING)) {
        /* First look at a runnable client: measure its CPU use over the next interval before judging. */
        watch_at = t;
        watch_cpu = cpu;
        return;
    }
    watch_at = t;
    watch_cpu = cpu;
    enum guard_verdict v = guard_judge(s, used, interval);
    if (v == GUARD_STARVED) {
        ++st.starved;
        if (!starved_said)
            say("openMHA (pid %d) is ready to run but gets no CPU (higher-priority work): starved, not hung; "
                "waiting for it", (int)client_pid);
        starved_said = 1;
        return;
    }
    if (v == GUARD_WAIT)
        return;
    say("openMHA (pid %d) has not answered for %.0f ms and is %s: stopping it so SLM starts a new one",
        (int)client_pid, (t - replied_at) * 1000.0,
        v == GUARD_LIVELOCK ? "running without answering" : s == GUARD_TH_STOPPED ? "stopped" : "blocked");
    kill(client_pid, SIGKILL);
    ++st.kills;
    replied_at = 0; /* its disconnect pulse follows */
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
    while ((c = getopt(argc, argv, "n:c:g:k:d:w:u:p:s:l:D:t:r:U:")) != -1) {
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
        case 'p': prio = atoi(optarg); break;
        case 's': status_path = optarg; break;
        case 'l': log_path = optarg; break;
        case 'D': dev = optarg; break;
        case 'r': record_path = optarg; break;
        case 'U': run_uid = (uid_t)atoi(optarg); break;
        case 't': {
            const char *colon = strchr(optarg, ':');
            if (!strncmp(optarg, "tone", 4))
                guard_test_init(&test, GUARD_TEST_TONE, colon ? strtof(colon + 1, NULL) : -20.0f, LAB_RATE);
            else if (!strncmp(optarg, "click", 5))
                guard_test_init(&test, GUARD_TEST_CLICK, colon ? strtof(colon + 1, NULL) : -6.0f, LAB_RATE);
            else {
                fprintf(stderr, "hearing-guard: -t tone[:dB] or click[:dB]\n");
                return 1;
            }
            break;
        }
        default:
            fprintf(stderr, "usage: %s [-n name] [-c ceiling] [-g fallback dB] [-d deadline ms] [-w watchdog ms] "
                            "[-u uid] [-p priority] [-s status] [-l log] [-D device] [-t tone|click[:dB]] "
                            "[-r level record] [-U run as uid] [-k threshold:ratio]\n", argv[0]);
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
    fb_gain = powf(10.0f, fb_gain_db / 20.0f);
    if (!(comp_thr_db >= -60.0f && comp_thr_db <= 0.0f) || !(comp_ratio >= 1.0f && comp_ratio <= 20.0f)) {
        fprintf(stderr, "hearing-guard: -k threshold:ratio needs -60 <= threshold <= 0 dB, 1 <= ratio <= 20\n");
        return 1;
    }
    guard_comp_init(&comp, comp_thr_db, comp_ratio, LAB_RATE);
    signal(SIGPIPE, SIG_IGN);
    if (run_uid != (uid_t)-1) {
        /* openMHA's user must not be able to signal the guard: never the same user, never root. */
        if (run_uid == 0 || run_uid == client_uid) {
            fprintf(stderr, "hearing-guard: -U must be a user other than root and the client (-u)\n");
            return 1;
        }
        if (guard_drop_root("hearing-guard", run_uid) != 0)
            return 1;
    }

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
        "SCHED_FIFO %d, client uid %d, running as uid %d%s", getpid(), LAB_PERIOD, deadline_ms, watchdog_ms,
        (double)ceiling, (double)fb_gain_db, prio, (int)client_uid, (int)geteuid(),
        test.kind == GUARD_TEST_TONE ? ", test signal: tone in place of the microphone"
        : test.kind == GUARD_TEST_CLICK ? ", test signal: clicks in place of the microphone" : "");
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
            receive(0); /* connects, pulses, hellos and late answers that are already queued */
            int got = 0;
            if (pending)
                give_input();
            /* Audio captured but not yet read, asked every 8th block while openMHA works, so the
             * question to io-snd is never between the microphone and openMHA. (QNX's libasound
             * has snd_pcm_delay, not snd_pcm_avail.) */
            snd_pcm_sframes_t backlog = -1;
            if (st.blocks % TIMING_EVERY == 0 && snd_pcm_delay(in, &backlog) != 0)
                backlog = -1;
            if (awaiting)
                got = receive(deadline_ms - (now() - t0) * 1000.0);
            if (got && warmup > 0) {
                --warmup; /* in time, but still the new client's start-up silence */
                got = 0;
            }
            awaiting = 0; /* an answer for this block from now on is late */
            if (got) {
                memcpy(out_f, proc_f, sizeof out_f);
                ++st.processed;
            } else {
                guard_fallback(in_f, out_f, N, fb_gain);
                guard_compress(&comp, out_f, LAB_PERIOD, LAB_CHANNELS);
                ++st.fallback;
            }
            set_mode(got);
            st.clamped += guard_limit_block(out_f, N, ceiling);
            if (test.kind == GUARD_TEST_CLICK)
                measure_click(got, clicked);
            float in_db = guard_rms_db(in_f, N), out_db = guard_rms_db(out_f, N);
            if (in_db > -50.0f && out_db < in_db - 40.0f)
                ++st.silent; /* the input was not silent, but what is played is */
            guard_to_s16(out_f, s16_out, N);
            err = lab_xfer(out, s16_out, 0);
            if (err == 0) {
                double t1 = now();
                snd_pcm_sframes_t queued = 0;
                if (backlog >= 0 && snd_pcm_delay(out, &queued) == 0 && queued >= 0) {
                    st.backlog_ms += 1000.0 * (double)backlog / LAB_RATE;
                    st.answer_ms += (t1 - t0) * 1000.0;
                    st.queue_ms += 1000.0 * (double)queued / LAB_RATE;
                    ++st.timed;
                }
                record_level(got ? 'P' : 'F', in_db, out_db);
            }
            watchdog();
            publish();
        }
        if (err) {
            ++st.dev_restarts;
            if (err != -EPIPE)
                say("sound device: %s, restarting it", snd_strerror(err));
            if (++failed > 50) { /* io-snd is gone: exit, and SLM restarts us with it */
                say("no sound device after 50 tries, exiting");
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
