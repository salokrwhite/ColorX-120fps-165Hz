#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <link.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define LOG_TAG "GpuOpt"
#define LOGI(...) __android_log_print(4, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(5, LOG_TAG, __VA_ARGS__)

extern int __android_log_print(int priority, const char *tag, const char *fmt, ...);

#define MAX_REGIONS 4096
#define MAX_STRINGS 256
#define MAX_ARRAYS 32
#define MAX_METADATA_CANDIDATES 16
#define METADATA_MIN_REGION_SIZE 0x10000000ULL
#define METADATA_MAX_REGION_SIZE 0x1000000000ULL
#define METADATA_SCAN_BYTES 0x40000000ULL
#define LEGACY_METADATA_ADDRESS 0x7000000000ULL
#define MANAGED_ARRAY_LENGTH_OFFSET 0x18
#define MANAGED_ARRAY_DATA_OFFSET 0x20
#define ORIGINAL_OPTION_COUNT 4
#define EXPANDED_OPTION_COUNT 5

#define OFF_FRAME_RATE 0x15b69154ULL
#define OFF_MIRROR_1 0x15cd11e0ULL
#define OFF_MIRROR_2 0x15cd7314ULL
#define OFF_MIRROR_3 0x15cdadccULL
#define OFF_MIRROR_4 0x163dc738ULL

typedef struct {
    uintptr_t start;
    uintptr_t end;
    int readable;
    int writable;
    int executable;
    char name[96];
} Region;

typedef struct {
    uintptr_t value[MAX_STRINGS];
    size_t count;
} StringSet;

typedef struct {
    uintptr_t base;
    uintptr_t elements;
    uintptr_t hash_array;
} OptionArray;

typedef struct {
    uintptr_t object;
    uintptr_t tables;
    uint32_t key;
    uint32_t encrypted120;
    int valid;
} CryptoInfo;

static Region regions[MAX_REGIONS];
static size_t region_count;
static volatile int worker_started;
static uintptr_t lib_base;
static OptionArray option_arrays[MAX_ARRAYS];
static size_t option_array_count;
static uintptr_t option_120;
static CryptoInfo crypto_info;
static size_t metadata_candidates[MAX_METADATA_CANDIDATES];
static size_t metadata_candidate_count;

static int load_regions(void) {
    FILE *file = fopen("/proc/self/maps", "r");
    if (!file) {
        return -1;
    }
    region_count = 0;
    char line[512];
    while (fgets(line, sizeof(line), file) && region_count < MAX_REGIONS) {
        unsigned long start = 0, end = 0, offset = 0, inode = 0;
        unsigned int major = 0, minor = 0;
        char perms[8] = {0};
        char name[96] = {0};
        int fields = sscanf(
            line, "%lx-%lx %7s %lx %x:%x %lu %95[^\n]",
            &start, &end, perms, &offset, &major, &minor, &inode, name);
        if (fields < 7 || end <= start) {
            continue;
        }
        Region *region = &regions[region_count++];
        region->start = (uintptr_t) start;
        region->end = (uintptr_t) end;
        region->readable = perms[0] == 'r';
        region->writable = perms[1] == 'w';
        region->executable = perms[2] == 'x';
        if (fields >= 8) {
            size_t length = strlen(name);
            while (length > 0 && name[length - 1] == ' ') {
                name[--length] = '\0';
            }
            strncpy(region->name, name, sizeof(region->name) - 1);
            region->name[sizeof(region->name) - 1] = '\0';
        } else {
            region->name[0] = '\0';
        }
    }
    fclose(file);
    return region_count > 0 ? 0 : -1;
}

static int region_is_readable(uintptr_t address, size_t length) {
    if (address == 0 || length == 0) {
        return 0;
    }
    for (size_t i = 0; i < region_count; i++) {
        const Region *region = &regions[i];
        if (!region->readable) {
            continue;
        }
        if (address >= region->start && address < region->end &&
            length <= region->end - address) {
            return 1;
        }
    }
    return 0;
}

static int region_is_writable(uintptr_t address, size_t length) {
    if (address == 0 || length == 0) {
        return 0;
    }
    for (size_t i = 0; i < region_count; i++) {
        const Region *region = &regions[i];
        if (!region->readable || !region->writable) {
            continue;
        }
        if (address >= region->start && address < region->end &&
            length <= region->end - address) {
            return 1;
        }
    }
    return 0;
}

static int is_candidate_heap_region(const Region *region) {
    if (!region->readable || !region->writable || region->executable) {
        return 0;
    }
    if (strstr(region->name, "stack") != NULL ||
        strstr(region->name, "libgpuopt.so") != NULL) {
        return 0;
    }
    const uintptr_t size = region->end - region->start;
    if (size < (uintptr_t) METADATA_MIN_REGION_SIZE ||
        size > (uintptr_t) METADATA_MAX_REGION_SIZE) {
        return 0;
    }
    if (region->name[0] == '/') {
        return 0;
    }

    static const char *const excluded[] = {
        "dalvik", "anon:art", "stack", "malloc", "scudo", "jit", "gpu",
        "kgsl", "gralloc", "ashmem", "vulkan", "adreno"
    };
    for (size_t i = 0; i < sizeof(excluded) / sizeof(excluded[0]); i++) {
        if (strstr(region->name, excluded[i]) != NULL) {
            return 0;
        }
    }
    return 1;
}

static uintptr_t metadata_scan_begin(const Region *region) {
    uintptr_t start = region->start;
    if (region->start <= (uintptr_t) LEGACY_METADATA_ADDRESS &&
        region->end > (uintptr_t) LEGACY_METADATA_ADDRESS) {
        start = (uintptr_t) LEGACY_METADATA_ADDRESS;
    }
    return (start + 7) & ~(uintptr_t) 7;
}

static uintptr_t metadata_scan_end(const Region *region) {
    const uintptr_t start = metadata_scan_begin(region);
    const uintptr_t limit = start + (uintptr_t) METADATA_SCAN_BYTES;
    return region->end < limit ? region->end : limit;
}

static int metadata_candidate_better(size_t candidate, size_t current) {
    const Region *a = &regions[candidate];
    const Region *b = &regions[current];
    const int a_legacy =
        a->start <= (uintptr_t) LEGACY_METADATA_ADDRESS &&
        a->end > (uintptr_t) LEGACY_METADATA_ADDRESS;
    const int b_legacy =
        b->start <= (uintptr_t) LEGACY_METADATA_ADDRESS &&
        b->end > (uintptr_t) LEGACY_METADATA_ADDRESS;
    if (a_legacy != b_legacy) {
        return a_legacy > b_legacy;
    }
    return a->end - a->start > b->end - b->start;
}

static size_t build_metadata_candidates(void) {
    metadata_candidate_count = 0;
    for (size_t r = 0; r < region_count; r++) {
        if (!is_candidate_heap_region(&regions[r])) {
            continue;
        }
        if (metadata_candidate_count < MAX_METADATA_CANDIDATES) {
            metadata_candidates[metadata_candidate_count++] = r;
            continue;
        }

        size_t worst = 0;
        for (size_t i = 1; i < metadata_candidate_count; i++) {
            if (metadata_candidate_better(metadata_candidates[worst],
                                          metadata_candidates[i])) {
                worst = i;
            }
        }
        if (metadata_candidate_better(r, metadata_candidates[worst])) {
            metadata_candidates[worst] = r;
        }
    }

    for (size_t i = 1; i < metadata_candidate_count; i++) {
        const size_t value = metadata_candidates[i];
        size_t j = i;
        while (j > 0 &&
               metadata_candidate_better(value, metadata_candidates[j - 1])) {
            metadata_candidates[j] = metadata_candidates[j - 1];
            j--;
        }
        metadata_candidates[j] = value;
    }
    return metadata_candidate_count;
}

static int utf16_equals_ascii(uintptr_t address, int32_t length, const char *text) {
    if (length != (int32_t) strlen(text)) {
        return 0;
    }
    const volatile uint16_t *chars = (const volatile uint16_t *) address;
    for (int32_t i = 0; i < length; i++) {
        if (chars[i] != (unsigned char) text[i]) {
            return 0;
        }
    }
    return 1;
}

static int add_string(StringSet *set, uintptr_t object) {
    for (size_t i = 0; i < set->count; i++) {
        if (set->value[i] == object) {
            return 0;
        }
    }
    if (set->count >= MAX_STRINGS) {
        return 0;
    }
    set->value[set->count++] = object;
    return 1;
}

static void find_string_objects(const Region *region, StringSet *s24,
                                StringSet *s30, StringSet *s45,
                                StringSet *s60, StringSet *s120) {
    memset(s24, 0, sizeof(*s24));
    memset(s30, 0, sizeof(*s30));
    memset(s45, 0, sizeof(*s45));
    memset(s60, 0, sizeof(*s60));
    memset(s120, 0, sizeof(*s120));

    const uintptr_t start = metadata_scan_begin(region);
    const uintptr_t scan_end = metadata_scan_end(region);
    if (scan_end <= start || scan_end - start < 0x40) {
        return;
    }
    const uintptr_t last = scan_end - 0x28;
    for (uintptr_t p = start; p <= last; p += 8) {
        int32_t length = *(const volatile int32_t *) (p + 0x10);
        if (length != 2 && length != 3) {
            continue;
        }
        uintptr_t klass = *(const volatile uintptr_t *) p;
        if (!region_is_readable(klass, 8)) {
            continue;
        }
        uintptr_t chars = p + 0x14;
        if (length == 2) {
            if (utf16_equals_ascii(chars, length, "24")) {
                add_string(s24, p);
            } else if (utf16_equals_ascii(chars, length, "30")) {
                add_string(s30, p);
            } else if (utf16_equals_ascii(chars, length, "45")) {
                add_string(s45, p);
            } else if (utf16_equals_ascii(chars, length, "60")) {
                add_string(s60, p);
            }
        } else if (utf16_equals_ascii(chars, length, "120")) {
            add_string(s120, p);
        }
    }
}

static int classify_option(uintptr_t pointer, const StringSet *s24,
                           const StringSet *s30, const StringSet *s45,
                           const StringSet *s60) {
    const StringSet *sets[4] = {s24, s30, s45, s60};
    for (int kind = 0; kind < 4; kind++) {
        for (size_t i = 0; i < sets[kind]->count; i++) {
            if (sets[kind]->value[i] == pointer) {
                return kind;
            }
        }
    }
    return -1;
}

static int find_option_arrays(const Region *region, const StringSet *s24,
                              const StringSet *s30, const StringSet *s45,
                              const StringSet *s60) {
    option_array_count = 0;
    const uintptr_t start = metadata_scan_begin(region);
    const uintptr_t scan_end = metadata_scan_end(region);
    if (scan_end <= start || scan_end - start < 0x40) {
        return -1;
    }
    const uintptr_t last = scan_end - 0x20;
    for (uintptr_t p = start; p <= last; p += 8) {
        int idx[4];
        uintptr_t values[4];
        int ok = 1;
        for (int i = 0; i < 4; i++) {
            values[i] = *(const volatile uintptr_t *) (p + (uintptr_t) i * 8);
            idx[i] = classify_option(values[i], s24, s30, s45, s60);
            if (idx[i] < 0) {
                ok = 0;
                break;
            }
        }
        if (!ok) {
            continue;
        }
        int seen = 0;
        for (int i = 0; i < 4; i++) {
            const int bit = 1 << idx[i];
            if (seen & bit) {
                ok = 0;
                break;
            }
            seen |= bit;
        }
        if (!ok || seen != 0x0f || p < start + 0x20) {
            continue;
        }
        uintptr_t base = p - 0x20;
        if (!region_is_writable(base, 0x48) ||
            *(const volatile uint32_t *) (base + 0x18) != 4) {
            continue;
        }
        int duplicate = 0;
        for (size_t i = 0; i < option_array_count; i++) {
            if (option_arrays[i].base == base) {
                duplicate = 1;
                break;
            }
        }
        if (duplicate || option_array_count >= MAX_ARRAYS) {
            continue;
        }
        OptionArray *array = &option_arrays[option_array_count++];
        array->base = base;
        array->elements = p;
        array->hash_array = 0;
    }
    return option_array_count > 0 ? 0 : -1;
}

static int is_permutation256(const volatile unsigned char *data) {
    unsigned char seen[256] = {0};
    for (size_t i = 0; i < 256; i++) {
        unsigned char value = data[i];
        if (seen[value]) {
            return 0;
        }
        seen[value] = 1;
    }
    return 1;
}

static int parse_option_value(uintptr_t object) {
    int32_t length = *(const volatile int32_t *) (object + 0x10);
    const volatile uint16_t *chars =
        (const volatile uint16_t *) (object + 0x14);
    int value = 0;
    for (int32_t i = 0; i < length; i++) {
        uint16_t c = chars[i];
        if (c < '0' || c > '9') {
            return -1;
        }
        value = value * 10 + (int) (c - '0');
    }
    return value;
}

static uint32_t transform_bits(uintptr_t tables, uint32_t bits) {
    const volatile unsigned char *t0 =
        (const volatile unsigned char *) (tables + 0);
    const volatile unsigned char *t1 =
        (const volatile unsigned char *) (tables + 0x100);
    const volatile unsigned char *t2 =
        (const volatile unsigned char *) (tables + 0x200);
    const volatile unsigned char *t3 =
        (const volatile unsigned char *) (tables + 0x300);
    uint32_t b0 = (bits >> 24) & 0xff;
    uint32_t b1 = (bits >> 16) & 0xff;
    uint32_t b2 = (bits >> 8) & 0xff;
    uint32_t b3 = bits & 0xff;
    uint32_t i0 = 0, i1 = 0, i2 = 0, i3 = 0;
    int f0 = 0, f1 = 0, f2 = 0, f3 = 0;
    for (uint32_t i = 0; i < 256; i++) {
        if (!f0 && t0[i] == b0) {
            i0 = i;
            f0 = 1;
        }
        if (!f1 && t1[i] == b1) {
            i1 = i;
            f1 = 1;
        }
        if (!f2 && t2[i] == b2) {
            i2 = i;
            f2 = 1;
        }
        if (!f3 && t3[i] == b3) {
            i3 = i;
            f3 = 1;
        }
        if (f0 && f1 && f2 && f3) {
            break;
        }
    }
    return (i0 << 24) | (i1 << 16) | (i2 << 8) | i3;
}

static uint32_t transform_float(uintptr_t tables, float value) {
    uint32_t bits = 0;
    memcpy(&bits, &value, sizeof(bits));
    return transform_bits(tables, bits);
}

static uint32_t transform_model(uintptr_t tables, int model, int fps) {
    float value = (float) fps;
    switch (model) {
        case 1:
            return transform_bits(tables, (uint32_t) fps);
        case 2:
            return transform_float(tables, 1.0f / value);
        case 3:
            return transform_float(tables, 1000.0f / value);
        case 4:
            return transform_float(tables, 1000000.0f / value);
        case 0:
        default:
            return transform_float(tables, value);
    }
}

static int match_encrypted_values(const int options[4], const uint32_t hashes[4],
                                  uintptr_t tables, int *out_model,
                                  uint32_t *out_key, int *out_match) {
    for (int model = 0; model <= 4; model++) {
        uint32_t key1 = hashes[1] ^ transform_model(tables, model, options[1]);
        uint32_t key2 = hashes[2] ^ transform_model(tables, model, options[2]);
        uint32_t key3 = hashes[3] ^ transform_model(tables, model, options[3]);
        if (key1 != key2 || key1 != key3) {
            continue;
        }
        uint32_t key0 = hashes[0] ^ transform_model(tables, model, options[0]);
        *out_model = model;
        *out_key = key1;
        *out_match = key0 == key1 ? 4 : 3;
        return 1;
    }
    return 0;
}

static int prepare_crypto_static(const Region *region) {
    const uintptr_t tables = lib_base + (uintptr_t) 0x162327e8ULL;
    if (!region_is_readable(tables, 1024) ||
        !is_permutation256((const volatile unsigned char *) tables) ||
        !is_permutation256((const volatile unsigned char *) (tables + 0x100)) ||
        !is_permutation256((const volatile unsigned char *) (tables + 0x200)) ||
        !is_permutation256((const volatile unsigned char *) (tables + 0x300))) {
        return -1;
    }

    int options[MAX_ARRAYS][4];
    for (size_t a = 0; a < option_array_count; a++) {
        for (int i = 0; i < 4; i++) {
            uintptr_t object =
                *(const volatile uintptr_t *) (option_arrays[a].elements +
                                               (uintptr_t) i * 8);
            options[a][i] = parse_option_value(object);
        }
    }

    const uintptr_t start = metadata_scan_begin(region);
    const uintptr_t scan_end = metadata_scan_end(region);
    if (scan_end <= start || scan_end - start < 0x30) {
        return -1;
    }
    const uintptr_t last = scan_end - 0x30;
    for (uintptr_t p = start; p <= last; p += 8) {
        if (*(const volatile uint32_t *) (p + 0x18) != 4) {
            continue;
        }
        uint32_t hashes[4];
        const volatile uint32_t *values =
            (const volatile uint32_t *) (p + 0x20);
        for (int i = 0; i < 4; i++) {
            hashes[i] = values[i];
        }
        for (size_t a = 0; a < option_array_count; a++) {
            int model = 0;
            uint32_t key = 0;
            int match = 0;
            if (!match_encrypted_values(options[a], hashes, tables,
                                        &model, &key, &match)) {
                continue;
            }
            option_arrays[a].hash_array = p;
            crypto_info.object = tables - 0x420;
            crypto_info.tables = tables;
            crypto_info.key = key;
            uint32_t raw120 = model == 1
                ? transform_bits(tables, 120u)
                : transform_model(tables, model, 120);
            crypto_info.encrypted120 = raw120 ^ key;
            crypto_info.valid = 1;
            LOGI("crypto mapping model=%d match=%d key=%08x enc120=%08x",
                 model, match, key, crypto_info.encrypted120);
            return 0;
        }
    }
    return -1;
}

static int reference_scan_bounds(const Region *region,
                                 const Region *metadata_region,
                                 uintptr_t *out_start, uintptr_t *out_end) {
    if (!region->readable || !region->writable || region->executable) {
        return 0;
    }
    if (strstr(region->name, "stack") != NULL ||
        strstr(region->name, "libgpuopt.so") != NULL) {
        return 0;
    }

    uintptr_t start = region->start;
    uintptr_t end = region->end;
    if (region->start == metadata_region->start &&
        region->end == metadata_region->end) {
        start = metadata_scan_begin(region);
        end = metadata_scan_end(region);
    } else if (end - start > 0x20000000ULL) {
        return 0;
    }

    start = (start + 7) & ~(uintptr_t) 7;
    end &= ~(uintptr_t) 7;
    if (end <= start) {
        return 0;
    }
    *out_start = start;
    *out_end = end;
    return 1;
}

static size_t count_pointer_references(uintptr_t value,
                                       const Region *metadata_region) {
    size_t count = 0;
    for (size_t r = 0; r < region_count; r++) {
        uintptr_t start = 0;
        uintptr_t end = 0;
        if (!reference_scan_bounds(&regions[r], metadata_region,
                                   &start, &end)) {
            continue;
        }
        for (uintptr_t p = start; p + 8 <= end; p += 8) {
            if (*(const volatile uintptr_t *) p == value) {
                count++;
            }
        }
    }
    return count;
}

static size_t replace_pointer_references(uintptr_t old_value,
                                         uintptr_t new_value,
                                         const Region *metadata_region) {
    size_t count = 0;
    for (size_t r = 0; r < region_count; r++) {
        uintptr_t start = 0;
        uintptr_t end = 0;
        if (!reference_scan_bounds(&regions[r], metadata_region,
                                   &start, &end)) {
            continue;
        }
        for (uintptr_t p = start; p + 8 <= end; p += 8) {
            volatile uintptr_t *slot = (volatile uintptr_t *) p;
            if (*slot == old_value) {
                *slot = new_value;
                count++;
            }
        }
    }
    return count;
}

static uintptr_t allocate_expanded_array(uintptr_t old_object,
                                         size_t old_payload_bytes,
                                         const void *append_data,
                                         size_t append_bytes) {
    const size_t total =
        MANAGED_ARRAY_DATA_OFFSET + old_payload_bytes + append_bytes;
    unsigned char *copy = (unsigned char *) calloc(1, total);
    if (!copy) {
        return 0;
    }

    memcpy(copy, (const void *) old_object, MANAGED_ARRAY_DATA_OFFSET);
    const uint32_t new_length = (uint32_t) EXPANDED_OPTION_COUNT;
    memcpy(copy + MANAGED_ARRAY_LENGTH_OFFSET, &new_length,
           sizeof(new_length));
    memcpy(copy + MANAGED_ARRAY_DATA_OFFSET,
           (const void *) (old_object + MANAGED_ARRAY_DATA_OFFSET),
           old_payload_bytes);
    memcpy(copy + MANAGED_ARRAY_DATA_OFFSET + old_payload_bytes,
           append_data, append_bytes);
    return (uintptr_t) copy;
}

static int expand_handlers(const Region *metadata_region) {
    if (!crypto_info.valid || option_120 == 0 ||
        option_array_count == 0 || option_array_count > MAX_ARRAYS) {
        return -1;
    }

    uintptr_t new_options[MAX_ARRAYS] = {0};
    uintptr_t old_hashes[MAX_ARRAYS] = {0};
    uintptr_t new_hashes[MAX_ARRAYS] = {0};
    size_t hash_for_array[MAX_ARRAYS] = {0};
    size_t hash_count = 0;
    int ok = 0;

    for (size_t a = 0; a < option_array_count; a++) {
        OptionArray *array = &option_arrays[a];
        if (array->hash_array == 0) {
            goto cleanup;
        }

        new_options[a] = allocate_expanded_array(
            array->base,
            (size_t) ORIGINAL_OPTION_COUNT * sizeof(uintptr_t),
            &option_120, sizeof(option_120));
        if (new_options[a] == 0) {
            goto cleanup;
        }

        size_t hash_index = hash_count;
        for (size_t i = 0; i < hash_count; i++) {
            if (old_hashes[i] == array->hash_array) {
                hash_index = i;
                break;
            }
        }
        if (hash_index == hash_count) {
            if (hash_count >= MAX_ARRAYS) {
                goto cleanup;
            }
            old_hashes[hash_count] = array->hash_array;
            new_hashes[hash_count] = allocate_expanded_array(
                array->hash_array,
                (size_t) ORIGINAL_OPTION_COUNT * sizeof(uint32_t),
                &crypto_info.encrypted120,
                sizeof(crypto_info.encrypted120));
            if (new_hashes[hash_count] == 0) {
                goto cleanup;
            }
            hash_index = hash_count++;
        }
        hash_for_array[a] = hash_index;
    }

    for (size_t a = 0; a < option_array_count; a++) {
        if (count_pointer_references(option_arrays[a].base,
                                     metadata_region) == 0) {
            goto cleanup;
        }
    }
    for (size_t i = 0; i < hash_count; i++) {
        if (count_pointer_references(old_hashes[i], metadata_region) == 0) {
            goto cleanup;
        }
    }

    for (size_t a = 0; a < option_array_count; a++) {
        replace_pointer_references(option_arrays[a].base,
                                   new_options[a], metadata_region);
    }
    for (size_t i = 0; i < hash_count; i++) {
        replace_pointer_references(old_hashes[i], new_hashes[i],
                                   metadata_region);
    }

    for (size_t a = 0; a < option_array_count; a++) {
        option_arrays[a].base = new_options[a];
        option_arrays[a].elements =
            new_options[a] + MANAGED_ARRAY_DATA_OFFSET;
        option_arrays[a].hash_array = new_hashes[hash_for_array[a]];
        new_options[a] = 0;
    }
    ok = 1;

cleanup:
    if (!ok) {
        for (size_t a = 0; a < option_array_count; a++) {
            if (new_options[a] != 0) {
                free((void *) new_options[a]);
            }
        }
        for (size_t i = 0; i < hash_count; i++) {
            if (new_hashes[i] != 0) {
                free((void *) new_hashes[i]);
            }
        }
    }
    return ok ? 0 : -1;
}

static void force_frame_rate(void) {
    if (lib_base == 0) {
        return;
    }
    static const uint64_t offsets[] = {
        OFF_FRAME_RATE, OFF_MIRROR_1, OFF_MIRROR_2, OFF_MIRROR_3, OFF_MIRROR_4
    };
    for (size_t i = 0; i < sizeof(offsets) / sizeof(offsets[0]); i++) {
        uintptr_t address = lib_base + (uintptr_t) offsets[i];
        if (region_is_writable(address, 4)) {
            volatile uint32_t *value = (volatile uint32_t *) address;
            if (*value != 120) {
                *value = 120;
                LOGI("frame field +%llx %u -> 120",
                     (unsigned long long) offsets[i], (unsigned) (*value));
            }
        }
    }
}

static int find_lib_base_callback(struct dl_phdr_info *info, size_t size,
                                  void *data) {
    (void) size;
    (void) data;
    if (info->dlpi_name && strstr(info->dlpi_name, "libyuanshen.so")) {
        lib_base = (uintptr_t) info->dlpi_addr;
        return 1;
    }
    return 0;
}

static void *worker_main(void *unused) {
    (void) unused;
    for (int i = 0; i < 600 && lib_base == 0; i++) {
        dl_iterate_phdr(find_lib_base_callback, NULL);
        if (lib_base != 0) {
            break;
        }
        if (load_regions() == 0) {
            for (size_t r = 0; r < region_count; r++) {
                if (regions[r].executable &&
                    strstr(regions[r].name, "libyuanshen.so")) {
                    lib_base = regions[r].start;
                    break;
                }
            }
        }
        if (lib_base == 0) {
            usleep(100 * 1000);
        }
    }
    if (lib_base == 0) {
        LOGW("libyuanshen.so not found");
        return NULL;
    }
    LOGI("lib base=%lx", (unsigned long) lib_base);

    int patched = 0;
    for (int attempt = 0; attempt < 180 && !patched; attempt++) {
        usleep(500 * 1000);
        if (load_regions() != 0) {
            continue;
        }
        const size_t candidate_count = build_metadata_candidates();
        if (candidate_count == 0) {
            continue;
        }
        const size_t try_count = attempt < 12 ? 1 : candidate_count;
        for (size_t i = 0; i < try_count && !patched; i++) {
            const Region *region = &regions[metadata_candidates[i]];
            StringSet s24, s30, s45, s60, s120;
            find_string_objects(region, &s24, &s30, &s45, &s60, &s120);
            if (s24.count == 0 || s30.count == 0 || s45.count == 0 ||
                s60.count == 0 || s120.count == 0) {
                continue;
            }
            if (find_option_arrays(region, &s24, &s30, &s45, &s60) != 0) {
                continue;
            }
            if (prepare_crypto_static(region) != 0) {
                continue;
            }
            option_120 = s120.value[0];
            if (expand_handlers(region) != 0) {
                continue;
            }
            patched = 1;
            LOGI("expanded options=%zu string120=%lx region=%lx-%lx",
                 option_array_count, (unsigned long) option_120,
                 (unsigned long) region->start,
                 (unsigned long) region->end);
        }
    }

    if (!patched) {
        LOGW("timed out waiting for CN 7.3 option tables");
        return NULL;
    }

    if (load_regions() == 0) {
        uintptr_t frame_address = lib_base + (uintptr_t) OFF_FRAME_RATE;
        if (region_is_writable(frame_address, 4) &&
            *(volatile uint32_t *) frame_address == 45) {
            force_frame_rate();
        }
    }
    return NULL;
}

__attribute__((visibility("default")))
void Java_com_colorx_fix_Genshin120Hook_nativeInit(void *env, void *clazz,
                                                   int width, int height,
                                                   int max_width,
                                                   int max_height) {
    (void) env;
    (void) clazz;
    LOGI("nativeInit screen=%dx%d max=%dx%d", width, height, max_width, max_height);
    if (worker_started) {
        return;
    }
    worker_started = 1;
    pthread_t thread;
    if (pthread_create(&thread, NULL, worker_main, NULL) == 0) {
        pthread_detach(thread);
    } else {
        LOGW("pthread_create failed");
    }
}

