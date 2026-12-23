#include "ad9220.h"
#include "stm32f4xx_gpio.h"
#include "stm32f4xx_rcc.h"
#include "stm32f4xx_tim.h"
#include "stm32f4xx_dma.h"

u16 ad9220_buf[AD9220_SAMPLE_LEN];

static u16 pack_gpioe_idr(u16 idr)
{
    u16 d;
    d  = (u16)((idr >> 5) & 0x07FF);          /* PE5..PE15 -> D0..D10 */
    d |= (u16)(((idr >> 2) & 0x0001) << 11);  /* PE2 -> D11 */
    return d;
}

void AD9220_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB | RCC_AHB1Periph_GPIOE, ENABLE);

    gpio.GPIO_Pin   = GPIO_Pin_0;
    gpio.GPIO_Mode  = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd  = GPIO_PuPd_NOPULL;
    gpio.GPIO_Speed = GPIO_Speed_100MHz;
    GPIO_Init(GPIOB, &gpio);
    GPIO_PinAFConfig(GPIOB, GPIO_PinSource0, GPIO_AF_TIM3);

    gpio.GPIO_Pin   = GPIO_Pin_2 | GPIO_Pin_5 | GPIO_Pin_6 | GPIO_Pin_7 |
                      GPIO_Pin_8 | GPIO_Pin_9 | GPIO_Pin_10 | GPIO_Pin_11 |
                      GPIO_Pin_12 | GPIO_Pin_13 | GPIO_Pin_14 | GPIO_Pin_15;
    gpio.GPIO_Mode  = GPIO_Mode_IN;
    gpio.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_Init(GPIOE, &gpio);
}

u16 AD9220_ReadData(void)
{
    return pack_gpioe_idr((u16)GPIOE->IDR);
}

void AD9220_SampleEngineInit(void)
{
    TIM_TimeBaseInitTypeDef tim;
    TIM_OCInitTypeDef oc;
    DMA_InitTypeDef dma;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA1, ENABLE);

    TIM_TimeBaseStructInit(&tim);
    tim.TIM_Prescaler     = 0;
    tim.TIM_Period        = 52 - 1;           /* 84MHz / 52 = 1.615384MHz */
    tim.TIM_ClockDivision = TIM_CKD_DIV1;
    tim.TIM_CounterMode   = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM3, &tim);

    TIM_OCStructInit(&oc);
    oc.TIM_OCMode      = TIM_OCMode_PWM2;
    oc.TIM_OutputState = TIM_OutputState_Enable;
    oc.TIM_Pulse       = 26;
    oc.TIM_OCPolarity  = TIM_OCPolarity_High;
    TIM_OC3Init(TIM3, &oc);
    TIM_OC3PreloadConfig(TIM3, TIM_OCPreload_Enable);

    /* 关键: STM32F407 上 TIM3_UP 对应 DMA1 Stream7 Channel5,
     * 不是 Stream2(那是 TIM3_CH1)。之前用 Stream2 导致 update 请求
     * 从不触发 DMA, 采样卡死。 */
    DMA_DeInit(DMA1_Stream7);
    while (DMA_GetCmdStatus(DMA1_Stream7) != DISABLE) {}
    DMA_StructInit(&dma);
    dma.DMA_Channel            = DMA_Channel_5;
    dma.DMA_PeripheralBaseAddr = (u32)&GPIOE->IDR;
    dma.DMA_Memory0BaseAddr    = (u32)ad9220_buf;
    dma.DMA_DIR                = DMA_DIR_PeripheralToMemory;
    dma.DMA_BufferSize         = AD9220_SAMPLE_LEN;
    dma.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
    dma.DMA_MemoryInc          = DMA_MemoryInc_Enable;
    dma.DMA_PeripheralDataSize = DMA_PeripheralDataSize_HalfWord;
    dma.DMA_MemoryDataSize     = DMA_MemoryDataSize_HalfWord;
    dma.DMA_Mode               = DMA_Mode_Normal;
    dma.DMA_Priority           = DMA_Priority_High;
    dma.DMA_FIFOMode           = DMA_FIFOMode_Disable;
    dma.DMA_FIFOThreshold      = DMA_FIFOThreshold_Full;
    dma.DMA_MemoryBurst        = DMA_MemoryBurst_Single;
    dma.DMA_PeripheralBurst    = DMA_PeripheralBurst_Single;
    DMA_Init(DMA1_Stream7, &dma);

    TIM_DMACmd(TIM3, TIM_DMA_Update, ENABLE);
    TIM_Cmd(TIM3, ENABLE);
}

void AD9220_CaptureBlock(u16 *buf, u16 n)
{
    u32 guard;
    if (n > AD9220_SAMPLE_LEN) n = AD9220_SAMPLE_LEN;

    DMA_Cmd(DMA1_Stream7, DISABLE);
    guard = 0;
    while (DMA_GetCmdStatus(DMA1_Stream7) != DISABLE)
    {
        if (++guard > 1000000) break;   /* 超时保护, 防止挂死 */
    }
    DMA_ClearFlag(DMA1_Stream7, DMA_FLAG_TCIF7 | DMA_FLAG_TEIF7 | DMA_FLAG_DMEIF7 | DMA_FLAG_FEIF7 | DMA_FLAG_HTIF7);
    DMA1_Stream7->M0AR = (u32)buf;
    DMA_SetCurrDataCounter(DMA1_Stream7, n);
    DMA_Cmd(DMA1_Stream7, ENABLE);

    guard = 0;
    while (DMA_GetFlagStatus(DMA1_Stream7, DMA_FLAG_TCIF7) == RESET)
    {
        if (++guard > 5000000) break;   /* 超时保护, DMA 异常也不挂死主循环 */
    }

    DMA_Cmd(DMA1_Stream7, DISABLE);
    guard = 0;
    while (DMA_GetCmdStatus(DMA1_Stream7) != DISABLE)
    {
        if (++guard > 1000000) break;
    }
    DMA_ClearFlag(DMA1_Stream7, DMA_FLAG_TCIF7 | DMA_FLAG_TEIF7 | DMA_FLAG_DMEIF7 | DMA_FLAG_FEIF7 | DMA_FLAG_HTIF7);
}
