#ifndef TL_VERSION_H
#define TL_VERSION_H

/* The build passes the contents of the VERSION file as TERLG_VERSION. */
#ifndef TERLG_VERSION
#error "TERLG_VERSION must be defined by the build system"
#endif

#define TL_APP_NAME "terlg"

#endif
