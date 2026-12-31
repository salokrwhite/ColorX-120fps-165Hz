#include <link.h>
#include <stddef.h>

int dl_iterate_phdr(int (*callback)(struct dl_phdr_info *, size_t, void *),
                    void *data) {
    (void) callback;
    (void) data;
    return 1;
}
