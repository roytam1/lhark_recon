#include "crypt.h"

typedef unsigned char u8;
typedef unsigned int u16;
typedef unsigned long u32;

static u32 ckey[8];
static u8 ctab[256];

static const u8 key_seed[32] = {
    0xA6, 0x0B, 0x31, 0xD1, 0xAC, 0xB5, 0xDF, 0x98,
    0xDB, 0x72, 0xFD, 0x2F, 0xB7, 0xDF, 0x1A, 0xD0,
    0xED, 0xAF, 0xE1, 0xB8, 0x96, 0x7E, 0x26, 0x6A,
    0x45, 0x90, 0x7C, 0xBA, 0x99, 0x7F, 0x2C, 0xF1
};

static u32 rotl32(u32 v, unsigned cnt)
{
    cnt &= 31u;
    if (cnt == 0) return v;
    return (u32)((v << cnt) | (v >> (32u - cnt)));
}

static u32 rotr32(u32 v, unsigned cnt)
{
    cnt &= 31u;
    if (cnt == 0) return v;
    return (u32)((v >> cnt) | (v << (32u - cnt)));
}

static u32 load32le(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void store32le(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static u32 tindex(u32 x)
{
    return (x >> 8) & 0xFFu;
}

static unsigned cnt_add(u32 x)
{
    unsigned lo = (unsigned)(x & 0xFFFFu);
    lo += (unsigned)ctab[tindex(x)];
    return lo & 31u;
}

static unsigned cnt_xor(u32 x)
{
    unsigned lo = (unsigned)(x & 0xFFFFu);
    lo ^= (unsigned)ctab[tindex(x)];
    return lo & 31u;
}

static void enc_block(u32 *lp, u32 *rp)
{
    u32 L = *lp, R = *rp;
    unsigned c;

    c = cnt_add(R);
    L = rotl32(L ^ R, c) + ckey[0];

    c = cnt_add(L);
    R = rotl32(R ^ L, c) + ckey[1];

    c = cnt_xor(R);
    L = rotl32(L + R, c) ^ ckey[2];

    c = cnt_xor(L);
    R = rotl32(R + L, c) ^ ckey[3];

    c = cnt_add(R);
    L = rotl32(L + ckey[4], c) ^ R;

    c = cnt_add(L);
    R = rotl32(R + ckey[5], c) ^ L;

    c = cnt_xor(R);
    L = rotl32(L ^ ckey[6], c) + R;

    c = cnt_xor(L);
    R = rotl32(R ^ ckey[7], c) + L;

    *lp = L;
    *rp = R;
}

static void dec_block(u32 *lp, u32 *rp)
{
    u32 L = *lp, R = *rp;
    unsigned c;

    c = cnt_xor(L);
    R = rotr32(R - L, c) ^ ckey[7];

    c = cnt_xor(R);
    L = rotr32(L - R, c) ^ ckey[6];

    c = cnt_add(L);
    R = rotr32(R ^ L, c) - ckey[5];

    c = cnt_add(R);
    L = rotr32(L ^ R, c) - ckey[4];

    c = cnt_xor(L);
    R = rotr32(R ^ ckey[3], c) - L;

    c = cnt_xor(R);
    L = rotr32(L ^ ckey[2], c) - R;

    c = cnt_add(L);
    R = rotr32(R - ckey[1], c) ^ L;

    c = cnt_add(R);
    L = rotr32(L - ckey[0], c) ^ R;

    *lp = L;
    *rp = R;
}

void crypt_init(const char *password)
{
    unsigned char pw[32];
    unsigned char *p;
    int i, j;
    unsigned long plen = 0;
    u32 L, R;

    while (password[plen] != 0 && plen < 32) plen++;
    for (i = 0; i < 32; i++) {
        pw[i] = (i < (int)plen) ? (unsigned char)password[i] : 0;
    }

    for (i = 0; i < 8; i++) {
        u32 ck = load32le(key_seed + i * 4);
        u32 pk = load32le(pw + i * 4);
        ckey[i] = ck ^ pk;
    }

    p = (unsigned char *)password;
    if (plen == 0) {
        for (i = 0; i < 256; i++) ctab[i] = 0;
    } else {
        j = 0;
        for (i = 0; i < 256; i++) {
            if (plen != 0 && j >= (int)plen) j = 0;
            ctab[i] = p[j++];
        }
    }

    L = 0;
    R = 0;
    for (i = 0; i < 4; i++) {
        u8 block[8];
        enc_block(&L, &R);
        store32le(block, L);
        store32le(block + 4, R);
        for (j = 0; j < 8; j++) ctab[i * 8 + j] = block[j];
    }

    for (i = 0; i < 4; i++) {
        u8 block[8];
        enc_block(&L, &R);
        store32le(block, L);
        store32le(block + 4, R);
        ckey[i * 2] = load32le(block);
        ckey[i * 2 + 1] = load32le(block + 4);
    }
}

void crypt_encrypt_buf(unsigned char *buf, unsigned long len)
{
    unsigned long blocks = len / 8;
    unsigned long i;
    for (i = 0; i < blocks; i++) {
        u32 L = load32le(buf + i * 8);
        u32 R = load32le(buf + i * 8 + 4);
        enc_block(&L, &R);
        store32le(buf + i * 8, L);
        store32le(buf + i * 8 + 4, R);
    }
}

void crypt_decrypt_buf(unsigned char *buf, unsigned long len)
{
    unsigned long blocks = len / 8;
    unsigned long i;
    for (i = 0; i < blocks; i++) {
        u32 L = load32le(buf + i * 8);
        u32 R = load32le(buf + i * 8 + 4);
        dec_block(&L, &R);
        store32le(buf + i * 8, L);
        store32le(buf + i * 8 + 4, R);
    }
}
