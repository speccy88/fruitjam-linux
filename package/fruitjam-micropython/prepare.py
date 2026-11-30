"""Apply the Fruit Jam's stack, allocation and CA-store settings to Unix 1.29.0."""
from pathlib import Path
import sys

root = Path(sys.argv[1])


def replace(path, old, new):
    path = root / path
    data = path.read_text()
    if new in data:
        return
    if data.count(old) != 1:
        raise SystemExit("Unexpected upstream code in " + str(path))
    path.write_text(data.replace(old, new))


main = "ports/unix/main.c"
replace(main, "long heap_size = 1024 * 1024", "long heap_size = 72 * 1024")
replace(main, "stack_size = 40000", "stack_size = 20000")
replace(main, "heaps[i] = malloc(multi_heap_size);", """heaps[i] = malloc(multi_heap_size);
        if (multi_heap_size < 1024 || heaps[i] == NULL) {
            fprintf(stderr, "micropython: cannot reserve GC heap\\n");
            return 1;
        }""")
replace("ports/unix/mbedtls/mbedtls_config_port.h",
        "// Include common mbedtls configuration.",
        "#define MBEDTLS_X509_TRUSTED_CERTIFICATE_CALLBACK\n// Include common mbedtls configuration.")
tls = "extmod/modtls_mbedtls.c"
replace(tls, '#include "mbedtls/ctr_drbg.h"',
        '#include "mbedtls/ctr_drbg.h"\n#include "ports/unix/variants/fruitjam/roots.h"')
replace(tls, "    mbedtls_ssl_conf_verify(&self->conf, &ssl_sock_cert_verify, self);",
        "    mbedtls_ssl_conf_ca_cb(&self->conf, fruitjam_lookup_root, NULL);\n"
        "    mbedtls_ssl_conf_verify(&self->conf, &ssl_sock_cert_verify, self);")
