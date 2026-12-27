#ifndef PIXELED_PALETTES_H
#define PIXELED_PALETTES_H

#include "pixeled.h"

extern const pix_palette_t PIXELED_PALETTES[];
extern const uint8_t PIXELED_PALETTE_COUNT;

const pix_palette_t *pix_get_palette(uint8_t idx);

#endif /* PIXELED_PALETTES_H */
