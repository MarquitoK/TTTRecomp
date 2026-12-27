#pragma once
/* TTTRecomp code mods: what main.o can use besides the game's own functions */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef signed char s8;
typedef signed short s16;
typedef signed int s32;

#define U8(a) (*(volatile u8 *)(a))
#define U16(a) (*(volatile u16 *)(a))
#define U32(a) (*(volatile u32 *)(a))
#define S32(a) (*(volatile s32 *)(a))
#define F32(a) (*(volatile float *)(a))

/* fighter offsets */
#define F_INDEX 0x0
#define F_TEAM 0x4
#define F_ACTIVE 0xC
#define F_ACTION 0x984
#define F_CPU 0x1690
#define F_LIFE 0x1A34
#define F_LIFE_MAX 0x1A38
#define F_KI 0x1A40
#define F_KI_MAX 0x1A44

void code_log(const char *text);
void code_logf(const char *fmt, ...); /* %d %i %u %x %X %c %s, up to 7 values, no floats */
void *code_alloc(u32 size);           /* zeroed, up to 8 MB per mod; 0 if there is no memory */
u32 code_fighter(u32 i);              /* fighter 0..3 in battle, or 0 */
u32 code_mode(void);
u32 code_fps(void);                   /* 30 or 60 */

void *memcpy(void *d, const void *s, u32 n);
void *memmove(void *d, const void *s, u32 n);
void *memset(void *d, int v, u32 n);
int memcmp(const void *a, const void *b, u32 n);
u32 strlen(const char *s);
int strcmp(const char *a, const char *b);
char *strcpy(char *d, const char *s);

float sinf(float x);
float cosf(float x);
float tanf(float x);
float asinf(float x);
float acosf(float x);
float atan2f(float y, float x);
float sqrtf(float x);
float fabsf(float x);
float powf(float x, float y);
float fmodf(float x, float y);
float floorf(float x);
float ceilf(float x);
