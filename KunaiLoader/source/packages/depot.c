#include "depot.h"
#include "releases.h"
#include <jansson.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

_Static_assert(sizeof(releases) / sizeof(*releases) <= DEPOT_LIMIT, "too many releases");

// Only use the live response to select from trusted build-time metadata.
// Neither the displayed title nor the CDN path comes from plain HTTP.
size_t depot_list(const Release **out)
{
    char *buf = malloc(65536);
    if (!buf)
        return 0;
    int n = http_get(API_IP, 80, API_HOST, "", DEPOT_QUERY, buf, 65536, NULL);
    json_t *list = n > 0 ? json_loadb(buf, n, JSON_REJECT_DUPLICATES, NULL) : NULL;
    free(buf);
    size_t count = 0;
    for (size_t r = 0; r < sizeof(releases) / sizeof(*releases); ++r) {
        const Release *release = &releases[r];
        size_t i;
        json_t *app;
        json_array_foreach(list, i, app)
        {
            const char *slug = json_string_value(json_object_get(app, "slug"));
            if (!slug || strcmp(slug, release->slug))
                continue;
            json_t *latest = json_array_get(json_object_get(app, "app_versions"), 0);
            json_t *assets = json_object_get(latest, "app_version_assets");
            size_t j;
            json_t *asset;
            json_array_foreach(assets, j, asset)
            {
                const char *hash = json_string_value(json_object_get(asset, "hash_sha256"));
                if (hash && !strcmp(hash, release->hash)) {
                    out[count++] = release;
                    break;
                }
            }
            break;
        }
    }
    json_decref(list);
    return count;
}

void free_bundle(Bundle *bundle)
{
    while (bundle->count)
        free(bundle->files[--bundle->count].data);
}

// Only install relative paths that FatFs can represent unambiguously.
static bool safe_path(const char *name)
{
    if (!*name || strlen(name) >= sizeof(((InstallFile *)0)->path) - 1)
        return false;
    for (const char *p = name; *p;) {
        const char *end = strchr(p, '/');
        if (!end)
            end = p + strlen(p);
        if (p == end || end[-1] == '.' || end[-1] == ' ' || *p == ' ')
            return false;
        for (; p < end; ++p)
            if (*p < 32 || *p > 126 || strchr("\\:*?\"<>|", *p))
                return false;
        if (*p)
            ++p;
    }
    return true;
}

static uint16_t le16(const unsigned char *p) { return p[0] | p[1] << 8; }

static uint32_t le32(const unsigned char *p) { return le16(p) | (uint32_t)le16(p + 2) << 16; }

static bool extract(InstallFile *file, unsigned method, const unsigned char *src, size_t length)
{
    if (method == 0) {
        if (length != file->size)
            return false;
        memcpy(file->data, src, length);
        return true;
    }
    if (method != 8)
        return false;
    z_stream stream = {.next_in = (Bytef *)src,
                       .avail_in = length,
                       .next_out = file->data,
                       .avail_out = file->size ? file->size : 1};
    if (inflateInit2(&stream, -MAX_WBITS) != Z_OK)
        return false;
    bool ok = inflate(&stream, Z_FINISH) == Z_STREAM_END && stream.total_out == file->size &&
              stream.total_in == length;
    inflateEnd(&stream);
    return ok;
}

// Depot distributes single-disk ZIPs without archive comments. Read sizes
// from the central directory so local data descriptors are also supported.
static bool unpack(const unsigned char *zip, const Release *release, Bundle *bundle)
{
    size_t size = release->size;
    if (size < 22 || size > 14 * 1024 * 1024)
        return false;
    const unsigned char *end = zip + size - 22;
    size_t central = le32(end + 16);
    unsigned entries = le16(end + 10);
    if (le32(end) != 0x06054b50 || le32(end + 4) || le16(end + 20) || le16(end + 8) != entries ||
        entries > 512 || central > size - 22 || le32(end + 12) != size - 22 - central)
        return false;

    size_t budget = 16 * 1024 * 1024 - size;
    int boot = -1;
    char standard[192];
    snprintf(standard, sizeof(standard), "apps/%s/default.dol", release->slug);
    const unsigned char *next = zip + central;
    for (unsigned i = 0; i < entries; ++i) {
        const unsigned char *entry = next;
        if (end - entry < 46 || le32(entry) != 0x02014b50 || le16(entry + 34) ||
            (le16(entry + 8) & ~0x080e))
            return false;
        size_t namesize = le16(entry + 28);
        size_t record = 46 + namesize + le16(entry + 30) + le16(entry + 32);
        char name[192];
        if (record > (size_t)(end - entry) || !namesize || namesize >= sizeof(name) ||
            memchr(entry + 46, 0, namesize))
            return false;
        next += record;
        memcpy(name, entry + 46, namesize);
        name[namesize] = 0;
        if (!safe_path(name))
            return false;
        if (name[namesize - 1] == '/')
            continue;
        size_t off = le32(entry + 42), packed = le32(entry + 20), length = le32(entry + 24);
        if (off > central || central - off < 30 || length > budget || bundle->count == FILE_LIMIT)
            return false;
        const unsigned char *local = zip + off;
        size_t header = 30 + namesize + le16(local + 28);
        if (le32(local) != 0x04034b50 || le16(local + 26) != namesize ||
            le32(local + 6) != le32(entry + 8) || header > central - off ||
            packed > central - off - header || memcmp(local + 30, name, namesize))
            return false;

        InstallFile *file = &bundle->files[bundle->count];
        file->path[0] = '/';
        memcpy(file->path + 1, name, namesize + 1);
        for (size_t j = 0; j < bundle->count; ++j)
            if (!strcasecmp(file->path, bundle->files[j].path))
                return false;
        if (!strcasecmp(name, standard) || !strcasecmp(name, "ipl.dol") ||
            !strcasecmp(name, "default.dol") || !strcasecmp(name, "boot.dol")) {
            if (boot >= 0)
                return false;
            boot = bundle->count;
        }
        file->size = length;
        budget -= length;
        file->data = memalign(32, length ? length : 1);
        if (!file->data)
            return false;
        ++bundle->count;
        if (!extract(file, le16(entry + 10), local + header, packed) ||
            crc32(0, file->data, length) != le32(entry + 16))
            return false;
    }
    if (next != end || boot < 0)
        return false;
    InstallFile tmp = bundle->files[0];
    bundle->files[0] = bundle->files[boot];
    bundle->files[boot] = tmp;
    return valid_dol(bundle->files[0].data, bundle->files[0].size);
}

bool depot_download(const Release *release, Bundle *bundle, bool (*progress)(size_t))
{
    char path[256];
    snprintf(path, sizeof(path), "/%s/release/", release->slug);
    void *bytes = malloc(release->size);
    if (!bytes)
        return false;
    int n = http_get(CDN_IP, 80, CDN_HOST, path, release->filename, bytes, release->size, progress);
    bool ok = n == (int)release->size && match_hash(release->hash, bytes, release->size) &&
              unpack(bytes, release, bundle);
    free(bytes);
    if (!ok)
        free_bundle(bundle);
    return ok;
}
