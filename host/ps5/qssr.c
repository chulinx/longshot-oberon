/* (2027-01-01, QSR1) Sony's QSSR upscaler on a base PS5, from the player's own libScePsmlMfsr2b.prx. Nothing of that file is in the title: the player puts it into the title's qssr
   folder. The library writes commands for the GPU; it was made for games that draw with Sony's graphics library, and we draw through a Vulkan driver. So:
     - The file. The console refuses a library marked newer than the title, so a copy with our mark is written beside it (longshot_mfsr2b.prx, made again at each start), and a few
       of its calls come to us: the driver starts Sony's graphics library as version 8 and QSSR wants to start it as 13. It is told that this is done; nothing in a frame of it
       depends on that version. Its memory is a buffer of the engine's (gpu/vk/vk_qssr.cpp), which the driver has mapped for the CPU and the GPU at one address.
     - The commands. They have to run in the middle of the frame, between the chain's passes, and Vulkan has no call for that. The engine records a run of buffer updates there: the
       driver writes those into its command stream as they are, one after another and never apart, each filled with our mark. Just before the stream goes to the console
       (hos_ps5_qssr_before_submit) QSSR's commands are written over them. Were they ever missed, the updates write where nobody reads, and that frame keeps the picture before it.
     - Its constants stay where it wrote them, in the engine's buffer, one of SLOTS places in turn; only the commands are moved.
   What its functions take was found by qssr-bridge (mtp-24) and VI.QSSR (Clippy95), both GPL-3.0; the signed file's form is that of make_fself.py in ps5-payload-sdk (John
   Toernblom, GPL-3.0). Written anew here. */
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <ps5platform/kernel.h>
#include <ps5platform/shm.h>

#include "qssr.h"

int32_t sceKernelLoadStartModule(const char *path, size_t args, const void *argp, uint32_t flags, const void *option, int *result);
int32_t sceKernelDlsym(int32_t module, const char *name, void **at);
int32_t sceKernelGetModuleInfo(int32_t module, void *info);
void hos_log(const char *fmt, ...);
extern uint64_t hos_ps5_direct_own;   /* (win32_ps5.c, ROOM1: the direct memory the title itself holds) */

#define UNIT 0x10000ull
#define CPU_RW (PS5_KERNEL_PROT_CPU_READ | PS5_KERNEL_PROT_CPU_WRITE)
#define GPU_RW (PS5_KERNEL_PROT_GPU_READ | PS5_KERNEL_PROT_GPU_WRITE)
#define FOLDER "/app0/qssr/"
#define COPY FOLDER "longshot_mfsr2b.prx"
#define SDK_OLD 0x08050001u   /* our title's two SDK words (ps5/tools/link.sh --companion-sdk, --module-sdk) */
#define SDK_NEW 0x02000009u
#define MARK_A 0x52535351u    /* ("QSSR": what the updates are filled with) */
#define MARK_B 0xb5297a4du
#define NOTHING 0xffff1000u   /* (a packet of one word that does nothing) */
enum { MOST = 4 << 20, FRAME_WORDS = 0x3000, SLOTS = 8, UPDATE_WORDS = HOS_QSSR_UPDATE / 4, PACKET_WORDS = UPDATE_WORDS + 4, FRONT = 32, BACK = 24, FEWEST = 8 };
#define UPDATE_HEAD (3u << 30 | (UPDATE_WORDS + 2u) << 16 | 0x37u << 8)   /* the driver's packet for one update: WRITE_DATA */
/* behind QSSR's own memory in the block: the commands of the last SLOTS frames as it wrote them, the GPU's clock before and after each, where the updates write */
enum { AT_CLOCKS = SLOTS * FRAME_WORDS * 4, AT_SCRATCH = AT_CLOCKS + 0x1000, BEHIND = 0x80000 };

/* the library's calls that come to us (its jumps to them are changed in the copy) */
enum { INIT, DEFAULTS, DEFAULTS_TOO, MAP, UNMAP, FILL, PROGRAM, PRINTF, PUTS, CALLS };
typedef struct { uint32_t type, flags; uint64_t off, vaddr, paddr, filesz, memsz, align; } Part;
typedef struct { uint32_t name; uint8_t info, other; uint16_t section; uint64_t value, size; } Symbol;
typedef struct { uint64_t off, info; int64_t add; } Reloc;
typedef struct { uint32_t *bottom, *top, *up, *down; void *more, *user; uint32_t reserved, zero; } Commands;   /* Sony's command buffer */

static struct {
    uint8_t *file, *lib;      /* the player's file; the plain library, and then our copy of it */
    size_t file_len, lib_len;
    int was_signed;
    uint32_t init, need, make, drop, draw;   /* its functions, from its start */
    uint32_t data, data_len;  /* its part with the GPU programs */
    uint32_t check, check_off;   /* a place among its constants, and the same in the file: to see that the address is right */
    uint32_t slot[CALLS];     /* where the loader leaves the real functions' addresses */
    uint8_t *base;            /* where it is */
    int64_t shift;            /* its GPU programs run from our copy of them, so far away; 0: from where the loader put them */
    int by_cp;                /* 1: its signals are set back by the command processor, not by a GPU program in Sony's graphics library */
    HosQssr *making;          /* whose memory it asks for now */
} q;
static int state_now;         /* (atomic) */

struct HosQssr {
    uint64_t context;
    uint8_t *memory;
    uint64_t own;             /* (QSSR's own part of it, from its start) */
    uint32_t out_w, out_h, in_w, in_h;
    uint32_t frames;
    uint8_t used[SLOTS];
};
/* A frame between its recording and its hand-over: SLOTS of them */
static struct Slot {
    HosQssr *x;               /* NULL: empty */
    uint32_t seq, n, updates;
    uint32_t words[HOS_QSSR_MOST * PACKET_WORDS];
} *slots;
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;   /* (the slots and the counts, between the recording thread and the one that hands over) */
static uint32_t seq_made;
static int waiting;           /* (atomic) frames recorded and not handed over yet: nothing is looked for while it is 0 */
static uint32_t missed_ever;
static HosQssrCounts counts;
static double gpu_sum, cpu_sum;

#define say(...) hos_log("ps5: QSSR: " __VA_ARGS__)
static int64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (int64_t)t.tv_sec * 1000000000ll + t.tv_nsec; }
/* out of the CPU's cache, for the GPU; or so that the next look reads what the GPU wrote */
static void flush(const void *from, size_t n) {
    uintptr_t at = (uintptr_t)from & ~(uintptr_t)63;
    const uintptr_t end = (uintptr_t)from + n;
    __asm__ volatile("mfence" : : : "memory");
    for (; at < end; at += 64) __asm__ volatile("clflushopt (%0)" : : "r"(at) : "memory");
    __asm__ volatile("mfence" : : : "memory");
}
static uint32_t protection_at(uint64_t at) {
    void *from = NULL, *to = NULL;
    uint32_t prot = 0;
    return sceKernelQueryMemoryProtection((void *)(uintptr_t)at, &from, &to, &prot) == 0 ? prot : 0;
}

/* ---- the calls that come to us ---- */
static void *real_call(int i) {   /* NULL: the console has none */
    uint64_t at = 0;
    memcpy(&at, q.base + q.slot[i], 8);
    return at && at - (uint64_t)(uintptr_t)q.base >= q.lib_len ? (void *)(uintptr_t)at : NULL;
}
static int our_init(uint32_t *state, uint32_t version) { (void)state, (void)version; return 0; }   /* (the driver has started Sony's graphics library) */
/* the graphics library's register defaults for a version. Nothing in a frame of QSSR depends on them (the same commands with an empty list, word for word), but it must be given a list */
static const void *defaults(int which, uint32_t version) {
    static uint64_t none[64];
    static const uint64_t zero[512];
    const void *(*real)(uint32_t) = (const void *(*)(uint32_t))real_call(which);
    const uint8_t *list = real ? real(version) : NULL;
    if (list) return list;
    for (int i = 0; i < 64; i++) none[i] = (uint64_t)(uintptr_t)zero;
    memset(&none[7], 0, 8);   /* (how many: none) */
    return none;
}
static const void *our_defaults(uint32_t version) { return defaults(DEFAULTS, version); }
static const void *our_defaults_too(uint32_t version) { return defaults(DEFAULTS_TOO, version); }
/* its memory: the engine's, which the driver has mapped for the CPU and the GPU already */
static int our_map(void **at, size_t n, int prot, int flags, int64_t phys, size_t align) {
    (void)prot, (void)flags, (void)phys, (void)align;
    if (!q.making || n > q.making->own) return (int)0x8002000c;
    *at = q.making->memory;
    return 0;
}
static int our_unmap(void *at, size_t n) { (void)at, (void)n; return 0; }
/* its signals set back to nothing at the start of each frame (16 bytes over and over, n in all): by a GPU program of the graphics library, or from among its commands by the command
   processor */
static uint32_t *our_fill(Commands *cb, void *to, const void *with, uint32_t n, uint64_t a, uint64_t b) {
    if (!q.by_cp) {
        uint32_t *(*real)(Commands *, void *, const void *, uint32_t, uint64_t, uint64_t) = (uint32_t *(*)(Commands *, void *, const void *, uint32_t, uint64_t, uint64_t))real_call(FILL);
        if (real) return real(cb, to, with, n, a, b);
    }
    const uint32_t words = (n + 15) / 16 * 4;
    if (!words || words > 0x2000 || (size_t)(cb->down - cb->up) < words + 8) return NULL;
    uint32_t *const at = cb->up, *const dma = at + 1 + words;
    const uint64_t source = (uint64_t)(uintptr_t)(at + 1), target = (uint64_t)(uintptr_t)to;
    at[0] = 3u << 30 | (words - 1) << 16 | 0x10u << 8;   /* (a packet that does nothing holds them) */
    for (uint32_t i = 0; i < words; i += 4) memcpy(at + 1 + i, with, 16);
    dma[0] = 0xc0055000u, dma[1] = 1u << 31 | 3u << 29 | 3u << 20;   /* DMA_DATA through the L2 cache, and what follows waits for it */
    dma[2] = (uint32_t)source, dma[3] = (uint32_t)(source >> 32), dma[4] = (uint32_t)target, dma[5] = (uint32_t)(target >> 32), dma[6] = n;
    cb->up = dma + 7;
    return at;
}
static int our_program(void **out, uint8_t *header, const uint8_t *code) {
    int (*real)(void **, void *, const void *) = (int (*)(void **, void *, const void *))real_call(PROGRAM);
    return real ? real(out, header + q.shift, code + q.shift) : -1;
}
static void gather(const char *text) {   /* (the library writes its complaints in pieces) */
    static char line[512];
    static size_t n;
    for (; *text; text++) {
        if (*text != '\n' && n < sizeof line - 1) line[n++] = *text;
        else if (n) line[n] = 0, n = 0, say("the library says: %s", line);
    }
}
static int our_printf(const char *fmt, ...) {
    char text[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(text, sizeof text, fmt, ap);
    va_end(ap);
    gather(text);
    return n;
}
static int our_puts(const char *text) { gather(text), gather("\n"); return 0; }

/* ---- the player's file, and our copy of it ---- */
static uint64_t u64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }
static uint32_t u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint16_t u16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static void put(uint8_t *p, uint64_t v, size_t n) { memcpy(p, &v, n); }
static int parts(void) { return u16(q.lib + 56); }
static Part part(int i) { Part p; memcpy(&p, q.lib + 64 + 56 * (size_t)i, sizeof p); return p; }
static int inside(uint64_t at, uint64_t n, uint64_t len) { return at <= len && n <= len - at; }
/* an address of the library in the file; NULL: n bytes from there are not in it */
static uint8_t *in_file(uint64_t at, uint64_t n) {
    for (int i = 0; i < parts(); i++) {
        const Part p = part(i);
        if (p.type == 1 && at >= p.vaddr && inside(at - p.vaddr, n, p.filesz)) return q.lib + p.off + (at - p.vaddr);
    }
    return NULL;
}
/* between the signed file and the plain one: into = 1 the signed file's parts into the library, 0 the library's (changed) into a copy of the signed file */
static const char *signed_parts(uint8_t *file, int into) {
    const int n = u16(file + 24);
    for (int i = 0; i < n; i++) {
        const uint8_t *e = file + 32 + 32 * (size_t)i;
        const uint64_t kind = u64(e), from = u64(e + 8), size = u64(e + 16);
        const int k = (int)(kind >> 20 & 0xfff);
        if (!(kind & 0x800)) continue;   /* (hashes) */
        if (kind & 0xa) return "it is encrypted: a decrypted one is needed";
        if (k >= parts()) return "its parts make no sense";
        const Part p = part(k);
        if (size != p.filesz || !inside(from, size, q.file_len) || !inside(p.off, size, MOST)) return "its parts make no sense";
        if (into) {
            memcpy(q.lib + p.off, file + from, size);
            if (p.off + size > q.lib_len) q.lib_len = p.off + size;
        } else memcpy(file + from, q.lib + p.off, size);
    }
    return NULL;
}
static const char *open_library(void) {
    uint8_t *f = q.file;
    q.lib = calloc(1, MOST);
    if (!q.lib) return "no memory for it";
    if (q.file_len < 0x1000) return "it is too short";
    if (!memcmp(f, "\x7f" "ELF", 4)) memcpy(q.lib, f, q.file_len), q.lib_len = q.file_len;
    else if (!memcmp(f, "\x54\x14\xf5\xee", 4) || !memcmp(f, "\x4f\x15\x3d\x1d", 4)) {
        const size_t at = 32 + 32 * (size_t)u16(f + 24);
        if (at + 0x1000 > q.file_len || memcmp(f + at, "\x7f" "ELF", 4)) return "it is encrypted: a decrypted one is needed";
        const size_t head = 64 + 56 * (size_t)u16(f + at + 56);
        if (head > 0x1000) return "its parts make no sense";
        memcpy(q.lib, f + at, head);
        memset(q.lib + 40, 0, 8), memset(q.lib + 58, 0, 6);   /* (its sections: of no use to the console) */
        q.was_signed = 1, q.lib_len = head;
        const char *why = signed_parts(f, 1);
        if (why) return why;
    } else return "it is no library of a PS5";
    if (u64(q.lib + 32) != 64 || u16(q.lib + 54) != 56 || parts() < 2 || parts() > 40) return "its parts make no sense";
    for (int i = 0; i < parts(); i++) {
        const Part p = part(i);
        if ((p.type == 1 || p.type == 2 || p.type == 0x61000002) && !inside(p.off, p.filesz, q.lib_len)) return "a part of it is missing";
    }
    return NULL;
}
/* Its functions by their ids, and its jumps to the calls that come to us: each becomes a jump to ours. "mov rax, address; jmp rax" fits into the 16 bytes a jump has */
static const char *prepare_library(void) {
    static const struct { char id[12]; uint32_t *at; } wanted[] = {
        {"qK6Ll0jePDs", &q.init}, {"uRTsFXYzZDM", &q.need}, {"BUEzu5r4sfE", &q.make}, {"SRRwSchoJ8Q", &q.drop}, {"CnQ0Rc59TBY", &q.draw}};
    static const struct { char id[12]; void *to; } ours[CALLS] = {
        {"23LRUSvYu1M", (void *)our_init}, {"2JtWUUiYBXs", (void *)our_defaults}, {"wRbq6ZjNop4", (void *)our_defaults_too}, {"L-Q3LEjIbgA", (void *)our_map}, {"cQke9UuBQOk", (void *)our_unmap},
        {"6nths4DHNrs", (void *)our_fill}, {"f3dg2CSgRKY", (void *)our_program}, {"hcuQgD53UxM", (void *)our_printf}, {"YQ0navp+YIc", (void *)our_puts}};
    uint64_t tag[0x40] = {0};
    int code = -1, marked = 0;
    for (int i = 0; i < parts(); i++) {
        const Part p = part(i);
        if (p.type == 2) for (uint64_t k = 0; k + 16 <= p.filesz; k += 16) { const uint64_t t = u64(q.lib + p.off + k); if (t && t < 0x40) tag[t] = u64(q.lib + p.off + k + 8); }
        if (p.type == 1 && p.flags == 1 && code < 0) code = i;
        if (p.type == 1 && p.flags == 4 && !q.check && p.filesz > 0x2000) q.check = (uint32_t)p.vaddr + 0x1c00, q.check_off = (uint32_t)p.off + 0x1c00;
        if (p.type == 1 && p.flags == 6 && p.filesz > 0x10000) q.data = (uint32_t)p.vaddr, q.data_len = (uint32_t)p.filesz;
        if (p.type == 0x61000002 && p.filesz >= 0x18 && u32(q.lib + p.off + 8) == 0x3c13f4bf) {
            put(q.lib + p.off + 0x10, SDK_OLD, 4), put(q.lib + p.off + 0x14, SDK_NEW, 4), marked = 1;
        }
    }
    const uint8_t *count = in_file(tag[4], 8);
    if (code < 0 || !marked || !q.data || !q.check || !count) return "its parts are not as expected";
    const uint32_t nsym = u32(count + 4);
    if (!in_file(tag[6], 24ull * nsym)) return "its list of names is missing";
    for (uint32_t i = 0; i < nsym; i++) {
        Symbol s;
        memcpy(&s, in_file(tag[6] + 24ull * i, 24), 24);
        const char *name = (const char *)in_file(tag[5] + s.name, 12);
        for (size_t k = 0; name && s.section && k < sizeof wanted / sizeof *wanted; k++) if (!strncmp(name, wanted[k].id, 11)) *wanted[k].at = (uint32_t)s.value;
    }
    for (size_t k = 0; k < sizeof wanted / sizeof *wanted; k++) if (!*wanted[k].at) return "it lacks a function we need (another build of it)";
    for (int t = 0; t < 2; t++) {
        const uint64_t at = tag[t ? 0x17 : 7], n = tag[t ? 2 : 8] / 24;
        for (uint64_t i = 0; i < n && in_file(at + 24 * i, 24); i++) {
            Reloc r;
            Symbol s;
            memcpy(&r, in_file(at + 24 * i, 24), 24);
            const uint8_t *from = in_file(tag[6] + 24 * (r.info >> 32), 24);
            if (((uint32_t)r.info != 7 && (uint32_t)r.info != 6) || !from) continue;
            memcpy(&s, from, 24);
            const char *name = (const char *)in_file(tag[5] + s.name, 12);
            for (int k = 0; name && !s.section && k < CALLS; k++) if (!strncmp(name, ours[k].id, 11)) q.slot[k] = (uint32_t)r.off;
        }
    }
    const Part c = part(code);
    for (int k = 0; k < CALLS; k++) {
        int done = 0;
        for (uint64_t at = 0; at + 16 <= c.filesz && q.slot[k]; at += 16) {
            uint8_t *jump = q.lib + c.off + at;
            if (jump[0] != 0xff || jump[1] != 0x25 || c.vaddr + at + 6 + (int64_t)(int32_t)u32(jump + 2) != q.slot[k]) continue;
            jump[0] = 0x48, jump[1] = 0xb8, put(jump + 2, (uint64_t)(uintptr_t)ours[k].to, 8);
            jump[10] = 0xff, jump[11] = 0xe0, memset(jump + 12, 0xcc, 4), done++;
        }
        if (done != 1) { say("its call %s: %d jumps to it", ours[k].id, done); return "its calls are not as expected"; }
    }
    return NULL;
}
static void sha256(const uint8_t *p, size_t len, uint8_t out[32]) {
    static const uint32_t k[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7,
        0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
        0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
        0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
        0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    const size_t whole = (len + 9 + 63) / 64 * 64;
    for (size_t at = 0; at < whole; at += 64) {
        uint8_t b[64];
        uint32_t w[64], v[8];
        for (size_t i = 0; i < 64; i++) b[i] = at + i < len ? p[at + i] : at + i == len ? 0x80 : 0;
        if (at + 64 == whole) for (int i = 0; i < 8; i++) b[63 - i] = (uint8_t)((uint64_t)len * 8 >> 8 * i);
        for (int i = 0; i < 16; i++) w[i] = (uint32_t)b[4 * i] << 24 | (uint32_t)b[4 * i + 1] << 16 | (uint32_t)b[4 * i + 2] << 8 | b[4 * i + 3];
#define R(x, n) ((x) >> (n) | (x) << (32 - (n)))
        for (int i = 16; i < 64; i++) w[i] = w[i - 16] + (R(w[i - 15], 7) ^ R(w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] + (R(w[i - 2], 17) ^ R(w[i - 2], 19) ^ w[i - 2] >> 10);
        memcpy(v, h, sizeof v);
        for (int i = 0; i < 64; i++) {
            const uint32_t x = v[7] + (R(v[4], 6) ^ R(v[4], 11) ^ R(v[4], 25)) + ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
            const uint32_t y = (R(v[0], 2) ^ R(v[0], 13) ^ R(v[0], 22)) + ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
            memmove(v + 1, v, 28), v[4] += x, v[0] = x + y;
        }
#undef R
        for (int i = 0; i < 8; i++) h[i] += v[i];
    }
    for (int i = 0; i < 32; i++) out[i] = (uint8_t)(h[i / 4] >> (24 - 8 * (i % 4)));
}
/* The library signed for homebrew, in the form of the title's own libc.prx, which this console loads */
static uint8_t *sign_library(size_t *len) {
    static const size_t block = 0x4000;
#define UP(x) (((x) + 15) & ~(size_t)15)
    const size_t head = 64 + 56 * (size_t)parts();
    int n = 0, version = -1;
    size_t data = 0;
    for (int i = 0; i < parts(); i++) {
        const Part p = part(i);
        if (p.type == 0x6fffff01) version = i;
        if (p.type == 1 || p.type == 0x61000010 || p.type == 0x61000000 || p.type == 0x6fffff00) n += 2, data = UP(data + (p.filesz + block - 1) / block * 32 + 15), data = UP(data + p.filesz + 15);
    }
    const size_t info = UP(32 + 32 * (size_t)n + head), header = info + 0x70, meta = 80 * (size_t)n + 0x150;
    uint8_t *out = calloc(1, header + meta + data + 0x1000), *e = out + 32;
    if (!out) return NULL;
    size_t at = header + meta;
    int k = 0;
    for (int i = 0; i < parts(); i++) {
        const Part p = part(i);
        if (p.type != 1 && p.type != 0x61000010 && p.type != 0x61000000 && p.type != 0x6fffff00) continue;
        const size_t hashes = (p.filesz + block - 1) / block * 32, there = inside(p.off, p.filesz, q.lib_len) ? p.filesz : 0;
        put(e, 0x10004u | (uint64_t)(k + 1) << 20, 8), put(e + 8, at, 8), put(e + 16, hashes, 8), put(e + 24, hashes, 8);
        at = UP(at + hashes), e += 32;
        put(e, 0x2804u | (uint64_t)i << 20, 8), put(e + 8, at, 8), put(e + 16, p.filesz, 8), put(e + 24, p.filesz, 8);
        memcpy(out + at, q.lib + p.off, there);
        at = UP(at + p.filesz), e += 32, k += 2;
    }
    memcpy(out, "\x54\x14\xf5\xee\x00\x01\x01\x12\x01\x01\x00\x00", 12);
    put(out + 12, header, 2), put(out + 14, meta, 2), put(out + 16, at, 8), put(out + 24, (uint64_t)n, 2), put(out + 26, 0x22, 2);
    memcpy(out + 32 + 32 * (size_t)n, q.lib, head);
    put(out + info, 0x3100000000000002ull, 8), put(out + info + 8, 1, 8);
    sha256(q.lib, q.lib_len, out + info + 32);
    put(out + info + 0x40, 3, 2);
    put(out + header + 80 * (size_t)n + 48, 0x10000, 4);
    *len = at;
    if (version >= 0) {
        const Part p = part(version);
        if (p.filesz <= 0x1000 && inside(p.off, p.filesz, q.lib_len)) memcpy(out + at, q.lib + p.off, p.filesz), *len = at + p.filesz;
    }
#undef UP
    return out;
}
static uint8_t *read_all(const char *path, size_t *len) {
    const int f = open(path, O_RDONLY);
    struct stat st;
    if (f < 0) return NULL;
    uint8_t *b = fstat(f, &st) == 0 && st.st_size > 0 && st.st_size <= MOST - 0x1000 ? malloc((size_t)st.st_size) : NULL;
    size_t n = 0;
    while (b && n < (size_t)st.st_size) {
        const ssize_t r = read(f, b + n, (size_t)st.st_size - n);
        if (r <= 0) break;
        n += (size_t)r;
    }
    close(f);
    if (b && n != (size_t)st.st_size) free(b), b = NULL;
    *len = n;
    return b;
}
static int write_all(const char *path, const uint8_t *b, size_t len) {
    const int f = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0777);
    size_t n = 0;
    while (f >= 0 && n < len) {
        const ssize_t r = write(f, b + n, len - n);
        if (r <= 0) break;
        n += (size_t)r;
    }
    if (f >= 0) fsync(f), close(f), chmod(path, 0777);
    return n == len;
}
static int32_t load_file(const uint8_t *file, size_t len, const char *what) {
    if (!file || !write_all(COPY, file, len)) { say("the copy could not be written to " COPY " (error %d)", errno); return -1; }
    int result = 0;
    const int32_t h = sceKernelLoadStartModule(COPY, 0, NULL, 0, NULL, &result);
    if (h > 0) say("our copy of it is loaded (%zu bytes, %s)", len, what);
    else say("our copy of it was refused (%s): %#x", what, (unsigned)h);
    return h;
}
static const char *load_library(void) {
    size_t len = 0;
    uint8_t *ours = sign_library(&len);
    int32_t h = load_file(ours, len, "signed as the title's own libc.prx is");
    free(ours);
    if (h <= 0 && q.was_signed && !signed_parts(q.file, 0)) h = load_file(q.file, q.file_len, "in the player's own file");
    if (h <= 0) return "the console does not load it";
    void *at = NULL;
    const int32_t r = sceKernelDlsym(h, "_ZN3sce4Psml6Mfsr2b4initEv", &at);
    if (r == 0 && at) q.base = (uint8_t *)at - q.init;
    struct { uint64_t size; char name[256]; struct { void *at; uint32_t size; int32_t prot; } part[4]; uint32_t n; uint8_t mark[20]; } info = {.size = sizeof info};
    const int32_t i = sceKernelGetModuleInfo(h, &info);
    if (!q.base && i == 0 && info.n) q.base = info.part[0].at;
    if (!q.base || ((uintptr_t)q.base & 0x3fff)) { say("its start: %#x, its parts: %#x, %u", (unsigned)r, (unsigned)i, info.n); return "where it was loaded is not known"; }
    const uint32_t prot = protection_at((uint64_t)(uintptr_t)(q.base + q.check));
    if (!(prot & PS5_KERNEL_PROT_CPU_READ) || memcmp(q.base + q.check, q.lib + q.check_off, 64)) return "it is not where it was said to be";
    return NULL;
}
/* The GPU reads QSSR's programs and their registers where the loader put them, if the system lets it; else from a copy in memory of our own */
static const char *place_programs(void) {
    const uint64_t at = (uint64_t)(uintptr_t)(q.base + q.data), end = at + q.data_len - 1;
    if (!(protection_at(at) & protection_at(end) & PS5_KERNEL_PROT_GPU_READ)) {
        const uint64_t lo = at & ~0x3fffull;
        sceKernelMprotect((void *)(uintptr_t)lo, (size_t)(((end | 0x3fff) + 1) - lo), CPU_RW | PS5_KERNEL_PROT_GPU_READ);
    }
    if (protection_at(at) & protection_at(end) & PS5_KERNEL_PROT_GPU_READ) { flush((void *)(uintptr_t)at, q.data_len); return NULL; }
    const size_t n = (q.data_len + UNIT - 1) & ~(size_t)(UNIT - 1);
    int64_t phys = -1;
    void *place = NULL;
    if (sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), n, UNIT, PS5_KERNEL_DIRECT_TYPE_CPU, &phys) != 0) return "no memory for its GPU programs";
    if (ps5_vrange_reserve(n, NULL, 2u << 20, &place) != 0 || !place || sceKernelMapDirectMemory(&place, n, CPU_RW | GPU_RW, PS5_KERNEL_MAP_FIXED, phys, UNIT) != 0) {
        sceKernelReleaseDirectMemory(phys, n);
        return "no memory for its GPU programs";
    }
    __atomic_fetch_add(&hos_ps5_direct_own, n, __ATOMIC_RELAXED);   /* (for good: the library is not unloaded) */
    memcpy(place, q.base + q.data, q.data_len);
    flush(place, q.data_len);
    q.shift = (int64_t)((uint64_t)(uintptr_t)place - at);
    say("the GPU may not read its programs where they are: they run from a copy");
    return NULL;
}
static int start_library(void) {
    static const char *const names[] = {FOLDER "libScePsmlMfsr2b.prx", FOLDER "libScePsmlMfsr2b.sprx", "/app0/libScePsmlMfsr2b.prx"};
    const char *from = NULL, *why = NULL;
    const int64_t t0 = now_ns();
    mkdir(FOLDER, 0777);
    for (size_t i = 0; i < sizeof names / sizeof *names && !q.file; i++) if ((q.file = read_all(names[i], &q.file_len))) from = names[i];
    if (!q.file) { say("there is no %s: put your own there to have QSSR", names[0]); return HOS_QSSR_NO_FILE; }
    if (!(why = open_library())) why = prepare_library();
    if (why) {
        say("%s (%zu bytes) cannot be used: %s", from, q.file_len, why);
        free(q.file), free(q.lib), q.file = q.lib = NULL;
        return HOS_QSSR_BAD_FILE;
    }
    if (!(why = load_library())) why = place_programs();
    if (!why && !(slots = calloc(SLOTS, sizeof *slots))) why = "no memory for its frames";
    if (!why) {
        const int r = ((int (*)(void))(q.base + q.init))();
        if (r) say("its start answered %#x", (unsigned)r), why = "it does not start here";
    }
    free(q.file), free(q.lib), q.file = q.lib = NULL;
    if (why) { say("%s: %s", from, why); return HOS_QSSR_REFUSED; }
    say("%s (%zu bytes) is ready, %.0f ms", from, q.file_len, (now_ns() - t0) / 1e6);
    return HOS_QSSR_READY;
}
static void *loader(void *unused) {
    (void)unused;
    __atomic_store_n(&state_now, start_library(), __ATOMIC_RELEASE);
    return NULL;
}
int hos_qssr_state(void) { return __atomic_load_n(&state_now, __ATOMIC_ACQUIRE); }
void hos_qssr_load(void) {
    int was = hos_qssr_state();
    if ((was != HOS_QSSR_IDLE && was != HOS_QSSR_NO_FILE) || !__atomic_compare_exchange_n(&state_now, &was, HOS_QSSR_LOADING, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) return;
    pthread_t t;
    pthread_attr_t a;
    pthread_attr_init(&a), pthread_attr_setstacksize(&a, 2u << 20);
    if (pthread_create(&t, &a, loader, NULL) == 0) pthread_detach(t);
    else __atomic_store_n(&state_now, HOS_QSSR_REFUSED, __ATOMIC_RELEASE);
    pthread_attr_destroy(&a);
}

/* ---- what it makes for a size ---- */
typedef struct { uint64_t size, align, blocks; } Need;
typedef struct { uint64_t phys, size; } Block;
typedef struct { uint64_t zero[2]; const Block *blocks; uint64_t n, zero2; uint16_t w, h; uint32_t zero3[5]; } Where;
typedef struct { uint32_t version; uint16_t w, h; int32_t option; uint8_t one, zero[19]; } Settings;   /* (w, h: the size QSSR works at inside) */
_Static_assert(sizeof(Where) == 0x40 && sizeof(Settings) == 0x20, "QSSR's layouts");

static uint64_t own_need(uint32_t out_w, uint32_t out_h, uint32_t in_w, uint32_t in_h) {
    if (hos_qssr_state() != HOS_QSSR_READY || ((out_w | out_h | in_w | in_h) & 7) || !in_w || !in_h || in_w > out_w || in_h > out_h || out_w > 7680 || out_h > 4320) return 0;
    Need need[2] = {{0}};
    Where where = {.w = (uint16_t)out_w, .h = (uint16_t)out_h};
    const Settings set = {.version = 4, .w = (uint16_t)in_w, .h = (uint16_t)in_h, .option = -1, .one = 1};
    const int r = ((int (*)(Need *, Where *, const Settings *))(q.base + q.need))(need, &where, &set);
    if (!r && need[0].size && need[0].blocks == 1 && need[0].size <= 512ull << 20) return (need[0].size + UNIT - 1) & ~(UNIT - 1);
    say("%ux%u from %ux%u: it asks for %llu bytes in %llu blocks (%#x)", out_w, out_h, in_w, in_h, (unsigned long long)need[0].size, (unsigned long long)need[0].blocks, (unsigned)r);
    return 0;
}
uint64_t hos_qssr_need(uint32_t out_w, uint32_t out_h, uint32_t in_w, uint32_t in_h) {
    const uint64_t own = own_need(out_w, out_h, in_w, in_h);
    return own ? own + BEHIND + UNIT : 0;   /* (UNIT: the block is put at a multiple of it) */
}
HosQssr *hos_qssr_make(uint32_t out_w, uint32_t out_h, uint32_t in_w, uint32_t in_h, void *memory, uint64_t bytes) {
    const uint64_t own = own_need(out_w, out_h, in_w, in_h), skip = -(uint64_t)(uintptr_t)memory & (UNIT - 1);
    HosQssr *const x = own && memory && bytes >= own + BEHIND + skip ? calloc(1, sizeof *x) : NULL;
    if (!x) return NULL;
    x->memory = (uint8_t *)memory + skip, x->own = own;
    x->out_w = out_w, x->out_h = out_h, x->in_w = in_w, x->in_h = in_h;
    Where where = {.w = (uint16_t)out_w, .h = (uint16_t)out_h};
    const Settings set = {.version = 4, .w = (uint16_t)in_w, .h = (uint16_t)in_h, .option = -1, .one = 1};
    const Block block = {UNIT, own};   /* (where its memory is, as far as it knows: our_map answers for it) */
    where.blocks = &block, where.n = 1;
    q.making = x;
    const int r = ((int (*)(uint64_t *, Where *, const Settings *))(q.base + q.make))(&x->context, &where, &set);
    q.making = NULL;
    if (r || !x->context) { say("%ux%u from %ux%u was not made: %#x", out_w, out_h, in_w, in_h, (unsigned)r); free(x); return NULL; }
    memset(x->memory + own, 0, BEHIND);
    flush(x->memory, own + BEHIND);
    return x;
}
void hos_qssr_drop(HosQssr *x) {
    if (!x) return;
    pthread_mutex_lock(&lock);
    for (int k = 0; k < SLOTS; k++) if (slots[k].x == x) slots[k].x = NULL, __atomic_fetch_sub(&waiting, 1, __ATOMIC_RELAXED);
    pthread_mutex_unlock(&lock);
    const int r = ((int (*)(uint64_t))(q.base + q.drop))(x->context);
    if (r) say("letting go answered %#x", (unsigned)r);
    free(x);
}
uint64_t hos_qssr_scratch(const HosQssr *x) { return (uint64_t)(uintptr_t)(x->memory + x->own + AT_SCRATCH); }

/* ---- a frame ---- */
typedef struct {   /* what QSSR takes; the gaps stay zero */
    const void *pictures[4];   /* out, colour, motion, depth */
    uint64_t zero[2];
    float exposure;
    uint32_t zero2[2], w, h;
    float jitter[2], motion_scale[2], motion_offset[2], near_z, far_z;
    uint8_t reset, zero3, encoding, zero4;
    uint32_t flags;            /* 1: the depth is 1 at the near plane; 8: its own sharpening */
    float sharpness;
    uint32_t zero5[4];
} Draw;
_Static_assert(sizeof(Draw) == 0x80 && __builtin_offsetof(Draw, w) == 0x3c && __builtin_offsetof(Draw, reset) == 0x64 && __builtin_offsetof(Draw, flags) == 0x68, "QSSR's layout");

/* Its commands without the packets that only hold its constants (those stay where it wrote them). Only what QSSR is known to write goes on: registers, dispatches, signals into its own
   memory, waits that one of those ends. closely: and nothing that the GPU may not read (*closed; the system is asked, so not for every frame). NULL: all is well */
static const char *take_commands(const HosQssr *x, const uint32_t *w, uint32_t n, uint32_t *to, uint32_t room, uint32_t *taken, int closely, uint64_t *closed) {
    static struct { uint64_t at; uint32_t value; } ended[512];
    const uint64_t own = (uint64_t)(uintptr_t)x->memory, behind = own + x->own;
    uint32_t nended = 0, lo = 0, hi = 0, set = 0, m = 0, dispatches = 0;
#define OPEN(a) do { const uint64_t where_ = (a); if (closely && !*closed && !(protection_at(where_) & PS5_KERNEL_PROT_GPU_READ)) *closed = where_; } while (0)
    for (uint32_t i = 0; i < n;) {
        const uint32_t h = w[i], op = h >> 8 & 0xff, len = (h >> 16 & 0x3fff) + 1, *b = w + i + 1;
        if (h >> 30 != 3) return "not a packet";
        if (op == 0x10 && len == 0x4000) { i++; continue; }   /* (a filler of one word) */
        if (len > n - i - 1) return "a packet runs past the end";
        switch (op) {
        case 0x10: break;
        case 0x37: case 0x46: case 0x58: case 0x79: break;   /* (a value, an event, a cache flush, a marker) */
        case 0x50:   /* (our own: our_fill) */
            if (len != 6 || (b[1] | (uint64_t)b[2] << 32) - (uint64_t)(uintptr_t)w >= n * 4ull || (b[3] | (uint64_t)b[4] << 32) - own >= x->own) return "an odd copy";
            break;
        case 0x76:
            for (uint32_t k = 1; k < len; k++) {
                const uint32_t reg = (b[0] & 0xffff) + k - 1;
                if (reg == 0x20c) lo = b[k], set |= 1;
                if (reg == 0x20d) hi = b[k], set |= 2;
            }
            break;
        case 0x63: {
            const uint64_t table = b[0] | (uint64_t)b[1] << 32;
            const int known = table - (uint64_t)(uintptr_t)(q.base + q.shift) < q.lib_len || table - own < x->own + BEHIND;
            if (len != 4 || (!known && !(protection_at(table) & PS5_KERNEL_PROT_CPU_READ))) return "an odd list of registers";   /* (else the graphics library's, for its own program) */
            for (uint32_t k = 0; k < (b[3] & 0x3fff); k++) {
                const uint32_t *pair = (const uint32_t *)(uintptr_t)table + 2 * k;
                if ((pair[0] & 0xffff) == 0x20c) lo = pair[1], set |= 1;
                if ((pair[0] & 0xffff) == 0x20d) hi = pair[1], set |= 2;
            }
            OPEN(table);
            break;
        }
        case 0x15:
            if (len != 4 || set != 3 || !b[0] || !b[1] || !b[2]) return "an odd dispatch";
            OPEN((uint64_t)lo << 8 | (uint64_t)(hi & 0xff) << 40);
            dispatches++;
            break;
        case 0x49: {
            const uint64_t at = b[2] | (uint64_t)b[3] << 32;
            if (len != 7 || at - own >= behind - own || nended == 512) return "a signal outside its memory";
            ended[nended].at = at, ended[nended++].value = b[4];
            break;
        }
        case 0x93: {
            int ok = 0;
            for (uint32_t k = nended; k-- > 0 && len == 8;) if (ended[k].at == (b[1] | (uint64_t)b[2] << 32)) { ok = ended[k].value == b[3]; break; }
            if (!ok) return "a wait that nothing ends";
            break;
        }
        default: return "a packet QSSR is not known to write";
        }
        if (op != 0x10) {
            if (1 + len > room - m) return "more commands than there is room for";
            memcpy(to + m, w + i, (1 + len) * 4ull), m += 1 + len;
        }
        i += 1 + len;
    }
#undef OPEN
    *taken = m;
    return dispatches > 8 ? NULL : "too few dispatches";
}
static uint32_t *set_registers(uint32_t *w, uint32_t reg, uint32_t n, uint32_t value) {
    w[0] = 3u << 30 | n << 16 | 0x76u << 8, w[1] = reg;
    for (uint32_t i = 0; i < n; i++) w[2 + i] = value;
    return w + 2 + n;
}
static uint32_t *clock_at_end(uint32_t *w, const volatile void *to) {   /* the GPU's clock once all work so far is done, as the driver writes its timestamps: RELEASE_MEM */
    const uint64_t at = (uint64_t)(uintptr_t)to;
    w[0] = 0xc0064900u, w[1] = 5u << 8 | 40u, w[2] = 3u << 29 | 3u << 24, w[3] = (uint32_t)at, w[4] = (uint32_t)(at >> 32), w[5] = w[6] = w[7] = 0;
    return w + 8;
}
static void give_up(int k) {   /* (locked) a frame whose commands the driver never handed over */
    slots[k].x->used[k] = 0, slots[k].x = NULL;
    counts.missed++, missed_ever++;
    __atomic_fetch_sub(&waiting, 1, __ATOMIC_RELAXED);
}
static volatile uint64_t *clocks(const HosQssr *x, int k) { return (volatile uint64_t *)(x->memory + x->own + AT_CLOCKS) + 8 * k; }   /* [0] before the frame, [1] after it */

int hos_qssr_record(HosQssr *x, const HosQssrFrame *f) {
    const uint32_t seq = seq_made + 1;
    const int k = (int)(seq % SLOTS);
    struct Slot *const s = &slots[k];
    volatile uint64_t *const clock = clocks(x, k);
    uint32_t *const words = (uint32_t *)(x->memory + x->own) + (size_t)k * FRAME_WORDS;
    pthread_mutex_lock(&lock);
    if (s->x) give_up(k);   /* (SLOTS frames ago, and never handed over) */
    pthread_mutex_unlock(&lock);
    if (x->used[k]) {   /* (what this slot's last frame took; not done yet: the GPU would read what is written over) */
        flush((const void *)clock, 16);
        if (!clock[1]) { static uint32_t told; if (told++ < 8) say("the GPU is %d frames behind: this one is left out", SLOTS); return 0; }
        const double ms = (double)(int64_t)(clock[1] - clock[0]) * 1e-5;   /* (100 MHz) */
        pthread_mutex_lock(&lock);
        if (ms > 0 && ms < 1000) { counts.timed++, gpu_sum += ms; if (ms > counts.gpu_worst) counts.gpu_worst = ms; }
        pthread_mutex_unlock(&lock);
        x->used[k] = 0;
    }
    Draw d __attribute__((aligned(16)));
    memset(&d, 0, sizeof d);
    d.pictures[0] = f->out, d.pictures[1] = f->color, d.pictures[2] = f->motion, d.pictures[3] = f->depth;
    d.exposure = f->exposure, d.w = f->width, d.h = f->height, d.near_z = f->near_z, d.far_z = f->far_z;
    d.jitter[0] = f->jitter[0], d.jitter[1] = f->jitter[1], d.motion_scale[0] = f->motion_scale[0], d.motion_scale[1] = f->motion_scale[1];
    d.reset = f->reset || !x->frames, d.encoding = (uint8_t)f->encoding, d.flags = (f->reversed ? 1 : 0) | (f->sharpness > 0 ? 8 : 0), d.sharpness = f->sharpness;
    Commands cb = {words, words + FRAME_WORDS, words, words + FRAME_WORDS, NULL, NULL, 0, 0};
    const int64_t t0 = now_ns();
    const int r = ((int (*)(uint64_t, Commands *, const Draw *, void *))(q.base + q.draw))(x->context, &cb, &d, NULL);
    if (r || cb.up > words + FRAME_WORDS || cb.down != words + FRAME_WORDS) { say("the frame was refused: %#x, %ld words", (unsigned)r, (long)(cb.up - words)); return 0; }
    /* all offsets and limits of the driver's last compute program away; its programs have the upper part of their address at 0, and it sets that only once in each submission */
    uint32_t *w = set_registers(set_registers(clock_at_end(s->words, &clock[0]), 0x204, 3, 0), 0x215, 1, 0);
    uint32_t n = 0;
    uint64_t closed = 0;
    const char *why = take_commands(x, words, (uint32_t)(cb.up - words), w, (uint32_t)(s->words + HOS_QSSR_MOST * PACKET_WORDS - BACK - w), &n, x->frames < 3, &closed);
    if (!why && closed && !q.by_cp && closed - (uint64_t)(uintptr_t)(q.base + q.shift) >= q.lib_len && closed - (uint64_t)(uintptr_t)x->memory >= x->own) {
        say("the GPU may not read %#llx, the graphics library's own: its signals are set back in another way", (unsigned long long)closed);
        q.by_cp = 1;
        return hos_qssr_record(x, f);
    }
    if (!why && closed) why = "the GPU may not read a part of it";
    if (why) { say("the frame cannot go out: %s (%#llx)", why, (unsigned long long)closed); return 0; }
    w = clock_at_end(set_registers(w + n, 0x20d, 1, 0), &clock[1]);
    n = (uint32_t)(w - s->words);
    clock[0] = clock[1] = 0;
    flush((const void *)clock, 16), flush(words, (size_t)((uint8_t *)cb.up - (uint8_t *)words));
    x->used[k] = 1, x->frames++, seq_made = seq;
    pthread_mutex_lock(&lock);
    s->seq = seq, s->n = n, s->updates = (n + PACKET_WORDS - 1) / PACKET_WORDS, s->x = x;
    if (s->updates < FEWEST) s->updates = FEWEST;
    counts.recorded++, cpu_sum += (now_ns() - t0) * 1e-6;
    __atomic_fetch_add(&waiting, 1, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&lock);
    return (int)s->updates;
}
void hos_qssr_mark(uint32_t update[HOS_QSSR_UPDATE / 4], int number) {
    for (int i = 0; i < UPDATE_WORDS; i++) update[i] = MARK_A;
    update[1] = MARK_B, update[2] = seq_made, update[3] = (uint32_t)number;
}
uint32_t hos_qssr_missed(void) { return __atomic_load_n(&missed_ever, __ATOMIC_RELAXED); }
void hos_qssr_counts(HosQssrCounts *c) {
    pthread_mutex_lock(&lock);
    *c = counts;
    c->gpu_ms = counts.timed ? gpu_sum / counts.timed : 0, c->cpu_ms = counts.recorded ? cpu_sum / counts.recorded : 0;
    memset(&counts, 0, sizeof counts), gpu_sum = cpu_sum = 0;
    pthread_mutex_unlock(&lock);
}

/* ---- the hand-over ---- */
/* the driver's packet for update `number` of frame `seq` at w (room: the words there are) */
static int is_update(const uint32_t *w, uint32_t room, uint32_t seq, uint32_t number) {
    return room >= PACKET_WORDS && w[0] == UPDATE_HEAD && w[4] == MARK_A && w[5] == MARK_B && w[6] == seq && w[7] == number && w[PACKET_WORDS - 1] == MARK_A;
}
static uint32_t skip_nothing(const uint32_t *w, uint32_t at, uint32_t n) {   /* (the driver may fill up between its packets) */
    while (at < n && (w[at] & 0xc000ff00u) == 0xc0001000u) at += w[at] == NOTHING ? 1 : (w[at] >> 16 & 0x3fff) + 2;
    return at < n ? at : n;
}
/* Before the driver's words go to the console, on the thread that hands them over: where the updates of a waiting frame are among them, its commands go over them. The updates lie together
   and hold almost nothing but the mark, so a look every 1000 words or so cannot miss them */
void hos_ps5_qssr_before_submit(void *description) {
    if (__atomic_load_n(&waiting, __ATOMIC_ACQUIRE) <= 0) return;
    struct { uint32_t *words; uint32_t n, rest; } d;
    memcpy(&d, description, 12);
    enum { STEP = (FEWEST - 2) * PACKET_WORDS };
    uint32_t *const w = d.words;
    if (!w || d.n < FEWEST * PACKET_WORDS) return;
    pthread_mutex_lock(&lock);
    for (uint32_t probe = STEP; probe < d.n + STEP && __atomic_load_n(&waiting, __ATOMIC_RELAXED) > 0; probe += STEP) {
        uint32_t at = probe < d.n ? probe : d.n - 1, marks = 0;
        for (uint32_t i = 0; i < 16 && i <= at; i++) marks += w[at - i] == MARK_A;
        if (marks < 4) continue;
        uint32_t back = 0;
        while (back < (HOS_QSSR_MOST + 1) * PACKET_WORDS && back <= at && !(d.n - (at - back) >= PACKET_WORDS && is_update(w + at - back, PACKET_WORDS, w[at - back + 6], 0))) back++;
        if (back > at || back == (HOS_QSSR_MOST + 1) * PACKET_WORDS) continue;
        const uint32_t from = at - back, seq = w[from + 6];
        struct Slot *const s = &slots[seq % SLOTS];
        if (!s->x || s->seq != seq) continue;   /* (one given up: its updates write where nobody reads) */
        uint32_t end = from, i = 0;
        for (; i < s->updates; i++) {
            const uint32_t next = i ? skip_nothing(w, end, d.n) : end;
            if (!is_update(w + next, d.n - next, seq, i)) break;
            end = next + PACKET_WORDS;
        }
        if (i < s->updates || s->n > end - from) {
            static uint32_t told;
            if (told++ < 8) say("its place among the driver's commands is not whole (%u of %u): the frame is lost", i, s->updates);
            continue;
        }
        memcpy(w + from, s->words, s->n * 4ull);
        const uint32_t left = end - from - s->n;
        if (left == 1) w[end - 1] = NOTHING;
        else if (left) w[from + s->n] = 3u << 30 | (left - 2) << 16 | 0x10u << 8;   /* (one packet that does nothing, as long as what is left) */
        flush(w + from, s->n * 4ull + 4);
        s->x = NULL, counts.placed++, __atomic_fetch_sub(&waiting, 1, __ATOMIC_RELAXED);
        for (int o = 0; o < SLOTS; o++)   /* (recorded before it, and never handed over) */
            if (slots[o].x && (int32_t)(slots[o].seq - seq) < 0) give_up(o);
        probe = end;
    }
    pthread_mutex_unlock(&lock);
}
