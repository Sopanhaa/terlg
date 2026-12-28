#include "util/cancel.h"
#include "util/str.h"

#include <stdatomic.h>
#include <stdlib.h>

struct tl_cancel {
    atomic_bool cancelled;
    atomic_uint references;
};

tl_cancel *tl_cancel_new(void) {
    tl_cancel *cancel = tl_alloc_zeroed(1, sizeof *cancel);
    atomic_init(&cancel->cancelled, false);
    atomic_init(&cancel->references, 1);
    return cancel;
}

tl_cancel *tl_cancel_ref(tl_cancel *cancel) {
    if (cancel) atomic_fetch_add(&cancel->references, 1);
    return cancel;
}

void tl_cancel_unref(tl_cancel *cancel) {
    if (cancel && atomic_fetch_sub(&cancel->references, 1) == 1) free(cancel);
}

void tl_cancel_set(tl_cancel *cancel, bool cancelled) {
    if (cancel) atomic_store(&cancel->cancelled, cancelled);
}

bool tl_cancelled(const tl_cancel *cancel) {
    return cancel && atomic_load(&cancel->cancelled);
}
