/**
 * @file        ow_version.h
 * @brief       The version of ow, written by libNIMA from libnima.yml.
 *
 * Change version: in libnima.yml, not this file. libNIMA writes it again on every
 * install, and its editor whenever it saves libnima.yml.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef OW_VERSION_H
#define OW_VERSION_H

#define OW_VERSION_MAJOR      2
#define OW_VERSION_MINOR      0
#define OW_VERSION_PATCH      0

/** The version as one number, for #if OW_VERSION >= OW_VERSION_OF(1, 2, 0). */
#define OW_VERSION_OF(major, minor, patch)  ((major) * 65536UL + (minor) * 256UL + (patch))
#define OW_VERSION            OW_VERSION_OF(OW_VERSION_MAJOR, OW_VERSION_MINOR, OW_VERSION_PATCH)

/** The version as text, such as "1.2.0", made from the three numbers. */
#define OW_VERSION_STRING     OW_VERSION_TEXT(OW_VERSION_MAJOR) "." \
                              OW_VERSION_TEXT(OW_VERSION_MINOR) "." \
                              OW_VERSION_TEXT(OW_VERSION_PATCH)
#define OW_VERSION_TEXT(x)    OW_VERSION_TEXT_(x)
#define OW_VERSION_TEXT_(x)   #x

#endif /* OW_VERSION_H */
