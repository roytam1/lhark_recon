#ifndef CRYPT_H
#define CRYPT_H

void crypt_init(const char *password);
void crypt_encrypt_buf(unsigned char *buf, unsigned long len);
void crypt_decrypt_buf(unsigned char *buf, unsigned long len);

#endif
