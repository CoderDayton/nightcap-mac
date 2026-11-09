// Copyright 2026 CoderDayton and Nightcap contributors
// SPDX-License-Identifier: Apache-2.0

// Darwin's <nl_types.h> (message catalogs), which Apple's Libc drop omits.

#ifndef _NIGHTCAP_NL_TYPES_H
#define _NIGHTCAP_NL_TYPES_H

#include <sys/cdefs.h>

#define NL_SETD 1
#define NL_CAT_LOCALE 1

__BEGIN_DECLS

// Opaque to callers; Darwin's points to a two-field struct.
typedef void* nl_catd;

typedef int nl_item;

nl_catd catopen(const char*, int);
char* catgets(nl_catd, int, int, const char*);
int catclose(nl_catd);

__END_DECLS

#endif
