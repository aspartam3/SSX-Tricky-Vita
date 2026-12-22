#pragma once
#include <stdint.h>
#define RING_NONE 0x7fffffff
extern volatile uint32_t ot_ring_w;                 /* where the game's last finished refill ended, in samples of the loop */
int ot_ring_fresh(void);                            /* fresh samples in front of the play position, the least of all speaker voices; below 0: already playing old sound; RING_NONE: no such voice plays */
void ot_ring_ready(void);                           /* a refill has ended */
