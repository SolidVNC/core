// SPDX-License-Identifier: AGPL-3.0-only OR LicenseRef-SolidVNC-Commercial
//
// Functions that FreeRDP uses, and that msvcrt.dll of Windows XP does not
// have. The build puts this file before each source file.
#pragma once
#ifndef RC_INVOKED
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

/**
 * Get the next part of a text. The function changes the text.
 * @param text       The text, or null to continue.
 * @param separators The characters between the parts.
 * @param next       Keeps the position between the calls.
 * @return The part, or null at the end.
 */
static __inline char* solidvnc_strtok_s(char* text, const char* separators, char** next)
{
    if (text == 0) text = *next;
    if (text == 0) return 0;
    text += strspn(text, separators);
    if (*text == 0) {
        *next = 0;
        return 0;
    }
    *next = text + strcspn(text, separators);
    if (**next != 0)
        *(*next)++ = 0;
    else
        *next = 0;
    return text;
}

/**
 * Write a number as text.
 * @param value  The number.
 * @param text   The destination.
 * @param size   The size of the destination in bytes.
 * @param radix  The base of the number system, for example 10.
 * @return 0, or an error number if the text does not fit.
 */
static __inline int solidvnc_itoa_s(int value, char* text, size_t size, int radix)
{
    char digits[34];
    _itoa(value, digits, radix);
    if (strlen(digits) >= size) return 34; /* ERANGE */
    strcpy(text, digits);
    return 0;
}

/**
 * Write formatted wide text.
 * @param text    The destination.
 * @param size    The size of the destination in characters.
 * @param format  The format, and then its values.
 * @return The number of characters, or -1 if the text does not fit.
 */
static __inline int solidvnc_swprintf_s(wchar_t* text, size_t size, const wchar_t* format, ...)
{
    int length;
    va_list values;
    if (size == 0) return -1;
    va_start(values, format);
    length = _vsnwprintf(text, size, format, values);
    va_end(values);
    if (length >= 0 && (size_t)length < size) return length;
    text[0] = 0;
    return -1;
}

/* FreeRDP reads only one character with this function. */
#define fscanf_s(file, format, value, size) fscanf(file, format, value)
#define swprintf_s solidvnc_swprintf_s
#define strtok_s solidvnc_strtok_s
#define _itoa_s solidvnc_itoa_s
#endif
