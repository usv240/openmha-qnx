/*
 * hearing-scene - listens to the input, decides what kind of place the wearer is in, and asks /dev/mha
 * for the hearing program that suits it. The model proposes; /dev/mha decides.
 *
 * It maps hearing-guard's input blocks read-only from shared memory (scene_ring.h), computes the features
 * in scene_features.h every half second over the last second, and runs the small network in
 * scene_model.h (written by train.py): quiet, everyday, noisy or music, one per program in target/hearing.
 * When one scene has led the averaged probabilities for -H seconds with at least -c confidence, it writes
 * that program's compression table to /dev/mha, as the wearer's own "hearing program" command would. It
 * runs as its own user, below the audio priorities, holds no openMHA token and has no other way to change
 * a setting: mha-resmgr checks its writes against the same fitted limits as anybody else's, and a table
 * outside them is refused with EPERM and never reaches openMHA. If the classifier is wrong, the wearer
 * gets another permitted program, never an unsafe one; if it crashes or hangs, the sound does not notice.
 *
 * The wearer stays in charge: if the program in openMHA is not the last one hearing-scene set, someone
 * chose it by hand, and hearing-scene leaves it alone for -m seconds. "hearing auto off" (the file -o)
 * stops it changing anything until removed.
 *
 * Usage: hearing-scene [-d /dev/mha] [-s status file] [-o off file] [-H hold s] [-c confidence]
 *                      [-m manual hold s] [-P scene=table]... [-u guard uid] [-n]
 *        hearing-scene -1 scene [-P scene=table]...   apply one scene's program once and exit
 *                                                     (0 applied, 2 refused by /dev/mha, 1 error)
 *        hearing-scene -f file.raw                    classify a raw 48 kHz stereo s16 file, print the
 *                                                     decisions (also builds on the host)
 *   -n  decide and report, but change nothing
 *   -u  use the shared memory only if this user (hearing-guard's) owns it; it must never be writable by
 *       group or others in any case
 * Defaults: /dev/mha, /tmp/hearing-scene.status, /tmp/hearing-scene.off, 3 s, 0.6, 300 s.
 *
 * SPDX-License-Identifier: AGPL-3.0-or-later
 */
#include "scene_features.h"
#include "scene_model.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "scene_ring.h"
#endif

#define GTDATA "mha.mhachain.overlapadd.mhachain.dc.gtdata"
#define AVG 6 /* decisions averaged: 3 s */

/* The programs of target/hearing, in scene_class order. */
static const char *table[SCENE_NCLASS] = {
    "[[20 14 4];[30 20 8];[20 14 4];[30 20 8]]", /* quiet */
    "[[15 10 0];[25 15 5];[15 10 0];[25 15 5]]", /* everyday */
    "[[5 0 -6];[20 10 0];[5 0 -6];[20 10 0]]",   /* noisy */
    "[[10 8 4];[12 10 6];[10 8 4];[12 10 6]]",   /* music */
};

static const char *dev = "/dev/mha", *status_path = "/tmp/hearing-scene.status", *off_path = "/tmp/hearing-scene.off";
static double hold_s = 3.0, conf_min = 0.6, manual_s = 300.0;
static int dry, guard_uid = -1;

static void classify(const float *f, float *p)
{
    float x[SCENE_NFEAT], h[SCENE_HIDDEN], z[SCENE_NCLASS], mx = -1e30f, sum = 0;
    for (int i = 0; i < SCENE_NFEAT; ++i)
        x[i] = (f[i] - scene_mean[i]) / scene_sd[i];
    for (int j = 0; j < SCENE_HIDDEN; ++j) {
        float a = scene_b1[j];
        for (int i = 0; i < SCENE_NFEAT; ++i)
            a += scene_w1[j][i] * x[i];
        h[j] = tanhf(a);
    }
    for (int k = 0; k < SCENE_NCLASS; ++k) {
        float a = scene_b2[k];
        for (int j = 0; j < SCENE_HIDDEN; ++j)
            a += scene_w2[k][j] * h[j];
        z[k] = a;
        if (a > mx)
            mx = a;
    }
    for (int k = 0; k < SCENE_NCLASS; ++k)
        sum += p[k] = expf(z[k] - mx);
    for (int k = 0; k < SCENE_NCLASS; ++k)
        p[k] /= sum;
}

/* Averaging and hysteresis: returns the scene to switch to, or -1. */
struct decider {
    float hist[AVG][SCENE_NCLASS], avg[SCENE_NCLASS];
    int n, lead, lead_for;
};

static int decide(struct decider *d, const float *p, int current)
{
    memcpy(d->hist[d->n % AVG], p, sizeof d->hist[0]);
    ++d->n;
    int m = d->n < AVG ? d->n : AVG, best = 0;
    for (int k = 0; k < SCENE_NCLASS; ++k) {
        d->avg[k] = 0;
        for (int i = 0; i < m; ++i)
            d->avg[k] += d->hist[i][k] / m;
        if (d->avg[k] > d->avg[best])
            best = k;
    }
    d->lead_for = best == d->lead ? d->lead_for + 1 : 1;
    d->lead = best;
    double held = d->lead_for * (double)SCENE_HOP * SCENE_FRAMES / SCENE_RATE;
    return best != current && held >= hold_s && d->avg[best] >= conf_min ? best : -1;
}

static int scene_index(const char *s)
{
    for (int k = 0; k < SCENE_NCLASS; ++k)
        if (!strcmp(s, scene_class[k]))
            return k;
    return -1;
}

#ifndef _WIN32
static void stamp(void)
{
    time_t t = time(NULL);
    char b[32];
    strftime(b, sizeof b, "%H:%M:%S", localtime(&t));
    printf("%s ", b);
}

static double now(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* One line to /dev/mha; the manager's reply (or refusal) in reply. Returns 0, or the errno of write(). */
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

/* Which program openMHA runs now: its index, -2 if none of ours (set by hand), -1 if it cannot be read. */
static int current_program(void)
{
    char reply[1024], q[128];
    snprintf(q, sizeof q, "%s?val\n", GTDATA);
    if (mha_line(q, reply, sizeof reply) != 0)
        return -1;
    float got[16], want[16];
    int ng = 0;
    for (char *s = reply; *s && ng < 16;) {
        char *e;
        float v = strtof(s, &e);
        if (e != s && (s == reply || strchr("[ ;", s[-1]))) {
            got[ng++] = v;
            s = e;
        } else {
            ++s;
        }
    }
    if (ng != 12)
        return -1;
    for (int k = 0; k < SCENE_NCLASS; ++k) {
        int nw = 0, same = 1;
        for (const char *s = table[k]; *s && nw < 16;) {
            char *e;
            float v = strtof(s, &e);
            if (e != s) {
                want[nw++] = v;
                s = e;
            } else {
                ++s;
            }
        }
        for (int i = 0; i < 12 && same; ++i)
            same = nw == 12 && got[i] == want[i];
        if (same)
            return k;
    }
    return -2;
}

/* Ask /dev/mha for scene k's program: 0 applied, else the errno (EPERM: refused by the fitted limits). */
static int apply(int k, char *why, size_t n)
{
    char line[512], reply[1024];
    snprintf(line, sizeof line, "%s=%s\n", GTDATA, table[k]);
    int err = mha_line(line, reply, sizeof reply);
    char *nl = strchr(reply, '\n');
    if (nl)
        *nl = '\0';
    snprintf(why, n, "%.200s", reply);
    return err;
}

static struct scene_ring *map_ring(void)
{
    int fd = shm_open(SCENE_RING_NAME, O_RDONLY, 0);
    if (fd == -1)
        return NULL;
    /* Only the guard's: an object someone else made could feed the classifier anything. */
    struct stat sb;
    if (fstat(fd, &sb) != 0 || (guard_uid >= 0 && sb.st_uid != (uid_t)guard_uid) || (sb.st_mode & 022)) {
        static int said;
        if (!said++) {
            stamp();
            printf("%s belongs to uid %d, mode %03o: not the guard's, not used\n", SCENE_RING_NAME,
                   (int)sb.st_uid, (unsigned)(sb.st_mode & 0777));
            fflush(stdout);
        }
        close(fd);
        return NULL;
    }
    void *p = mmap(NULL, sizeof(struct scene_ring), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (p == MAP_FAILED)
        return NULL;
    struct scene_ring *r = p;
    if (r->magic != SCENE_RING_MAGIC || r->frames != SCENE_FRAMES || r->rate != SCENE_RATE) {
        munmap(p, sizeof *r);
        return NULL;
    }
    return r;
}

static long changes, refused, decisions;

static void write_status(const float *p, const struct decider *d, int prog, const char *state)
{
    char tmp[256];
    snprintf(tmp, sizeof tmp, "%s.new", status_path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return;
    fprintf(f, "scene %s\nconfidence %.2f\nprobabilities", scene_class[d->lead], d->avg[d->lead]);
    for (int k = 0; k < SCENE_NCLASS; ++k)
        fprintf(f, " %s %.2f", scene_class[k], p[k]);
    fprintf(f, "\nprogram %s\nstate %s\nchanges %ld\nrefused %ld\ndecisions %ld\npid %d\n",
            prog >= 0 ? scene_class[prog] : prog == -2 ? "set by hand" : "unknown", state, changes, refused,
            decisions, (int)getpid());
    fclose(f);
    rename(tmp, status_path);
}

static _Noreturn void run(void)
{
    struct scene_ring *ring = NULL;
    struct scene_tracker t;
    struct decider d;
    memset(&d, 0, sizeof d);
    scene_reset(&t);
    uint64_t next = 0, last_seq = 0;
    double last_new = now(), paused_until = 0;
    int ours = -1;  /* the program hearing-scene last set */
    int noted = -1; /* the last scene logged while changes are held, so it is logged once */
    float block[SCENE_FRAMES], f[SCENE_NFEAT], p[SCENE_NCLASS];
    stamp();
    printf("pid %d, uid %d: hold %.1f s, confidence %.2f, wearer's choice kept %.0f s%s\n", (int)getpid(),
           (int)getuid(), hold_s, conf_min, manual_s, dry ? ", dry run (changes nothing)" : "");
    fflush(stdout);
    for (;;) {
        if (!ring) {
            if (!(ring = map_ring())) {
                sleep(1);
                continue;
            }
            next = atomic_load_explicit(&ring->seq, memory_order_acquire);
            last_seq = next;
            last_new = now();
            scene_reset(&t);
            stamp();
            printf("listening to %s\n", SCENE_RING_NAME);
            fflush(stdout);
        }
        uint64_t seq = atomic_load_explicit(&ring->seq, memory_order_acquire);
        if (seq != last_seq) {
            last_seq = seq;
            last_new = now();
        } else if (now() - last_new > 2.0) { /* the guard is gone, or made a new object: map it again */
            munmap(ring, sizeof *ring);
            ring = NULL;
            continue;
        }
        if (seq - next > SCENE_RING_SLOTS - 8) { /* fell behind (or the guard restarted): start over */
            next = seq - SCENE_WIN;
            scene_reset(&t);
        }
        for (; next < seq; ++next) {
            memcpy(block, ring->block[next % SCENE_RING_SLOTS], sizeof block);
            if (atomic_load_explicit(&ring->seq, memory_order_acquire) - next >= SCENE_RING_SLOTS)
                continue; /* overwritten while copying */
            if (!scene_push(&t, block, f))
                continue;
            classify(f, p);
            ++decisions;
            int prog = current_program();
            const char *state = "auto";
            if (prog == -2 || (prog >= 0 && ours >= 0 && prog != ours)) {
                if (paused_until < now()) {
                    stamp();
                    printf("the wearer chose a program by hand: no automatic change for %.0f s\n", manual_s);
                }
                paused_until = now() + manual_s;
                ours = prog;
            }
            int want = decide(&d, p, prog);
            if (access(off_path, F_OK) == 0)
                state = "off";
            else if (paused_until > now())
                state = "paused";
            else if (dry)
                state = "dry";
            int held = strcmp(state, "auto") != 0;
            if (want >= 0 && prog != -1 && !(held && want == noted)) {
                stamp();
                printf("scene %s (%.2f, %.1f s)", scene_class[want], d.avg[want],
                       d.lead_for * (double)SCENE_HOP * SCENE_FRAMES / SCENE_RATE);
                noted = want;
                if (held) {
                    printf(": %s, program left at %s\n", state, prog >= 0 ? scene_class[prog] : "the wearer's");
                } else {
                    char why[256];
                    int err = apply(want, why, sizeof why);
                    if (!err) {
                        ++changes;
                        ours = prog = want;
                        printf(": program %s\n", scene_class[want]);
                    } else {
                        ++refused;
                        printf(": /dev/mha refused program %s (%s): %s\n", scene_class[want], strerror(err), why);
                    }
                }
                fflush(stdout);
            }
            write_status(p, &d, prog, state);
        }
        usleep(100000);
    }
}
#endif

/* -f: classify a file offline (raw 48 kHz stereo s16, as hearing-guard -t file: plays). */
static int offline(const char *path)
{
    FILE *in = fopen(path, "rb");
    if (!in) {
        perror(path);
        return 1;
    }
    struct scene_tracker t;
    struct decider d;
    memset(&d, 0, sizeof d);
    scene_reset(&t);
    int16_t s[SCENE_FRAMES * 2];
    float block[SCENE_FRAMES], f[SCENE_NFEAT], p[SCENE_NCLASS];
    int prog = 1, count[SCENE_NCLASS] = { 0 };
    long blocks = 0;
    while (fread(s, sizeof s, 1, in) == 1) {
        for (int i = 0; i < SCENE_FRAMES; ++i)
            block[i] = 0.5f * (s[2 * i] + s[2 * i + 1]) / 32768.0f;
        ++blocks;
        if (!scene_push(&t, block, f))
            continue;
        classify(f, p);
        int want = decide(&d, p, prog);
        ++count[d.lead];
        printf("%6.1f s  %-8s", blocks * (double)SCENE_FRAMES / SCENE_RATE, scene_class[d.lead]);
        for (int k = 0; k < SCENE_NCLASS; ++k)
            printf(" %s %.2f", scene_class[k], p[k]);
        if (want >= 0) {
            prog = want;
            printf("  -> program %s", scene_class[want]);
        }
        putchar('\n');
    }
    fclose(in);
    printf("averaged scene:");
    for (int k = 0; k < SCENE_NCLASS; ++k)
        printf(" %s %d", scene_class[k], count[k]);
    printf(" (decisions); program at the end: %s\n", scene_class[prog]);
    return 0;
}

int main(int argc, char **argv)
{
    const char *file = NULL, *once = NULL;
    int c;
    umask(022); /* its status file: readable by all, written by this user only */
    while ((c = getopt(argc, argv, "d:s:o:H:c:m:P:n1:f:u:")) != -1) {
        switch (c) {
        case 'u': guard_uid = atoi(optarg); break;
        case 'd': dev = optarg; break;
        case 's': status_path = optarg; break;
        case 'o': off_path = optarg; break;
        case 'H': hold_s = atof(optarg); break;
        case 'c': conf_min = atof(optarg); break;
        case 'm': manual_s = atof(optarg); break;
        case 'n': dry = 1; break;
        case '1': once = optarg; break;
        case 'f': file = optarg; break;
        case 'P': {
            char *eq = strchr(optarg, '=');
            int k = -1;
            if (eq) {
                *eq = '\0';
                k = scene_index(optarg);
            }
            if (k < 0) {
                fprintf(stderr, "hearing-scene: -P wants scene=table, scene one of quiet everyday noisy music\n");
                return 1;
            }
            table[k] = eq + 1;
            break;
        }
        default:
            fprintf(stderr, "usage: hearing-scene [-d dev] [-s status] [-o offfile] [-H hold s] [-c confidence] "
                            "[-m manual s] [-P scene=table]... [-n] | -1 scene | -f file.raw\n");
            return 1;
        }
    }
    if (file)
        return offline(file);
#ifdef _WIN32
    (void)once;
    fprintf(stderr, "hearing-scene: only -f works on this system\n");
    return 1;
#else
    if (once) {
        int k = scene_index(once);
        if (k < 0) {
            fprintf(stderr, "hearing-scene: no scene '%s'\n", once);
            return 1;
        }
        char why[256];
        int err = apply(k, why, sizeof why);
        if (err)
            printf("program %s: refused by /dev/mha: %s: %s\n", once, strerror(err), why);
        else
            printf("program %s: applied\n", once);
        return err == EPERM ? 2 : err ? 1 : 0;
    }
    run();
#endif
}
