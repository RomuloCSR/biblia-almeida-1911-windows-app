/* =============================================================================
 * sha256.h — SHA-256 (FIPS 180-4) pequeno e sem dependências.
 *
 * O que faz: calcula o SHA-256 de um bloco de bytes e devolve em hexadecimal
 *            (64 letras maiúsculas, igual ao Get-FileHash do PowerShell).
 * Por quê:   o teste de regressão e o gerador conferem a saída da Bíblia inteira
 *            e o motor de origem por SHA-256, sem precisar de biblioteca externa.
 * Data:      27/11/2026. Fonte: cópia do sha256.h de biblia-build/kernel_rev
 *            (protótipo da revisão de arquitetura), sem mudança no algoritmo.
 * Uso:       Sha256 s; sha256_ini(&s); sha256_add(&s, dados, n); sha256_fim(&s, hex65);
 * ============================================================================= */
#ifndef SHA256_H
#define SHA256_H
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

typedef struct { uint32_t h[8]; uint64_t total; unsigned char bloco[64]; size_t n; } Sha256;

static const uint32_t SHA_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2};

#define SHA_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static void sha256_bloco(Sha256 *s, const unsigned char *p) {
    uint32_t w[64], a, b, c, d, e, f, g, h;
    for (int i = 0; i < 16; i++)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = SHA_ROR(w[i - 15], 7) ^ SHA_ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = SHA_ROR(w[i - 2], 17) ^ SHA_ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + (SHA_ROR(e, 6) ^ SHA_ROR(e, 11) ^ SHA_ROR(e, 25)) + ((e & f) ^ (~e & g)) + SHA_K[i] + w[i];
        uint32_t t2 = (SHA_ROR(a, 2) ^ SHA_ROR(a, 13) ^ SHA_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}

static void sha256_ini(Sha256 *s) {
    static const uint32_t h0[8] = {0x6a09e667,0xbb67ae85,0x3c6ef372,0xa54ff53a,0x510e527f,0x9b05688c,0x1f83d9ab,0x5be0cd19};
    memcpy(s->h, h0, sizeof(h0)); s->total = 0; s->n = 0;
}

static void sha256_add(Sha256 *s, const void *dados, size_t n) {
    const unsigned char *p = (const unsigned char *)dados;
    s->total += n;
    while (n > 0) {
        size_t k = 64 - s->n; if (k > n) k = n;
        memcpy(s->bloco + s->n, p, k); s->n += k; p += k; n -= k;
        if (s->n == 64) { sha256_bloco(s, s->bloco); s->n = 0; }
    }
}

static void sha256_fim(Sha256 *s, char hex[65]) {
    uint64_t bits = s->total * 8;
    unsigned char um = 0x80, zero = 0, tam[8];
    sha256_add(s, &um, 1);
    while (s->n != 56) sha256_add(s, &zero, 1);
    for (int i = 0; i < 8; i++) tam[i] = (unsigned char)(bits >> (56 - 8 * i));
    sha256_add(s, tam, 8);
    for (int i = 0; i < 8; i++) snprintf(hex + 8 * i, 9, "%08X", (unsigned)s->h[i]);
    hex[64] = '\0';
}
#endif
