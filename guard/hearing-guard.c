/*
 * hearing-guard - owns the sound device and keeps the wearer hearing, whatever openMHA does.
 *
 * openMHA (its MHAIOqnxmsg IO library) gets each input block from this process and sends back the
 * processed block, over QNX message passing (guard_msg.h). For every block the guard plays:
 *   - openMHA's output, if it arrived before the deadline;
 *   - otherwise the input itself at a fixed gain (the fallback), in that same block.
 * Either way the block is limited to the output ceiling here, in a process openMHA cannot configure.
 * If openMHA stops answering (hung, stopped, livelocked) for longer than the watchdog time, the guard
 * kills it, and SLM starts a new one. A crash of openMHA therefore costs no silence: the wearer hears
 * unprocessed, limited sound until the restarted openMHA delivers its first block.
 *
 * The channel has a fixed priority (_NTO_CHF_FIXED_PRIORITY): a message from openMHA does not lower
 * the guard's thread to openMHA's priority. Only a client with the configured user ID (-u) is served.
 *
 * Usage: hearing-guard [-n name] [-c ceiling] [-g fallback gain dB] [-d deadline ms] [-w watchdog ms]
 *                      [-u client uid] [-p priority] [-s status file] [-l log file] [-D device]
 * Defaults: hearing-guard, 0.2, 0 dB, 12 ms, 500 ms, 0, SCHED_FIFO 53, none, none, "default".
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -I../codelab/src -o hearing-guard hearing-guard.c -lasound -lm
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"
#include "guard_dsp.h"
#include "guard_msg.h"

#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>
#include <unistd.h>

#define N (LAB_PERIOD * LAB_CHANNELS)
#define BLOCK_MS (1000.0 * LAB_PERIOD / LAB_RATE)

static const char *name = "hearing-guard", *status_path, *log_path, *dev = "default";
static float ceiling = 0.2f, fb_gain = 1.0f, fb_gain_db = 0.0f;
static double deadline_ms = 12.0, watchdog_ms = 500.0;
static uid_t client_uid = 0;
static int prio = 53;

static int chid;
static int client_scoid; /* the one client (openMHA), 0 if none */
static pid_t client_pid;
static int pending;        /* rcvid of the client, reply-blocked until it is given an input block */
static int awaiting;       /* the client holds input block await_seq and its output is due */
static uint32_t await_seq;
static double replied_at;  /* when the client was last given an input block (0: not waiting for it) */

static float in_f[N], out_f[N], proc_f[N];
static int16_t s16_in[N], s16_out[N];

static long blocks, processed, fallback, late, clamped, kills, dev_restarts, clients;
static int processing;     /* mode of the last block: 1 openMHA's output, 0 fallback */
static long fb_blocks;     /* blocks in the current (or last) fallback episode */
static double last_fb_ms, longest_fb_ms;

static union {
    uint16_t type;
    struct _pulse pulse;
    struct {
        struct guard_hdr h;
        float data[N];
    } m;
} rx;

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

static void say(const char *fmt, ...)
{
    char line[300];
    struct timespec t;
    struct tm tm;
    clock_gettime(CLOCK_REALTIME, &t);
    localtime_r(&t.tv_sec, &tm);
    int n = snprintf(line, sizeof line, "%02d:%02d:%02d.%03ld hearing-guard: ", tm.tm_hour, tm.tm_min, tm.tm_sec,
                     t.tv_nsec / 1000000);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line + n, sizeof line - (size_t)n - 1, fmt, ap);
    va_end(ap);
    strcat(line, "\n");
    fputs(line, stderr);
    if (log_path) {
        int fd = open(log_path, O_WRONLY | O_CREAT | O_APPEND, 0644);
        if (fd >= 0) {
            ssize_t w = write(fd, line, strlen(line));
            (void)w;
            close(fd);
        }
    }
}

/* Written to a temporary file and renamed, so a reader never sees half a file. */
static void write_status(void)
{
    if (!status_path)
        return;
    char tmp[PATH_MAX];
    if (snprintf(tmp, sizeof tmp, "%s.tmp", status_path) >= (int)sizeof tmp)
        return;
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f,
            "mode %s\nclient_pid %d\nblocks %ld\nprocessed %ld\nfallback %ld\nlate %ld\nclamped_samples %ld\n"
            "watchdog_kills %ld\ndevice_restarts %ld\nclients %ld\nlast_fallback_ms %.0f\n"
            "longest_fallback_ms %.0f\nceiling %g\nfallback_gain_db %.1f\ndeadline_ms %.1f\nwatchdog_ms %.0f\n"
            "block_ms %.1f\n",
            processing ? "processing" : "fallback", (int)client_pid, blocks, processed, fallback, late, clamped,
            kills, dev_restarts, clients, last_fb_ms, longest_fb_ms, (double)ceiling, (double)fb_gain_db,
            deadline_ms, watchdog_ms, BLOCK_MS);
    fclose(f);
    rename(tmp, status_path);
}

static void drop_client(const char *why)
{
    if (!client_scoid)
        return;
    say("openMHA (pid %d) %s", (int)client_pid, why);
    client_scoid = 0;
    client_pid = 0;
    pending = 0;
    awaiting = 0;
    replied_at = 0;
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
    if (rx.type == _IO_CONNECT) { /* name_open() */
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
        client_scoid = info->scoid;
        client_pid = info->pid;
        pending = rcvid;
        awaiting = 0;
        ++clients;
        say("openMHA connected (pid %d)", (int)client_pid);
        return 0;
    }
    if (rx.type == GUARD_MSG_BLOCK) {
        if (info->scoid != client_scoid) {
            MsgError(rcvid, EPERM);
            return 0;
        }
        if (info->srcmsglen != (ssize_t)sizeof rx.m || rx.m.h.channels != LAB_CHANNELS ||
            rx.m.h.frames != LAB_PERIOD) {
            MsgError(rcvid, EINVAL);
            drop_client("sent a malformed block");
            return 0;
        }
        pending = rcvid;
        replied_at = 0;
        if (awaiting && rx.m.h.seq == await_seq) {
            memcpy(proc_f, rx.m.data, sizeof proc_f);
            awaiting = 0;
            return 1;
        }
        ++late; /* too late for its block, which was already played from the fallback */
        return 0;
    }
    MsgError(rcvid, ENOSYS);
    return 0;
}

/* Receives until the awaited block arrives or timeout_ms passes; 0 handles only what is queued. */
static int receive(double timeout_ms)
{
    double end = now() + timeout_ms / 1000.0;
    for (;;) {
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
    }
}

static void give_input(void)
{
    struct guard_hdr h = { GUARD_MSG_BLOCK, LAB_CHANNELS, LAB_PERIOD, (uint32_t)blocks, GUARD_MAGIC };
    iov_t iov[2];
    SETIOV(&iov[0], &h, sizeof h);
    SETIOV(&iov[1], in_f, sizeof in_f);
    int rcvid = pending;
    pending = 0;
    if (MsgReplyv(rcvid, EOK, iov, 2) == -1)
        return; /* the client is gone; its disconnect pulse follows */
    awaiting = 1;
    await_seq = (uint32_t)blocks;
    replied_at = now();
}

static void set_mode(int got)
{
    if (got && !processing) {
        last_fb_ms = (double)fb_blocks * BLOCK_MS;
        if (last_fb_ms > longest_fb_ms)
            longest_fb_ms = last_fb_ms;
        say("openMHA output again after %.0f ms of fallback (%ld blocks); no block was silent", last_fb_ms,
            fb_blocks);
        processing = 1;
        write_status();
    } else if (!got && processing) {
        say("no output from openMHA for block %ld: playing the input at %.1f dB, limited to %g", blocks,
            (double)fb_gain_db, (double)ceiling);
        processing = 0;
        fb_blocks = 0;
        write_status();
    }
    if (!got)
        ++fb_blocks;
}

static void watchdog(void)
{
    if (client_pid > 0 && replied_at > 0 && (now() - replied_at) * 1000.0 > watchdog_ms) {
        say("openMHA (pid %d) has not answered for %.0f ms: stopping it so SLM starts a new one", (int)client_pid,
            watchdog_ms);
        kill(client_pid, SIGKILL);
        ++kills;
        replied_at = 0; /* its disconnect pulse follows */
        write_status();
    }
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

int main(int argc, char **argv)
{
    int c;
    while ((c = getopt(argc, argv, "n:c:g:d:w:u:p:s:l:D:")) != -1) {
        switch (c) {
        case 'n': name = optarg; break;
        case 'c': ceiling = strtof(optarg, NULL); break;
        case 'g': fb_gain_db = strtof(optarg, NULL); break;
        case 'd': deadline_ms = atof(optarg); break;
        case 'w': watchdog_ms = atof(optarg); break;
        case 'u': client_uid = (uid_t)atoi(optarg); break;
        case 'p': prio = atoi(optarg); break;
        case 's': status_path = optarg; break;
        case 'l': log_path = optarg; break;
        case 'D': dev = optarg; break;
        default:
            fprintf(stderr, "usage: %s [-n name] [-c ceiling] [-g fallback dB] [-d deadline ms] [-w watchdog ms] "
                            "[-u uid] [-p priority] [-s status] [-l log] [-D device]\n", argv[0]);
            return 1;
        }
    }
    if (!(ceiling > 0.0f && ceiling <= 1.0f) || !(fb_gain_db <= 0.0f) || !(deadline_ms > 0) ||
        !(watchdog_ms >= BLOCK_MS)) {
        fprintf(stderr, "hearing-guard: need 0 < ceiling <= 1, fallback gain <= 0 dB, deadline > 0, "
                        "watchdog >= one block\n");
        return 1;
    }
    fb_gain = powf(10.0f, fb_gain_db / 20.0f);
    signal(SIGPIPE, SIG_IGN);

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
        "SCHED_FIFO %d, client uid %d", getpid(), LAB_PERIOD, deadline_ms, watchdog_ms, (double)ceiling,
        (double)fb_gain_db, prio, (int)client_uid);
    write_status();

    int failed = 0;
    const struct timespec pause = { 0, 10000000 };
    start(in, out);
    for (;;) {
        int err = lab_xfer(in, s16_in, 1);
        if (err == 0) {
            double t0 = now();
            ++blocks;
            guard_from_s16(s16_in, in_f, N);
            receive(0); /* connects, pulses, hellos and late answers that are already queued */
            int got = 0;
            if (pending)
                give_input();
            if (awaiting)
                got = receive(deadline_ms - (now() - t0) * 1000.0);
            awaiting = 0; /* an answer for this block from now on is late */
            if (got) {
                memcpy(out_f, proc_f, sizeof out_f);
                ++processed;
            } else {
                guard_fallback(in_f, out_f, N, fb_gain);
                ++fallback;
            }
            set_mode(got);
            clamped += guard_limit_block(out_f, N, ceiling);
            guard_to_s16(out_f, s16_out, N);
            err = lab_xfer(out, s16_out, 0);
            watchdog();
            if (blocks % 25 == 0)
                write_status();
        }
        if (err) {
            ++dev_restarts;
            if (err != -EPIPE)
                say("sound device: %s, restarting it", snd_strerror(err));
            if (++failed > 50) { /* io-snd is gone: exit, and SLM restarts us with it */
                say("no sound device after 50 tries, exiting");
                write_status();
                return 2;
            }
            nanosleep(&pause, NULL);
            start(in, out);
            continue;
        }
        failed = 0;
    }
}
