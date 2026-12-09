/*
 * hda_statests_shim.c - LD_PRELOAD shim so QNX's sndrv-ctrl-intel_hda.so finds
 * the codec on QEMU's emulated ICH9 HDA controller.
 *
 * Why: on real hardware a codec sets its STATESTS bit after the controller
 * LEAVES reset. QEMU's intel-hda model sets the bit when the controller ENTERS
 * reset. The QNX driver enters reset, clears STATESTS, waits ~150 us with
 * nanospin_ns(), then leaves reset, so under QEMU the bit is gone and the
 * driver reports "Codec count = 0".
 *
 * Fix: wrap nanospin_ns(). On the first call made while the controller is in
 * reset (GCTL.CRST == 0) with STATESTS already cleared, write GCTL = 0 once more. The controller is already
 * in reset, so nothing is lost, and QEMU sets the codec bits again before the
 * driver reads them. On real hardware the extra write is harmless.
 *
 * Use:  LD_PRELOAD=/path/hda_statests_shim.so io-snd -c hda.conf
 * Logs one line to stderr when it acts. Set HDA_SHIM_QUIET=1 to silence it.
 */
#include <dlfcn.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <sys/mman.h>
#include <pci/pci.h>

#define HDA_GCTL     0x08
#define HDA_STATESTS 0x0e
#define HDA_CORBWP   0x48
#define HDA_CORBRP   0x4a
#define HDA_CORBCTL  0x4c
#define HDA_RIRBWP   0x58
#define HDA_RINTCNT  0x5a
#define HDA_RIRBCTL  0x5c
#define HDA_RIRBSTS  0x5d
#define HDA_BAR_LEN  0x4000

#define R8(o)  (*(volatile uint8_t  *)(hda_regs + (o)))
#define R16(o) (*(volatile uint16_t *)(hda_regs + (o)))
#define R32(o) (*(volatile uint32_t *)(hda_regs + (o)))

static volatile uint8_t *hda_regs;
static int done, tried, rintcnt_fixed, dumped;

static const struct { uint16_t vid, did; } hda_ids[] = {
    { 0x8086, 0x293e },   /* ICH9: qemu -device ich9-intel-hda */
    { 0x8086, 0x293f },
};

static void map_hda(void)
{
    tried = 1;
    for (unsigned i = 0; i < sizeof hda_ids / sizeof hda_ids[0]; i++) {
        pci_bdf_t bdf = pci_device_find(0, hda_ids[i].vid, hda_ids[i].did, PCI_CCODE_ANY);
        if (bdf == PCI_BDF_NONE)
            continue;
        uint32_t lo = 0, hi = 0;
        if (pci_device_cfg_rd32(bdf, 0x10, &lo) != PCI_ERR_OK)
            continue;
        uint64_t phys = lo & ~0xfULL;
        if ((lo & 0x6) == 0x4 && pci_device_cfg_rd32(bdf, 0x14, &hi) == PCI_ERR_OK)
            phys |= (uint64_t)hi << 32;          /* 64-bit BAR */
        void *p = mmap_device_memory(NULL, HDA_BAR_LEN, PROT_READ | PROT_WRITE | PROT_NOCACHE, 0, phys);
        if (p != MAP_FAILED)
            hda_regs = p;
        return;
    }
}

int nanospin_ns(unsigned long nsec)
{
    static int (*real)(unsigned long);
    if (!real)
        real = (int (*)(unsigned long))dlsym(RTLD_NEXT, "nanospin_ns");

    if (!tried)
        map_hda();
    if (!hda_regs)
        return real(nsec);

    /* 1. STATESTS: re-assert reset while in reset with STATESTS cleared. */
    if (!done && (R32(HDA_GCTL) & 1) == 0 && R16(HDA_STATESTS) == 0) {
        R32(HDA_GCTL) = 0;
        done = 1;
        if (!getenv("HDA_SHIM_QUIET"))
            fprintf(stderr, "hda_statests_shim: re-asserted reset, STATESTS=0x%x\n", R16(HDA_STATESTS));
    }

    /* 2. RINTCNT: the spec reads 0 as 256 responses; QEMU reads it as 0 and stops the
     *    command ring. Once the controller runs and the rings are on, set it to 0xff
     *    and kick the command ring by rewriting CORBWP with its own value. */
    if (done && (R32(HDA_GCTL) & 1) && (R8(HDA_CORBCTL) & 2) && (R8(HDA_RIRBCTL) & 2)) {
        if (!dumped && !getenv("HDA_SHIM_QUIET")) {
            dumped = 1;
            fprintf(stderr, "hda_statests_shim: CORBWP=%u CORBRP=%u CORBCTL=0x%x RIRBWP=%u RINTCNT=%u RIRBCTL=0x%x RIRBSTS=0x%x\n",
                    R16(HDA_CORBWP), R16(HDA_CORBRP), R8(HDA_CORBCTL), R16(HDA_RIRBWP),
                    R16(HDA_RINTCNT), R8(HDA_RIRBCTL), R8(HDA_RIRBSTS));
            R16(HDA_RINTCNT) = 0xff;
            R16(HDA_CORBWP) = R16(HDA_CORBWP);
            fprintf(stderr, "hda_statests_shim: after CORBWP rewrite: CORBRP=%u RIRBWP=%u RIRBSTS=0x%x\n",
                    R16(HDA_CORBRP), R16(HDA_RIRBWP), R8(HDA_RIRBSTS));
        }
        if (!rintcnt_fixed && R16(HDA_RINTCNT) == 0) {
            R16(HDA_RINTCNT) = 0xff;
            rintcnt_fixed = 1;
            R16(HDA_CORBWP) = R16(HDA_CORBWP);
            if (!getenv("HDA_SHIM_QUIET"))
                fprintf(stderr, "hda_statests_shim: RINTCNT 0 -> 255, RIRBWP now %u\n", R16(HDA_RIRBWP));
        }
    }
    return real(nsec);
}
