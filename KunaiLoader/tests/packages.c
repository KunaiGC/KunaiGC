#include "../source/packages/catalog.h"
#include "../.catalog/catalog.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int get(unsigned port, const char *file, void *data, size_t limit)
{
    return http_get("127.0.0.1", port, CATALOG_HOST, "/", file, data, limit, NULL);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    unsigned port = atoi(argv[1]);
    Package packages[PACKAGE_LIMIT];
    const unsigned char key[] = CATALOG_KEY;
    unsigned char index[INDEX_LIMIT], sig[64];
    assert(get(port, "missing", index, sizeof(index)) < 0);
    assert(get(port, "index.json", index, 10) < 0);
    assert(get(port, "truncated", index, sizeof(index)) < 0);
    assert(get(port, "chunked", index, sizeof(index)) < 0);
    int n = get(port, "index.json", index, sizeof(index));
    assert(n > 0 && get(port, "index.sig", sig, sizeof(sig)) == 64);
    sig[0] ^= 1;
    assert(!parse_index(packages, index, n, sig, key));
    sig[0] ^= 1;
    size_t count = parse_index(packages, index, n, sig, key);
    assert(count > 0);
    for (size_t i = 0; i < count; ++i) {
        Package *pkg = &packages[i];
        char filename[69];
        snprintf(filename, sizeof(filename), "%s.dol", pkg->hash);
        unsigned char *data = malloc(pkg->size);
        assert(data && get(port, filename, data, pkg->size) == (int)pkg->size);
        assert(verify_package(pkg, data));
        data[256] ^= 1;
        assert(!verify_package(pkg, data));
        free(data);
        printf("Verified %s and rejected altered payload\n", pkg->name);
    }
}
