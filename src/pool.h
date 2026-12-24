#ifndef GWPORT_POOL_H
#define GWPORT_POOL_H
#define POOL_MAX 16
void pool_for(int items, void (*fn)(void *ctx, int item, int thread), void *ctx);
void pool_install(void);
#endif
