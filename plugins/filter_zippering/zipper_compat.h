#pragma once

#ifdef _MSC_VER
#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#ifndef PATH_MAX
#define PATH_MAX 260
#endif
#define strdup _strdup

double drand48(void);
void srand48(long seed);
#endif
