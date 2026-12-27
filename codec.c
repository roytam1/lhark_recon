#include "codec.h"
#include <stdlib.h>
#include <string.h>

typedef unsigned char u8;
typedef unsigned int u16;
typedef unsigned long u32;

#define MAX_SYMS 512
#define MAX_LEN 16
#define BLOCK_TOKENS_MAX 32768
#define FAST_BITS 10
#define FAST_SIZE (1 << FAST_BITS)

static const u32 g_bitmask[17] = {
    0x0000UL, 0x0001UL, 0x0003UL, 0x0007UL, 0x000FUL,
    0x001FUL, 0x003FUL, 0x007FUL, 0x00FFUL, 0x01FFUL,
    0x03FFUL, 0x07FFUL, 0x0FFFUL, 0x1FFFUL, 0x3FFFUL,
    0x7FFFUL, 0xFFFFUL
};

/* ---------------- bit writer ---------------- */

typedef struct {
    u8 *buf;
    u32 len;
    u32 cap;
    u32 bitacc;
    int bitcnt; /* number of valid bits currently in bitacc (0..15) */
} BitW;

static int bw_grow(BitW *w)
{
    u32 ncap = w->cap ? w->cap * 2 : 4096;
    u8 *nb = (u8 *)realloc(w->buf, ncap);
    if (!nb) return -1;
    w->buf = nb;
    w->cap = ncap;
    return 0;
}

static int bw_putbits(BitW *w, u32 val, int n)
{
    u32 word;
    if (n <= 0) return 0;
    val &= g_bitmask[n];
    w->bitacc = (w->bitacc << n) | val;
    w->bitcnt += n;
    if (w->bitcnt >= 16) {
        w->bitcnt -= 16;
        word = (w->bitacc >> w->bitcnt) & 0xFFFFUL;
        if (w->len + 2 > w->cap) {
            if (bw_grow(w) != 0) return -1;
        }
        w->buf[w->len] = (u8)(word >> 8);
        w->buf[w->len + 1] = (u8)(word & 0xFF);
        w->len += 2;
        if (w->bitcnt == 0) w->bitacc = 0;
        else w->bitacc &= g_bitmask[w->bitcnt];
    }
    return 0;
}

static int bw_putbit(BitW *w, int b)
{
    return bw_putbits(w, (u32)(b ? 1 : 0), 1);
}

static int bw_finish(BitW *w)
{
    if (w->bitcnt > 0) {
        u32 word = (w->bitacc << (16 - w->bitcnt)) & 0xFFFFUL;
        if (w->len + 2 > w->cap) {
            if (bw_grow(w) != 0) return -1;
        }
        w->buf[w->len] = (u8)(word >> 8);
        w->buf[w->len + 1] = (u8)(word & 0xFF);
        w->len += 2;
        w->bitcnt = 0;
        w->bitacc = 0;
    }
    return 0;
}

/* ---------------- bit reader ---------------- */

typedef struct {
    const u8 *buf;
    u32 len;
    u32 pos;
    u32 bitbuf;
    int bitcnt;
} BitR;

static void br_fill(BitR *r, int need)
{
    while (r->bitcnt < need && r->pos < r->len) {
        r->bitbuf = (r->bitbuf << 8) | (u32)r->buf[r->pos++];
        r->bitcnt += 8;
    }
}

static int br_getbit(BitR *r)
{
    if (r->bitcnt == 0) {
        if (r->pos >= r->len) return 0;
        r->bitbuf = (u32)r->buf[r->pos++];
        r->bitcnt = 8;
    }
    r->bitcnt--;
    return (int)((r->bitbuf >> r->bitcnt) & 1);
}

static u32 br_getbits(BitR *r, int n)
{
    if (n <= 0) return 0;
    if (r->bitcnt < n) br_fill(r, n);
    if (r->bitcnt >= n) {
        r->bitcnt -= n;
        return (r->bitbuf >> r->bitcnt) & g_bitmask[n];
    }
    {
        int have = r->bitcnt;
        u32 v = (r->bitbuf & g_bitmask[have]) << (n - have);
        r->bitcnt = 0;
        return v;
    }
}

/* ---------------- Huffman helpers ---------------- */

typedef struct {
    int n;
    u8 len[MAX_SYMS];
    u32 code[MAX_SYMS];
} EncTree;

typedef struct {
    int n;
    int maxlen;
    int fixed;
    int fixed_sym;
    u32 count[MAX_LEN + 1];
    u32 first_code[MAX_LEN + 1];
    int first_idx[MAX_LEN + 1];
    u16 syms[MAX_SYMS];
    u16 fast_sym[FAST_SIZE];
    u8 fast_len[FAST_SIZE];
} DecTree;

static int build_enc_codes(EncTree *t, int n, const u8 *lens)
{
    u32 count[MAX_LEN + 1];
    u32 next[MAX_LEN + 1];
    u32 code;
    int i, l;
    t->n = n;
    for (i = 0; i < MAX_LEN + 1; i++) count[i] = 0;
    for (i = 0; i < n; i++) {
        t->len[i] = lens[i];
        t->code[i] = 0;
        if (lens[i] > MAX_LEN) return -1;
        count[lens[i]]++;
    }
    code = 0;
    count[0] = 0;
    for (l = 1; l <= MAX_LEN; l++) {
        code = (code + count[l - 1]) << 1;
        next[l] = code;
    }
    for (i = 0; i < n; i++) {
        l = lens[i];
        if (l != 0) {
            t->code[i] = next[l]++;
        }
    }
    return 0;
}

static int build_dec_tree(DecTree *t, int n, const u8 *lens)
{
    int i, l, idx, k;
    u32 next[MAX_LEN + 1];
    t->n = n;
    t->maxlen = 0;
    t->fixed = 0;
    t->fixed_sym = 0;
    for (i = 0; i < MAX_LEN + 1; i++) {
        t->count[i] = 0;
        t->first_code[i] = 0;
        t->first_idx[i] = 0;
        next[i] = 0;
    }
    for (i = 0; i < n; i++) {
        if (lens[i] > MAX_LEN) return -1;
        t->count[lens[i]]++;
        if (lens[i] > t->maxlen) t->maxlen = lens[i];
    }
    {
        u32 code = 0;
        t->count[0] = 0;
        for (l = 1; l <= MAX_LEN; l++) {
            code = (code + t->count[l - 1]) << 1;
            t->first_code[l] = code;
            next[l] = code;
        }
    }
    idx = 0;
    for (l = 1; l <= MAX_LEN; l++) {
        t->first_idx[l] = idx;
        for (i = 0; i < n; i++) {
            if (lens[i] == l) {
                if (idx < MAX_SYMS) t->syms[idx++] = (u16)i;
            }
        }
    }
    for (k = 0; k < FAST_SIZE; k++) t->fast_len[k] = 0;
    for (i = 0; i < n; i++) {
        l = lens[i];
        if (l > 0 && l <= FAST_BITS) {
            u32 code = next[l]++;
            u32 base = code << (FAST_BITS - l);
            u32 cnt = 1UL << (FAST_BITS - l);
            for (k = 0; k < (int)cnt; k++) {
                t->fast_sym[base + (u32)k] = (u16)i;
                t->fast_len[base + (u32)k] = (u8)l;
            }
        } else if (l > FAST_BITS) {
            next[l]++;
        }
    }
    return 0;
}

static int dec_symbol(BitR *r, const DecTree *t)
{
    if (t->fixed) return t->fixed_sym;
    if (r->bitcnt < FAST_BITS) br_fill(r, FAST_BITS);
    {
        u32 peek;
        int fl;
        if (r->bitcnt >= FAST_BITS) {
            peek = (r->bitbuf >> (r->bitcnt - FAST_BITS)) & (FAST_SIZE - 1);
        } else {
            peek = (r->bitbuf & g_bitmask[r->bitcnt]) << (FAST_BITS - r->bitcnt);
        }
        fl = t->fast_len[peek];
        if (fl > 0 && fl <= r->bitcnt) {
            r->bitcnt -= fl;
            return (int)t->fast_sym[peek];
        }
    }
    {
        u32 code = 0;
        int l;
        for (l = 1; l <= t->maxlen; l++) {
            code = (code << 1) | (u32)br_getbit(r);
            if (t->count[l] != 0 &&
                code >= t->first_code[l] &&
                code - t->first_code[l] < t->count[l]) {
                int idx = t->first_idx[l] + (int)(code - t->first_code[l]);
                return (int)t->syms[idx];
            }
        }
    }
    return -1;
}

static int enc_symbol(BitW *w, const EncTree *t, int sym)
{
    if (sym < 0 || sym >= t->n) return -1;
    if (t->len[sym] == 0) return -1;
    return bw_putbits(w, t->code[sym], t->len[sym]);
}

/* ---------------- length-limited Huffman (package-merge) ---------------- */

typedef struct {
    u32 weight;
    int left;
    int right;
    int sym;
} PMItem;

static void pm_traverse(const PMItem *pool, int idx, u8 *lens, int *ok)
{
    if (idx < 0) return;
    if (pool[idx].sym >= 0) {
        if (lens[pool[idx].sym] < 250) lens[pool[idx].sym]++;
    } else {
        if (pool[idx].left < 0 || pool[idx].right < 0) { *ok = 0; return; }
        pm_traverse(pool, pool[idx].left, lens, ok);
        pm_traverse(pool, pool[idx].right, lens, ok);
    }
}

static int item_less(const PMItem *pool, int a, int b)
{
    u32 wa = pool[a].weight;
    u32 wb = pool[b].weight;
    if (wa != wb) return wa < wb;
    /* leaves before packages, then symbol order */
    if ((pool[a].sym >= 0) != (pool[b].sym >= 0)) return pool[a].sym >= 0;
    if (pool[a].sym >= 0 && pool[b].sym >= 0) return pool[a].sym < pool[b].sym;
    return a < b;
}

#define PM_POOL_MAX (MAX_SYMS * (MAX_LEN + 3) + 32)
static PMItem g_pm_pool[PM_POOL_MAX];
static int g_pm_active[MAX_SYMS];
static int g_pm_leaf[MAX_SYMS];
static int g_pm_prev[2 * MAX_SYMS + 8];
static int g_pm_cur[2 * MAX_SYMS + 8];
static int g_pm_pk[MAX_SYMS + 8];

static int make_lengths(const u32 *freq, int n, int maxlen, u8 *lens)
{
    PMItem *pool = g_pm_pool;
    int *active = g_pm_active;
    int *leafids = g_pm_leaf;
    int *prev = g_pm_prev;
    int *cur = g_pm_cur;
    int *pk = g_pm_pk;
    int nact = 0;
    int i, j;
    int pool_n = 0, pool_cap;
    int prev_len, pk_cnt;

    if (n > MAX_SYMS) return -1;
    for (i = 0; i < n; i++) lens[i] = 0;
    for (i = 0; i < n; i++) {
        if (freq[i] != 0) active[nact++] = i;
    }
    if (nact == 0) return 0;
    if (nact == 1) {
        int a = active[0];
        int b = -1;
        lens[a] = 1;
        for (i = 0; i < n; i++) {
            if (i != a) { b = i; break; }
        }
        if (b < 0) return -1;
        lens[b] = 1;
        return 0;
    }

    /* sort active symbols by (freq, symbol) */
    for (i = 1; i < nact; i++) {
        int x = active[i];
        j = i - 1;
        while (j >= 0 &&
               (freq[active[j]] > freq[x] ||
                (freq[active[j]] == freq[x] && active[j] > x))) {
            active[j + 1] = active[j];
            j--;
        }
        active[j + 1] = x;
    }

    pool_cap = (maxlen + 3) * nact + 32;
    if (pool_cap > PM_POOL_MAX) return -1;

    for (i = 0; i < nact; i++) {
        pool[pool_n].weight = freq[active[i]];
        pool[pool_n].left = -1;
        pool[pool_n].right = -1;
        pool[pool_n].sym = active[i];
        leafids[i] = pool_n;
        prev[i] = pool_n;
        pool_n++;
    }
    prev_len = nact;

    for (j = 1; j < maxlen; j++) {
        int li, pi, ci;
        int *tmp;
        pk_cnt = 0;
        for (i = 0; i + 1 < prev_len; i += 2) {
            int id1 = prev[i], id2 = prev[i + 1];
            if (pool_n >= pool_cap) return -1;
            pool[pool_n].weight = pool[id1].weight + pool[id2].weight;
            pool[pool_n].left = id1;
            pool[pool_n].right = id2;
            pool[pool_n].sym = -1;
            pk[pk_cnt++] = pool_n;
            pool_n++;
        }
        /* merge sorted leafids and pk into cur */
        li = 0; pi = 0; ci = 0;
        while (li < nact || pi < pk_cnt) {
            if (li >= nact) cur[ci++] = pk[pi++];
            else if (pi >= pk_cnt) cur[ci++] = leafids[li++];
            else if (item_less(pool, leafids[li], pk[pi])) cur[ci++] = leafids[li++];
            else cur[ci++] = pk[pi++];
        }
        tmp = prev; prev = cur; cur = tmp;
        prev_len = ci;
    }

    {
        int need = 2 * nact - 2;
        int ok = 1;
        if (need > prev_len) need = prev_len;
        for (i = 0; i < need; i++) {
            pm_traverse(pool, prev[i], lens, &ok);
        }
        if (!ok) return -1;
    }

    /* sanity: all active have length 1..maxlen and Kraft sum is complete */
    {
        u32 sum = 0;
        for (i = 0; i < n; i++) {
            if (lens[i] > maxlen) return -1;
            if (lens[i] != 0) sum += (1UL << (16 - lens[i]));
        }
        if (sum != 65536UL) {
            /* fall back to a fixed complete code if the package merge fails */
            int bits = 0;
            int cnt = nact;
            while ((1 << bits) < cnt) bits++;
            for (i = 0; i < n; i++) lens[i] = 0;
            for (i = 0; i < nact; i++) {
                int depth = bits;
                if (i < (1 << bits) - cnt) depth = bits - 1;
                if (depth < 1) depth = 1;
                lens[active[i]] = (u8)depth;
            }
        }
    }
    return 0;
}

/* ---------------- tree header serialization ---------------- */

static int write_pt_len(BitW *w, const u8 *lens, int nn, int nbit, int special)
{
    int i, j, n;
    n = nn;
    while (n > 0 && lens[n - 1] == 0) n--;
    if (n >= (1 << nbit)) return -1;
    if (bw_putbits(w, (u32)n, nbit) != 0) return -1;
    if (n == 0) {
        if (bw_putbits(w, 0, nbit) != 0) return -1;
        return 0;
    }
    for (i = 0; i < n; i++) {
        int l = lens[i];
        if (l < 7) {
            if (bw_putbits(w, (u32)l, 3) != 0) return -1;
        } else {
            if (bw_putbits(w, 7, 3) != 0) return -1;
            for (j = 7; j < l; j++) {
                if (bw_putbit(w, 1) != 0) return -1;
            }
            if (bw_putbit(w, 0) != 0) return -1;
        }
        if (special >= 0 && i + 1 == special) {
            if (bw_putbits(w, 0, 2) != 0) return -1;
        }
    }
    return 0;
}

static int read_pt_len(BitR *r, int special, int nbit, int nn, DecTree *tree)
{
    int n, i, c, k;
    u8 lens[64];
    if (nn > (int)(sizeof(lens) / sizeof(lens[0]))) return -1;
    n = (int)br_getbits(r, nbit);
    if (n == 0) {
        c = (int)br_getbits(r, nbit);
        for (i = 0; i < nn; i++) lens[i] = 0;
        tree->n = nn;
        tree->maxlen = 0;
        tree->fixed = 1;
        tree->fixed_sym = c;
        return 0;
    }
    if (n > nn) return -1;
    for (i = 0; i < nn; i++) lens[i] = 0;
    i = 0;
    while (i < n) {
        k = (int)br_getbits(r, 3);
        if (k == 7) {
            while (br_getbit(r)) {
                k++;
                if (k > 31) return -1;
            }
        }
        if (k > MAX_LEN) return -1;
        lens[i++] = (u8)k;
        if (special >= 0 && i == special) {
            c = (int)br_getbits(r, 2);
            while (c-- > 0) {
                if (i >= nn) return -1;
                lens[i++] = 0;
            }
        }
    }
    for (; i < nn; i++) lens[i] = 0;
    if (build_dec_tree(tree, nn, lens) != 0) return -1;
    return 0;
}

static int read_c_len(BitR *r, const DecTree *pttree, int nc, DecTree *ctree)
{
    int n, i, c, k;
    u8 lens[512];
    if (nc > (int)(sizeof(lens) / sizeof(lens[0]))) return -1;
    n = (int)br_getbits(r, 9);
    if (n == 0) {
        c = (int)br_getbits(r, 9);
        ctree->n = nc;
        ctree->maxlen = 0;
        ctree->fixed = 1;
        ctree->fixed_sym = c;
        return 0;
    }
    if (n > nc) n = nc;
    for (i = 0; i < nc; i++) lens[i] = 0;
    i = 0;
    while (i < n) {
        c = dec_symbol(r, pttree);
        if (c < 0 || c > 18) return -1;
        if (c <= 2) {
            if (c == 0) k = 1;
            else if (c == 1) k = (int)br_getbits(r, 4) + 3;
            else k = (int)br_getbits(r, 9) + 20;
            while (k-- > 0) {
                if (i < nc) lens[i] = 0;
                i++;
            }
        } else {
            if (i < nc) lens[i] = (u8)(c - 2);
            i++;
        }
    }
    for (; i < nc; i++) lens[i] = 0;
    if (build_dec_tree(ctree, nc, lens) != 0) return -1;
    return 0;
}

/* ---------------- decompression ---------------- */

#define DEC_STAGE_SIZE 65536UL
#define DEC_STAGE_PAD  1024UL

typedef struct {
    u8 win[65536];
    u32 pos;
    u8 stage[DEC_STAGE_SIZE + DEC_STAGE_PAD];
    u32 stg;
    lh_sink sink;
    void *ctx;
    u32 produced;
    u32 target;
} DecState;

static int dec_flush(DecState *s)
{
    if (s->stg > 0) {
        if (s->sink(s->ctx, s->stage, s->stg) != 0) return -1;
        s->stg = 0;
    }
    return 0;
}

static int dec_emit_lit(DecState *s, u8 b)
{
    s->win[s->pos & 0xFFFFUL] = b;
    s->pos++;
    s->stage[s->stg++] = b;
    s->produced++;
    if (s->stg >= DEC_STAGE_SIZE) return dec_flush(s);
    return 0;
}

static int dec_copy_match(DecState *s, unsigned length, u32 distance)
{
    u32 i;
    u32 n = length;
    u32 pos;
    u32 src;
    u32 stg;
    u32 rem;
    u8 *win;
    u8 *stage;
    if (distance == 0 || distance > 65536UL) return -1;
    rem = s->target - s->produced;
    if (n > rem) n = rem;
    if (n == 0) return 0;
    pos = s->pos & 0xFFFFUL;
    src = (pos - distance) & 0xFFFFUL;
    stg = s->stg;
    win = s->win;
    stage = s->stage;
    for (i = 0; i < n; i++) {
        u8 b = win[src];
        win[pos] = b;
        stage[stg + i] = b;
        src = (src + 1) & 0xFFFFUL;
        pos = (pos + 1) & 0xFFFFUL;
    }
    s->pos = pos;
    s->stg = stg + n;
    s->produced += n;
    if (s->stg >= DEC_STAGE_SIZE) return dec_flush(s);
    return 0;
}

static int decode_lh5(BitR *br, int method, DecState *s)
{
    u32 tokens_left = 0;
    DecTree ptlen_tree, ctree, off_tree;

    while (s->produced < s->target) {
        while (tokens_left == 0) {
            int blocksize;
            if (br->pos >= br->len && br->bitcnt == 0) return -1;
            blocksize = (int)br_getbits(br, 16);
            if (blocksize <= 0) return -1;
            tokens_left = (u32)blocksize;
            if (read_pt_len(br, 3, 5, 19, &ptlen_tree) != 0) return -1;
            if (read_c_len(br, &ptlen_tree, 510, &ctree) != 0) return -1;
            if (read_pt_len(br, -1, (method == 6) ? 5 : 4, 16, &off_tree) != 0)
                return -1;
        }
        {
            int code = dec_symbol(br, &ctree);
            tokens_left--;
            if (code < 0) return -1;
            if (code < 256) {
                if (dec_emit_lit(s, (u8)code) != 0) return -1;
            } else {
                unsigned length;
                int ocode;
                u32 d0, dist;
                if (code < 256 || code > 509) return -1;
                length = (unsigned)(code - 253);
                ocode = dec_symbol(br, &off_tree);
                if (ocode < 0) return -1;
                if (ocode <= 1) {
                    d0 = (u32)ocode;
                } else {
                    int n = ocode - 1;
                    if (n > 15) return -1;
                    d0 = (1UL << n) | br_getbits(br, n);
                }
                dist = d0 + 1;
                if (dec_copy_match(s, length, dist) != 0) return -1;
            }
        }
    }
    return 0;
}

static int decode_lh7(BitR *br, DecState *s)
{
    u32 tokens_left = 0;
    DecTree ptlen_tree, ctree, off_tree;

    while (s->produced < s->target) {
        while (tokens_left == 0) {
            int blocksize;
            if (br->pos >= br->len && br->bitcnt == 0) return -1;
            blocksize = (int)br_getbits(br, 16);
            if (blocksize <= 0) return -1;
            tokens_left = (u32)blocksize;
            if (read_pt_len(br, 3, 5, 19, &ptlen_tree) != 0) return -1;
            if (read_c_len(br, &ptlen_tree, 289, &ctree) != 0) return -1;
            if (read_pt_len(br, -1, 6, 33, &off_tree) != 0) return -1;
        }
        {
            int code = dec_symbol(br, &ctree);
            tokens_left--;
            if (code < 0) return -1;
            if (code < 256) {
                if (dec_emit_lit(s, (u8)code) != 0) return -1;
            } else {
                unsigned length;
                int ocode;
                u32 d0, dist;
                if (code == 288) {
                    length = 514;
                } else if (code >= 256 && code <= 263) {
                    length = (unsigned)(code - 253);
                } else if (code >= 264 && code <= 287) {
                    int n = (code - 260) / 4;
                    u32 low = br_getbits(br, n);
                    u32 base = (((u32)(4 + (code & 3))) << n) + 3;
                    length = (unsigned)(base + low);
                } else {
                    return -1;
                }
                ocode = dec_symbol(br, &off_tree);
                if (ocode < 0 || ocode > 31) return -1;
                if (ocode <= 3) {
                    d0 = (u32)ocode;
                } else {
                    int n = (ocode - 2) / 2;
                    u32 low = br_getbits(br, n);
                    u32 base = ((u32)(2 + (ocode & 1))) << n;
                    d0 = base + low;
                }
                dist = d0 + 1;
                if (dec_copy_match(s, length, dist) != 0) return -1;
            }
        }
    }
    return 0;
}

int lh_decompress(int method, const unsigned char *in, unsigned long inlen,
                  unsigned long outlen, lh_sink sink, void *ctx)
{
    BitR br;
    DecState *s;
    int rc;
    if (outlen == 0) return 0;
    s = (DecState *)malloc(sizeof(DecState));
    if (!s) return -2;
    memset(s, 0, sizeof(DecState));
    s->sink = sink;
    s->ctx = ctx;
    s->target = outlen;
    br.buf = in;
    br.len = inlen;
    br.pos = 0;
    br.bitbuf = 0;
    br.bitcnt = 0;
    if (method == 7) rc = decode_lh7(&br, s);
    else rc = decode_lh5(&br, method, s);
    if (rc == 0) rc = dec_flush(s);
    if (rc == 0 && s->produced != outlen) rc = -1;
    free(s);
    return rc;
}

/* ---------------- compression ---------------- */

typedef struct {
    u32 lit;      /* literal byte when len==0 */
    unsigned length;
    u32 dist;
} Tok;

typedef struct {
    u8 sym;
    u16 extra;
    int ebits;
} CLSym;

static int flush_llblock(BitW *bw, const Tok *toks, int ntoks, int method)
{
    int nc = (method == 7) ? 289 : 510;
    int np = (method == 7) ? 32 : 14;
    int np_nn = (method == 7) ? 33 : 16;
    int np_nbit = (method == 7) ? 6 : 4;
    u32 llfreq[MAX_SYMS], offfreq[MAX_SYMS], ptfreq[19];
    u8 lllen[MAX_SYMS], offlen[MAX_SYMS], ptlen[19];
    static CLSym clseq[MAX_SYMS + 8];
    EncTree lltree, offtree, pttree;
    int cln = 0;
    int i, j, last;

    memset(llfreq, 0, sizeof(llfreq));
    memset(offfreq, 0, sizeof(offfreq));
    memset(ptfreq, 0, sizeof(ptfreq));
    memset(lllen, 0, sizeof(lllen));
    memset(offlen, 0, sizeof(offlen));
    memset(ptlen, 0, sizeof(ptlen));

    for (i = 0; i < ntoks; i++) {
        if (toks[i].length == 0) {
            llfreq[toks[i].lit & 0xFF] += 1;
        } else {
            unsigned len = toks[i].length;
            u32 d0 = toks[i].dist - 1;
            int llcode;
            if (method == 7) {
                if (len == 514) {
                    llcode = 288;
                } else if (len <= 10) {
                    llcode = (int)len + 253;
                } else {
                    int c;
                    llcode = -1;
                    for (c = 264; c <= 287; c++) {
                        int n = (c - 260) / 4;
                        u32 base = (((u32)(4 + (c & 3))) << n) + 3;
                        u32 span = 1UL << n;
                        if ((u32)len >= base && (u32)len < base + span) {
                            llcode = c;
                            break;
                        }
                    }
                    if (llcode < 0) return -1;
                }
            } else {
                if (len < 3 || len > 256) return -1;
                llcode = (int)len + 253;
            }
            llfreq[llcode] += 1;
            if (method == 7) {
                int ocode = -1;
                if (d0 <= 3) ocode = (int)d0;
                else {
                    int c;
                    for (c = 4; c <= 31; c++) {
                        int n = (c - 2) / 2;
                        u32 base = ((u32)(2 + (c & 1))) << n;
                        u32 span = 1UL << n;
                        if (d0 >= base && d0 < base + span) {
                            ocode = c;
                            break;
                        }
                    }
                }
                if (ocode < 0 || ocode >= np) return -1;
                offfreq[ocode] += 1;
            } else {
                int ocode;
                if (d0 <= 1) ocode = (int)d0;
                else {
                    int n = 0;
                    u32 v = d0;
                    while (v >>= 1) n++;
                    ocode = n + 1;
                }
                if (ocode < 0 || ocode >= np) return -1;
                offfreq[ocode] += 1;
            }
        }
    }

    if (make_lengths(llfreq, nc, MAX_LEN, lllen) != 0) return -1;
    if (build_enc_codes(&lltree, nc, lllen) != 0) return -1;
    if (make_lengths(offfreq, np, MAX_LEN, offlen) != 0) return -1;
    if (build_enc_codes(&offtree, np, offlen) != 0) return -1;

    /* determine c_len count and build the sequence of literal-length symbols */
    last = nc - 1;
    while (last >= 0 && lllen[last] == 0) last--;
    if (last < 0) return -1;
    cln = last + 1;

    j = 0;
    i = 0;
    while (i < cln) {
        if (lllen[i] != 0) {
            clseq[j].sym = (u8)(lllen[i] + 2);
            clseq[j].extra = 0;
            clseq[j].ebits = 0;
            ptfreq[clseq[j].sym]++;
            j++;
            i++;
        } else {
            int start = i;
            int k;
            while (i < cln && lllen[i] == 0) i++;
            k = i - start;
            while (k > 0) {
                if (k == 1) {
                    clseq[j].sym = 0; clseq[j].extra = 0; clseq[j].ebits = 0;
                    ptfreq[0]++; j++; k -= 1;
                } else if (k == 2) {
                    clseq[j].sym = 0; clseq[j].extra = 0; clseq[j].ebits = 0;
                    ptfreq[0]++; j++;
                    clseq[j].sym = 0; clseq[j].extra = 0; clseq[j].ebits = 0;
                    ptfreq[0]++; j++; k -= 2;
                } else if (k <= 18) {
                    clseq[j].sym = 1;
                    clseq[j].extra = (u16)(k - 3);
                    clseq[j].ebits = 4;
                    ptfreq[1]++; j++; k = 0;
                } else if (k == 19) {
                    clseq[j].sym = 1; clseq[j].extra = 15; clseq[j].ebits = 4;
                    ptfreq[1]++; j++;
                    clseq[j].sym = 0; clseq[j].extra = 0; clseq[j].ebits = 0;
                    ptfreq[0]++; j++; k = 0;
                } else {
                    if (k > 531) k = 531;
                    clseq[j].sym = 2;
                    clseq[j].extra = (u16)(k - 20);
                    clseq[j].ebits = 9;
                    ptfreq[2]++; j++;
                    k = 0;
                }
            }
        }
    }

    if (make_lengths(ptfreq, 19, MAX_LEN, ptlen) != 0) return -1;
    if (build_enc_codes(&pttree, 19, ptlen) != 0) return -1;

    /* header: block token count */
    if (bw_putbits(bw, (u32)ntoks, 16) != 0) return -1;

    /* tree used to encode c_len symbols */
    if (write_pt_len(bw, ptlen, 19, 5, 3) != 0) return -1;

    /* c_len values */
    if (bw_putbits(bw, (u32)cln, 9) != 0) return -1;
    for (i = 0; i < j; i++) {
        if (enc_symbol(bw, &pttree, clseq[i].sym) != 0) return -1;
        if (clseq[i].ebits == 4) {
            if (bw_putbits(bw, clseq[i].extra, 4) != 0) return -1;
        } else if (clseq[i].ebits == 9) {
            if (bw_putbits(bw, clseq[i].extra, 9) != 0) return -1;
        }
    }

    /* offset tree */
    {
        u8 offlens33[33];
        memset(offlens33, 0, sizeof(offlens33));
        for (i = 0; i < np; i++) offlens33[i] = offlen[i];
        if (write_pt_len(bw, offlens33, np_nn, np_nbit, -1) != 0) return -1;
    }

    /* tokens */
    for (i = 0; i < ntoks; i++) {
        if (toks[i].length == 0) {
            if (enc_symbol(bw, &lltree, (int)(toks[i].lit & 0xFF)) != 0) return -1;
        } else {
            unsigned len = toks[i].length;
            u32 d0 = toks[i].dist - 1;
            int llcode;
            if (method == 7) {
                if (len == 514) {
                    llcode = 288;
                    if (enc_symbol(bw, &lltree, llcode) != 0) return -1;
                } else if (len <= 10) {
                    llcode = (int)len + 253;
                    if (enc_symbol(bw, &lltree, llcode) != 0) return -1;
                } else {
                    int c;
                    llcode = -1;
                    for (c = 264; c <= 287; c++) {
                        int n = (c - 260) / 4;
                        u32 base = (((u32)(4 + (c & 3))) << n) + 3;
                        u32 span = 1UL << n;
                        if ((u32)len >= base && (u32)len < base + span) {
                            llcode = c;
                            if (enc_symbol(bw, &lltree, llcode) != 0) return -1;
                            if (bw_putbits(bw, (u32)len - base, n) != 0) return -1;
                            break;
                        }
                    }
                    if (llcode < 0) return -1;
                }
                if (d0 <= 3) {
                    if (enc_symbol(bw, &offtree, (int)d0) != 0) return -1;
                } else {
                    int found = 0;
                    int c;
                    for (c = 4; c <= 31; c++) {
                        int n = (c - 2) / 2;
                        u32 base = ((u32)(2 + (c & 1))) << n;
                        u32 span = 1UL << n;
                        if (d0 >= base && d0 < base + span) {
                            if (enc_symbol(bw, &offtree, c) != 0) return -1;
                            if (bw_putbits(bw, d0 - base, n) != 0) return -1;
                            found = 1;
                            break;
                        }
                    }
                    if (!found) return -1;
                }
            } else {
                int ocode;
                llcode = (int)len + 253;
                if (enc_symbol(bw, &lltree, llcode) != 0) return -1;
                if (d0 <= 1) ocode = (int)d0;
                else {
                    int n = 0;
                    u32 v = d0;
                    while (v >>= 1) n++;
                    ocode = n + 1;
                    if (enc_symbol(bw, &offtree, ocode) != 0) return -1;
                    if (bw_putbits(bw, d0 - (1UL << n), n) != 0) return -1;
                    continue;
                }
                if (enc_symbol(bw, &offtree, ocode) != 0) return -1;
            }
        }
    }
    return 0;
}

typedef struct {
    u32 *head;   /* hash of 4 bytes, chain via prev[] */
    u32 *head3;  /* most recent position for 3-byte hash */
    int *prev;
    const u8 *data;
    u32 n;
    u32 window;
    unsigned maxlen;
} Matcher;

static u32 hash3(const u8 *p)
{
    u32 h = ((u32)p[0] << 16) ^ ((u32)p[1] << 8) ^ (u32)p[2];
    h ^= h >> 9;
    h *= 0x9E3779B1UL;
    h >>= 15;
    return h & 0xFFFFUL;
}

static u32 hash4(const u8 *p)
{
    u32 h = ((u32)p[0] << 24) | ((u32)p[1] << 16) |
            ((u32)p[2] << 8) | (u32)p[3];
    h ^= h >> 15;
    h *= 0x85EBCA6BUL;
    h ^= h >> 13;
    return h & 0xFFFFUL;
}

static void match_insert_h(Matcher *m, u32 pos, u32 h4, u32 h3,
                           int has4, int has3)
{
    if (has4) {
        m->prev[pos] = (int)m->head[h4];
        m->head[h4] = pos;
    }
    if (has3) {
        m->head3[h3] = pos;
    }
}

static void match_insert(Matcher *m, u32 pos)
{
    const u8 *data = m->data;
    u32 h4 = 0, h3 = 0;
    int has4 = (pos + 4 <= m->n);
    int has3 = (pos + 3 <= m->n);
    if (has4) h4 = hash4(data + pos);
    if (has3) h3 = hash3(data + pos);
    match_insert_h(m, pos, h4, h3, has4, has3);
}

static void find_best_match(Matcher *m, u32 pos, int max_chain,
                            u32 h4, u32 h3, int has4, int has3,
                            unsigned *bestlen_p, u32 *bestdist_p)
{
    const u8 *in = m->data;
    unsigned bestlen = 0;
    u32 bestdist = 0;
    u32 maxl = m->maxlen;
    u32 cur;

    if (maxl > m->n - pos) maxl = m->n - pos;

    if (maxl >= 4 && has4) {
        int chain = 0;
        cur = m->head[h4];
        while (cur != 0xFFFFFFFFUL && cur < pos &&
               pos - cur <= m->window && chain < max_chain) {
            if (in[cur] == in[pos] &&
                in[cur + 1] == in[pos + 1] &&
                in[cur + 2] == in[pos + 2] &&
                in[cur + 3] == in[pos + 3]) {
                unsigned l = 4;
                while (l < maxl && in[cur + l] == in[pos + l]) l++;
                if (l > bestlen) {
                    bestlen = l;
                    bestdist = pos - cur;
                    if (l == maxl) break;
                }
            }
            {
                int pv = m->prev[cur];
                if (pv < 0) break;
                cur = (u32)pv;
            }
            chain++;
        }
    }
    if (maxl >= 3 && bestlen < 4 && has3) {
        cur = m->head3[h3];
        if (cur != 0xFFFFFFFFUL && cur < pos && pos - cur <= m->window) {
            if (in[cur] == in[pos] &&
                in[cur + 1] == in[pos + 1] &&
                in[cur + 2] == in[pos + 2]) {
                unsigned l = 3;
                while (l < maxl && in[cur + l] == in[pos + l]) l++;
                if (l > bestlen) {
                    bestlen = l;
                    bestdist = pos - cur;
                }
            }
        }
    }
    *bestlen_p = bestlen;
    *bestdist_p = bestdist;
}

static unsigned char *lh_compress_core(int method, const unsigned char *in,
                                       unsigned long inlen, unsigned long *outlen,
                                       int allow_abort, int *aborted, int level)
{
    BitW bw;
    Matcher m;
    Tok *toks;
    int ntoks = 0;
    u32 pos = 0;
    u32 i;
    int block_tokens;
    int max_chain;
    int stop_now = 0;

    if (level < 0) level = 0;
    if (level > 3) level = 3;
    if (level == 0) {
        block_tokens = 8192;
        max_chain = 16;
    } else if (level == 1) {
        block_tokens = 16384;
        max_chain = 128;
    } else if (level == 2) {
        block_tokens = 32768;
        max_chain = 256;
    } else {
        block_tokens = 32768;
        max_chain = 512;
    }

    if (aborted) *aborted = 0;
    memset(&bw, 0, sizeof(bw));
    toks = (Tok *)malloc(sizeof(Tok) * (size_t)block_tokens);
    if (!toks) return 0;

    m.head = (u32 *)malloc(sizeof(u32) * 65536);
    m.head3 = (u32 *)malloc(sizeof(u32) * 65536);
    m.prev = (int *)malloc(sizeof(int) * (inlen > 0 ? inlen : 1));
    if (!m.head || !m.head3 || !m.prev) {
        free(toks); free(m.head); free(m.head3); free(m.prev);
        return 0;
    }
    memset(m.head, 0xFF, sizeof(u32) * 65536);
    memset(m.head3, 0xFF, sizeof(u32) * 65536);
    m.data = in;
    m.n = (u32)inlen;
    m.window = (method == 7) ? 65536UL : 8192UL;
    m.maxlen = (method == 7) ? 514U : 256U;

    while (pos < (u32)inlen) {
        unsigned bestlen = 0;
        u32 bestdist = 0;
        int has4 = (pos + 4 <= (u32)inlen);
        int has3 = (pos + 3 <= (u32)inlen);
        u32 h4 = 0, h3 = 0;
        if (has4) h4 = hash4(in + pos);
        if (has3) h3 = hash3(in + pos);

        find_best_match(&m, pos, max_chain, h4, h3, has4, has3,
                        &bestlen, &bestdist);

        if (bestlen >= 3) {
            match_insert_h(&m, pos, h4, h3, has4, has3);
            for (i = 1; i < bestlen; i++) match_insert(&m, pos + i);
            {
                Tok *t = &toks[ntoks++];
                t->lit = 0;
                t->length = bestlen;
                t->dist = bestdist;
            }
            pos += bestlen;
        } else {
            Tok *t = &toks[ntoks++];
            t->lit = in[pos];
            t->length = 0;
            t->dist = 0;
            match_insert_h(&m, pos, h4, h3, has4, has3);
            pos++;
        }

        if (ntoks >= block_tokens || pos >= (u32)inlen) {
            if (flush_llblock(&bw, toks, ntoks, method) != 0) {
                free(toks); free(m.head); free(m.head3); free(m.prev); free(bw.buf);
                return 0;
            }
            ntoks = 0;
            if (allow_abort && pos < (u32)inlen &&
                (bw.len + (bw.bitcnt ? 2U : 0U)) >= pos) {
                /* Compressed output already reached input size: store fallback. */
                stop_now = 1;
            }
        }
        if (stop_now) {
            free(toks); free(m.head); free(m.head3); free(m.prev); free(bw.buf);
            *outlen = inlen;
            if (aborted) *aborted = 1;
            return 0;
        }
    }

    free(toks);
    free(m.head);
    free(m.head3);
    free(m.prev);

    if (bw_finish(&bw) != 0) {
        free(bw.buf);
        return 0;
    }
    *outlen = bw.len;
    if (!bw.buf) {
        bw.buf = (u8 *)malloc(1);
    }
    return bw.buf;
}

unsigned char *lh_compress(int method, const unsigned char *in, unsigned long inlen,
                           unsigned long *outlen)
{
    return lh_compress_core(method, in, inlen, outlen, 0, 0, 1);
}

unsigned char *lh_compress_limited(int method, const unsigned char *in,
                                   unsigned long inlen, unsigned long *outlen,
                                   int *aborted)
{
    return lh_compress_core(method, in, inlen, outlen, 1, aborted, 1);
}

unsigned char *lh_compress_limited_level(int method, const unsigned char *in,
                                         unsigned long inlen, unsigned long *outlen,
                                         int *aborted, int level)
{
    return lh_compress_core(method, in, inlen, outlen, 1, aborted, level);
}
