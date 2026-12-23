#include "sys.h"
#include "delay.h"
#include "usart.h"
#include "led.h"
#include "key.h"
#include "adc.h"
#include "iqdemod.h"
#include "dacout.h"
#include "g2_ui.h"

static void dac_show(const g2_result_t *res, g2_display_mode_t mode)
{
    if (!res->valid)
    {
        DACOUT_Stop();
        return;
    }
    if (mode == G2_MODE_ONE_CYCLE)
        DACOUT_OutputWave(res->wave_one, res->wave_one_len);
    else
        DACOUT_OutputWave(res->wave_three, res->wave_three_len);
}

int main(void)
{
    g2_result_t res;
    g2_display_mode_t mode = G2_MODE_ONE_CYCLE;
    u8 key;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    delay_init(168);
    uart_init(115200);
    G2_UI_Init();
    LED_Init();
    KEY_Init();
    INTADC_Init();
    INTADC_SampleEngineInit();
    DACOUT_Init();

    G2_UI_SendReady();
    LED0 = 1;

    while (1)
    {
        LED0 = 0;
        INTADC_CaptureBlock(intadc_buf, INTADC_SAMPLE_LEN);
        G2_AnalyzeAdcCodes(intadc_buf, INTADC_SAMPLE_LEN, &res);
        dac_show(&res, mode);

        G2_UI_SendFrame(&res, mode);
        LED0 = 1;

        /* 用"持续扫描"的等待窗口代替死等 delay:
         * 每 10ms 扫一次按键, 按 WK_UP 立即切模式并结束本轮等待。
         * 否则串口发送 + delay 占满时间, KEY_Scan 一轮只扫一次极易漏检。 */
        {
            u16 wait;
            for (wait = 0; wait < 300; wait += 10)
            {
                key = KEY_Scan(0);
                if (key == WKUP_PRES)
                {
                    mode = (mode == G2_MODE_ONE_CYCLE) ? G2_MODE_THREE_CYCLE : G2_MODE_ONE_CYCLE;
                    G2_UI_SendMode(mode);
                    break;
                }
                delay_ms(10);
            }
        }
    }
}
