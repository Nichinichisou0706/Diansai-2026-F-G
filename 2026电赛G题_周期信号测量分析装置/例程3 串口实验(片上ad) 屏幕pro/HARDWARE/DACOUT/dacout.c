#include "dacout.h"
#include "stm32f4xx_rcc.h"
#include "stm32f4xx_gpio.h"
#include "stm32f4xx_dac.h"
#include "stm32f4xx_tim.h"
#include "stm32f4xx_dma.h"

#define SAMPLE_RATE 200000UL
#define BUF_MAX     1024

static u16 dac_buf[BUF_MAX];

static void hw_stop(void)
{
    TIM_Cmd(TIM6, DISABLE);
    DMA_Cmd(DMA1_Stream5, DISABLE);
    while (DMA_GetCmdStatus(DMA1_Stream5) != DISABLE) {}
}

void DACOUT_Init(void)
{
    GPIO_InitTypeDef gpio;
    DAC_InitTypeDef dac;
    TIM_TimeBaseInitTypeDef tim;
    DMA_InitTypeDef dma;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA | RCC_AHB1Periph_DMA1, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_DAC | RCC_APB1Periph_TIM6, ENABLE);

    gpio.GPIO_Pin = GPIO_Pin_4;
    gpio.GPIO_Mode = GPIO_Mode_AN;
    gpio.GPIO_PuPd = GPIO_PuPd_NOPULL;
    GPIO_Init(GPIOA, &gpio);

    DAC_StructInit(&dac);
    dac.DAC_Trigger = DAC_Trigger_T6_TRGO;
    dac.DAC_OutputBuffer = DAC_OutputBuffer_Enable;
    DAC_Init(DAC_Channel_1, &dac);
    DAC_Cmd(DAC_Channel_1, ENABLE);
    DAC_DMACmd(DAC_Channel_1, ENABLE);
    DAC_SetChannel1Data(DAC_Align_12b_R, 2048);

    TIM_TimeBaseStructInit(&tim);
    tim.TIM_Prescaler = 0;
    tim.TIM_Period = (84000000UL / SAMPLE_RATE) - 1;
    tim.TIM_CounterMode = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM6, &tim);
    TIM_SelectOutputTrigger(TIM6, TIM_TRGOSource_Update);

    DMA_DeInit(DMA1_Stream5);
    while (DMA_GetCmdStatus(DMA1_Stream5) != DISABLE) {}
    DMA_StructInit(&dma);
    dma.DMA_Channel = DMA_Channel_7;
    dma.DMA_PeripheralBaseAddr = (u32)&DAC->DHR12R1;
    dma.DMA_Memory0BaseAddr = (u32)dac_buf;
    dma.DMA_DIR = DMA_DIR_MemoryToPeripheral;
    dma.DMA_BufferSize = 0;
    dma.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    dma.DMA_MemoryInc = DMA_MemoryInc_Enable;
    dma.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord;
    dma.DMA_MemoryDataSize = DMA_MemoryDataSize_HalfWord;
    dma.DMA_Mode = DMA_Mode_Circular;
    dma.DMA_Priority = DMA_Priority_High;
    dma.DMA_FIFOMode = DMA_FIFOMode_Disable;
    dma.DMA_FIFOThreshold = DMA_FIFOThreshold_Full;
    dma.DMA_MemoryBurst = DMA_MemoryBurst_Single;
    dma.DMA_PeripheralBurst = DMA_PeripheralBurst_Single;
    DMA_Init(DMA1_Stream5, &dma);
}

void DACOUT_OutputWave(const u16 *buf, u16 len)
{
    u16 i;
    if (buf == 0 || len == 0)
    {
        DACOUT_Stop();
        return;
    }
    if (len > BUF_MAX) len = BUF_MAX;
    for (i = 0; i < len; i++) dac_buf[i] = buf[i];

    hw_stop();
    DMA_SetCurrDataCounter(DMA1_Stream5, len);
    DMA_Cmd(DMA1_Stream5, ENABLE);
    TIM_SetCounter(TIM6, 0);
    TIM_Cmd(TIM6, ENABLE);
}

void DACOUT_Stop(void)
{
    hw_stop();
    DAC_SetChannel1Data(DAC_Align_12b_R, 0);
}
