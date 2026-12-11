/* tdreg.c: tdreg's main and its reporting (tdreg.h): finds the 3dfx board on PCI, maps its BARs, runs the suites the
   command line names (all without names) on the chips they cover, and writes the verdicts to tdreg.log, standard
   output and port E9h.

       tdreg [-o OUTDIR] [SUITE...]

   The log opens with BOARD, then for each case CASE id and its source, a RESULT line per check and ends with
   SUMMARY and TDREG DONE (TDREG NO-BOARD without a board). */
#include "tdreg.h"

static const suite_t *const suites[] = { &suite_pci, &suite_init, &suite_2d, &suite_2dfifo, &suite_timing };

static const char  *case_id = "-";
static unsigned int counts[4]; /* PASS, FAIL, INFO, SKIP */

static void
result(unsigned int kind, const char *what, const char *values)
{
    static const char *const names[4] = { "PASS", "FAIL", "INFO", "SKIP" };

    counts[kind]++;
    log_line("RESULT %s %s %s%s%s", case_id, names[kind], what, *values ? " " : "", values);
}

void
tdr_case(const char *id, const char *source)
{
    case_id = id;
    log_line("CASE %s", id);
    log_line("  %s", source);
}

void
tdr_check(const char *what, uint32_t expected, uint32_t got)
{
    char values[32];

    fmt(values, sizeof(values), "%08x %08x", expected, got);
    result((expected == got) ? 0 : 1, what, values);
}

void
tdr_info(const char *what, uint32_t got)
{
    char values[16];

    fmt(values, sizeof(values), "%08x", got);
    result(2, what, values);
}

void
tdr_skip(const char *why)
{
    result(3, why, "");
}

void
tdr_note(const char *f, ...)
{
    char    line[256];
    va_list ap;

    va_start(ap, f);
    vfmt(line, sizeof(line), f, ap);
    va_end(ap);
    log_line("  %s", line);
}

static int
is_board(uint16_t device)
{
    return (device == 1) || (device == 2) || (device == 3) || (device == 5);
}

/* The first 3dfx board, its BARs mapped; 0 when there is none or a BAR does not map. */
static int
find_board(board_t *b)
{
    static const struct {
        uint16_t     device;
        unsigned int chip;
        const char  *name;
    } chips[] = {
        { 1, CHIP_V1,      "Voodoo Graphics" },
        { 2, CHIP_V2,      "Voodoo2"         },
        { 3, CHIP_BANSHEE, "Voodoo Banshee"  },
        { 5, CHIP_V3,      "Voodoo3"         },
    };
    const int fn = pci_find(0x121a, is_board, 0, &b->device);

    if (fn < 0)
        return 0;
    b->fn = (unsigned int) fn;
    for (size_t i = 0; i < sizeof(chips) / sizeof(chips[0]); i++)
        if (chips[i].device == b->device) {
            b->chip = chips[i].chip;
            b->name = chips[i].name;
        }
    for (unsigned int i = 0; i < 3; i++)
        b->bar[i] = pci_read(b->fn, 0x10 + 4 * i, 4);
    b->regs = dos_map(b->bar[0] & ~0xfu, (b->chip & CHIPS_SST) ? (16u << 20) : (32u << 20));
    if (b->chip & CHIPS_SST)
        b->lfb = b->regs ? (volatile uint8_t *) b->regs + (4u << 20) : NULL;
    else {
        b->lfb = dos_map(b->bar[1] & ~0xfu, 32u << 20);
        b->io  = (uint16_t) (b->bar[2] & ~3u);
    }
    return b->regs && b->lfb;
}

int
main(int argc, char **argv)
{
    static char path[96] = "TDREG.LOG";
    board_t     b;
    int         named = 0;

    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "-o") && (i + 1 < argc)) {
            fmt(path, sizeof(path), "%sTDREG.LOG", argv[++i]);
            argv[i - 1] = argv[i] = NULL;
        } else
            named = 1;
    log_open(path, "tdreg ");
    memset(&b, 0, sizeof(b));
    if (!find_board(&b)) {
        log_line("TDREG NO-BOARD");
        log_close();
        return 2;
    }
    log_line("BOARD %s device %04x at %02x:%02x.%x BAR0 %08x BAR1 %08x BAR2 %08x", b.name, b.device, b.fn >> 8,
             (b.fn >> 3) & 0x1f, b.fn & 7, b.bar[0], b.bar[1], b.bar[2]);
    for (size_t s = 0; s < sizeof(suites) / sizeof(suites[0]); s++) {
        int run = !named;

        for (int i = 1; named && (i < argc); i++)
            run |= argv[i] && !strcmp(argv[i], suites[s]->name);
        if (!run)
            continue;
        log_line("SUITE %s", suites[s]->name);
        if (suites[s]->chips & b.chip)
            suites[s]->run(&b);
        else {
            case_id = suites[s]->name;
            tdr_skip("not this chip");
        }
    }
    log_line("SUMMARY pass=%u fail=%u info=%u skip=%u", counts[0], counts[1], counts[2], counts[3]);
    log_line("TDREG DONE");
    log_close();
    return counts[1] ? 1 : 0;
}
