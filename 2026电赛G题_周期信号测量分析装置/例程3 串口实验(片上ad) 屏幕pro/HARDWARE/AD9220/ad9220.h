#ifndef __AD9220_H
#define __AD9220_H
#include "sys.h"

#define AD9220_CLK   PBout(0)

/* F407 推荐接线：
 * CLK -> PB0
 * D0  -> PE5
 * D1  -> PE6
 * D2  -> PE7
 * D3  -> PE8
 * D4  -> PE9
 * D5  -> PE10
 * D6  -> PE11
 * D7  -> PE12
 * D8  -> PE13
 * D9  -> PE14
 * D10 -> PE15
 * D11 -> PE2
 */
#define AD9220_SAMPLE_LEN   4096
extern u16 ad9220_buf[AD9220_SAMPLE_LEN];

void  AD9220_Init(void);
u16   AD9220_ReadData(void);
void  AD9220_SampleEngineInit(void);
void  AD9220_CaptureBlock(u16 *buf, u16 n);

#endif
