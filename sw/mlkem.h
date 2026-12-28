// Driver for the accelerator. Coefficients are uint16_t in [0, 3329).
#pragma once
#include <stdint.h>

#define REG(o)   (*(volatile uint32_t *)(0x40000000u + (o)))
#define CTRL     REG(0x00)
#define ADDR     REG(0x04)
#define DATA     REG(0x08)
#define SEED     REG(0x0C)
#define MSG      REG(0x10)
enum { OP_NTT, OP_INTT, OP_MAC, OP_DECODE };
enum { SLOT_S0, SLOT_S1, SLOT_U, SLOT_W0, SLOT_W1 };

static inline uint32_t hw_masked(void) { return CTRL >> 2 & 1; }
static inline void hw_wait(void) { while (CTRL & 1) ; }
static inline void hw_run(uint32_t op, uint32_t slot, uint32_t share, uint32_t first) {
    CTRL = op | slot << 4 | share << 8 | first << 9;
    hw_wait();
}
static inline void hw_load(uint32_t slot, const uint16_t *p) {
    ADDR = slot << 8;
    for (int i = 0; i < 256; i += 2) DATA = p[i] | (uint32_t)p[i + 1] << 16;
}
static inline void hw_seed(const uint32_t s[5]) {
    for (int i = 0; i < 5; i++) SEED = s[i];
    while (!(CTRL & 2)) ;
}
static inline void hw_message(uint32_t share, uint32_t m[8]) {
    for (uint32_t w = 0; w < 8; w++) { MSG = share << 3 | w; m[w] = MSG; }
}
