/*
 * SOLARFIX - code-only patcher for Solar Winds on AWE64.
 *
 * Tested on the v1.0 and v1.1 shareware release.
 *
 * Modifies SOLAR1.EXE and BH_VFD.DAT to not hang under AWE64 Gold:
 *
 *  EXE: repair CT-VOICE fn6 table entry (0x6B06 -> 0x083A)
 *       and force the driver init to run.
 *
 *  DAT: decode Creative ADPCM to 8-bit PCM, resample to 4000 Hz,
 *       apply 2x gain, and rebuild the bank no larger than the original.
 *
 * 32-bit build: gcc -O2 -o SolarFix.exe solarfix.c
 * 16-bit build: wcl -bcl=dos -fe=SOLARFIX.EXE solarfix.c
 *
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SIG "Creative Sound Blaster Card"
#define TARGET_RATE 4000L
#define TARGET_TC (256 - (1000000L / TARGET_RATE))

static void die(const char *msg)
{
    fprintf(stderr, "error: %s\n", msg);
    exit(1);
}

static FILE *open_file(const char *path, const char *mode)
{
    FILE *f = fopen(path, mode);
    if (!f) { fprintf(stderr, "cannot open %s\n", path); exit(1); }
    return f;
}

static void seek_file(FILE *f, long pos)
{
    if (fseek(f, pos, SEEK_SET)) die("seek failed");
}

static long file_size(FILE *f)
{
    long n;
    if (fseek(f, 0, SEEK_END)) die("seek failed");

    n = ftell(f);
    if (n < 0) die("bad file size");

    seek_file(f, 0);
    return n;
}

static void read_bytes(FILE *f, void *p, size_t n)
{
    if (fread(p, 1, n, f) != n) die("short read");
}

static void write_bytes(FILE *f, const void *p, size_t n)
{
    if (fwrite(p, 1, n, f) != n) die("short write");
}

static void close_file(FILE *f)
{
    if (fclose(f)) die("close failed");
}

static int read_byte(FILE *f)
{
    int c = fgetc(f);
    if (c == EOF) die("short read");
    return c;
}

static void write_byte(FILE *f, int c)
{
    if (fputc(c, f) == EOF) die("short write");
}

static void copy_bytes(FILE *src, FILE *dst, unsigned long n)
{
    static unsigned char buf[4096];
    while (n)
    {
        size_t k = n > sizeof(buf) ? sizeof(buf) : (size_t)n;
        read_bytes(src, buf, k);
        write_bytes(dst, buf, k);
        n -= k;
    }
}

/* Explicit 8.3 backup names work on DOS and Windows alike. */
static void backup_once(const char *path, const char *bak)
{
    FILE *src, *dst;
    long n;
    dst = fopen(bak, "rb");
    if (dst) { close_file(dst); return; }
    src = open_file(path, "rb");
    n = file_size(src);
    dst = open_file(bak, "wb");
    copy_bytes(src, dst, (unsigned long)n);
    close_file(dst);
    close_file(src);
}

static int patch_exe(const char *path, const char *bak)
{
    static const unsigned char init[7] = {0xB8,0x3A,0x08,0x3B,0x06,0x91,0x00};
    static const unsigned char fn6_new[2] = {0x3A,0x08};
    static const unsigned char jump_new[2] = {0x90,0x90};
    unsigned char buf[sizeof(SIG)];
    FILE *f = open_file(path, "rb");
    long size = file_size(f);
    long pos = -1, base, fn6, jump, i;
    int c, fn6_changed, jump_changed;

    /* Only inspect candidate positions beginning with the signature's C. */
    for (i = 0; i <= size - (long)sizeof(SIG); i++)
    {
        c = read_byte(f);
        if (c != SIG[0]) continue;
        read_bytes(f, buf, sizeof(SIG) - 1);
        if (memcmp(buf, SIG + 1, sizeof(SIG) - 1) == 0) { pos = i; break; }
        seek_file(f, i + 1);
    }

    if (pos < 0) die("CT-VOICE header string not found in EXE");
    if (pos < 0x0C) die("bad driver base");

    base = pos - 0x0C;
    if (size - base < 0x7E3L) die("truncated CT-VOICE driver");

    seek_file(f, base);
    if (read_byte(f) != 0xE9) die("unexpected CT-VOICE driver header");

    seek_file(f, base + 0x7DAL);
    read_bytes(f, buf, sizeof(init));
    if (memcmp(buf, init, sizeof(init)) != 0) die("unexpected CT-VOICE init bytes");

    fn6 = base + 0x91L;
    jump = base + 0x7E1L;
    seek_file(f, fn6);
    read_bytes(f, buf, 2);
    fn6_changed = buf[0] == 0x06 && buf[1] == 0x6B;
    if (!fn6_changed && memcmp(buf, fn6_new, 2)) die("unexpected fn6 table bytes");

    seek_file(f, jump);
    read_bytes(f, buf, 2);
    jump_changed = buf[0] == 0x74 && buf[1] == 0x25;
    if (!jump_changed && memcmp(buf, jump_new, 2)) die("unexpected init jump bytes");
    close_file(f);

    if (!fn6_changed && !jump_changed) printf("%s already patched\n", path);
    else
    {
        backup_once(path, bak);
        f = open_file(path, "r+b");
        seek_file(f, fn6);
        write_bytes(f, fn6_new, 2);
        seek_file(f, jump);
        write_bytes(f, jump_new, 2);
        close_file(f);
        printf("patched %s (fn6 0x%lX, init jump 0x%lX)\n", path, (unsigned long)fn6, (unsigned long)jump);
    }
    return fn6_changed || jump_changed;
}

static unsigned char clip8(int v)
{
    if (v < 0) return 0;
    if (v > 255) return 255;
    return (unsigned char)v;
}

static int expand_nibble(int pred, int *step, int nib, int size, int shift)
{
    int sign = nib & (1 << (size - 1));
    int delta = nib & ((1 << (size - 1)) - 1);
    long diff = (long)delta << (7 + *step + shift);
    long next = (long)pred + (sign ? -diff : diff);
    if (next < -16384L) next = -16384L;
    if (next > 16256L) next = 16256L;
    if (delta >= (2 * size - 3) && *step < 3) (*step)++;
    else if (delta == 0 && *step > 0) (*step)--;
    return (int)next;
}

/* Sequential SB-Pro ADPCM decoder: one PCM value at a time. */
typedef struct
{
    FILE *f;
    int pack, pred, step, b, part, per;
    int first;
} Decoder;

static int samples_per_byte(int pack)
{
    return pack == 1 ? 2 : pack == 2 ? 3 : 4;
}

static void decoder_init(Decoder *d, FILE *f, int pack)
{
    d->f = f;
    d->pack = pack;
    d->pred = (read_byte(f) - 128) * 128;
    d->step = 0;
    d->b = 0;
    d->part = 0;
    d->per = samples_per_byte(pack);
    d->first = 1;
}

static int decode_next(Decoder *d)
{
    int nib, bits, shift = 0;
    if (d->first) d->first = 0;
    else
    {
        if (d->part == 0) d->b = read_byte(d->f);
        if (d->pack == 1)
        {
            bits = 4;
            nib = (d->b >> (4 - 4 * d->part)) & 15;
        }
        else if (d->pack == 2)
        {
            bits = d->part == 2 ? 2 : 3;
            nib = d->part == 0 ? d->b >> 5 : d->part == 1 ? (d->b >> 2) & 7 : d->b & 3;
        }
        else
        {
            bits = 2;
            shift = 2;
            nib = (d->b >> (6 - 2 * d->part)) & 3;
        }
        d->pred = expand_nibble(d->pred, &d->step, nib, bits, shift);
        if (++d->part == d->per) d->part = 0;
    }

    /* Same as an arithmetic right shift by 8, without relying on it. */
    return clip8((int)(((long)d->pred + 32768L) / 256L));
}

static void put24(FILE *f, unsigned long v)
{
    write_byte(f, (int)(v & 0xFF));
    write_byte(f, (int)((v >> 8) & 0xFF));
    write_byte(f, (int)((v >> 16) & 0xFF));
}

static unsigned long get24(const unsigned char *p)
{
    return (unsigned long)p[0] | ((unsigned long)p[1] << 8) | ((unsigned long)p[2] << 16);
}

typedef struct
{
    unsigned long off, payload_len, decoded_len, pcm_len, new_off;
    long src_rate;
    int pack, tc, present;
} Sample;

/* Emit only the required output samples, using two adjacent decoded values. */
static void write_resampled(FILE *in, FILE *out, const Sample *s)
{
    Decoder d;
    unsigned long i, j, at = 0;
    int a, b, v;
    double pos, frac;
    if (!s->pcm_len) return;

    decoder_init(&d, in, s->pack);
    a = decode_next(&d);
    b = s->decoded_len > 1 ? decode_next(&d) : a;

    for (i = 0; i < s->pcm_len; i++)
    {
        pos = ((double)i * s->src_rate) / TARGET_RATE;
        j = (unsigned long)pos;
        frac = pos - (double)j;
        while (at < j)
        {
            ++at;
            a = b;
            if (at + 1 < s->decoded_len) b = decode_next(&d);
        }
        v = (int)(a + (b - a) * frac + 0.5);
        write_byte(out, clip8(128 + ((int)clip8(v) - 128) * 2));
    }
}

static void build_bank(const char *path, const char *bak)
{
    FILE *in = open_file(path, "rb"), *out;
    unsigned long size = (unsigned long)file_size(in);
    unsigned char header[0x28], block[6];
    Sample s[7] = {0};
    unsigned long total = 0x28, len, excess;
    int i, last;
    if (size < sizeof(header)) die("BH_VFD.DAT too small");

    read_bytes(in, header, sizeof(header));

    /* First pass: calculate the complete output layout before writing. */
    for (i = 0; i < 7; i++)
    {
        s[i].off = (unsigned long)header[i*2] | ((unsigned long)header[i*2+1] << 8);
        if (s[i].off >= size) continue;

        seek_file(in, (long)s[i].off);
        if (read_byte(in) == 0) continue; /* empty block in a rebuilt bank */

        seek_file(in, (long)s[i].off);
        if (size - s[i].off < sizeof(block)) die("truncated VOC header");

        read_bytes(in, block, sizeof(block));
        if (block[0] != 1) die("unexpected VOC block type");

        len = get24(block + 1);
        if (len < 2 || len > size - s[i].off - 4) die("bad VOC block length");

        s[i].present = 1;
        s[i].payload_len = len - 2;
        s[i].pack = block[5];
        s[i].tc = block[4];
        if (s[i].pack == 0) s[i].pcm_len = s[i].payload_len;
        else
        {
            if (s[i].pack > 3) die("unsupported VOC pack method");
            if (!s[i].payload_len) die("empty ADPCM block");

            s[i].decoded_len = 1 + (s[i].payload_len - 1) * samples_per_byte(s[i].pack);
            s[i].src_rate = (long)(1000000.0 / (256 - s[i].tc) + 0.5);
            s[i].pcm_len = (unsigned long)(((double)s[i].decoded_len * TARGET_RATE) / s[i].src_rate + 0.5);
            s[i].tc = (int)TARGET_TC;
        }
    }

    for (i = 0; i < 7; i++) total += s[i].present ? 7 + s[i].pcm_len : 1;
    if (total > size)
    {
        excess = total - size;
        last = 5; /* sample 6 */
        while (last >= 0 && !s[last].present) last--;

        if (last < 0 || s[last].pcm_len <= excess) die("cannot fit bank");

        s[last].pcm_len -= excess;
        total -= excess;
        printf("trimmed sample %d by %lu samples\n", last + 1, excess);
    }

    memset(header, 0, sizeof(header));
    len = sizeof(header);
    for (i = 0; i < 7; i++)
    {
        if (len > 0xFFFFUL) die("bank offset exceeds 16 bits");
        if (s[i].present && s[i].pcm_len > 0xFFFFFDUL) die("VOC length exceeds 24 bits");

        s[i].new_off = len;
        header[i*2] = (unsigned char)len;
        header[i*2+1] = (unsigned char)(len >> 8);
        len += s[i].present ? 7 + s[i].pcm_len : 1;
    }
    if (len != total) die("internal bank size mismatch");

    /* Second pass: stage the bank on disk so the input stays intact. */
    out = tmpfile();
    if (!out) die("cannot create temporary bank");

    write_bytes(out, header, sizeof(header));
    for (i = 0; i < 7; i++)
    {
        if (s[i].present)
        {
            seek_file(in, (long)(s[i].off + 6));
            write_byte(out, 1);
            put24(out, 2 + s[i].pcm_len);
            write_byte(out, s[i].tc);
            write_byte(out, 0);

            if (s[i].pack == 0) copy_bytes(in, out, s[i].pcm_len);
            else write_resampled(in, out, &s[i]);
        }
        write_byte(out, 0);
    }

    if (ftell(out) != (long)total) die("internal bank size mismatch");
    if (fflush(out)) die("temporary bank write failed");

    seek_file(out, 0);
    close_file(in);

    backup_once(path, bak);
    in = open_file(path, "wb");
    copy_bytes(out, in, total);
    close_file(in);
    close_file(out);

    printf("rebuilt %s: %lu -> %lu bytes\n", path, size, total);
    printf("  offsets:");

    for (i = 0; i < 7; i++) printf(" 0x%lX", s[i].new_off);
    printf("\n");
}

int main(void)
{
    FILE *t = open_file("SOLAR1.EXE", "rb");
    close_file(t);

    t = open_file("BH_VFD.DAT", "rb");
    close_file(t);

    printf("Solar Winds AWE64 fix patcher\n");

    patch_exe("SOLAR1.EXE", "SOLAR1.BAK");
    build_bank("BH_VFD.DAT", "BH_VFD.BAK");

    printf("done; originals saved as .BAK\n");
    return 0;
}
