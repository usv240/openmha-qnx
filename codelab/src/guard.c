/*
 * guard.c - owns the sound device and never lets it go silent.
 *
 * A processing client (proc.c) connects by name and exchanges one block per period with the guard:
 *   client  MsgSend(its output for block n)  ->  guard replies with input block n+1
 * Each 16 ms block the guard reads the input, replies to the waiting client with it, and waits for the
 * processed block until a deadline (MsgReceive with TimerTimeout). It plays the processed block if it
 * came in time, and otherwise the input itself. Either way every sample is limited to half of full
 * scale. So a client that crashes, hangs or is late costs processing, never sound.
 *
 * Usage: guard [deadline ms, default 12]
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o guard guard.c -lasound
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"
#include "labmsg.h"

#include <pthread.h>
#include <sched.h>
#include <stdlib.h>
#include <string.h>
#include <sys/dispatch.h>
#include <sys/iomsg.h>
#include <sys/neutrino.h>

#define N (LAB_PERIOD * LAB_CHANNELS)
#define LIMIT 16384 /* half of full scale */
_Static_assert(N == LAB_MSG_SAMPLES, "labmsg.h and labpcm.h disagree on the block size");

static double now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec / 1e9;
}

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
    double deadline_ms = argc > 1 ? atof(argv[1]) : 12;

    /* The guard runs above the processing, so the processing can never starve it. */
    struct sched_param sp = { .sched_priority = 53 };
    if (pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp) != 0) {
        fprintf(stderr, "guard: cannot set SCHED_FIFO 53\n");
        return 1;
    }

    /* Our own channel: with _NTO_CHF_FIXED_PRIORITY a message from a lower-priority client does not
     * lower this thread to the client's priority. The UNBLOCK and DISCONNECT flags make the kernel
     * send us a pulse when a client is being killed or has gone. name_attach() publishes the channel
     * as /dev/name/local/lab-guard, where name_open() finds it. */
    int chid = ChannelCreate(_NTO_CHF_FIXED_PRIORITY | _NTO_CHF_UNBLOCK | _NTO_CHF_DISCONNECT);
    dispatch_t *dpp = chid == -1 ? NULL : dispatch_create_channel(chid, DISPATCH_FLAG_NOLOCK);
    if (!dpp || !name_attach(dpp, LAB_GUARD_NAME, 0)) {
        perror("guard: name_attach");
        return 1;
    }
    snd_pcm_t *in = lab_open("default", SND_PCM_STREAM_CAPTURE);
    snd_pcm_t *out = in ? lab_open("default", SND_PCM_STREAM_PLAYBACK) : NULL;
    if (!out)
        return 1;
    printf("guard: pid %d, deadline %.0f ms of each %d ms block\n", getpid(), deadline_ms,
           LAB_PERIOD * 1000 / LAB_RATE);
    fflush(stdout);

    static struct lab_block inb, outb;
    static union {
        uint16_t type;
        struct _pulse pulse;
        struct lab_block b;
    } m;
    int client = 0;       /* rcvid of a client that is waiting for its next input block */
    int client_scoid = 0; /* its connection: one client at a time */
    long blocks = 0, processed = 0, fallback = 0, run = 0;
    int was_fallback = 1;
    double next_report = now() + 10;
    start(in, out);

    for (;;) {
        if (lab_xfer(in, inb.pcm, 1)) {
            start(in, out);
            continue;
        }
        inb.type = LAB_MSG_BLOCK;
        inb.seq = (uint32_t)++blocks;
        double end = now() + deadline_ms / 1000;

        /* Hand the input to the client that is waiting for it, then wait for its answer. */
        int waiting = 0, got = 0;
        if (client) {
            MsgReply(client, EOK, &inb, sizeof inb);
            client = 0;
            waiting = 1;
        }
        for (int polled = 0;;) {
            double left = waiting && !got ? end - now() : 0; /* 0: only what is already queued */
            if (left <= 0 && polled++ >= 16)
                break; /* a sender that keeps the queue full must not hold up the next block */
            uint64_t ns = left > 0 ? (uint64_t)(left * 1e9) : 0;
            TimerTimeout(CLOCK_MONOTONIC, _NTO_TIMEOUT_RECEIVE, NULL, &ns, NULL);
            struct _msg_info info;
            int rcvid = MsgReceive(chid, &m, sizeof m, &info);
            if (rcvid == -1)
                break; /* the deadline passed, or nothing was queued */
            if (rcvid == 0) { /* a pulse from the kernel */
                if (m.pulse.code == _PULSE_CODE_DISCONNECT) { /* a connection has gone */
                    if (m.pulse.scoid == client_scoid) { /* our client: stop waiting for it */
                        client_scoid = 0;
                        client = 0;
                        waiting = 0;
                    }
                    ConnectDetach(m.pulse.scoid);
                } else if (m.pulse.code == _PULSE_CODE_UNBLOCK) { /* the client is being killed */
                    if (client == m.pulse.value.sival_int)
                        client = 0;
                    MsgError(m.pulse.value.sival_int, EINTR);
                }
                continue;
            }
            if (m.type == _IO_CONNECT) { /* name_open() */
                MsgReply(rcvid, EOK, NULL, 0);
                continue;
            }
            if (m.type != LAB_MSG_BLOCK || info.msglen != (ssize_t)sizeof m.b) {
                MsgError(rcvid, EINVAL); /* not a whole block */
                continue;
            }
            if (client_scoid && info.scoid != client_scoid) {
                MsgError(rcvid, EBUSY); /* another client is connected */
                continue;
            }
            client_scoid = info.scoid;
            client = rcvid; /* it is now blocked until we reply with its next input */
            if (waiting && m.b.seq == inb.seq) {
                memcpy(outb.pcm, m.b.pcm, sizeof outb.pcm);
                got = 1;
            } else if (!waiting) { /* a new client, or a late answer: give it this block now */
                MsgReply(client, EOK, &inb, sizeof inb);
                client = 0;
                waiting = 1;
            }
        }

        int16_t *play = got ? outb.pcm : inb.pcm; /* the processed block, or the input itself */
        for (int i = 0; i < N; ++i)
            play[i] = play[i] > LIMIT ? LIMIT : play[i] < -LIMIT ? -LIMIT : play[i];
        if (got) {
            ++processed;
            if (was_fallback && blocks > 1)
                printf("guard: block %ld: processed audio again after %ld blocks (%ld ms) of fallback, none silent\n",
                       blocks, run, run * LAB_PERIOD * 1000 / LAB_RATE);
            was_fallback = 0;
            run = 0;
        } else {
            ++fallback;
            ++run;
            if (!was_fallback)
                printf("guard: block %ld: no answer in time, playing the input itself\n", blocks);
            was_fallback = 1;
        }
        fflush(stdout);
        if (lab_xfer(out, play, 0))
            start(in, out);
        if (now() >= next_report) {
            printf("guard: %ld blocks played: %ld processed, %ld fallback\n", blocks, processed, fallback);
            fflush(stdout);
            next_report += 10;
        }
    }
}
