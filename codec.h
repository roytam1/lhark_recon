#ifndef CODEC_H
#define CODEC_H

typedef int (*lh_sink)(void *ctx, const unsigned char *data, unsigned long len);

/* Compress with method 5 (LH5) or 7 (LH7/LHARK). Returns malloc'ed buffer. */
unsigned char *lh_compress(int method, const unsigned char *in, unsigned long inlen,
                           unsigned long *outlen);

/* As above, but may stop early if compressed data is already larger than the
   input; returns NULL with *aborted = 1 in that case. */
unsigned char *lh_compress_limited(int method, const unsigned char *in,
                                   unsigned long inlen, unsigned long *outlen,
                                   int *aborted);

/* As above with an explicit effort level: 0=fast, 1=default, 2=strong,
   3=maximum. Higher levels search more match candidates and use larger
   Huffman blocks. */
unsigned char *lh_compress_limited_level(int method, const unsigned char *in,
                                         unsigned long inlen, unsigned long *outlen,
                                         int *aborted, int level);

/* Decompress method 4, 5, 6 (LHA LH5 family) or 7 (LHARK LH7). */
int lh_decompress(int method, const unsigned char *in, unsigned long inlen,
                  unsigned long outlen, lh_sink sink, void *ctx);

#endif
