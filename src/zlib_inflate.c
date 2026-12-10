#include "zlib_inflate.h"

#include <string.h>

/* ------------------------------------------------------------------ bits --- */

typedef struct {
    const unsigned char *data;
    size_t len;
    size_t pos;    /* byte position */
    unsigned bit;  /* bits consumed in data[pos] */
    bool overrun;
} Bits;

static unsigned peek_bits(Bits *b, int n)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < n; ++i) {
        size_t byte = b->pos;
        unsigned bit = b->bit + (unsigned)i;
        unsigned char c;
        if (byte + (bit >> 3) >= b->len) {
            b->overrun = true;
            return 0;
        }
        c = b->data[byte + (bit >> 3)];
        v |= (unsigned)((c >> (bit & 7)) & 1) << i;
    }
    return v;
}

static void drop_bits(Bits *b, int n)
{
    b->bit += (unsigned)n;
    b->pos += b->bit >> 3;
    b->bit &= 7;
}

/* --------------------------------------------------------------- huffman --- */

#define MAX_BITS 15
#define MAX_LIT 288
#define MAX_DIST 32

typedef struct {
    short count[MAX_BITS + 1];
    short symbol[MAX_LIT + MAX_DIST];
} Huff;

/* Builds canonical Huffman decoding tables from code lengths (RFC 1951 3.2.2). */
static void huff_build(Huff *h, const unsigned char *lengths, int n)
{
    short offs[MAX_BITS + 1];
    int i;
    memset(h->count, 0, sizeof(h->count));
    memset(h->symbol, 0, sizeof(h->symbol));
    for (i = 0; i < n; ++i) {
        h->count[lengths[i]]++;
    }
    h->count[0] = 0;
    offs[1] = 0;
    for (i = 1; i < MAX_BITS; ++i) {
        offs[i + 1] = (short)(offs[i] + h->count[i]);
    }
    for (i = 0; i < n; ++i) {
        if (lengths[i] != 0) {
            h->symbol[offs[lengths[i]]++] = (short)i;
        }
    }
}

static int huff_decode(Bits *b, const Huff *h)
{
    int code = 0;
    int first = 0;
    int index = 0;
    int len;
    for (len = 1; len <= MAX_BITS; ++len) {
        int count;
        code |= (int)peek_bits(b, 1);
        drop_bits(b, 1);
        if (b->overrun) {
            return -1;
        }
        count = h->count[len];
        if (code - count < first) {
            return h->symbol[index + (code - first)];
        }
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

/* ------------------------------------------------------------- inflate ----- */

static const short LEN_BASE[29] = {3,  4,  5,  6,  7,  8,  9,  10, 11,  13,  15,  17,  19,  23, 27,
                                   31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258};
static const short LEN_EXTRA[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2,
                                    2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short DIST_BASE[30] = {1,   2,   3,   4,   5,   7,    9,    13,   17,   25,
                                    33,  49,  65,  97,  129, 193,  257,  385,  513,  769,
                                    1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const short DIST_EXTRA[30] = {0, 0, 0, 0, 1, 1, 2, 2,  3,  3,  4,  4,  5,  5,  6,
                                     6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13};
static const unsigned char CLEN_ORDER[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5,
                                             11, 4, 12, 3, 13, 2, 14, 1, 15};

typedef struct {
    unsigned char *out;
    size_t cap;
    size_t used;
    bool full;
} Sink;

static bool put_byte(Sink *s, unsigned char c)
{
    if (s->used >= s->cap) {
        s->full = true;
        return false;
    }
    s->out[s->used++] = c;
    return true;
}

static void fixed_tables(Huff *lit, Huff *dist)
{
    unsigned char lengths[MAX_LIT];
    int i;
    for (i = 0; i < 144; ++i) {
        lengths[i] = 8;
    }
    for (i = 144; i < 256; ++i) {
        lengths[i] = 9;
    }
    for (i = 256; i < 280; ++i) {
        lengths[i] = 7;
    }
    for (i = 280; i < 288; ++i) {
        lengths[i] = 8;
    }
    huff_build(lit, lengths, 288);
    for (i = 0; i < 32; ++i) {
        lengths[i] = 5;
    }
    huff_build(dist, lengths, 32);
}

static long inflate_blocks(Bits *b, Sink *sink)
{
    Huff lit;
    Huff dist;
    bool last = false;

    while (!last && !b->overrun) {
        int type;
        last = peek_bits(b, 1) != 0;
        drop_bits(b, 1);
        type = (int)peek_bits(b, 2);
        drop_bits(b, 2);

        if (type == 0) {
            /* stored block: align to a byte, then LEN / NLEN / data */
            unsigned len;
            unsigned nlen;
            drop_bits(b, (int)((8 - (b->bit & 7)) & 7));
            len = peek_bits(b, 16);
            drop_bits(b, 16);
            nlen = peek_bits(b, 16);
            drop_bits(b, 16);
            if ((len ^ 0xFFFFu) != nlen) {
                return -1;
            }
            if (b->pos + len > b->len) {
                return -1;
            }
            while (len-- > 0) {
                if (!put_byte(sink, b->data[b->pos])) {
                    return -1;
                }
                b->pos++;
            }
            continue;
        }
        if (type == 1) {
            fixed_tables(&lit, &dist);
        } else if (type == 2) {
            unsigned char lengths[MAX_LIT + MAX_DIST];
            int hlit;
            int hdist;
            int hclen;
            int i;
            unsigned char clen[19];
            Huff cl;

            hlit = (int)peek_bits(b, 5) + 257;
            drop_bits(b, 5);
            hdist = (int)peek_bits(b, 5) + 1;
            drop_bits(b, 5);
            hclen = (int)peek_bits(b, 4) + 4;
            drop_bits(b, 4);
            if (hlit > 286 || hdist > 30) {
                return -1;
            }
            memset(clen, 0, sizeof(clen));
            for (i = 0; i < hclen; ++i) {
                clen[CLEN_ORDER[i]] = (unsigned char)peek_bits(b, 3);
                drop_bits(b, 3);
            }
            huff_build(&cl, clen, 19);
            i = 0;
            while (i < hlit + hdist) {
                int sym = huff_decode(b, &cl);
                if (sym < 0) {
                    return -1;
                }
                if (sym < 16) {
                    lengths[i++] = (unsigned char)sym;
                    continue;
                }
                {
                    int repeat;
                    unsigned char value = 0;
                    if (sym == 16) {
                        if (i == 0) {
                            return -1;
                        }
                        value = lengths[i - 1];
                        repeat = 3 + (int)peek_bits(b, 2);
                        drop_bits(b, 2);
                    } else if (sym == 17) {
                        repeat = 3 + (int)peek_bits(b, 3);
                        drop_bits(b, 3);
                    } else {
                        repeat = 11 + (int)peek_bits(b, 7);
                        drop_bits(b, 7);
                    }
                    if (i + repeat > hlit + hdist) {
                        return -1;
                    }
                    while (repeat-- > 0) {
                        lengths[i++] = value;
                    }
                }
            }
            if (lengths[256] == 0) {
                return -1; /* no end-of-block code */
            }
            huff_build(&lit, lengths, hlit);
            huff_build(&dist, lengths + hlit, hdist);
        } else {
            return -1;
        }

        /* the actual literal / length / distance loop */
        for (;;) {
            int sym = huff_decode(b, &lit);
            if (sym < 0) {
                return -1;
            }
            if (sym < 256) {
                if (!put_byte(sink, (unsigned char)sym)) {
                    return -1;
                }
                continue;
            }
            if (sym == 256) {
                break;
            }
            {
                int idx = sym - 257;
                int length;
                int dsym;
                int distance;
                if (idx >= 29) {
                    return -1;
                }
                length = LEN_BASE[idx];
                if (LEN_EXTRA[idx] > 0) {
                    length += (int)peek_bits(b, LEN_EXTRA[idx]);
                    drop_bits(b, LEN_EXTRA[idx]);
                }
                dsym = huff_decode(b, &dist);
                if (dsym < 0 || dsym >= 30) {
                    return -1;
                }
                distance = DIST_BASE[dsym];
                if (DIST_EXTRA[dsym] > 0) {
                    distance += (int)peek_bits(b, DIST_EXTRA[dsym]);
                    drop_bits(b, DIST_EXTRA[dsym]);
                }
                if ((size_t)distance > sink->used) {
                    return -1;
                }
                while (length-- > 0) {
                    unsigned char c = sink->out[sink->used - (size_t)distance];
                    if (!put_byte(sink, c)) {
                        return -1;
                    }
                }
            }
            if (b->overrun) {
                return -1;
            }
        }
    }
    if (b->overrun) {
        return -1;
    }
    return (long)sink->used;
}

long deflate_inflate(const unsigned char *src, size_t src_len, unsigned char *dst, size_t dst_cap)
{
    Bits b;
    Sink sink;
    if (src == NULL || dst == NULL) {
        return -1;
    }
    b.data = src;
    b.len = src_len;
    b.pos = 0;
    b.bit = 0;
    b.overrun = false;
    sink.out = dst;
    sink.cap = dst_cap;
    sink.used = 0;
    sink.full = false;
    return inflate_blocks(&b, &sink);
}

long zlib_inflate(const unsigned char *src, size_t src_len, unsigned char *dst, size_t dst_cap)
{
    unsigned cmf;
    unsigned flg;
    if (src == NULL || src_len < 2) {
        return -1;
    }
    cmf = src[0];
    flg = src[1];
    if ((cmf & 0x0F) != 8) {
        return -1; /* not deflate */
    }
    if (((cmf << 8) + flg) % 31 != 0) {
        return -1;
    }
    if ((flg & 0x20) != 0) {
        return -1; /* preset dictionaries are never used by Minecraft */
    }
    return deflate_inflate(src + 2, src_len - 2, dst, dst_cap);
}
