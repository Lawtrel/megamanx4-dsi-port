/* addr.h — named absolute addresses (scratchpad 0x1F800000..). One `D_<ADDR>` per address; raw
 * constant-address casts live only here (readability scan exempts this file). An address read
 * through several pointee types is a union of views, member = lowercased pointee type. */
#ifndef ADDR_H
#define ADDR_H

#include "types.h"

/* Native ARM9 memory instead of PS1 absolute addresses. */
extern u8 x5_scratchpad[0x400];
extern u8 x5_highram[0x10000];
extern u8 x5_lowram[0x10000];


typedef union {
    u8* bytes;
    s8* s8s;
    Scr4C* scr4c;
    Scr80* scr80;
    Scr82* scr82;
    Scr85* scr85;
    Scr84* scr84;
    Scr01A8* scr01a8;
    Scr0418* scr0418;
    Scr092C* scr092c;
    Scr0B1C* scr0b1c;
    Scr780* scr780;
    Scr1090* scr1090;
    Scr10C8* scr10c8;
    Scr1344* scr1344;
    Scr3594* scr3594;
    Scr36AC* scr36ac;
    Ctx0F18* ctx0f18;
    Ctx1040* ctx1040;
    Obj0470* obj0470;
    Scr5308* scr5308;
    Scr1334* scr1334;
    Scr24D4* scr24d4;
    Scr2074* scr2074;
    Scr* scr;
    Scr09F4* scr09f4;
    Ctx800EFCD8* ctx800efcd8;
} D_1F80004C_t;

typedef union {
    u32* u32s;
    s32* s32s;
} D_1F800020_t;

typedef union {
    u8* bytes;
    s32* s32s;
} D_1F80001C_t;

#define D_1F800000 (*(s32*)(x5_scratchpad + 0x0))
#define D_1F800004 (*(u8**)(x5_scratchpad + 0x4))
#define D_1F800008 (*(u8**)(x5_scratchpad + 0x8))
#define D_1F80000C (*(u8**)(x5_scratchpad + 0xC))
#define D_1F800014 (*(u8**)(x5_scratchpad + 0x14))
#define D_1F80001C (*(D_1F80001C_t*)(x5_scratchpad + 0x1C))
#define D_1F800020 (*(D_1F800020_t*)(x5_scratchpad + 0x20))
#define D_1F800024 (*(u8**)(x5_scratchpad + 0x24))
#define D_1F800028 (*(u8**)(x5_scratchpad + 0x28))
#define D_1F800030 (*(u8**)(x5_scratchpad + 0x30))
#define D_1F800038 (*(void**)(x5_scratchpad + 0x38))
#define D_1F800044 (*(void**)(x5_scratchpad + 0x44))
#define D_1F800048 (*(u8**)(x5_scratchpad + 0x48))
#define D_1F80004C (*(D_1F80004C_t*)(x5_scratchpad + 0x4C))
#define D_1F800050 (*(u8**)(x5_scratchpad + 0x50))
#define D_1F800054 (*(s8**)(x5_scratchpad + 0x54))
#define D_1F80005C (*(s8**)(x5_scratchpad + 0x5C))
#define D_1F800060 (*(u8**)(x5_scratchpad + 0x60))
#define D_1F800064 (*(s8**)(x5_scratchpad + 0x64))
#define D_1F800068 (*(s8**)(x5_scratchpad + 0x68))
#define D_1F800080 (*(void (***)(u8*))(x5_scratchpad + 0x80))
#define D_1F800084 (*(void (***)(u8*))(x5_scratchpad + 0x84))
#define D_1F800088 (*(void (***)(s8*))(x5_scratchpad + 0x88))
#define D_1F80008C (*(void (***)())(x5_scratchpad + 0x8C))
#define D_1F800090 (*(void (***)(s8*))(x5_scratchpad + 0x90))
#define D_1F800094 (*(void (***)(u8*))(x5_scratchpad + 0x94))
#define D_1F800098 (*(void (***)())(x5_scratchpad + 0x98))
#define D_1F80009C (*(u8**)(x5_scratchpad + 0x9C))
#define D_1F800100 (*(u8**)(x5_scratchpad + 0x100))
#define D_1F800104 (*(u8**)(x5_scratchpad + 0x104))
#define D_1F800108 (*(u8**)(x5_scratchpad + 0x108))
#define D_1F80011C (*(s32*)(x5_scratchpad + 0x11C))
#define D_1F800124 (*(s32*)(x5_scratchpad + 0x124))
#define D_801F3000 ((u8*)(x5_highram + 0x3000))
#define D_801F6000 (*(s32*)(x5_highram + 0x6000))
#define D_801F6384 ((u16*)(x5_highram + 0x6384))
#define D_801F3004 (*(s32*)(x5_highram + 0x3004))
#define D_801F300C (*(s32*)(x5_highram + 0x300C))
#define D_801F3018 (*(s32*)(x5_highram + 0x3018))
#define D_801F8100 ((u8*)(x5_highram + 0x8100))
#define g_cur_task_slot (*(u8**)(x5_highram + 0x8300))

#endif
