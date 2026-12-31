// Just enough Arduino for ui.h and model.h to compile on a PC.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <algorithm>
using std::min; using std::max;
typedef void* QueueHandle_t;
extern uint32_t simNow;
static inline uint32_t millis() { return simNow; }
#define constrain(v, a, b) ((v) < (a) ? (a) : (v) > (b) ? (b) : (v))
#ifndef __APPLE__
#if !defined(__GLIBC__) || (__GLIBC__ == 2 && __GLIBC_MINOR__ < 38)
static inline size_t strlcpy(char* d, const char* s, size_t n) { if (n) { strncpy(d, s, n - 1); d[n - 1] = 0; } return strlen(s); }
#endif
#endif
