/*
** fmodlib_crypto.c — crypto builtin module for FigC
**
** Provides: md5, sha1, sha256, sha512, hmac,
**           base64Encode, base64Decode, hexEncode, hexDecode,
**           randomBytes, randomInt, uuid,
**           constantTimeEqual, pbkdf2, crc32.
**
** Pure C implementations — no external libraries required.
*/

#include "fmodlib_crypto.h"
#include "fmem.h"
#include "ferror.h"

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

/* ================================================================
** MD5 — RFC 1321
** ================================================================ */

typedef struct {
    uint32_t state[4];
    uint64_t count;
    uint8_t buffer[64];
} MD5_CTX;

static const uint32_t md5_T[64] = {
    0xd76aa478,0xe8c7b756,0x242070db,0xc1bdceee,
    0xf57c0faf,0x4787c62a,0xa8304613,0xfd469501,
    0x698098d8,0x8b44f7af,0xffff5bb1,0x895cd7be,
    0x6b901122,0xfd987193,0xa679438e,0x49b40821,
    0xf61e2562,0xc040b340,0x265e5a51,0xe9b6c7aa,
    0xd62f105d,0x02441453,0xd8a1e681,0xe7d3fbc8,
    0x21e1cde6,0xc33707d6,0xf4d50d87,0x455a14ed,
    0xa9e3e905,0xfcefa3f8,0x676f02d9,0x8d2a4c8a,
    0xfffa3942,0x8771f681,0x6d9d6122,0xfde5380c,
    0xa4beea44,0x4bdecfa9,0xf6bb4b60,0xbebfbc70,
    0x289b7ec6,0xeaa127fa,0xd4ef3085,0x04881d05,
    0xd9d4d039,0xe6db99e5,0x1fa27cf8,0xc4ac5665,
    0xf4292244,0x432aff97,0xab9423a7,0xfc93a039,
    0x655b59c3,0x8f0ccc92,0xffeff47d,0x85845dd1,
    0x6fa87e4f,0xfe2ce6e0,0xa3014314,0x4e0811a1,
    0xf7537e82,0xbd3af235,0x2ad7d2bb,0xeb86d391
};

static const int md5_s[64] = {
    7,12,17,22,7,12,17,22,7,12,17,22,7,12,17,22,
    5, 9,14,20,5, 9,14,20,5, 9,14,20,5, 9,14,20,
    4,11,16,23,4,11,16,23,4,11,16,23,4,11,16,23,
    6,10,15,21,6,10,15,21,6,10,15,21,6,10,15,21
};

#define ROTL32(x,n) (((x)<<(n))|((x)>>(32-(n))))

static void md5_transform(MD5_CTX *ctx, const uint8_t block[64]) {
    uint32_t M[16];
    for (int i = 0; i < 16; i++)
        M[i] = (uint32_t)block[i*4] | ((uint32_t)block[i*4+1]<<8) |
               ((uint32_t)block[i*4+2]<<16) | ((uint32_t)block[i*4+3]<<24);

    uint32_t a=ctx->state[0], b=ctx->state[1], c=ctx->state[2], d=ctx->state[3];
    for (int i = 0; i < 64; i++) {
        uint32_t f, g;
        if (i < 16)      { f = (b & c) | (~b & d);     g = i; }
        else if (i < 32) { f = (d & b) | (~d & c);     g = (5*i+1) % 16; }
        else if (i < 48) { f = b ^ c ^ d;              g = (3*i+5) % 16; }
        else              { f = c ^ (b | ~d);           g = (7*i) % 16; }
        f += a + md5_T[i] + M[g];
        a = d; d = c; c = b; b += ROTL32(f, md5_s[i]);
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c; ctx->state[3]+=d;
}

static void md5_init(MD5_CTX *ctx) {
    ctx->state[0]=0x67452301; ctx->state[1]=0xefcdab89;
    ctx->state[2]=0x98badcfe; ctx->state[3]=0x10325476;
    ctx->count = 0;
    memset(ctx->buffer, 0, 64);
}

static void md5_update(MD5_CTX *ctx, const uint8_t *data, size_t len) {
    size_t idx = (size_t)(ctx->count % 64);
    ctx->count += len;
    for (size_t i = 0; i < len; i++) {
        ctx->buffer[idx++] = data[i];
        if (idx == 64) { md5_transform(ctx, ctx->buffer); idx = 0; }
    }
}

static void md5_final(MD5_CTX *ctx, uint8_t digest[16]) {
    uint64_t bits = ctx->count * 8;
    uint8_t pad = 0x80;
    md5_update(ctx, &pad, 1);
    pad = 0;
    while (ctx->count % 64 != 56) md5_update(ctx, &pad, 1);
    uint8_t bitsle[8];
    for (int i = 0; i < 8; i++) bitsle[i] = (uint8_t)(bits >> (i*8));
    md5_update(ctx, bitsle, 8);
    for (int i = 0; i < 4; i++) {
        digest[i*4]   = (uint8_t)(ctx->state[i]);
        digest[i*4+1] = (uint8_t)(ctx->state[i]>>8);
        digest[i*4+2] = (uint8_t)(ctx->state[i]>>16);
        digest[i*4+3] = (uint8_t)(ctx->state[i]>>24);
    }
}

/* ================================================================
** SHA-1 — FIPS 180-4
** ================================================================ */

typedef struct {
    uint32_t state[5];
    uint64_t count;
    uint8_t buffer[64];
} SHA1_CTX;

static void sha1_transform(SHA1_CTX *ctx, const uint8_t block[64]) {
    uint32_t W[80];
    for (int i = 0; i < 16; i++)
        W[i] = ((uint32_t)block[i*4]<<24) | ((uint32_t)block[i*4+1]<<16) |
               ((uint32_t)block[i*4+2]<<8) | (uint32_t)block[i*4+3];
    for (int i = 16; i < 80; i++)
        W[i] = ROTL32(W[i-3]^W[i-8]^W[i-14]^W[i-16], 1);

    uint32_t a=ctx->state[0], b=ctx->state[1], c=ctx->state[2],
             d=ctx->state[3], e=ctx->state[4];
    for (int i = 0; i < 80; i++) {
        uint32_t f, k;
        if (i < 20)      { f=(b&c)|((~b)&d); k=0x5A827999; }
        else if (i < 40) { f=b^c^d;          k=0x6ED9EBA1; }
        else if (i < 60) { f=(b&c)|(b&d)|(c&d); k=0x8F1BBCDC; }
        else              { f=b^c^d;          k=0xCA62C1D6; }
        uint32_t temp = ROTL32(a,5) + f + e + k + W[i];
        e=d; d=c; c=ROTL32(b,30); b=a; a=temp;
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c;
    ctx->state[3]+=d; ctx->state[4]+=e;
}

static void sha1_init(SHA1_CTX *ctx) {
    ctx->state[0]=0x67452301; ctx->state[1]=0xEFCDAB89;
    ctx->state[2]=0x98BADCFE; ctx->state[3]=0x10325476;
    ctx->state[4]=0xC3D2E1F0;
    ctx->count = 0;
}

static void sha1_update(SHA1_CTX *ctx, const uint8_t *data, size_t len) {
    size_t idx = (size_t)(ctx->count % 64);
    ctx->count += len;
    for (size_t i = 0; i < len; i++) {
        ctx->buffer[idx++] = data[i];
        if (idx == 64) { sha1_transform(ctx, ctx->buffer); idx = 0; }
    }
}

static void sha1_final(SHA1_CTX *ctx, uint8_t digest[20]) {
    uint64_t bits = ctx->count * 8;
    uint8_t pad = 0x80;
    sha1_update(ctx, &pad, 1);
    pad = 0;
    while (ctx->count % 64 != 56) sha1_update(ctx, &pad, 1);
    uint8_t bitsbe[8];
    for (int i = 0; i < 8; i++) bitsbe[i] = (uint8_t)(bits >> (56 - i*8));
    sha1_update(ctx, bitsbe, 8);
    for (int i = 0; i < 5; i++) {
        digest[i*4]   = (uint8_t)(ctx->state[i]>>24);
        digest[i*4+1] = (uint8_t)(ctx->state[i]>>16);
        digest[i*4+2] = (uint8_t)(ctx->state[i]>>8);
        digest[i*4+3] = (uint8_t)(ctx->state[i]);
    }
}

/* ================================================================
** SHA-256 — FIPS 180-4
** ================================================================ */

typedef struct {
    uint32_t state[8];
    uint64_t count;
    uint8_t buffer[64];
} SHA256_CTX;

static const uint32_t sha256_K[64] = {
    0x428a2f98,0x71374491,0xb5c0fbcf,0xe9b5dba5,
    0x3956c25b,0x59f111f1,0x923f82a4,0xab1c5ed5,
    0xd807aa98,0x12835b01,0x243185be,0x550c7dc3,
    0x72be5d74,0x80deb1fe,0x9bdc06a7,0xc19bf174,
    0xe49b69c1,0xefbe4786,0x0fc19dc6,0x240ca1cc,
    0x2de92c6f,0x4a7484aa,0x5cb0a9dc,0x76f988da,
    0x983e5152,0xa831c66d,0xb00327c8,0xbf597fc7,
    0xc6e00bf3,0xd5a79147,0x06ca6351,0x14292967,
    0x27b70a85,0x2e1b2138,0x4d2c6dfc,0x53380d13,
    0x650a7354,0x766a0abb,0x81c2c92e,0x92722c85,
    0xa2bfe8a1,0xa81a664b,0xc24b8b70,0xc76c51a3,
    0xd192e819,0xd6990624,0xf40e3585,0x106aa070,
    0x19a4c116,0x1e376c08,0x2748774c,0x34b0bcb5,
    0x391c0cb3,0x4ed8aa4a,0x5b9cca4f,0x682e6ff3,
    0x748f82ee,0x78a5636f,0x84c87814,0x8cc70208,
    0x90befffa,0xa4506ceb,0xbef9a3f7,0xc67178f2
};

#define ROTR32(x,n) (((x)>>(n))|((x)<<(32-(n))))
#define CH(x,y,z) (((x)&(y))^(~(x)&(z)))
#define MAJ(x,y,z) (((x)&(y))^((x)&(z))^((y)&(z)))
#define EP0(x) (ROTR32(x,2)^ROTR32(x,13)^ROTR32(x,22))
#define EP1(x) (ROTR32(x,6)^ROTR32(x,11)^ROTR32(x,25))
#define SIG0(x) (ROTR32(x,7)^ROTR32(x,18)^((x)>>3))
#define SIG1(x) (ROTR32(x,17)^ROTR32(x,19)^((x)>>10))

static void sha256_transform(SHA256_CTX *ctx, const uint8_t block[64]) {
    uint32_t W[64];
    for (int i = 0; i < 16; i++)
        W[i] = ((uint32_t)block[i*4]<<24)|((uint32_t)block[i*4+1]<<16)|
               ((uint32_t)block[i*4+2]<<8)|(uint32_t)block[i*4+3];
    for (int i = 16; i < 64; i++)
        W[i] = SIG1(W[i-2]) + W[i-7] + SIG0(W[i-15]) + W[i-16];

    uint32_t a=ctx->state[0], b=ctx->state[1], c=ctx->state[2], d=ctx->state[3],
             e=ctx->state[4], f=ctx->state[5], g=ctx->state[6], h=ctx->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t t1 = h + EP1(e) + CH(e,f,g) + sha256_K[i] + W[i];
        uint32_t t2 = EP0(a) + MAJ(a,b,c);
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c; ctx->state[3]+=d;
    ctx->state[4]+=e; ctx->state[5]+=f; ctx->state[6]+=g; ctx->state[7]+=h;
}

static void sha256_init(SHA256_CTX *ctx) {
    ctx->state[0]=0x6a09e667; ctx->state[1]=0xbb67ae85;
    ctx->state[2]=0x3c6ef372; ctx->state[3]=0xa54ff53a;
    ctx->state[4]=0x510e527f; ctx->state[5]=0x9b05688c;
    ctx->state[6]=0x1f83d9ab; ctx->state[7]=0x5be0cd19;
    ctx->count = 0;
}

static void sha256_update(SHA256_CTX *ctx, const uint8_t *data, size_t len) {
    size_t idx = (size_t)(ctx->count % 64);
    ctx->count += len;
    for (size_t i = 0; i < len; i++) {
        ctx->buffer[idx++] = data[i];
        if (idx == 64) { sha256_transform(ctx, ctx->buffer); idx = 0; }
    }
}

static void sha256_final(SHA256_CTX *ctx, uint8_t digest[32]) {
    uint64_t bits = ctx->count * 8;
    uint8_t pad = 0x80;
    sha256_update(ctx, &pad, 1);
    pad = 0;
    while (ctx->count % 64 != 56) sha256_update(ctx, &pad, 1);
    uint8_t bitsbe[8];
    for (int i = 0; i < 8; i++) bitsbe[i] = (uint8_t)(bits >> (56 - i*8));
    sha256_update(ctx, bitsbe, 8);
    for (int i = 0; i < 8; i++) {
        digest[i*4]   = (uint8_t)(ctx->state[i]>>24);
        digest[i*4+1] = (uint8_t)(ctx->state[i]>>16);
        digest[i*4+2] = (uint8_t)(ctx->state[i]>>8);
        digest[i*4+3] = (uint8_t)(ctx->state[i]);
    }
}

/* ================================================================
** SHA-512 — FIPS 180-4
** ================================================================ */

typedef struct {
    uint64_t state[8];
    uint64_t count;
    uint8_t buffer[128];
} SHA512_CTX;

static const uint64_t sha512_K[80] = {
    0x428a2f98d728ae22ULL,0x7137449123ef65cdULL,0xb5c0fbcfec4d3b2fULL,0xe9b5dba58189dbbcULL,
    0x3956c25bf348b538ULL,0x59f111f1b605d019ULL,0x923f82a4af194f9bULL,0xab1c5ed5da6d8118ULL,
    0xd807aa98a3030242ULL,0x12835b0145706fbeULL,0x243185be4ee4b28cULL,0x550c7dc3d5ffb4e2ULL,
    0x72be5d74f27b896fULL,0x80deb1fe3b1696b1ULL,0x9bdc06a725c71235ULL,0xc19bf174cf692694ULL,
    0xe49b69c19ef14ad2ULL,0xefbe4786384f25e3ULL,0x0fc19dc68b8cd5b5ULL,0x240ca1cc77ac9c65ULL,
    0x2de92c6f592b0275ULL,0x4a7484aa6ea6e483ULL,0x5cb0a9dcbd41fbd4ULL,0x76f988da831153b5ULL,
    0x983e5152ee66dfabULL,0xa831c66d2db43210ULL,0xb00327c898fb213fULL,0xbf597fc7beef0ee4ULL,
    0xc6e00bf33da88fc2ULL,0xd5a79147930aa725ULL,0x06ca6351e003826fULL,0x142929670a0e6e70ULL,
    0x27b70a8546d22ffcULL,0x2e1b21385c26c926ULL,0x4d2c6dfc5ac42aedULL,0x53380d139d95b3dfULL,
    0x650a73548baf63deULL,0x766a0abb3c77b2a8ULL,0x81c2c92e47edaee6ULL,0x92722c851482353bULL,
    0xa2bfe8a14cf10364ULL,0xa81a664bbc423001ULL,0xc24b8b70d0f89791ULL,0xc76c51a30654be30ULL,
    0xd192e819d6ef5218ULL,0xd69906245565a910ULL,0xf40e35855771202aULL,0x106aa07032bbd1b8ULL,
    0x19a4c116b8d2d0c8ULL,0x1e376c085141ab53ULL,0x2748774cdf8eeb99ULL,0x34b0bcb5e19b48a8ULL,
    0x391c0cb3c5c95a63ULL,0x4ed8aa4ae3418acbULL,0x5b9cca4f7763e373ULL,0x682e6ff3d6b2b8a3ULL,
    0x748f82ee5defb2fcULL,0x78a5636f43172f60ULL,0x84c87814a1f0ab72ULL,0x8cc702081a6439ecULL,
    0x90befffa23631e28ULL,0xa4506cebde82bde9ULL,0xbef9a3f7b2c67915ULL,0xc67178f2e372532bULL,
    0xca273eceea26619cULL,0xd186b8c721c0c207ULL,0xeada7dd6cde0eb1eULL,0xf57d4f7fee6ed178ULL,
    0x06f067aa72176fbaULL,0x0a637dc5a2c898a6ULL,0x113f9804bef90daeULL,0x1b710b35131c471bULL,
    0x28db77f523047d84ULL,0x32caab7b40c72493ULL,0x3c9ebe0a15c9bebcULL,0x431d67c49c100d4cULL,
    0x4cc5d4becb3e42b6ULL,0x597f299cfc657e2aULL,0x5fcb6fab3ad6faecULL,0x6c44198c4a475817ULL
};

#define ROTR64(x,n) (((x)>>(n))|((x)<<(64-(n))))
#define CH64(x,y,z) (((x)&(y))^(~(x)&(z)))
#define MAJ64(x,y,z) (((x)&(y))^((x)&(z))^((y)&(z)))
#define EP0_64(x) (ROTR64(x,28)^ROTR64(x,34)^ROTR64(x,39))
#define EP1_64(x) (ROTR64(x,14)^ROTR64(x,18)^ROTR64(x,41))
#define SIG0_64(x) (ROTR64(x,1)^ROTR64(x,8)^((x)>>7))
#define SIG1_64(x) (ROTR64(x,19)^ROTR64(x,61)^((x)>>6))

static void sha512_transform(SHA512_CTX *ctx, const uint8_t block[128]) {
    uint64_t W[80];
    for (int i = 0; i < 16; i++)
        W[i] = ((uint64_t)block[i*8]<<56)|((uint64_t)block[i*8+1]<<48)|
               ((uint64_t)block[i*8+2]<<40)|((uint64_t)block[i*8+3]<<32)|
               ((uint64_t)block[i*8+4]<<24)|((uint64_t)block[i*8+5]<<16)|
               ((uint64_t)block[i*8+6]<<8)|(uint64_t)block[i*8+7];
    for (int i = 16; i < 80; i++)
        W[i] = SIG1_64(W[i-2]) + W[i-7] + SIG0_64(W[i-15]) + W[i-16];

    uint64_t a=ctx->state[0], b=ctx->state[1], c=ctx->state[2], d=ctx->state[3],
             e=ctx->state[4], f=ctx->state[5], g=ctx->state[6], h=ctx->state[7];
    for (int i = 0; i < 80; i++) {
        uint64_t t1 = h + EP1_64(e) + CH64(e,f,g) + sha512_K[i] + W[i];
        uint64_t t2 = EP0_64(a) + MAJ64(a,b,c);
        h=g; g=f; f=e; e=d+t1; d=c; c=b; b=a; a=t1+t2;
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c; ctx->state[3]+=d;
    ctx->state[4]+=e; ctx->state[5]+=f; ctx->state[6]+=g; ctx->state[7]+=h;
}

static void sha512_init(SHA512_CTX *ctx) {
    ctx->state[0]=0x6a09e667f3bcc908ULL; ctx->state[1]=0xbb67ae8584caa73bULL;
    ctx->state[2]=0x3c6ef372fe94f82bULL; ctx->state[3]=0xa54ff53a5f1d36f1ULL;
    ctx->state[4]=0x510e527fade682d1ULL; ctx->state[5]=0x9b05688c2b3e6c1fULL;
    ctx->state[6]=0x1f83d9abfb41bd6bULL; ctx->state[7]=0x5be0cd19137e2179ULL;
    ctx->count = 0;
}

static void sha512_update(SHA512_CTX *ctx, const uint8_t *data, size_t len) {
    size_t idx = (size_t)(ctx->count % 128);
    ctx->count += len;
    for (size_t i = 0; i < len; i++) {
        ctx->buffer[idx++] = data[i];
        if (idx == 128) { sha512_transform(ctx, ctx->buffer); idx = 0; }
    }
}

static void sha512_final(SHA512_CTX *ctx, uint8_t digest[64]) {
    uint64_t bits = ctx->count * 8;
    uint8_t pad = 0x80;
    sha512_update(ctx, &pad, 1);
    pad = 0;
    while (ctx->count % 128 != 112) sha512_update(ctx, &pad, 1);
    /* High 64 bits = 0 for messages < 2^64 bits */
    uint8_t zero8[8] = {0};
    sha512_update(ctx, zero8, 8);
    uint8_t bitsbe[8];
    for (int i = 0; i < 8; i++) bitsbe[i] = (uint8_t)(bits >> (56 - i*8));
    sha512_update(ctx, bitsbe, 8);
    for (int i = 0; i < 8; i++) {
        digest[i*8]   = (uint8_t)(ctx->state[i]>>56);
        digest[i*8+1] = (uint8_t)(ctx->state[i]>>48);
        digest[i*8+2] = (uint8_t)(ctx->state[i]>>40);
        digest[i*8+3] = (uint8_t)(ctx->state[i]>>32);
        digest[i*8+4] = (uint8_t)(ctx->state[i]>>24);
        digest[i*8+5] = (uint8_t)(ctx->state[i]>>16);
        digest[i*8+6] = (uint8_t)(ctx->state[i]>>8);
        digest[i*8+7] = (uint8_t)(ctx->state[i]);
    }
}

/* ================================================================
** Helpers: hex output, secure random
** ================================================================ */

static char *bytes_to_hex(const uint8_t *data, int len) {
    char *hex = fig_alloc(len * 2 + 1);
    for (int i = 0; i < len; i++)
        sprintf(hex + i*2, "%02x", data[i]);
    hex[len*2] = '\0';
    return hex;
}

static int get_random_bytes(uint8_t *buf, int n) {
    int fd = open("/dev/urandom", O_RDONLY);
    if (fd < 0) return 0;
    ssize_t r = read(fd, buf, n);
    close(fd);
    return r == n;
}

/* ================================================================
** HMAC (generic over sha256/sha512)
** ================================================================ */

static void hmac_sha256(const uint8_t *key, size_t key_len,
                        const uint8_t *data, size_t data_len,
                        uint8_t digest[32]) {
    uint8_t k_ipad[64], k_opad[64], tk[32];
    if (key_len > 64) {
        SHA256_CTX c; sha256_init(&c);
        sha256_update(&c, key, key_len);
        sha256_final(&c, tk);
        key = tk; key_len = 32;
    }
    memset(k_ipad, 0x36, 64);
    memset(k_opad, 0x5c, 64);
    for (size_t i = 0; i < key_len; i++) {
        k_ipad[i] ^= key[i];
        k_opad[i] ^= key[i];
    }
    SHA256_CTX inner; sha256_init(&inner);
    sha256_update(&inner, k_ipad, 64);
    sha256_update(&inner, data, data_len);
    uint8_t inner_digest[32];
    sha256_final(&inner, inner_digest);

    SHA256_CTX outer; sha256_init(&outer);
    sha256_update(&outer, k_opad, 64);
    sha256_update(&outer, inner_digest, 32);
    sha256_final(&outer, digest);
}

static void hmac_sha512(const uint8_t *key, size_t key_len,
                        const uint8_t *data, size_t data_len,
                        uint8_t digest[64]) {
    uint8_t k_ipad[128], k_opad[128], tk[64];
    if (key_len > 128) {
        SHA512_CTX c; sha512_init(&c);
        sha512_update(&c, key, key_len);
        sha512_final(&c, tk);
        key = tk; key_len = 64;
    }
    memset(k_ipad, 0x36, 128);
    memset(k_opad, 0x5c, 128);
    for (size_t i = 0; i < key_len; i++) {
        k_ipad[i] ^= key[i];
        k_opad[i] ^= key[i];
    }
    SHA512_CTX inner; sha512_init(&inner);
    sha512_update(&inner, k_ipad, 128);
    sha512_update(&inner, data, data_len);
    uint8_t inner_digest[64];
    sha512_final(&inner, inner_digest);

    SHA512_CTX outer; sha512_init(&outer);
    sha512_update(&outer, k_opad, 128);
    sha512_update(&outer, inner_digest, 64);
    sha512_final(&outer, digest);
}

/* ================================================================
** Base64
** ================================================================ */

static const char b64_table[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static char *base64_encode(const uint8_t *data, size_t len) {
    size_t out_len = 4 * ((len + 2) / 3);
    char *out = fig_alloc(out_len + 1);
    size_t j = 0;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t a = data[i];
        uint32_t b = (i+1 < len) ? data[i+1] : 0;
        uint32_t c = (i+2 < len) ? data[i+2] : 0;
        uint32_t triple = (a << 16) | (b << 8) | c;
        out[j++] = b64_table[(triple >> 18) & 0x3F];
        out[j++] = b64_table[(triple >> 12) & 0x3F];
        out[j++] = (i+1 < len) ? b64_table[(triple >> 6) & 0x3F] : '=';
        out[j++] = (i+2 < len) ? b64_table[triple & 0x3F] : '=';
    }
    out[j] = '\0';
    return out;
}

static int b64_decode_char(char c) {
    if (c >= 'A' && c <= 'Z') return c - 'A';
    if (c >= 'a' && c <= 'z') return c - 'a' + 26;
    if (c >= '0' && c <= '9') return c - '0' + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
}

static char *base64_decode(const char *input, size_t *out_len) {
    size_t in_len = strlen(input);
    if (in_len % 4 != 0) { *out_len = 0; return fig_strdup(""); }
    size_t alloc = (in_len / 4) * 3;
    uint8_t *out = fig_alloc(alloc + 1);
    size_t j = 0;
    for (size_t i = 0; i < in_len; i += 4) {
        int a = b64_decode_char(input[i]);
        int b = b64_decode_char(input[i+1]);
        int c = (input[i+2] == '=') ? 0 : b64_decode_char(input[i+2]);
        int d = (input[i+3] == '=') ? 0 : b64_decode_char(input[i+3]);
        if (a < 0 || b < 0 || c < 0 || d < 0) { *out_len = 0; fig_free(out); return fig_strdup(""); }
        uint32_t triple = ((uint32_t)a<<18)|((uint32_t)b<<12)|((uint32_t)c<<6)|(uint32_t)d;
        out[j++] = (uint8_t)(triple >> 16);
        if (input[i+2] != '=') out[j++] = (uint8_t)(triple >> 8);
        if (input[i+3] != '=') out[j++] = (uint8_t)(triple);
    }
    out[j] = '\0';
    *out_len = j;
    return (char *)out;
}

/* ================================================================
** CRC-32 (ISO 3309 / ITU-T V.42)
** ================================================================ */

static uint32_t crc32_table[256];
static int crc32_table_ready = 0;

static void crc32_build_table(void) {
    for (uint32_t i = 0; i < 256; i++) {
        uint32_t c = i;
        for (int j = 0; j < 8; j++)
            c = (c & 1) ? (0xEDB88320 ^ (c >> 1)) : (c >> 1);
        crc32_table[i] = c;
    }
    crc32_table_ready = 1;
}

static uint32_t compute_crc32(const uint8_t *data, size_t len) {
    if (!crc32_table_ready) crc32_build_table();
    uint32_t crc = 0xFFFFFFFF;
    for (size_t i = 0; i < len; i++)
        crc = crc32_table[(crc ^ data[i]) & 0xFF] ^ (crc >> 8);
    return crc ^ 0xFFFFFFFF;
}

/* ================================================================
** Native function implementations
** ================================================================ */

/* crypto.md5(data) → string */
static FigValue cry_md5(FigValue *args, int argc,
                         struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.md5(data) expects a string");
        return fig_null();
    }
    MD5_CTX ctx; md5_init(&ctx);
    md5_update(&ctx, (const uint8_t *)args[0].as.string, strlen(args[0].as.string));
    uint8_t digest[16]; md5_final(&ctx, digest);
    char *hex = bytes_to_hex(digest, 16);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.sha1(data) → string */
static FigValue cry_sha1(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.sha1(data) expects a string");
        return fig_null();
    }
    SHA1_CTX ctx; sha1_init(&ctx);
    sha1_update(&ctx, (const uint8_t *)args[0].as.string, strlen(args[0].as.string));
    uint8_t digest[20]; sha1_final(&ctx, digest);
    char *hex = bytes_to_hex(digest, 20);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.sha256(data) → string */
static FigValue cry_sha256(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.sha256(data) expects a string");
        return fig_null();
    }
    SHA256_CTX ctx; sha256_init(&ctx);
    sha256_update(&ctx, (const uint8_t *)args[0].as.string, strlen(args[0].as.string));
    uint8_t digest[32]; sha256_final(&ctx, digest);
    char *hex = bytes_to_hex(digest, 32);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.sha512(data) → string */
static FigValue cry_sha512(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.sha512(data) expects a string");
        return fig_null();
    }
    SHA512_CTX ctx; sha512_init(&ctx);
    sha512_update(&ctx, (const uint8_t *)args[0].as.string, strlen(args[0].as.string));
    uint8_t digest[64]; sha512_final(&ctx, digest);
    char *hex = bytes_to_hex(digest, 64);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.hmac(algorithm, key, data) → string */
static FigValue cry_hmac(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 3 || args[0].type != VAL_STRING ||
        args[1].type != VAL_STRING || args[2].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.hmac(algorithm, key, data) expects 3 strings");
        return fig_null();
    }
    const char *alg = args[0].as.string;
    const uint8_t *key = (const uint8_t *)args[1].as.string;
    size_t key_len = strlen(args[1].as.string);
    const uint8_t *data = (const uint8_t *)args[2].as.string;
    size_t data_len = strlen(args[2].as.string);

    if (strcmp(alg, "sha256") == 0) {
        uint8_t digest[32];
        hmac_sha256(key, key_len, data, data_len, digest);
        char *hex = bytes_to_hex(digest, 32);
        FigValue result = fig_string(hex);
        fig_free(hex);
        return result;
    } else if (strcmp(alg, "sha512") == 0) {
        uint8_t digest[64];
        hmac_sha512(key, key_len, data, data_len, digest);
        char *hex = bytes_to_hex(digest, 64);
        FigValue result = fig_string(hex);
        fig_free(hex);
        return result;
    }
    fig_runtime_error(state, 0, "crypto.hmac: unsupported algorithm '%s' (use sha256 or sha512)", alg);
    return fig_null();
}

/* crypto.base64Encode(data) → string */
static FigValue cry_base64Encode(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.base64Encode(data) expects a string");
        return fig_null();
    }
    char *encoded = base64_encode((const uint8_t *)args[0].as.string,
                                   strlen(args[0].as.string));
    FigValue result = fig_string(encoded);
    fig_free(encoded);
    return result;
}

/* crypto.base64Decode(encoded) → string */
static FigValue cry_base64Decode(FigValue *args, int argc,
                                  struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.base64Decode(encoded) expects a string");
        return fig_null();
    }
    size_t out_len;
    char *decoded = base64_decode(args[0].as.string, &out_len);
    FigValue result = fig_string(decoded);
    fig_free(decoded);
    return result;
}

/* crypto.hexEncode(data) → string */
static FigValue cry_hexEncode(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.hexEncode(data) expects a string");
        return fig_null();
    }
    const char *s = args[0].as.string;
    int len = (int)strlen(s);
    char *hex = bytes_to_hex((const uint8_t *)s, len);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.hexDecode(hex) → string */
static FigValue cry_hexDecode(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.hexDecode(hex) expects a string");
        return fig_null();
    }
    const char *hex = args[0].as.string;
    int hlen = (int)strlen(hex);
    if (hlen % 2 != 0) {
        fig_runtime_error(state, 0, "crypto.hexDecode: odd-length hex string");
        return fig_null();
    }
    int blen = hlen / 2;
    char *out = fig_alloc(blen + 1);
    for (int i = 0; i < blen; i++) {
        unsigned int byte;
        if (sscanf(hex + i*2, "%2x", &byte) != 1) {
            fig_free(out);
            fig_runtime_error(state, 0, "crypto.hexDecode: invalid hex chars");
            return fig_null();
        }
        out[i] = (char)byte;
    }
    out[blen] = '\0';
    FigValue result = fig_string(out);
    fig_free(out);
    return result;
}

/* crypto.randomBytes(n) → string */
static FigValue cry_randomBytes(FigValue *args, int argc,
                                 struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_INT) {
        fig_runtime_error(state, 0, "crypto.randomBytes(n) expects an int");
        return fig_null();
    }
    int n = (int)args[0].as.integer;
    if (n <= 0 || n > 1024) {
        fig_runtime_error(state, 0, "crypto.randomBytes: n must be 1..1024");
        return fig_null();
    }
    uint8_t *buf = fig_alloc(n);
    if (!get_random_bytes(buf, n)) {
        fig_free(buf);
        fig_runtime_error(state, 0, "crypto.randomBytes: failed to read /dev/urandom");
        return fig_null();
    }
    char *hex = bytes_to_hex(buf, n);
    fig_free(buf);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.randomInt(min, max) → int */
static FigValue cry_randomInt(FigValue *args, int argc,
                               struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_INT || args[1].type != VAL_INT) {
        fig_runtime_error(state, 0, "crypto.randomInt(min, max) expects two ints");
        return fig_null();
    }
    long long lo = args[0].as.integer;
    long long hi = args[1].as.integer;
    if (lo > hi) {
        fig_runtime_error(state, 0, "crypto.randomInt: min > max");
        return fig_null();
    }
    uint64_t range = (uint64_t)(hi - lo) + 1;
    uint64_t rnd;
    if (!get_random_bytes((uint8_t *)&rnd, sizeof(rnd))) {
        fig_runtime_error(state, 0, "crypto.randomInt: failed to read /dev/urandom");
        return fig_null();
    }
    long long val = lo + (long long)(rnd % range);
    return fig_int(val);
}

/* crypto.uuid() → string */
static FigValue cry_uuid(FigValue *args, int argc,
                          struct FigState *state, void *udata) {
    (void)udata; (void)args; (void)argc;
    uint8_t bytes[16];
    if (!get_random_bytes(bytes, 16)) {
        fig_runtime_error(state, 0, "crypto.uuid: failed to read /dev/urandom");
        return fig_null();
    }
    /* Set version 4 and variant bits */
    bytes[6] = (bytes[6] & 0x0F) | 0x40;
    bytes[8] = (bytes[8] & 0x3F) | 0x80;
    char uuid[37];
    sprintf(uuid, "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
            bytes[0],bytes[1],bytes[2],bytes[3],
            bytes[4],bytes[5],bytes[6],bytes[7],
            bytes[8],bytes[9],bytes[10],bytes[11],
            bytes[12],bytes[13],bytes[14],bytes[15]);
    return fig_string(uuid);
}

/* crypto.constantTimeEqual(a, b) → bool */
static FigValue cry_constantTimeEqual(FigValue *args, int argc,
                                       struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 2 || args[0].type != VAL_STRING || args[1].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.constantTimeEqual(a, b) expects two strings");
        return fig_null();
    }
    const char *a = args[0].as.string;
    const char *b = args[1].as.string;
    size_t la = strlen(a), lb = strlen(b);
    if (la != lb) return fig_bool(0);
    volatile uint8_t diff = 0;
    for (size_t i = 0; i < la; i++)
        diff |= (uint8_t)(a[i] ^ b[i]);
    return fig_bool(diff == 0);
}

/* crypto.pbkdf2(password, salt, iterations, keyLength, algorithm?) → string */
static FigValue cry_pbkdf2(FigValue *args, int argc,
                            struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 4 || args[0].type != VAL_STRING || args[1].type != VAL_STRING ||
        args[2].type != VAL_INT || args[3].type != VAL_INT) {
        fig_runtime_error(state, 0, "crypto.pbkdf2(password, salt, iterations, keyLength, algorithm?) expects string, string, int, int");
        return fig_null();
    }
    const char *password = args[0].as.string;
    const char *salt = args[1].as.string;
    int iterations = (int)args[2].as.integer;
    int key_len = (int)args[3].as.integer;
    int use_512 = 0;

    if (argc >= 5 && args[4].type == VAL_STRING) {
        if (strcmp(args[4].as.string, "sha512") == 0) use_512 = 1;
        else if (strcmp(args[4].as.string, "sha256") != 0) {
            fig_runtime_error(state, 0, "crypto.pbkdf2: algorithm must be sha256 or sha512");
            return fig_null();
        }
    }
    if (iterations <= 0 || key_len <= 0 || key_len > 512) {
        fig_runtime_error(state, 0, "crypto.pbkdf2: invalid iterations or keyLength");
        return fig_null();
    }

    int hash_len = use_512 ? 64 : 32;
    size_t pass_len = strlen(password);
    size_t salt_len = strlen(salt);
    uint8_t *derived = fig_alloc(key_len);
    int blocks = (key_len + hash_len - 1) / hash_len;

    for (int blk = 1; blk <= blocks; blk++) {
        /* U1 = HMAC(password, salt || INT_32_BE(blk)) */
        size_t msg_len = salt_len + 4;
        uint8_t *msg = fig_alloc(msg_len);
        memcpy(msg, salt, salt_len);
        msg[salt_len]   = (uint8_t)(blk >> 24);
        msg[salt_len+1] = (uint8_t)(blk >> 16);
        msg[salt_len+2] = (uint8_t)(blk >> 8);
        msg[salt_len+3] = (uint8_t)(blk);

        uint8_t U[64]; /* max hash_len is 64 */
        uint8_t T[64];
        if (use_512)
            hmac_sha512((const uint8_t *)password, pass_len, msg, msg_len, U);
        else
            hmac_sha256((const uint8_t *)password, pass_len, msg, msg_len, U);
        fig_free(msg);
        memcpy(T, U, hash_len);

        for (int iter = 1; iter < iterations; iter++) {
            if (use_512)
                hmac_sha512((const uint8_t *)password, pass_len, U, hash_len, U);
            else
                hmac_sha256((const uint8_t *)password, pass_len, U, hash_len, U);
            for (int j = 0; j < hash_len; j++) T[j] ^= U[j];
        }

        int offset = (blk - 1) * hash_len;
        int copy_len = key_len - offset;
        if (copy_len > hash_len) copy_len = hash_len;
        memcpy(derived + offset, T, copy_len);
    }

    char *hex = bytes_to_hex(derived, key_len);
    fig_free(derived);
    FigValue result = fig_string(hex);
    fig_free(hex);
    return result;
}

/* crypto.crc32(data) → int */
static FigValue cry_crc32(FigValue *args, int argc,
                           struct FigState *state, void *udata) {
    (void)udata;
    if (argc < 1 || args[0].type != VAL_STRING) {
        fig_runtime_error(state, 0, "crypto.crc32(data) expects a string");
        return fig_null();
    }
    uint32_t crc = compute_crc32((const uint8_t *)args[0].as.string,
                                  strlen(args[0].as.string));
    return fig_int((fig_Integer)crc);
}

/* ==== Module Initialization ==== */

FigValue crypto_init(FigState *state) {
    (void)state;
    FigObject *obj = fig_object_new();

    /* Hashing */
    fig_object_set(obj, "md5",     fig_native_fn("md5",     cry_md5,     NULL));
    fig_object_set(obj, "sha1",    fig_native_fn("sha1",    cry_sha1,    NULL));
    fig_object_set(obj, "sha256",  fig_native_fn("sha256",  cry_sha256,  NULL));
    fig_object_set(obj, "sha512",  fig_native_fn("sha512",  cry_sha512,  NULL));
    fig_object_set(obj, "hmac",    fig_native_fn("hmac",    cry_hmac,    NULL));

    /* Encoding / Decoding */
    fig_object_set(obj, "base64Encode", fig_native_fn("base64Encode", cry_base64Encode, NULL));
    fig_object_set(obj, "base64Decode", fig_native_fn("base64Decode", cry_base64Decode, NULL));
    fig_object_set(obj, "hexEncode",    fig_native_fn("hexEncode",    cry_hexEncode,    NULL));
    fig_object_set(obj, "hexDecode",    fig_native_fn("hexDecode",    cry_hexDecode,    NULL));

    /* Random */
    fig_object_set(obj, "randomBytes", fig_native_fn("randomBytes", cry_randomBytes, NULL));
    fig_object_set(obj, "randomInt",   fig_native_fn("randomInt",   cry_randomInt,   NULL));
    fig_object_set(obj, "uuid",        fig_native_fn("uuid",        cry_uuid,        NULL));

    /* Comparison */
    fig_object_set(obj, "constantTimeEqual", fig_native_fn("constantTimeEqual", cry_constantTimeEqual, NULL));

    /* Key Derivation */
    fig_object_set(obj, "pbkdf2", fig_native_fn("pbkdf2", cry_pbkdf2, NULL));

    /* CRC */
    fig_object_set(obj, "crc32", fig_native_fn("crc32", cry_crc32, NULL));

    return fig_object(obj);
}
