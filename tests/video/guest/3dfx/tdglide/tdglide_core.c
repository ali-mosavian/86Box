/* SPDX-License-Identifier: GPL-2.0-or-later */
/* tdglide's core: runs the suites' cases on the board, holds each to the model (tdglide_ref.c) under every open
   convention and keeps the closest, and writes the log (tdglide.log) and a BMP per case that is not a pass. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "tdglide.h"

struct tdg {
    tdg_board   board;
    tdg_file   *log;
    const char *outdir;
    const char *only[16];
    int         only_n;
    char        resume[72];
    int         resuming;
    int         bmp_all;
    int         captures_off; /* a capture that did not fit the output disk stops the rest */
    int         list;
    u32         n, pass, fail, counts, skip, unchecked;
    int         conv_first; /* the convention that won last, tried first */
};

/* ---- output ---- */

static void
out(tdg *t, const char *fmt, ...)
{
    char    line[512];
    va_list ap;

    va_start(ap, fmt);
    vsprintf(line, fmt, ap);
    va_end(ap);
    strcat(line, "\r\n");
    if (t->log)
        plat_write(t->log, line, (u32) strlen(line));
    plat_debug(line);
}

static void
put16(u8 *p, u32 v)
{
    p[0] = (u8) v;
    p[1] = (u8) (v >> 8);
}

static void
put32(u8 *p, u32 v)
{
    put16(p, v);
    put16(p + 2, v >> 16);
}

/* Three panels, each pixel doubled: what the board drew, what the model expects, and where they part (red differs,
   green matches, grey is left out). 0 when the file could not be written whole. */
static int
write_bmp(tdg *t, const char *name, const tdg_cell *got, const tdg_expect *e, const u8 *differs)
{
    static u8 row[TDG_W * 3 * 2 * 3];
    u8        head[54];
    char      path[160];
    tdg_file *f;
    int       y, x, panel, rep;
    u32       w = TDG_W * 3 * 2, h = TDG_H * 2;
    int       ok;

    sprintf(path, "%s%s", t->outdir, name);
    f = plat_create(path);
    if (!f)
        return 0;
    memset(head, 0, sizeof(head));
    head[0] = 'B';
    head[1] = 'M';
    put32(head + 2, 54 + w * h * 3);
    put32(head + 10, 54);
    put32(head + 14, 40);
    put32(head + 18, w);
    put32(head + 22, h);
    put16(head + 26, 1);
    put16(head + 28, 24);
    put32(head + 34, w * h * 3);
    ok = plat_write(f, head, 54);
    for (y = TDG_H - 1; y >= 0; y--) {
        u8 *p = row;

        for (panel = 0; panel < 3; panel++)
            for (x = 0; x < TDG_W; x++) {
                int i = y * TDG_W + x;
                u8  r, g, b;

                if (panel < 2) {
                    u16 c = panel ? e->cell.color[i] : got->color[i];

                    r = (u8) (((c >> 8) & 0xf8) | (c >> 13));
                    g = (u8) (((c >> 3) & 0xfc) | ((c >> 9) & 3));
                    b = (u8) (((c << 3) & 0xf8) | ((c >> 2) & 7));
                } else if (!e->sure[i]) {
                    r = g = b = 0x60;
                } else {
                    r = differs[i] ? 0xff : 0;
                    g = differs[i] ? 0 : 0xa0;
                    b = 0;
                }
                for (rep = 0; rep < 2; rep++) {
                    *p++ = b;
                    *p++ = g;
                    *p++ = r;
                }
            }
        for (rep = 0; rep < 2; rep++)
            ok = ok && plat_write(f, row, w * 3);
    }
    plat_close(f);
    return ok;
}

/* ---- judging ---- */

typedef struct verdict {
    u32 checked, differ;         /* colour pixels */
    u32 aux_checked, aux_differ; /* depth or alpha pixels */
    u32 drawn_checked, aux_drawn_checked; /* of those, the pixels the case reaches */
    u32 mean_differ;             /* 4x4 blocks whose mean is off (dithering) */
    int counts_differ;
    int unchecked;               /* a buffer the case asks for has none of the pixels it reaches checked */
    int first, aux_first;        /* the first pixel that differs, -1 for none */
    u8  differs[TDG_PIXELS];
} verdict;

static int
off565(u16 a, u16 b, int slack)
{
    int dr = (int) (a >> 11) - (int) (b >> 11);
    int dg = (int) ((a >> 5) & 63) - (int) ((b >> 5) & 63);
    int db = (int) (a & 31) - (int) (b & 31);

    return dr > slack || -dr > slack || dg > slack || -dg > slack || db > slack || -db > slack;
}

static int
count_off(u32 got, u32 want, u32 slack)
{
    u32 d = got > want ? got - want : want - got;

    return d > slack;
}

static void
judge(const tdg_case *c, const tdg_cell *got, const tdg_counts *gc, const tdg_expect *e, verdict *v)
{
    int i;

    memset(v, 0, sizeof(*v));
    v->first = v->aux_first = -1;
    for (i = 0; i < TDG_PIXELS; i++) {
        if ((c->checks & TDG_CHECK_COLOR) && e->sure[i]) {
            v->checked++;
            v->drawn_checked += e->drawn[i];
            if (off565(got->color[i], e->cell.color[i], e->slack[i])) {
                if (v->first < 0)
                    v->first = i;
                v->differ++;
                v->differs[i] = 1;
            }
        }
        if ((c->checks & TDG_CHECK_AUX) && e->aux_sure[i]) {
            int d = (int) got->aux[i] - (int) e->cell.aux[i];

            v->aux_checked++;
            v->aux_drawn_checked += e->drawn[i];
            if (d > e->aux_slack[i] || -d > e->aux_slack[i]) {
                if (v->aux_first < 0)
                    v->aux_first = i;
                v->aux_differ++;
                v->differs[i] = 1;
            }
        }
    }
    if (c->checks & TDG_CHECK_MEAN) {
        int bx, by, x, y;

        for (by = 0; by < TDG_H; by += 4)
            for (bx = 0; bx < TDG_W; bx += 4) {
                int sum[3] = { 0, 0, 0 }, same = 1;
                u32 full = e->full[by * TDG_W + bx];

                for (y = by; y < by + 4; y++)
                    for (x = bx; x < bx + 4; x++) {
                        int i2 = y * TDG_W + x;
                        u16 p  = got->color[i2];

                        if (!e->sure[i2] || e->full[i2] != full)
                            same = 0;
                        sum[0] += ((p >> 8) & 0xf8) | (p >> 13);
                        sum[1] += ((p >> 3) & 0xfc) | ((p >> 9) & 3);
                        sum[2] += ((p << 3) & 0xf8) | ((p >> 2) & 7);
                    }
                if (same && (sum[0] / 16 - TDG_R(full) > 4 || TDG_R(full) - sum[0] / 16 > 4
                             || sum[1] / 16 - TDG_G(full) > 4 || TDG_G(full) - sum[1] / 16 > 4
                             || sum[2] / 16 - TDG_B(full) > 4 || TDG_B(full) - sum[2] / 16 > 4))
                    v->mean_differ++;
            }
    }
    /* a case that reaches no pixel (all clipped or culled) is checked by the pixels it leaves alone */
    for (i = 0; i < TDG_PIXELS && !e->drawn[i]; i++)
        ;
    if (i == TDG_PIXELS)
        v->unchecked = ((c->checks & TDG_CHECK_COLOR) && !v->checked) || ((c->checks & TDG_CHECK_AUX) && !v->aux_checked);
    else
        v->unchecked = ((c->checks & TDG_CHECK_COLOR) && !v->drawn_checked)
                       || ((c->checks & TDG_CHECK_AUX) && !v->aux_drawn_checked);
    if (c->checks & TDG_CHECK_COUNTERS)
        v->counts_differ = count_off(gc->in, e->counts.in, e->counts_slack)
                           || count_off(gc->chroma_fail, e->counts.chroma_fail, e->counts_slack)
                           || count_off(gc->z_fail, e->counts.z_fail, e->counts_slack)
                           || count_off(gc->a_fail, e->counts.a_fail, e->counts_slack)
                           || count_off(gc->out, e->counts.out, e->counts_slack);
}

static u32
differences(const verdict *v)
{
    return v->differ + v->aux_differ + v->mean_differ + (u32) v->counts_differ;
}

/* How far a convention is from the drawing, the closest first: one that checks pixels the case reaches, by its
   differences (0 a match), then one that checks none of them in a buffer the case asks for, which is no evidence
   either way and so never wins over one that checks. */
static u32
score(const verdict *v)
{
    const u32 d = differences(v);

    return v->unchecked ? 0x80000000UL + d : d;
}

/* ---- running a case ---- */

static int
selected(tdg *t, const char *suite)
{
    int i;

    if (!t->only_n)
        return 1;
    for (i = 0; i < t->only_n; i++)
        if (!strcmp(t->only[i], suite))
            return 1;
    return 0;
}

static const char *current_suite;

static void
run_case(tdg *t, const tdg_case *c)
{
    static tdg_cell   before, after;
    static tdg_expect e, best_e;
    static verdict    v, best_v;
    tdg_counts        counts;
    tdg_conv          conv;
    int               k, best = -1;
    u32               ms;
    const char       *word;
    u32               pixels;

    t->n++;
    if (t->list) {
        out(t, "CASE %lu %s %s calls=%s", t->n, current_suite, c->id, c->calls);
        return;
    }
    if (t->resuming) {
        if (!strcmp(c->id, t->resume))
            t->resuming = 0;
        return;
    }
    if (c->tmus > t->board.tmus) {
        t->skip++;
        out(t, "RESULT %lu %s SKIP needs %d texture units", t->n, c->id, c->tmus);
        return;
    }
    ms = plat_ms();
    tdg_glide_scene(c);
    tdg_glide_read(&t->board, c, &before);
    tdg_glide_draw(&t->board, c);
    tdg_glide_read(&t->board, c, &after);
    tdg_glide_counts(&counts);

    for (k = 0; k < TDG_CONVS; k++) {
        int index = k == 0 ? t->conv_first : (k == t->conv_first ? 0 : k);

        tdg_conv_get(index, &conv);
        tdg_ref_run(&t->board, c, &before, &conv, &e);
        judge(c, &after, &counts, &e, &v);
        if (best < 0 || score(&v) < score(&best_v)) {
            best   = index;
            best_v = v;
            best_e = e;
        }
        if (!score(&v))
            break;
    }
    if (!score(&best_v))
        t->conv_first = best;
    /* the pixels decide DIFFER; counters alone that differ are COUNTS; a case that asks for a buffer and has none of
       the pixels it reaches there checked shows nothing of it, whatever its counters do */
    pixels = best_v.differ + best_v.aux_differ + best_v.mean_differ;
    if (pixels) {
        word = "DIFFER";
        t->fail++;
    } else if (best_v.unchecked) {
        word = "UNCHECKED";
        t->unchecked++;
    } else if (best_v.counts_differ) {
        word = "COUNTS";
        t->counts++;
    } else {
        word = "PASS";
        t->pass++;
    }
    out(t, "RESULT %lu %s %s conv=%d color=%lu/%lu aux=%lu/%lu mean=%lu counts=%s in=%lu/%lu out=%lu/%lu "
           "chroma=%lu/%lu z=%lu/%lu a=%lu/%lu ms=%lu",
        t->n, c->id, word, best, best_v.differ, best_v.checked, best_v.aux_differ, best_v.aux_checked,
        best_v.mean_differ, best_v.counts_differ ? "differ" : "ok", counts.in, best_e.counts.in, counts.out,
        best_e.counts.out, counts.chroma_fail, best_e.counts.chroma_fail, counts.z_fail, best_e.counts.z_fail,
        counts.a_fail, best_e.counts.a_fail, plat_ms() - ms);
    if (best_v.first >= 0)
        out(t, "  color first at %d,%d got %04x want %04x before %04x", best_v.first % TDG_W, best_v.first / TDG_W,
            after.color[best_v.first], best_e.cell.color[best_v.first], before.color[best_v.first]);
    if (best_v.aux_first >= 0)
        out(t, "  aux first at %d,%d got %04x want %04x before %04x", best_v.aux_first % TDG_W,
            best_v.aux_first / TDG_W, after.aux[best_v.aux_first], best_e.cell.aux[best_v.aux_first],
            before.aux[best_v.aux_first]);
    if ((pixels || t->bmp_all) && !t->captures_off) {
        char name[16];

        sprintf(name, "C%05lu.BMP", t->n);
        if (!write_bmp(t, name, &after, &best_e, best_v.differs)) {
            t->captures_off = 1;
            out(t, "CAPTURES OFF: %s did not fit, no more are written", name);
        }
    }
}

static void
emit(tdg *t, const tdg_case *c)
{
    run_case(t, c);
}

const tdg_board *
tdg_board_of(const tdg *t)
{
    return &t->board;
}

/* ---- cases ---- */

void
tdg_case_id(tdg_case *c, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsprintf(c->id, fmt, ap);
    va_end(ap);
}

void
tdg_case_calls(tdg_case *c, const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    vsprintf(c->calls, fmt, ap);
    va_end(ap);
}

static void
corner(tdg_vertex *v, float x, float y)
{
    v->x   = x;
    v->y   = y;
    v->r   = 200.0f;
    v->g   = 100.0f;
    v->b   = 50.0f;
    v->a   = 160.0f;
    v->z   = 16384.0f;
    v->oow = 1.0f;
    v->s   = 0.0f;
    v->t   = 0.0f;
}

void
tdg_base_case(tdg_case *c)
{
    int i;

    memset(c, 0, sizeof(*c));
    c->st.cc.func       = GR_COMBINE_FUNCTION_LOCAL;
    c->st.cc.factor     = GR_COMBINE_FACTOR_NONE;
    c->st.cc.local      = GR_COMBINE_LOCAL_ITERATED;
    c->st.cc.other      = GR_COMBINE_OTHER_NONE;
    c->st.ac            = c->st.cc;
    c->st.constant      = TDG_ARGB(90, 30, 220, 140);
    c->st.blend_src     = GR_BLEND_ONE;
    c->st.blend_dst     = GR_BLEND_ZERO;
    c->st.blend_asrc    = GR_BLEND_ONE;
    c->st.blend_adst    = GR_BLEND_ZERO;
    c->st.alpha_func    = GR_CMP_ALWAYS;
    c->st.chroma_key    = TDG_ARGB(0, 1, 2, 3);
    c->st.depth_mode    = GR_DEPTHBUFFER_DISABLE;
    c->st.depth_func    = GR_CMP_LESS;
    c->st.rgb_mask      = 1;
    c->st.fog_mode      = GR_FOG_DISABLE;
    c->st.fog_color     = TDG_ARGB(0, 240, 16, 120);
    c->st.dither        = GR_DITHER_DISABLE;
    c->st.origin        = GR_ORIGIN_UPPER_LEFT;
    c->st.buffer        = GR_BUFFER_BACKBUFFER;
    c->st.cull          = GR_CULL_DISABLE;
    for (i = 0; i < 2; i++) {
        tdg_tmu *u = &c->st.tmu[i];

        u->format     = GR_TEXFMT_ARGB_4444;
        u->large_lod  = GR_LOD_8;
        u->small_lod  = GR_LOD_8;
        u->aspect     = GR_ASPECT_1x1;
        u->pattern    = TDG_TEX_SOLID;
        u->solid      = 0xc4be;
        u->min_filter = u->mag_filter = GR_TEXTUREFILTER_POINT_SAMPLED;
        u->clamp_s = u->clamp_t = GR_TEXTURECLAMP_WRAP;
        u->mipmap     = GR_MIPMAP_DISABLE;
        u->levels     = GR_MIPMAPLEVELMASK_BOTH;
        u->pal_from   = 1; /* no entry patched */
        u->pal_to     = 0;
        u->table      = GR_TEXTABLE_NCC0;
        u->detail_max = 1.0f;
        u->rgb.func   = GR_COMBINE_FUNCTION_LOCAL;
        u->rgb.factor = GR_COMBINE_FACTOR_NONE;
        u->alpha      = u->rgb;
    }
    c->sc.kind  = TDG_SCENE_PLAIN;
    c->sc.color = TDG_ARGB(0, 32, 64, 96);
    c->sc.alpha = 0x40;
    c->sc.depth = 0x8000;
    c->pr.kind  = TDG_PRIM_TRIS;
    c->pr.n     = 6;
    corner(&c->pr.v[0], 8.0f, 8.0f);
    corner(&c->pr.v[1], 56.0f, 8.0f);
    corner(&c->pr.v[2], 56.0f, 56.0f);
    c->pr.v[3] = c->pr.v[0];
    c->pr.v[4] = c->pr.v[2];
    corner(&c->pr.v[5], 8.0f, 56.0f);
    c->checks = TDG_CHECK_COLOR | TDG_CHECK_AUX | TDG_CHECK_COUNTERS;
}

/* ---- main ---- */

static void
usage(void)
{
    int i;

    plat_debug("tdglide [-o OUTDIR] [-bmp] [-list] [-resume CASE] [SUITE...]\r\n");
    for (i = 0; tdg_suites[i].name; i++) {
        char line[160];

        sprintf(line, "  %-8s %s\r\n", tdg_suites[i].name, tdg_suites[i].what);
        plat_debug(line);
    }
}

int
tdg_main(int argc, char **argv)
{
    static tdg t;
    char       path[160];
    tdg_case   base;
    int        i, rc;

    memset(&t, 0, sizeof(t));
    t.outdir = "";
    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-o") && i + 1 < argc)
            t.outdir = argv[++i];
        else if (!strcmp(argv[i], "-bmp"))
            t.bmp_all = 1;
        else if (!strcmp(argv[i], "-list"))
            t.list = 1;
        else if (!strcmp(argv[i], "-resume") && i + 1 < argc) {
            strncpy(t.resume, argv[++i], sizeof(t.resume) - 1);
            t.resuming = 1;
        } else if (argv[i][0] == '-') {
            usage();
            return 2;
        } else if (t.only_n < 16)
            t.only[t.only_n++] = argv[i];
    }
    sprintf(path, "%stdglide.log", t.outdir);
    t.log = plat_create(path);
    if (!t.list) {
        rc = tdg_glide_open(&t.board);
        if (rc) {
            out(&t, "TDGLIDE NO-BOARD %d", rc);
            if (t.log)
                plat_close(t.log);
            return 1;
        }
    } else
        t.board.tmus = 2;
    out(&t, "TDGLIDE board glide=%s type=%d fbi_rev=%d fb=%dMB tmus=%d tmu_rev=%d/%d tmu_mem=%d/%dMB sli=%d",
        t.board.version, t.board.type, t.board.fbi_rev, t.board.fb_mb, t.board.tmus, t.board.tmu_rev[0],
        t.board.tmu_rev[1], t.board.tmu_mb[0], t.board.tmu_mb[1], t.board.sli);
    tdg_base_case(&base);
    for (i = 0; tdg_suites[i].name; i++) {
        if (!selected(&t, tdg_suites[i].name))
            continue;
        current_suite = tdg_suites[i].name;
        out(&t, "SUITE %s", tdg_suites[i].name);
        tdg_suites[i].make(&t, emit, &base);
    }
    out(&t, "TDGLIDE DONE cases=%lu pass=%lu differ=%lu counts=%lu skip=%lu unchecked=%lu", t.n, t.pass, t.fail, t.counts,
        t.skip, t.unchecked);
    if (!t.list)
        tdg_glide_close();
    if (t.log)
        plat_close(t.log);
    return t.fail ? 1 : 0;
}
