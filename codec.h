#ifndef CODEC_H
#define CODEC_H

typedef int (*lh_sink)(void *ctx, const unsigned char *data, unsigned long len);

/* Compress with method 5 (LH5) or 7 (LH7/LHARK). Returns malloc'ed buffer. */
unsigned char *lh_compress(int method, const unsigned char *in, unsigned long inlen,
                           unsigned long *outlen);

/* Decompress method 4, 5, 6 (LHA LH5 family) or 7 (LHARK LH7). */
int lh_decompress(int method, const unsigned char *in, unsigned long inlen,
                  unsigned long outlen, lh_sink sink, void *ctx);

#endif
