/* qprof: ARM instruction counts per tick and per function, from qemu's log.
 *
 *   qemu-arm -d in_asm,exec,nochain -D /dev/stdout PROG ... | qprof MARK [FROM TO] [-top N] [-tb N]
 *
 * qemu logs each translated block once (in_asm: its address and its code,
 * four octets per ARM instruction) and each execution of a block (exec,
 * with nochain: every one). A block's instructions are counted each time it
 * runs and charged to the function its first instruction is in (the name
 * qemu prints on the Trace line). MARK is the address (hex) of a function
 * the program calls once before each tick: the instructions between one
 * call and the next are that tick's (the program's own loop included).
 *
 * Prints the total, the N heaviest ticks, and the instructions per function
 * over ticks FROM to TO - 1 (all ticks without them). With -peak instead one
 * line per function, "peak TOTAL MOST TICK NAME": its instructions in the
 * window, the most of them in one tick, and which tick that was.
 *
 * -syms FILE names the functions, in the place of qemu, which cannot tell
 * two of one name apart: lines "ADDRESS KIND NAME" in the order of their
 * addresses (hex), KIND one letter. -peak then prints the kind before the
 * name, and last for each kind "kind K MOST TICK", the most instructions of
 * all its functions together in one tick (tools/hot-check.sh). -per FILE
 * writes a line for each tick: "TICK ALL MOST NAME", all its instructions
 * and the function with the most of them.
 *
 * A block cut short by an exception is counted whole; ARM code only (no
 * Thumb). Not installed. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <inttypes.h>

#define HB 22                      /* blocks: 4 M slots */
#define NF 4096                    /* functions */
#define NT (1 << 21)               /* ticks */

static uint64_t bpc[1u << HB];
static uint32_t bn[1u << HB];
static int16_t bf[1u << HB];       /* function, -1 not yet named */
static char fname[NF][64];
static uint64_t fcnt[NF];
static uint64_t bcnt[1u << HB];    /* instructions of each block in the window */
static int nf;
static uint32_t *tcnt;
static uint64_t fnow[NF], fmost[NF]; /* per function: in this tick, the most in one */
static int64_t fat[NF];
static char fkind[NF];
static uint64_t kmost[128]; static int64_t kat[128];
static uint64_t saddr[NF]; static int nsym;   /* -syms: functions 0 to nsym - 1 */
static int fran[NF], nran;          /* the functions that ran in this tick */

static FILE *per;                   /* -per */

static void tick_end(int64_t tick)
{
    uint64_t know[128] = { 0 };
    uint64_t all = 0, most = 0;
    int i, who = -1;
    for (i = 0; i < nran; i++) {
        int f = fran[i];
        all += fnow[f];
        if (fnow[f] > most) { most = fnow[f]; who = f; }
        know[(int)fkind[f]] += fnow[f];
        if (fnow[f] > fmost[f]) { fmost[f] = fnow[f]; fat[f] = tick; }
        fnow[f] = 0;
    }
    nran = 0;
    if (per && who >= 0) fprintf(per, "%" PRId64 " %" PRIu64 " %" PRIu64 " %s\n", tick, all, most, fname[who]);
    for (i = 0; i < 128; i++) if (know[i] > kmost[i]) { kmost[i] = know[i]; kat[i] = tick; }
}

static int read_syms(const char *file)
{
    FILE *f = fopen(file, "r");
    char kind;
    if (!f) return 0;
    while (nsym < NF - 1 && fscanf(f, "%" SCNx64 " %c %63s", &saddr[nsym], &kind, fname[nsym]) == 3) {
        if (kind <= 0 || (nsym && saddr[nsym] < saddr[nsym - 1])) break;
        fkind[nsym++] = kind;
    }
    if (!feof(f) || !nsym) { fclose(f); return 0; }   /* too many, not in order or not such lines */
    fclose(f);
    nf = nsym;
    return 1;
}

/* the function of -syms that pc is in, -1 before the first */
static int sym_of(uint64_t pc)
{
    int lo = 0, hi = nsym;
    while (lo < hi) { int m = (lo + hi) / 2; if (saddr[m] <= pc) lo = m + 1; else hi = m; }
    return lo - 1;
}

static uint32_t slot(uint64_t pc)
{
    uint32_t h = (uint32_t)((pc * 0x9e3779b97f4a7c15u) >> (64 - HB));
    while (bpc[h] && bpc[h] != pc + 1) h = (h + 1) & ((1u << HB) - 1);
    return h;
}

static int fid(const char *s)
{
    int i;
    for (i = 0; i < nf; i++) if (strcmp(fname[i], s) == 0) return i;
    if (nf == NF) return NF - 1;
    snprintf(fname[nf], sizeof fname[nf], "%s", s);
    return nf++;
}

static int cmpf(const void *a, const void *b)
{
    uint64_t x = fcnt[*(const int *)a], y = fcnt[*(const int *)b];
    return x < y ? 1 : x > y ? -1 : 0;
}

int main(int argc, char **argv)
{
    static char line[4096];
    uint64_t mark, pc, cur = 0, total = 0, win = 0;
    int64_t tick = -1, from = -1, to = -1, ntick;
    int top = 10, ntb = 0, peak = 0, i, ai = 2, inb = 0;
    uint32_t h;

    if (argc < 2) { fprintf(stderr, "usage: qprof MARK [FROM TO] [-top N] [-tb N] [-peak] [-syms FILE] [-per FILE] < qemu-log\n"); return 2; }
    mark = strtoull(argv[1], NULL, 16);
    if (argc > 3 && argv[2][0] != '-') { from = atoll(argv[2]); to = atoll(argv[3]); ai = 4; }
    for (; ai < argc; ai++) if (strcmp(argv[ai], "-peak") == 0) peak = 1;
        else if (ai == argc - 1) break;
        else if (strcmp(argv[ai], "-top") == 0) top = atoi(argv[++ai]);
        else if (strcmp(argv[ai], "-tb") == 0) ntb = atoi(argv[++ai]);
        else if (strcmp(argv[ai], "-per") == 0) { if (!(per = fopen(argv[++ai], "w"))) { perror(argv[ai]); return 2; } }
        else if (strcmp(argv[ai], "-syms") == 0 && !read_syms(argv[++ai])) { fprintf(stderr, "qprof: cannot use %s\n", argv[ai]); return 2; }
    tcnt = calloc(NT, sizeof *tcnt);
    if (!tcnt) return 1;
    while (fgets(line, sizeof line, stdin)) {
        if (line[0] == 'T' && strncmp(line, "Trace ", 6) == 0) {
            char *p = strchr(line, '['), *q;
            uint32_t n;
            if (!p || !(p = strchr(p, '/'))) continue;
            pc = strtoull(p + 1, &q, 16);
            h = slot(pc);
            n = bpc[h] ? bn[h] : 0;
            if (pc == mark) { tick_end(tick); tick++; }
            if (bpc[h] && bf[h] < 0) {
                char *s = strchr(q, ']');
                size_t l;
                s = s ? s + 1 : q;
                while (*s == ' ') s++;
                l = strcspn(s, "\r\n");
                s[l] = 0;
                bf[h] = (int16_t)(nsym && sym_of(pc) >= 0 ? sym_of(pc) : fid(l ? s : "?"));
            }
            total += n;
            if (tick >= 0 && tick < NT) tcnt[tick] += n;
            if (from < 0 || (tick >= from && tick < to)) {
                win += n;
                if (bpc[h]) {
                    fcnt[bf[h]] += n; bcnt[h] += n;
                    if (n && tick >= 0) { if (!fnow[bf[h]]) fran[nran++] = bf[h]; fnow[bf[h]] += n; }
                }
            }
        } else if (strncmp(line, "IN:", 3) == 0) {
            inb = 1;
        } else if (inb == 1 && line[0] == '0' && line[1] == 'x') {
            cur = strtoull(line, NULL, 16);
            h = slot(cur);
            bpc[h] = cur + 1; bn[h] = 0; bf[h] = -1;
            inb = 2;
        } else if (inb == 2 && strncmp(line, "OBJD-T: ", 8) == 0) {
            bn[slot(cur)] += (uint32_t)(strcspn(line + 8, "\r\n") / 8);
        } else if (inb == 2 && (line[0] == '\n' || line[0] == '-')) {
            inb = 0;
        }
    }
    tick_end(tick);
    ntick = tick + 1;
    if (per && fclose(per)) { perror("qprof: -per"); return 1; }
    if (peak) {
        for (i = 0; i < nf; i++) if (fmost[i]) {
            printf("peak %" PRIu64 " %" PRIu64 " %" PRId64 " ", fcnt[i], fmost[i], fat[i]);
            if (nsym) printf("%c ", fkind[i] ? fkind[i] : '?');
            printf("%s\n", fname[i]);
        }
        if (nsym) for (i = 1; i < 128; i++) if (kmost[i]) printf("kind %c %" PRIu64 " %" PRId64 "\n", i, kmost[i], kat[i]);
        return 0;
    }
    printf("total %" PRIu64 " instructions, %" PRId64 " ticks\n", total, ntick);
    {
        static int64_t tk[64];
        int nt = top < 64 ? top : 64, j;
        for (j = 0; j < nt; j++) tk[j] = -1;
        for (tick = 0; tick < ntick && tick < NT; tick++) {
            j = nt - 1;
            if (tk[j] >= 0 && tcnt[tick] <= tcnt[tk[j]]) continue;
            while (j > 0 && (tk[j - 1] < 0 || tcnt[tick] > tcnt[tk[j - 1]])) { tk[j] = tk[j - 1]; j--; }
            tk[j] = tick;
        }
        for (j = 0; j < nt; j++) if (tk[j] >= 0)
            printf("tick %" PRId64 " (%.3f s): %" PRIu32 "\n", tk[j], (double)tk[j] / 8000.0, tcnt[tk[j]]);
    }
    if (getenv("QPROF_TICKS")) {
        FILE *f = fopen(getenv("QPROF_TICKS"), "wb");
        if (f) { fwrite(tcnt, sizeof *tcnt, (size_t)(ntick < NT ? ntick : NT), f); fclose(f); }
    }
    {
        static int ord[NF];
        for (i = 0; i < nf; i++) ord[i] = i;
        qsort(ord, (size_t)nf, sizeof ord[0], cmpf);
        printf("window: %" PRIu64 " instructions", win);
        if (from >= 0) printf(" over ticks %" PRId64 " to %" PRId64 " (%.0f per second of line)", from, to, (double)win * 8000.0 / (double)(to - from));
        printf("\n");
        for (i = 0; i < nf && fcnt[ord[i]]; i++)
            printf("%12" PRIu64 " %5.1f%%  %s\n", fcnt[ord[i]], 100.0 * (double)fcnt[ord[i]] / (double)(win ? win : 1), fname[ord[i]]);
    }
    /* the heaviest blocks in the window: address, instructions, function */
    for (i = 0; i < ntb; i++) {
        uint32_t b, bi = 0;
        uint64_t bm = 0;
        for (b = 0; b < (1u << HB); b++) if (bcnt[b] > bm) { bm = bcnt[b]; bi = b; }
        if (!bm) break;
        printf("block %08" PRIx64 " %3" PRIu32 " insns %12" PRIu64 "  %s\n", bpc[bi] - 1, bn[bi], bm, bf[bi] >= 0 ? fname[bf[bi]] : "?");
        bcnt[bi] = 0;
    }
    return 0;
}
