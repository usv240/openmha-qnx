/*
 * toned.c - a tone player whose level can be changed only through /dev/tone, and only up to a limit.
 *
 *   cat /dev/tone            level 60 (limit 85)
 *   echo 70 > /dev/tone      accepted
 *   echo 95 > /dev/tone      refused with EPERM: above the limit
 *   echo 7e1 > /dev/tone     refused with EINVAL: not a plain whole number
 *
 * Level is in dB with 100 = digital full scale, so level 60 plays at -40 dBFS.
 * Two threads: the audio thread (SCHED_FIFO 50) plays the tone; the main thread is a QNX resource
 * manager that owns the path /dev/tone. The level lives in this process and nowhere else, so there
 * is no way to change it that goes around the check.
 *
 * Usage: toned [limit, default 85] [device]       (run as root: registering a path needs it)
 * Build: qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o toned toned.c -lasound -lm
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "labpcm.h"

#include <math.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>

static _Atomic int level = 60;
static int limit = 85;
static const char *dev = "default";

/* ---------- audio thread ---------- */

static void *play(void *arg)
{
    (void)arg;
    struct sched_param sp = { .sched_priority = 50 };
    pthread_setschedparam(pthread_self(), SCHED_FIFO, &sp);
    snd_pcm_t *pcm = lab_open(dev, SND_PCM_STREAM_PLAYBACK);
    if (!pcm)
        exit(1);
    static int16_t buf[LAB_PERIOD * LAB_CHANNELS];
    const double step = 2.0 * M_PI * 1000.0 / LAB_RATE;
    const struct timespec pause = { 0, 10000000 };
    double phase = 0;
    for (;;) {
        const double amp = 32767.0 * pow(10.0, (atomic_load(&level) - 100) / 20.0); /* read once per block */
        for (int i = 0; i < LAB_PERIOD; ++i) {
            const int16_t s = (int16_t)lrint(amp * sin(phase));
            phase += step;
            if (phase >= 2.0 * M_PI)
                phase -= 2.0 * M_PI;
            for (int c = 0; c < LAB_CHANNELS; ++c)
                buf[i * LAB_CHANNELS + c] = s;
        }
        if (lab_xfer(pcm, buf, 0) < 0) {
            nanosleep(&pause, NULL);
            snd_pcm_prepare(pcm);
        }
    }
    return NULL;
}

/* ---------- resource manager: /dev/tone ---------- */

/* The one parser for a level. It accepts only what it can read without doubt: optional blanks, 1 to 3
 * decimal digits, optional blanks and newline. The number it returns is both what gets checked and what
 * gets used, so the check cannot disagree with the consumer. Returns 0 on success. */
static int parse_level(const char *s, int *out)
{
    int v = 0, digits = 0;
    while (*s == ' ' || *s == '\t')
        ++s;
    for (; *s >= '0' && *s <= '9'; ++s, ++digits)
        v = v * 10 + (*s - '0');
    while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
        ++s;
    if (*s || digits == 0 || digits > 3)
        return -1;
    *out = v;
    return 0;
}

static int io_write(resmgr_context_t *ctp, io_write_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_write_verify(ctp, msg, ocb, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    char text[32];
    size_t nbytes = _IO_WRITE_GET_NBYTES(msg);
    if (nbytes >= sizeof text)
        return EINVAL; /* no valid level is this long */
    /* The data follows the message header; it may not all have arrived with the header. */
    if (resmgr_msgread(ctp, text, nbytes, sizeof msg->i) != (ssize_t)nbytes)
        return EFAULT;
    text[nbytes] = '\0';
    int value;
    if (parse_level(text, &value) != 0)
        return EINVAL;
    if (value > limit) {
        fprintf(stderr, "toned: refused level %d (limit %d)\n", value, limit);
        return EPERM;
    }
    atomic_store(&level, value);
    _IO_SET_WRITE_NBYTES(ctp, (long)nbytes);
    return EOK;
}

static int io_read(resmgr_context_t *ctp, io_read_t *msg, RESMGR_OCB_T *ocb)
{
    int status = iofunc_read_verify(ctp, msg, ocb, NULL);
    if (status != EOK)
        return status;
    if ((msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return ENOSYS;
    char text[64];
    size_t len = (size_t)snprintf(text, sizeof text, "level %d (limit %d)\n", atomic_load(&level), limit);
    size_t off = ocb->offset < (off_t)len ? (size_t)ocb->offset : len;
    size_t n = len - off < _IO_READ_GET_NBYTES(msg) ? len - off : _IO_READ_GET_NBYTES(msg);
    MsgReply(ctp->rcvid, (long)n, text + off, n);
    ocb->offset += (off_t)n;
    return _RESMGR_NOREPLY;
}

int main(int argc, char **argv)
{
    if (argc > 1 && (parse_level(argv[1], &limit) != 0 || limit > 100)) {
        fprintf(stderr, "usage: toned [limit 0..100] [device]\n");
        return 1;
    }
    if (argc > 2)
        dev = argv[2];
    if (atomic_load(&level) > limit)
        atomic_store(&level, limit);

    pthread_t audio;
    if (pthread_create(&audio, NULL, play, NULL) != 0) {
        perror("toned: audio thread");
        return 1;
    }

    static resmgr_connect_funcs_t connect_funcs;
    static resmgr_io_funcs_t io_funcs;
    static iofunc_attr_t attr;
    dispatch_t *dpp = dispatch_create();
    if (!dpp) {
        perror("toned: dispatch_create");
        return 1;
    }
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect_funcs, _RESMGR_IO_NFUNCS, &io_funcs);
    io_funcs.read = io_read;
    io_funcs.write = io_write;
    iofunc_attr_init(&attr, S_IFNAM | 0666, NULL, NULL); /* anyone may try; the rule decides */
    if (resmgr_attach(dpp, NULL, "/dev/tone", _FTYPE_ANY, 0, &connect_funcs, &io_funcs, &attr) == -1) {
        perror("toned: resmgr_attach /dev/tone");
        return 1;
    }
    printf("toned: /dev/tone ready, level %d, limit %d\n", atomic_load(&level), limit);
    fflush(stdout);

    dispatch_context_t *ctp = dispatch_context_alloc(dpp);
    for (;;) {
        dispatch_context_t *next = dispatch_block(ctp);
        if (!next) {
            if (errno == EINTR)
                continue;
            perror("toned: dispatch_block");
            return 1;
        }
        ctp = next;
        dispatch_handler(ctp);
    }
}
