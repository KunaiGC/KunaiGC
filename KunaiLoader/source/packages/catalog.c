#include "../etc/dol.h"
#include "catalog.h"
#include <jansson.h>
#include <sodium/crypto_hash_sha256.h>
#include <sodium/crypto_sign_ed25519.h>
#include <string.h>

size_t parse_index(Package *out, const unsigned char *json, size_t length,
                   const unsigned char signature[64], const unsigned char key[32])
{
    if (!length || length > INDEX_LIMIT ||
        crypto_sign_ed25519_verify_detached(signature, json, length, key) != 0)
        return 0;
    json_t *root = json_loadb((const char *)json, length, JSON_REJECT_DUPLICATES, NULL);
    json_t *list = json_object_get(root, "packages");
    size_t count = json_array_size(list);
    if (json_integer_value(json_object_get(root, "version")) != 1 || count > PACKAGE_LIMIT)
        count = 0;
    for (size_t i = 0; i < count; ++i) {
        json_t *item = json_array_get(list, i);
        const char *name = json_string_value(json_object_get(item, "name"));
        const char *hash = json_string_value(json_object_get(item, "sha256"));
        json_int_t size = json_integer_value(json_object_get(item, "size"));
        if (!name || !*name || strlen(name) >= sizeof(out[i].name) || !hash || strlen(hash) != 64 ||
            strspn(hash, "0123456789abcdef") != 64 || size < 256 || size > DOL_LIMIT) {
            count = 0;
            break;
        }
        for (const unsigned char *p = (const unsigned char *)name; *p; ++p)
            if (*p < 32 || *p > 126) {
                count = 0;
                break;
            }
        if (!count)
            break;
        strcpy(out[i].name, name);
        strcpy(out[i].hash, hash);
        out[i].size = size;
    }
    json_decref(root);
    return count;
}

bool match_hash(const char *hash, const unsigned char *data, size_t length)
{
    unsigned char digest[32];
    const char hex[] = "0123456789abcdef";
    crypto_hash_sha256(digest, data, length);
    for (size_t i = 0; i < sizeof(digest); ++i)
        if (hash[2 * i] != hex[digest[i] >> 4] || hash[2 * i + 1] != hex[digest[i] & 15])
            return false;

    return true;
}

bool verify_package(const Package *package, const unsigned char *data)
{
    return valid_dol(data, package->size) && match_hash(package->hash, data, package->size);
}

bool valid_dol(const unsigned char *data, size_t length)
{
    return length <= DOL_LIMIT && valid_boot_header(data, length);
}
