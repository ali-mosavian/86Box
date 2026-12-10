/* text.c: the runtime's strings and formatting (dos.h): the mem and str functions clang may also call on its own,
   a printf subset, and the log a guest program writes its verdicts to. */
#include "dos.h"

void *
memset(void *p, int c, size_t n)
{
    void *d = p;

    __asm__ volatile("rep stosb" : "+D"(d), "+c"(n) : "a"(c) : "memory");
    return p;
}

void *
memcpy(void *d, const void *s, size_t n)
{
    void *to = d;

    __asm__ volatile("rep movsb" : "+D"(to), "+S"(s), "+c"(n) : : "memory");
    return d;
}

int
memcmp(const void *a, const void *b, size_t n)
{
    const uint8_t *x = a;
    const uint8_t *y = b;

    for (; n; n--, x++, y++)
        if (*x != *y)
            return *x - *y;
    return 0;
}

size_t
strlen(const char *s)
{
    size_t n = 0;

    while (s[n])
        n++;
    return n;
}

int
strncmp(const char *a, const char *b, size_t n)
{
    for (; n; n--, a++, b++)
        if ((*a != *b) || !*a)
            return (uint8_t) *a - (uint8_t) *b;
    return 0;
}

int
strcmp(const char *a, const char *b)
{
    return strncmp(a, b, (size_t) -1);
}

/* Appends c to buf while room is left; counts it either way. */
static void
put(char *buf, size_t n, size_t *at, char c)
{
    if (*at + 1 < n)
        buf[*at] = c;
    (*at)++;
}

int
vfmt(char *buf, size_t n, const char *f, va_list ap)
{
    size_t at = 0;

    for (; *f; f++) {
        char         digits[12];
        const char  *s;
        unsigned int len   = 0;
        int          left  = 0;
        int          zero  = 0;
        int          width = 0;
        int          prec  = -1;
        int          minus = 0;

        if (*f != '%') {
            put(buf, n, &at, *f);
            continue;
        }
        for (f++; (*f == '-') || (*f == '0'); f++) {
            if (*f == '-')
                left = 1;
            else
                zero = 1;
        }
        for (; (*f >= '0') && (*f <= '9'); f++)
            width = width * 10 + (*f - '0');
        if (*f == '.')
            for (prec = 0, f++; (*f >= '0') && (*f <= '9'); f++)
                prec = prec * 10 + (*f - '0');
        while (*f == 'l')
            f++;
        switch (*f) {
            case 'd':
            case 'i':
            case 'u':
            case 'x':
            case 'X':
                {
                    const unsigned int base = ((*f == 'x') || (*f == 'X')) ? 16 : 10;
                    const char        *set  = (*f == 'X') ? "0123456789ABCDEF" : "0123456789abcdef";
                    uint32_t           v    = va_arg(ap, uint32_t);

                    if (((*f == 'd') || (*f == 'i')) && ((int32_t) v < 0)) {
                        minus = 1;
                        v     = (uint32_t) - (int32_t) v;
                    }
                    do {
                        digits[sizeof(digits) - 1 - len++] = set[v % base];
                        v /= base;
                    } while (v);
                    s = digits + sizeof(digits) - len;
                    break;
                }
            case 'c':
                digits[0] = (char) va_arg(ap, int);
                s         = digits;
                len       = 1;
                break;
            case 's':
                s = va_arg(ap, const char *);
                if (!s)
                    s = "(null)";
                while (s[len] && ((prec < 0) || (len < (unsigned int) prec)))
                    len++;
                break;
            default:
                put(buf, n, &at, *f ? *f : '%');
                if (!*f)
                    f--;
                continue;
        }
        width -= (int) len + minus;
        if (minus && zero)
            put(buf, n, &at, '-');
        for (; !left && (width > 0); width--)
            put(buf, n, &at, zero ? '0' : ' ');
        if (minus && !zero)
            put(buf, n, &at, '-');
        for (unsigned int i = 0; i < len; i++)
            put(buf, n, &at, s[i]);
        for (; left && (width > 0); width--)
            put(buf, n, &at, ' ');
    }
    if (n)
        buf[(at < n) ? at : n - 1] = 0;
    return (int) at;
}

int
fmt(char *buf, size_t n, const char *f, ...)
{
    va_list ap;
    int     len;

    va_start(ap, f);
    len = vfmt(buf, n, f, ap);
    va_end(ap);
    return len;
}

static int         log_file   = -1;
static const char *log_prefix = "";

void
log_open(const char *path, const char *prefix)
{
    log_prefix = prefix;
    log_file   = path ? dos_create(path) : -1;
}

void
log_line(const char *f, ...)
{
    char    line[512];
    va_list ap;
    size_t  len;

    va_start(ap, f);
    vfmt(line, sizeof(line) - 2, f, ap);
    va_end(ap);
    len         = strlen(line);
    line[len++] = '\r';
    line[len++] = '\n';
    if (log_file >= 0)
        dos_write(log_file, line, (unsigned int) len);
    dos_write(1, line, (unsigned int) len);
    for (const char *p = log_prefix; *p; p++)
        outb(0xe9, (uint8_t) *p);
    for (size_t i = 0; i + 2 < len; i++)
        outb(0xe9, (uint8_t) line[i]);
    outb(0xe9, '\n');
}

void
log_close(void)
{
    if (log_file >= 0)
        dos_close(log_file);
    log_file = -1;
}
