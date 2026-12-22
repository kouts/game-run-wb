#ifndef NATIVE_PREVIEW_SIZE_H
#define NATIVE_PREVIEW_SIZE_H

/* Cap each axis at 40% of the client area, leaving room for the list and metadata. */
static inline int nativePreviewExtent(int inner, int available)
{
	int limit = inner * 2 / 5;
	if (available < limit)
		limit = available;
	return limit > 0 ? limit : 1;
}

#endif
