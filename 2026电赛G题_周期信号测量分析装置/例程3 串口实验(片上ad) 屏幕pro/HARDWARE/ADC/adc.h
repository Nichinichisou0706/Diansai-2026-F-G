#ifndef __ADC_H
#define __ADC_H
#include "sys.h"

#define INTADC_SAMPLE_LEN 4096
#define INTADC_FS_HZ     1400000.0f
#define INTADC_CHANNEL   ADC_Channel_5

/* 片内 ADC 兜底输入脚: PA5 / ADC1_IN5。
 * 输入必须限制在 0~3.3V, 交流信号需先偏置到约 1.65V。 */
extern u16 intadc_buf[INTADC_SAMPLE_LEN];

void INTADC_Init(void);
void INTADC_SampleEngineInit(void);
void INTADC_CaptureBlock(u16 *buf, u16 n);

void Adc_Init(void);
u16  Get_Adc(u8 ch);
u16  Get_Adc_Average(u8 ch, u8 times);

#endif
