/*
 * 86Box    A hypervisor and IBM PC system emulator that specializes in
 *          running old operating systems and software designed for IBM
 *          PC systems and compatibles from 1981 through fairly recent
 *          system designs based on the PCI bus.
 *
 *          This file is part of the 86Box distribution.
 *
 *          atidrv_check CASES BOARD CELL ACTIONS [-p PROFILE] < TRACE:
 *          the checks of cases.tsv over the BOX_VIDEO_TRACE stream of one
 *          ATI driver run on the Radeon 7000 or 7200
 *          (src/video/ati/vid_ati_trace.c writes it). BOARD is 7000 or
 *          7200, CELL the cell's name (w98-62, xp-3276, ...), ACTIONS the
 *          run's actions, comma-separated (boot,mstage). A case runs when
 *          its boards hold BOARD, one of its cell tokens is in CELL (or
 *          it has `*`) and its action is one of ACTIONS. One line per
 *          case: RESULT id PASS|FAIL|NOT-SEEN rows: clause counts. -p
 *          writes every register, PLL index, VGA port and type-3 opcode
 *          the run touched, with up to 32 values each, for writing new
 *          cases. The README has the clause forms. Host program, C99, no
 *          86Box code.
 *
 * Authors: Ali Mosavian
 *
 *          Copyright 2026 Ali Mosavian.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { K_REG,
       K_PLL,
       K_VGA,
       K_PKT3,
       K_KINDS };
enum { C_W,
       C_R,
       C_RANY,
       C_N,
       C_NR };
enum { V_ANY,
       V_VAL,
       V_LAST,
       V_VAL_OR_LAST,
       V_IN_FB,
       V_IN_AGP,
       V_IN_GART };

/* The memory windows =in: names, from V_IN_FB on: MC_FB_LOCATION and MC_AGP_LOCATION ([15:0] start >> 16, [31:16]
   end >> 16, one register), the PCI GART's AIC_LO_ADDR and AIC_HI_ADDR (byte addresses, two). */
static const struct {
    const char *name;
    uint32_t    lo, hi;
} windows[] = {
    { "=in:fb",   0x148, 0x148 },
    { "=in:agp",  0x14c, 0x14c },
    { "=in:gart", 0x1dc, 0x1e0 },
};

#define MAX_CASES   256
#define MAX_CLAUSES 12
#define SPACE       0x10000 /* registers, by byte offset */
#define PROFILE_MAX 32

typedef struct {
    int      op, kind, vmode, info;
    uint32_t lo, hi, mask, val;
    char     text[96];
    long     hits, bad;
    char     first_bad[160];
} clause_t;

typedef struct {
    char     id[48], rows[96], cells[96], action[32];
    int      boards, nclauses, on;
    clause_t c[MAX_CLAUSES];
} case_t;

typedef struct {
    uint32_t vals[PROFILE_MAX];
    long     counts[PROFILE_MAX];
    int      n;
    long     total;
} prof_t;

static case_t   cases[MAX_CASES];
static int      ncases;
static uint32_t last_val[K_KINDS][SPACE / 4];
static uint8_t  last_set[K_KINDS][SPACE / 4];
static prof_t  *prof[K_KINDS][2];
static long     accesses; /* every access the trace showed: none means no driver ran, so no case can pass */

static int
parse_key(const char *s, clause_t *c)
{
    char *end;

    c->mask = 0xffffffffu;
    if (!strncmp(s, "r:", 2))
        c->kind = K_REG;
    else if (!strncmp(s, "pll:", 4))
        c->kind = K_PLL;
    else if (!strncmp(s, "vga:", 4))
        c->kind = K_VGA;
    else if (!strncmp(s, "pkt3:", 5))
        c->kind = K_PKT3;
    else
        return 0;
    s     = strchr(s, ':') + 1;
    c->lo = c->hi = (uint32_t) strtoul(s, &end, 16);
    if (*end == '-')
        c->hi = (uint32_t) strtoul(end + 1, &end, 16);
    if (*end == '&')
        c->mask = (uint32_t) strtoul(end + 1, &end, 16);
    if (c->kind == K_REG) {
        c->lo &= ~3u;
        c->hi &= ~3u;
    }
    return (*end == 0) && (c->hi >= c->lo) && (c->hi < SPACE);
}

/* One clause: OP KEY [=V|=last|=V|last] [?] */
static int
parse_clause(char *s, clause_t *c)
{
    char *tok[4];
    int   n = 0;

    memset(c, 0, sizeof(*c));
    snprintf(c->text, sizeof(c->text), "%s", s);
    for (char *t = strtok(s, " "); t && n < 4; t = strtok(NULL, " "))
        tok[n++] = t;
    if (n && !strcmp(tok[n - 1], "?")) {
        c->info = 1;
        n--;
    }
    if (n < 2)
        return 0;
    if (!strcmp(tok[0], "W"))
        c->op = C_W;
    else if (!strcmp(tok[0], "R"))
        c->op = C_R;
    else if (!strcmp(tok[0], "R+"))
        c->op = C_RANY;
    else if (!strcmp(tok[0], "N"))
        c->op = C_N;
    else if (!strcmp(tok[0], "NR"))
        c->op = C_NR;
    else
        return 0;
    if (!parse_key(tok[1], c))
        return 0;
    if (n == 2)
        return c->op != C_R;
    if (tok[2][0] != '=' || c->op == C_NR || (c->op != C_W && c->op != C_N && !strncmp(tok[2], "=in:", 4)))
        return 0;
    if (!strcmp(tok[2], "=last"))
        c->vmode = V_LAST;
    else if (!strncmp(tok[2], "=in:", 4)) {
        size_t w;

        for (w = 0; w < sizeof(windows) / sizeof(windows[0]) && strcmp(tok[2], windows[w].name); w++)
            ;
        if (w == sizeof(windows) / sizeof(windows[0]))
            return 0;
        c->vmode = V_IN_FB + (int) w;
    } else {
        char *end;

        c->val   = (uint32_t) strtoul(tok[2] + 1, &end, 16);
        c->vmode = !strcmp(end, "|last") ? V_VAL_OR_LAST : V_VAL;
        if (*end && c->vmode == V_VAL)
            return 0;
    }
    return 1;
}

static int
has_token(const char *list, const char *tok, char sep)
{
    size_t n = strlen(tok);

    for (const char *p = list; *p;) {
        const char *e = strchr(p, sep);
        size_t      l = e ? (size_t) (e - p) : strlen(p);

        if ((l == n && !strncmp(p, tok, n)) || (l == 1 && *p == '*'))
            return 1;
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

static void
load_cases(const char *path, int board, const char *cell, const char *actions)
{
    FILE *f = fopen(path, "r");
    char  line[2048];
    int   lineno = 0;

    if (!f) {
        perror(path);
        exit(2);
    }
    while (fgets(line, sizeof(line), f)) {
        char   *col[7] = { 0 };
        int     n      = 0;
        case_t *k      = &cases[ncases];

        lineno++;
        line[strcspn(line, "\r\n")] = 0;
        if (lineno == 1 || !line[0] || line[0] == '#')
            continue;
        for (char *p = line; p && n < 7; n++) {
            col[n] = p;
            p      = strchr(p, '\t');
            if (p)
                *p++ = 0;
        }
        if (n < 6 || ncases == MAX_CASES) {
            fprintf(stderr, "%s:%d: bad line\n", path, lineno);
            exit(2);
        }
        memset(k, 0, sizeof(*k));
        snprintf(k->id, sizeof(k->id), "%s", col[0]);
        snprintf(k->rows, sizeof(k->rows), "%s", col[1]);
        snprintf(k->cells, sizeof(k->cells), "%s", col[3]);
        snprintf(k->action, sizeof(k->action), "%s", col[4]);
        k->boards = (strstr(col[2], "7000") ? 1 : 0) | (strstr(col[2], "7200") ? 2 : 0);
        for (char *p = col[5]; p && *p;) {
            char *e = strstr(p, " ; ");

            if (e)
                *e = 0;
            if (k->nclauses == MAX_CLAUSES || !parse_clause(p, &k->c[k->nclauses++])) {
                fprintf(stderr, "%s:%d: bad clause '%s'\n", path, lineno, p);
                exit(2);
            }
            p = e ? e + 3 : NULL;
        }
        k->on = (k->boards & (board == 7000 ? 1 : 2)) && has_token(actions, k->action, ',');
        if (k->on && strcmp(k->cells, "*")) {
            k->on = 0;
            for (char *p = k->cells; *p;) {
                char  tok[32];
                char *e = strchr(p, ' ');
                int   l = e ? (int) (e - p) : (int) strlen(p);

                snprintf(tok, sizeof(tok), "%.*s", l, p);
                k->on |= strstr(cell, tok) != NULL;
                if (!e)
                    break;
                p = e + 1;
            }
        }
        ncases++;
    }
    fclose(f);
}

static void
profile(int kind, int write, uint32_t key, uint32_t val)
{
    prof_t *p;

    if (!prof[kind][write])
        return;
    p = &prof[kind][write][key];
    p->total++;
    for (int i = 0; i < p->n; i++)
        if (p->vals[i] == val) {
            p->counts[i]++;
            return;
        }
    if (p->n < PROFILE_MAX) {
        p->vals[p->n]     = val;
        p->counts[p->n++] = 1;
    }
}

/* Whether an address lies in the window vmode names, as its registers were last written. */
static int
in_range(int vmode, uint32_t addr)
{
    const uint32_t lo = windows[vmode - V_IN_FB].lo >> 2, hi = windows[vmode - V_IN_FB].hi >> 2;

    if (!last_set[K_REG][lo] || !last_set[K_REG][hi])
        return 0;
    if (lo == hi)
        return (addr >= (last_val[K_REG][lo] << 16)) && (addr <= ((last_val[K_REG][lo] & 0xffff0000u) | 0xffffu));
    return (addr >= last_val[K_REG][lo]) && (addr <= last_val[K_REG][hi]);
}

/* One access: kind, key (register dword offset, PLL index, port, opcode), the bits it covers and its value there. */
static void
access(int kind, int write, uint32_t key, uint32_t lanes, uint32_t val, const char *where)
{
    const uint32_t slot = (kind == K_REG) ? key >> 2 : key;
    const uint32_t last = last_val[kind][slot];
    const int      set  = last_set[kind][slot];

    accesses++;
    profile(kind, write, slot, val);
    for (int i = 0; i < ncases; i++) {
        if (!cases[i].on)
            continue;
        for (int j = 0; j < cases[i].nclauses; j++) {
            clause_t      *c = &cases[i].c[j];
            const uint32_t m = c->mask & lanes;
            int            ok;

            if (c->kind != kind || key < c->lo || key > c->hi || !m)
                continue;
            if (c->op == C_NR) {
                c->hits += !write;
                continue;
            }
            if (c->op == C_W || c->op == C_N) {
                if (!write)
                    continue;
                ok = (c->vmode == V_ANY) || ((c->vmode >= V_IN_FB) ? in_range(c->vmode, val & m) : !((val ^ c->val) & m));
                if (ok)
                    c->hits++;
                continue;
            }
            if (write)
                continue;
            if (c->vmode == V_LAST && !set)
                continue;
            if (c->vmode == V_ANY)
                ok = 1;
            else if (c->vmode == V_LAST || (c->vmode == V_VAL_OR_LAST && set))
                ok = !((val ^ last) & m);
            else
                ok = !((val ^ c->val) & m);
            c->hits += (c->op == C_RANY) ? ok : 1;
            if (c->op == C_R && !ok && !c->bad++)
                snprintf(c->first_bad, sizeof(c->first_bad), "%s read %08x%s%08x", where, val,
                         set ? " after " : "", set ? last : 0);
        }
    }
    if (write) {
        last_val[kind][slot] = (last & ~lanes) | (val & lanes);
        last_set[kind][slot] = 1;
    }
}

/* The CP's reads, as streams of packets: a stream goes on where the last read of one ended. */
#define STREAMS 8
static struct {
    uint32_t next;
    int      left, used;
} streams[STREAMS];

static void
cp_read(uint32_t addr, uint32_t val, const char *where)
{
    int s = -1;

    for (int i = 0; i < STREAMS; i++)
        if (streams[i].used && streams[i].next == addr)
            s = i;
    if (s < 0) {
        static int victim;

        s               = victim++ % STREAMS;
        streams[s].used = 1;
        streams[s].left = 0;
    }
    streams[s].next = addr + 4;
    if (streams[s].left) {
        streams[s].left--;
        return;
    }
    switch (val >> 30) {
        case 0:
        case 3:
            streams[s].left = (int) ((val >> 16) & 0x3fff) + 1;
            break;
        case 1:
            streams[s].left = 2;
            break;
        default:
            break;
    }
    if ((val >> 30) == 3)
        access(K_PKT3, 0, (val >> 8) & 0xff, 0xffffffffu, val, where);
}

static void
line(const char *s)
{
    char     path[16], where[32], dir;
    uint32_t addr, val;
    unsigned size, byte = 0;
    char     astr[24];

    if (strncmp(s, "RADEON ", 7))
        return;
    if (sscanf(s + 7, "%15s %c %31s %23s size=%u value=%x", path, &dir, where, astr, &size, &val) != 6)
        return;
    {
        char *eq = strchr(astr, '=');
        char *dot;

        if (!eq)
            return;
        addr = (uint32_t) strtoul(eq + 1, &dot, 16);
        if (*dot == '.')
            byte = (unsigned) strtoul(dot + 1, NULL, 10);
    }
    if (size == 0 || size > 4)
        return;
    {
        const int      write = dir == 'W';
        const uint32_t width = (size == 4) ? 0xffffffffu : ((1u << (8 * size)) - 1);

        if (!strcmp(path, "MMIO") || !strcmp(path, "ENGINE") || !strcmp(path, "IO")
            || (!strcmp(path, "INDEX") && addr < SPACE)) {
            const unsigned b = addr & 3;

            if (addr >= SPACE)
                return;
            access(K_REG, write, addr & ~3u, width << (8 * b), val << (8 * b), where);
        } else if (!strcmp(path, "PLL")) {
            if (addr < 64)
                access(K_PLL, write, addr, width << (8 * byte), val << (8 * byte), where);
        } else if (!strcmp(path, "VGA")) {
            if (addr < SPACE)
                access(K_VGA, write, addr, 0xff, val & 0xff, where);
        } else if (!strcmp(path, "CP") && !write)
            cp_read(addr, val, where);
    }
}

static void
write_profile(const char *path)
{
    static const char *names[K_KINDS] = { "r", "pll", "vga", "pkt3" };
    FILE              *f              = fopen(path, "w");

    if (!f) {
        perror(path);
        exit(2);
    }
    for (int k = 0; k < K_KINDS; k++)
        for (int w = 1; w >= 0; w--)
            for (uint32_t i = 0; i < SPACE / 4; i++) {
                const prof_t *p = &prof[k][w][i];

                if (!p->total)
                    continue;
                fprintf(f, "%s %s:%04X %ld", w ? "W" : "R", names[k], (k == K_REG) ? i << 2 : i, p->total);
                for (int j = 0; j < p->n; j++)
                    fprintf(f, " %08x*%ld", p->vals[j], p->counts[j]);
                fprintf(f, "%s\n", p->n == PROFILE_MAX ? " ..." : "");
            }
    fclose(f);
}

static void
report(void)
{
    printf("TRACE %ld accesses\n", accesses);
    for (int i = 0; i < ncases; i++) {
        const case_t *k       = &cases[i];
        const char   *verdict = "PASS";

        if (!k->on)
            continue;
        if (!accesses || (k->c[0].op != C_N && k->c[0].op != C_NR && !k->c[0].hits))
            verdict = "NOT-SEEN";
        for (int j = 0; j < k->nclauses && strcmp(verdict, "NOT-SEEN"); j++) {
            const clause_t *c     = &k->c[j];
            const int       broke = (c->op == C_W || c->op == C_RANY) ? !c->hits
                      : (c->op == C_N || c->op == C_NR)               ? c->hits > 0
                                                                      : c->bad > 0;

            if (broke && !c->info)
                verdict = "FAIL";
        }
        printf("RESULT %s %s %s:", k->id, verdict, k->rows);
        for (int j = 0; j < k->nclauses; j++) {
            const clause_t *c = &k->c[j];

            printf(" %s %s: %ld", j ? "|" : "", c->text, c->hits);
            if (c->bad)
                printf(" (%ld wrong, first %s)", c->bad, c->first_bad);
        }
        printf("\n");
    }
}

int
main(int argc, char **argv)
{
    static char buf[4096];

    if (argc != 5 && !(argc == 7 && !strcmp(argv[5], "-p"))) {
        fprintf(stderr, "usage: atidrv_check CASES BOARD CELL ACTIONS [-p PROFILE] < TRACE\n");
        return 2;
    }
    load_cases(argv[1], atoi(argv[2]), argv[3], argv[4]);
    if (argc == 7)
        for (int k = 0; k < K_KINDS; k++)
            for (int w = 0; w < 2; w++)
                prof[k][w] = calloc(SPACE / 4, sizeof(prof_t));
    while (fgets(buf, sizeof(buf), stdin))
        line(buf);
    report();
    if (argc == 7)
        write_profile(argv[6]);
    return 0;
}
