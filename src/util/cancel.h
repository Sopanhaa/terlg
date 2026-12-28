#ifndef TL_UTIL_CANCEL_H
#define TL_UTIL_CANCEL_H

#include <stdbool.h>

/*
 * A thread-safe, reference-counted cancellation flag. Every holder releases its
 * own reference with tl_cancel_unref(). NULL means "cannot be cancelled".
 */
typedef struct tl_cancel tl_cancel;

tl_cancel *tl_cancel_new(void);
tl_cancel *tl_cancel_ref(tl_cancel *cancel);
void tl_cancel_unref(tl_cancel *cancel);
void tl_cancel_set(tl_cancel *cancel, bool cancelled);
bool tl_cancelled(const tl_cancel *cancel);

#endif
