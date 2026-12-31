/*
 * sweet-linear.dylib: only linear.h, for programs that write such pictures and have no Metal device (the device tree lists them:
 * Messages and its helper keep the previews of pictures so).
 */
#include <stdio.h>
#include "linear.h"

__attribute__((constructor)) static void
sweet_linear(void)
{
	const int r = linear_pictures();
	if (r != 0) {
		fprintf(stderr, "sweet-linear: not done, %d\n", r);
	}
}
