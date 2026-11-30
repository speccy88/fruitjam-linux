/* Called by mbedTLS during chain validation. Load only candidate trust anchors. */
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "mbedtls/platform.h"
#include "mbedtls/sha256.h"
#include "mbedtls/x509_crt.h"

static uint32_t fruitjam_le32(const unsigned char *p) {
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* Match a superset of the possible anchors. mbedTLS handles the full issuer
 * name (including ASN.1 string tag/case rules), signatures and constraints. */
static int fruitjam_issuer_key(const mbedtls_x509_name *name, unsigned char *hash) {
    static const unsigned char common_name[] = {0x55, 0x04, 0x03};
    mbedtls_sha256_context ctx;
    mbedtls_sha256_init(&ctx);
    int rc = mbedtls_sha256_starts(&ctx, 0);
    for (; rc == 0 && name; name = name->next) {
        if (name->oid.len != sizeof(common_name) ||
            memcmp(name->oid.p, common_name, sizeof(common_name)) != 0) {
            continue;
        }
        for (size_t i = 0; i < name->val.len && rc == 0; ++i) {
            unsigned char c = name->val.p[i];
            if (c >= 'A' && c <= 'Z') {
                c += 'a' - 'A';
            }
            rc = mbedtls_sha256_update(&ctx, &c, 1);
        }
        break;
    }
    if (!rc) {
        rc = mbedtls_sha256_finish(&ctx, hash);
    }
    mbedtls_sha256_free(&ctx);
    return rc;
}

static int fruitjam_lookup_root(void *unused, const mbedtls_x509_crt *child,
                                mbedtls_x509_crt **candidates) {
    unsigned char record[40], hash[32];
    unsigned char *der = NULL;
    int result = MBEDTLS_ERR_X509_FILE_IO_ERROR;
    FILE *f;
    (void)unused;
    *candidates = NULL;
    if (fruitjam_issuer_key(&child->issuer, hash) != 0) {
        return MBEDTLS_ERR_X509_FATAL_ERROR;
    }
    f = fopen("/etc/ssl/fruitjam-roots", "rb");
    if (!f) {
        return result;
    }
    if (fread(record, 1, 4, f) != 4) {
        goto done;
    }
    uint32_t count = fruitjam_le32(record);
    if (!count || count > 4096) {
        goto done;
    }
    for (uint32_t i = 0; i < count; ++i) {
        if (fread(record, 1, sizeof(record), f) != sizeof(record)) {
            goto done;
        }
        if (memcmp(record, hash, sizeof(hash)) != 0) {
            continue;
        }
        uint32_t offset = fruitjam_le32(record + 32), len = fruitjam_le32(record + 36);
        if (len == 0 || len > 16384 || fseek(f, offset, SEEK_SET) != 0) {
            goto done;
        }
        der = mbedtls_calloc(1, len);
        if (!der) {
            result = MBEDTLS_ERR_X509_ALLOC_FAILED;
            goto done;
        }
        if (fread(der, 1, len, f) != len) {
            goto done;
        }
        if (*candidates == NULL) {
            *candidates = mbedtls_calloc(1, sizeof(**candidates));
            if (*candidates == NULL) {
                result = MBEDTLS_ERR_X509_ALLOC_FAILED;
                goto done;
            }
            mbedtls_x509_crt_init(*candidates);
        }
        if (mbedtls_x509_crt_parse_der(*candidates, der, len) != 0) {
            goto done;
        }
        mbedtls_free(der);
        der = NULL;
        if (fseek(f, 4 + (long)(i + 1) * sizeof(record), SEEK_SET) != 0) {
            goto done;
        }
    }
    result = 0;
done:
    mbedtls_free(der);
    fclose(f);
    if (result && *candidates) {
        mbedtls_x509_crt_free(*candidates);
        mbedtls_free(*candidates);
        *candidates = NULL;
    }
    return result;
}
