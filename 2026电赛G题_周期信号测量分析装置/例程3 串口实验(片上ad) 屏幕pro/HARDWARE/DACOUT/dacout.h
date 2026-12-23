#ifndef __DACOUT_H
#define __DACOUT_H
#include "sys.h"

void DACOUT_Init(void);
void DACOUT_OutputWave(const u16 *buf, u16 len);
void DACOUT_Stop(void);

#endif
