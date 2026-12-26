/* Instrumentacao de desempenho do X5 nativo (bench build apenas).
 *
 * Usa os timers de hardware do NDS/DSi em vez de tickGetCount()/IRQ:
 *   TM0: prescaler 64 (523.437,5 Hz, 1 tick = 64 ciclos @ 33.513982 MHz)
 *   TM2+TM3: cascata, prescaler 1 (33.513982 MHz, 1 tick = 1 ciclo)
 * O jogo roda com IRQ/FIQ mascaradas; os timers contam de forma autonoma.
 */
#ifndef X5_BENCH_H
#define X5_BENCH_H

#include <stdint.h>

/* Frames pulados (sem DrawOTag/PutDrawEnv/present) apenas para acelerar o
 * boot/titulo/cutscene; a partir de SKIP_UNTIL o caminho e 100% real
 * (rasterizador + espera de VBlank + flush + DMA). */
#define X5_BENCH_SKIP_UNTIL    6400u
#define X5_BENCH_MEASURE_FROM  6601u
#define X5_BENCH_REPORT_EVERY  30u

#define X5B_TM0L (*(volatile uint16_t *)0x04000100u)
#define X5B_TM0H (*(volatile uint16_t *)0x04000102u)
#define X5B_TM2L (*(volatile uint16_t *)0x04000108u)
#define X5B_TM2H (*(volatile uint16_t *)0x0400010Au)
#define X5B_TM3L (*(volatile uint16_t *)0x0400010Cu)
#define X5B_TM3H (*(volatile uint16_t *)0x0400010Eu)

#define X5B_CLK_HZ 33513982ULL

/* Leitura de 32 bits da cascata TM2(low)+TM3(high): le o low primeiro para
 * latches o high (GBATEK). */
/* Leitura de 32 bits da cascata TM2(low)+TM3(high). O melonDS nao emula o
 * latch do GBATEK: TimerGetCounter() le o contador corrente sem latch. Para
 * evitar glitches de +/-65536 quando o low estoura entre as leituras, le-se
 * low, high, low de novo e re-le-se high se o low andou para tras. */
static inline uint32_t x5_bench_now(void) {
    uint32_t lo1 = X5B_TM2L;
    uint32_t hi = X5B_TM3L;
    uint32_t lo2 = X5B_TM2L;
    if (lo2 < lo1) hi = X5B_TM3L;
    return (hi << 16) | lo2;
}

/* Timer lento (TM0, prescaler 64): 1 tick = 64 ciclos. Leitura unica de
 * 16 bits, imune a qualquer latch de cascata. */
static inline uint32_t x5_bench_slow(void) {
    return (uint16_t)X5B_TM0L;
}

/* Acumuladores por frame (reiniciados em x5_bench_frame_enter). */
extern uint32_t x5_gb_drawotag_ticks;
extern uint32_t x5_gb_drawotag_calls;
extern uint32_t x5_gb_drawotag_max;
extern uint32_t x5_gb_env_ticks;
extern uint32_t x5_gb_env_clear_ticks;
extern uint32_t x5_gb_env_calls;
extern uint32_t x5_gb_dispenv_ticks;
extern uint32_t x5_gb_clearimage_ticks;
extern uint32_t x5_gb_loadimage_ticks;
extern uint32_t x5_gb_moveimage_ticks;
extern uint32_t x5_gb_storeimage_ticks;
extern uint32_t x5_gb_clearotag_ticks;
extern uint32_t x5_gb_gpuother_ticks;
extern uint32_t x5_gb_nodes;
extern uint32_t x5_gb_op_ticks[256];
extern uint32_t x5_gb_op_count[256];

static inline void x5_bench_add_node(uint8_t opcode, uint32_t ticks) {
    x5_gb_op_ticks[opcode] += ticks;
    x5_gb_op_count[opcode] += 1u;
    x5_gb_nodes += 1u;
}

/* Boot / ambiente. */
void x5_bench_early_init(void);
void x5_bench_print_env(void);
void x5_bench_boot_add(int idx, uint32_t ticks);
void x5_bench_boot_report(void);

/* Contabilidade de frames (chamadas de x5_frame.c / x5_gpu.c). */
void x5_bench_count_vsync(int32_t mode);
void x5_bench_frame_enter(int32_t mode);
void x5_bench_frame_exit(void);
int  x5_bench_skip_draw(void);
int  x5_bench_skip_present(uint32_t frame);

/* Present (x5_gpu_present / x5_ds_video.c). */
void x5_bench_pres_enter(void);
void x5_bench_pres_exit(void);
void x5_bench_pres_add(int part, uint32_t ticks); /* 0=cvt 1=wait 2=flush 3=dma */

/* Servicos GPU fora do DrawOTag (chamados de x5_gpu.c). */
void x5_bench_add_drawotag(uint32_t ticks);
void x5_bench_add_env(uint32_t ticks);
void x5_bench_add_env_clear(uint32_t ticks);
void x5_bench_add_dispenv(uint32_t ticks);
void x5_bench_add_clearimage(uint32_t ticks);
void x5_bench_add_loadimage(uint32_t ticks);
void x5_bench_add_moveimage(uint32_t ticks);
void x5_bench_add_storeimage(uint32_t ticks);
void x5_bench_add_clearotag(uint32_t ticks);
void x5_bench_add_gpuother(uint32_t ticks);

/* CD / preload de overlays (x5_main.c). */
void x5_bench_add_cdread(uint32_t ticks, uint32_t bytes);
void x5_bench_add_preload(uint32_t ticks, uint32_t bytes);

#endif /* X5_BENCH_H */
