#include "g2_ui.h"
#include "usart.h"
#include "delay.h"
#include <stdio.h>
#include <stdarg.h>
#include <math.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

static u16 ui_frame_count = 0;

#if G2_UART_OUTPUT_MODE != G2_UART_MODE_DEBUG_CSV
static u8 wave_last_valid = 0;
static u8 spec_last_valid = 0;
#endif

#if G2_UART_OUTPUT_MODE == G2_UART_MODE_DEBUG_CSV
static const char *mode_text(g2_display_mode_t mode)
{
    return mode == G2_MODE_ONE_CYCLE ? "ONE" : "THREE";
}
#endif

/* 虚拟浮点数 vvs1=1 位小数, 发送值 = 实际值 x 10 */
static int to_vvs1(float v)
{
    float s = v * 10.0f;
    if (s < 0.0f) s = 0.0f;
    if (s > 2000000.0f) s = 2000000.0f;
    return (int)(s + 0.5f);
}

/* 按 G2_UI_AMP_MODE 把内部峰值幅度换成要显示的幅值 */
static float amp_for_show(float peak_mv)
{
#if G2_UI_AMP_MODE == 1
    return peak_mv * 2.0f;
#elif G2_UI_AMP_MODE == 2
    return peak_mv * 0.70710678f;
#else
    return peak_mv;
#endif
}

#if G2_UART_OUTPUT_MODE != G2_UART_MODE_DEBUG_CSV
/* 屏幕显示用相位。
 * phase_rad 是相对 ADC 采样块起点的绝对相位, 采样块起点每帧不同会造成波形横向漂。
 * 默认直接忽略它, 用固定显示相位; 如需保留谐波相对相位, 打开 G2_WAVE_USE_REL_PHASE。 */
static float wave_display_phase(const g2_result_t *res, u8 idx)
{
#if G2_WAVE_USE_REL_PHASE
    float phi1 = 0.0f;
    u8 have_fund = 0;
    u8 i;
    for (i = 0; i < res->component_count; i++)
    {
        if (res->components[i].harmonic_index == 1)
        {
            phi1 = res->components[i].phase_rad;
            have_fund = 1;
            break;
        }
    }
    if (have_fund)
        return res->components[idx].phase_rad -
               (float)res->components[idx].harmonic_index * phi1;
#endif
    (void)res;
    (void)idx;
    return 0.0f;
}

static float wave_mv_at_display(const g2_result_t *res, float t01, u8 cycles)
{
    float value = 0.0f;
    u8 k;
    for (k = 0; k < res->component_count; k++)
    {
        float h = (float)res->components[k].harmonic_index * (float)cycles;
        value += res->components[k].amp_peak_mv *
                 sinf(2.0f * M_PI * h * t01 + wave_display_phase(res, k));
    }
    return value;
}

/* ==================== 串口底层 ====================
 * 直接写 USART1 寄存器, 不经过 printf, 保证 0x00/0xFF 等二进制字节
 * 能原样发出(addt 透传要用)。
 */
/* 等 TXE(bit7) 而不是 TC(bit6): TXE 可在上一字节还在移位时就装入下一字节,
 * 连续发送效率约为 TC 的两倍。曲线一帧要发近千字节, 这个差别是有意义的。 */
static void ui_put(u8 ch)
{
    while ((USART1->SR & 0x80) == 0);
    USART1->DR = ch;
}

static void ui_puts(const char *s)
{
    while (*s) ui_put((u8)(*s++));
}

/* 一条完整屏幕指令: 指令体 + FF FF FF。
 * DRYRUN 下改成可读文本, 便于串口助手核对。 */
static void scr_cmd(const char *cmd)
{
#if G2_UART_OUTPUT_MODE == G2_UART_MODE_SCREEN_DRYRUN
    ui_puts("[SCR] ");
    ui_puts(cmd);
    ui_puts("\r\n");
#else
    ui_puts(cmd);
    ui_put(0xFF);
    ui_put(0xFF);
    ui_put(0xFF);
#endif
}

static void scr_cmdf(const char *fmt, ...)
{
    char buf[80];
    va_list args;
    va_start(args, fmt);
    vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    scr_cmd(buf);
}

static void screen_refresh_stop(void)
{
#if G2_SCREEN_HIDE_WAVE_UPDATE
    scr_cmd("ref_stop");
#endif
}

static void screen_refresh_start(void)
{
#if G2_SCREEN_HIDE_WAVE_UPDATE
    scr_cmd("ref_star");
#endif
}

/* ==================== 曲线点下发 ====================
 * 曲线控件值域 0~255, 且必须小于控件高度; 0 在控件底部。
 * addt 透传: 先发头指令, 等屏幕就绪, 再发裸字节, 最后发 0x01 收尾。
 * DRYRUN 下裸字节不可读, 所以退化成十进制列表打印。
 */
static void curve_clear(const char *obj)
{
    scr_cmdf("cle %s.id,255", obj);
}

#if G2_SCREEN_USE_ADDT
static void curve_send_chunk(const char *obj, const u8 *pts, u16 n)
{
    u16 i;
    if (n == 0) return;

#if G2_UART_OUTPUT_MODE == G2_UART_MODE_SCREEN_DRYRUN
    {
        char buf[16];
        ui_puts("[SCR] addt ");
        ui_puts(obj);
        ui_puts(".id,0,");
        sprintf(buf, "%d", n);
        ui_puts(buf);
        ui_puts(" ->");
        for (i = 0; i < n; i++)
        {
            sprintf(buf, " %d", pts[i]);
            ui_puts(buf);
        }
        ui_puts("\r\n");
    }
#else
    scr_cmdf("addt %s.id,0,%d", obj, n);
    delay_ms(G2_ADDT_WAIT_MS);
    for (i = 0; i < n; i++) ui_put(pts[i]);
    /* 收尾, 防止透传状态影响下一条指令 */
    ui_put(0x01);
    ui_put(0xFF);
    ui_put(0xFF);
    ui_put(0xFF);
    /* 必须等屏幕退出透传态。少了这一步, 下一条 addt 头指令会被当成透传数据吞掉,
     * 随后的裸数据字节又被当指令解析 -> 只画出前一个 chunk 的宽度, 并刷出一堆
     * "变量名无效"。这正是 480 点波形只占左起 6 格(=240px=旧 chunk 宽)的原因。 */
    delay_ms(G2_ADDT_POST_MS);
#endif
}
#else
static void curve_send_chunk(const char *obj, const u8 *pts, u16 n)
{
    u16 i;
    for (i = 0; i < n; i++)
        scr_cmdf("add %s.id,0,%d", obj, pts[i]);
}
#endif

/* ==================== s0 时域波形 ====================
 * 纵向: G2_WAVE_MV_PER_DIV mV/格 x G2_WAVE_DIV_V 格 = 满量程, 0mV 落在控件正中。
 * 横向: 一屏正好 1 个或 3 个完整周期, 由 cycles 决定。
 */
static u8 wave_pts[G2_WAVE_W];

/* 返回本帧实际使用的 mV/格, 供状态显示 */
static float wave_pick_mv_per_div(const g2_result_t *res)
{
#if G2_WAVE_AUTORANGE
    /* 让 Upp 占满约 4 格, 再按 1-2-5 序列向上取档 */
    static const float steps[] = {2.0f, 5.0f, 10.0f, 20.0f, 50.0f,
                                  100.0f, 200.0f, 500.0f, 1000.0f};
    float need = res->upp_mv / 4.0f;
    u8 i;
    for (i = 0; i < sizeof(steps) / sizeof(steps[0]); i++)
        if (steps[i] >= need) return steps[i];
    return steps[sizeof(steps) / sizeof(steps[0]) - 1];
#else
    (void)res;
    return G2_WAVE_MV_PER_DIV;
#endif
}

static u8 wave_mv_to_point(float mv, float mv_per_div)
{
    float full_mv = mv_per_div * (float)G2_WAVE_DIV_V;
    float px_per_mv = (float)G2_WAVE_H / full_mv;
    float mid = (float)G2_WAVE_H * 0.5f;
    float y = mid + mv * px_per_mv;
    if (y < 0.0f) y = 0.0f;
    if (y > (float)(G2_WAVE_H - 1)) y = (float)(G2_WAVE_H - 1);
    return (u8)(y + 0.5f);
}

static void build_wave_full_points(const g2_result_t *res,
                                   g2_display_mode_t mode,
                                   u8 *dst,
                                   u16 n)
{
    u8 cycles = (mode == G2_MODE_ONE_CYCLE) ? 1 : 3;
    float mv_per_div = wave_pick_mv_per_div(res);
    u16 i;

    for (i = 0; i < n; i++)
    {
        float t01 = (float)i / (float)n;
        float mv = wave_mv_at_display(res, t01, cycles);
        dst[i] = wave_mv_to_point(mv, mv_per_div);
    }
}

static void send_wave_full_hidden(const g2_result_t *res, g2_display_mode_t mode)
{
    u16 i;
    build_wave_full_points(res, mode, wave_pts, G2_WAVE_W);

    screen_refresh_stop();
    curve_clear(G2_OBJ_WAVE);
    for (i = 0; i < G2_WAVE_W; i += G2_ADDT_CHUNK)
    {
        u16 n = G2_WAVE_W - i;
        if (n > G2_ADDT_CHUNK) n = G2_ADDT_CHUNK;
        curve_send_chunk(G2_OBJ_WAVE, &wave_pts[i], n);
    }
    screen_refresh_start();
}

static void send_wave(const g2_result_t *res, g2_display_mode_t mode)
{
    send_wave_full_hidden(res, mode);
}

/* 无信号: 只在有效->无效时画一次居中零线, 不再每帧反复清屏。 */
static void send_wave_flat_once(void)
{
    u16 i;
    for (i = 0; i < G2_WAVE_W; i++) wave_pts[i] = (u8)(G2_WAVE_H / 2);
    screen_refresh_stop();
    curve_clear(G2_OBJ_WAVE);
    for (i = 0; i < G2_WAVE_W; i += G2_ADDT_CHUNK)
    {
        u16 n = G2_WAVE_W - i;
        if (n > G2_ADDT_CHUNK) n = G2_ADDT_CHUNK;
        curve_send_chunk(G2_OBJ_WAVE, &wave_pts[i], n);
    }
    screen_refresh_start();
}

/* ==================== s1 频域波形 ====================
 * 横轴: 0 ~ G2_SPEC_KHZ_PER_DIV x G2_SPEC_DIV_H (默认 0~600kHz) 线性映射到控件宽度。
 * 纵轴: 相对幅度, 满格 = 当前最强分量。题目对频谱只要求定性显示,
 *       定量幅值由 x7~x11 给出。
 * res->spectrum_bars 是 G2_SPECTRUM_BARS(64) 个 0~63 的柱, 覆盖
 * G2_FREQ_MIN_HZ~G2_FREQ_MAX_HZ, 这里重采样到屏幕横轴的 kHz 刻度上。
 */
static u8 spec_pts[G2_SPEC_W];

static void spec_refresh_stop(void)
{
#if G2_SCREEN_HIDE_SPEC_UPDATE
    scr_cmd("ref_stop");
#endif
}

static void spec_refresh_start(void)
{
#if G2_SCREEN_HIDE_SPEC_UPDATE
    scr_cmd("ref_star");
#endif
}

static void send_spectrum(const g2_result_t *res)
{
    const float f_min_khz = G2_FREQ_MIN_HZ / 1000.0f;
    const float f_max_khz = G2_FREQ_MAX_HZ / 1000.0f;
    const float axis_khz  = G2_SPEC_KHZ_PER_DIV * (float)G2_SPEC_DIV_H;
    u16 i;

    for (i = 0; i < G2_SPEC_W; i++)
    {
        /* 本像素对应的频率 */
        float khz = axis_khz * (float)i / (float)G2_SPEC_W;
        float v = 0.0f;
        if (khz >= f_min_khz && khz <= f_max_khz)
        {
            /* 落到 spectrum_bars 的哪一柱 */
            float pos = (khz - f_min_khz) / (f_max_khz - f_min_khz);
            u16 b = (u16)(pos * (float)G2_SPECTRUM_BARS);
            if (b >= G2_SPECTRUM_BARS) b = G2_SPECTRUM_BARS - 1;
            v = (float)res->spectrum_bars[b] / 63.0f;   /* 归一到 0~1 */
        }
        {
            float y = v * (float)(G2_SPEC_H - 1);
            if (y < 0.0f) y = 0.0f;
            if (y > (float)(G2_SPEC_H - 1)) y = (float)(G2_SPEC_H - 1);
            /* s1 实测显示方向与 addt 输入顺序相反: 不反向会把 150kHz 显到 450kHz。
             * 这里把发送数组反过来, 让屏幕左到右仍对应 0~600kHz。 */
            spec_pts[G2_SPEC_W - 1 - i] = (u8)(y + 0.5f);
        }
    }

    spec_refresh_stop();
    curve_clear(G2_OBJ_SPEC);
    for (i = 0; i < G2_SPEC_W; i += G2_ADDT_CHUNK)
    {
        u16 n = G2_SPEC_W - i;
        if (n > G2_ADDT_CHUNK) n = G2_ADDT_CHUNK;
        curve_send_chunk(G2_OBJ_SPEC, &spec_pts[i], n);
    }
    spec_refresh_start();
}

static void send_spectrum_zero(void)
{
    u16 i;
    for (i = 0; i < G2_SPEC_W; i++) spec_pts[i] = 0;
    spec_refresh_stop();
    curve_clear(G2_OBJ_SPEC);
    for (i = 0; i < G2_SPEC_W; i += G2_ADDT_CHUNK)
    {
        u16 n = G2_SPEC_W - i;
        if (n > G2_ADDT_CHUNK) n = G2_ADDT_CHUNK;
        curve_send_chunk(G2_OBJ_SPEC, &spec_pts[i], n);
    }
    spec_refresh_start();
}

/* ==================== 数值控件 x0~x11 ====================
 * 槽位按谐波次数排, 不按检出顺序: slot n <-> (n+1) 次谐波。
 *   slot0=基波 -> x2(频率 kHz) / x7(幅值 mV)
 *   slot1=2次  -> x3 / x8    slot2=3次 -> x4 / x9
 *   slot3=4次  -> x5 / x10   slot4=5次 -> x6 / x11
 * 未检出或未过门限的槽位一律置 0。
 */
static void send_values(const g2_result_t *res)
{
    float f_khz[G2_SLOT_MAX];
    float a_mv[G2_SLOT_MAX];
    u8 i;

    for (i = 0; i < G2_SLOT_MAX; i++)
    {
        f_khz[i] = 0.0f;
        a_mv[i]  = 0.0f;
    }

    if (res->valid)
    {
        for (i = 0; i < res->component_count; i++)
        {
            u8 k = res->components[i].harmonic_index;
            if (k >= 1 && k <= G2_SLOT_MAX)
            {
                f_khz[k - 1] = res->components[i].freq_hz / 1000.0f;
                a_mv[k - 1]  = amp_for_show(res->components[i].amp_peak_mv);
            }
        }
    }

    /* 时域参数: 无效帧显式清零, 避免残留读数被当成测量结果 */
    scr_cmdf("%s.val=%d", G2_OBJ_UPP, res->valid ? to_vvs1(res->upp_mv) : 0);
    scr_cmdf("%s.val=%d", G2_OBJ_UMS, res->valid ? to_vvs1(res->ums_mv) : 0);

    /* 频率 x2..x6 [kHz], 幅值 x7..x11 [mV]。
     * 前缀要和 x0/x1 一致, 否则换页名前缀时这十个控件会漏掉。 */
    for (i = 0; i < G2_SLOT_MAX; i++)
        scr_cmdf(G2_OBJ_PREFIX "x%d.val=%d", 2 + i, to_vvs1(f_khz[i]));
    for (i = 0; i < G2_SLOT_MAX; i++)
        scr_cmdf(G2_OBJ_PREFIX "x%d.val=%d", 7 + i, to_vvs1(a_mv[i]));
}

/* 上电把 vvs1 统一钉成 1 位, 免得 HMI 工程里漏改某个控件 */
static void send_vvs1_init(void)
{
#if G2_SCREEN_FORCE_VVS1
    u8 i;
    scr_cmdf("%s.vvs1=1", G2_OBJ_UPP);
    scr_cmdf("%s.vvs1=1", G2_OBJ_UMS);
    for (i = 2; i < 2 + 2 * G2_SLOT_MAX; i++)
        scr_cmdf(G2_OBJ_PREFIX "x%d.vvs1=1", i);
#endif
}

#endif /* G2_UART_OUTPUT_MODE != DEBUG_CSV */

/* ==================== CSV 调试输出 ====================
 * 保留原有 G2/CP/SP/W1/W3 格式, 另加 XV 行: 直接列出即将写入
 * x0~x11 的整数值, 用串口助手就能核对控件映射对不对。
 */
#if G2_UART_OUTPUT_MODE == G2_UART_MODE_DEBUG_CSV
static void send_debug_summary(const g2_result_t *res, g2_display_mode_t mode)
{
    printf("G2,%d,%s,%d,%d,%d,%d\r\n",
           res->valid,
           mode_text(mode),
           (int)(res->upp_mv + 0.5f),
           (int)(res->ums_mv + 0.5f),
           (int)(res->fundamental_hz + 0.5f),
           res->component_count);
}

static void send_debug_components(const g2_result_t *res)
{
    u8 i;
    for (i = 0; i < res->component_count; i++)
    {
        printf("CP,%d,%d,%d\r\n",
               res->components[i].harmonic_index,
               (int)(res->components[i].freq_hz + 0.5f),
               (int)(res->components[i].amp_peak_mv + 0.5f));
    }
}

/* XV,x0,x1,x2..x6,x7..x11 —— 与屏幕收到的完全一致(已 x10) */
static void send_debug_values(const g2_result_t *res)
{
    float f_khz[G2_SLOT_MAX];
    float a_mv[G2_SLOT_MAX];
    u8 i;

    for (i = 0; i < G2_SLOT_MAX; i++)
    {
        f_khz[i] = 0.0f;
        a_mv[i]  = 0.0f;
    }
    if (res->valid)
    {
        for (i = 0; i < res->component_count; i++)
        {
            u8 k = res->components[i].harmonic_index;
            if (k >= 1 && k <= G2_SLOT_MAX)
            {
                f_khz[k - 1] = res->components[i].freq_hz / 1000.0f;
                a_mv[k - 1]  = amp_for_show(res->components[i].amp_peak_mv);
            }
        }
    }

    printf("XV,%d,%d",
           res->valid ? to_vvs1(res->upp_mv) : 0,
           res->valid ? to_vvs1(res->ums_mv) : 0);
    for (i = 0; i < G2_SLOT_MAX; i++) printf(",%d", to_vvs1(f_khz[i]));
    for (i = 0; i < G2_SLOT_MAX; i++) printf(",%d", to_vvs1(a_mv[i]));
    printf("\r\n");
}

static void send_debug_spectrum(const g2_result_t *res)
{
    u8 i;
    printf("SP");
    for (i = 0; i < G2_SPECTRUM_BARS; i++)
        printf(",%d", res->spectrum_bars[i]);
    printf("\r\n");
}

#if G2_DEBUG_SEND_WAVE
static void send_debug_wave(const g2_result_t *res, g2_display_mode_t mode)
{
    u16 i;
    const u16 *wave = (mode == G2_MODE_ONE_CYCLE) ? res->wave_one : res->wave_three;
    u16 len = (mode == G2_MODE_ONE_CYCLE) ? res->wave_one_len : res->wave_three_len;
    printf(mode == G2_MODE_ONE_CYCLE ? "W1" : "W3");
    for (i = 0; i < len; i++)
        printf(",%d", wave[i]);
    printf("\r\n");
}
#endif
#endif /* DEBUG_CSV */

/* ==================== 对外接口 ==================== */
void G2_UI_Init(void)
{
    ui_frame_count = 0;
#if G2_UART_OUTPUT_MODE != G2_UART_MODE_DEBUG_CSV
    wave_last_valid = 0;
    spec_last_valid = 0;
#endif
}

void G2_UI_SendReady(void)
{
#if G2_UART_OUTPUT_MODE == G2_UART_MODE_DEBUG_CSV
    printf("G2 READY\r\n");
#else
#if G2_SCREEN_SEND_PAGE
    scr_cmd("page " G2_SCREEN_PAGE);
    delay_ms(50);
#endif
    send_vvs1_init();
    send_wave_flat_once();
    send_spectrum_zero();
    wave_last_valid = 0;
    spec_last_valid = 0;
#endif
}

/* 模式(1周期/3周期)只影响 s0 的横向周期数, 下一帧波形自然体现。
 * 题目未要求单独显示模式, HMI 里也没约定对应控件, 故屏幕模式下不发指令。 */
void G2_UI_SendMode(g2_display_mode_t mode)
{
#if G2_UART_OUTPUT_MODE == G2_UART_MODE_DEBUG_CSV
    printf(mode == G2_MODE_ONE_CYCLE ? "MODE,ONE\r\n" : "MODE,THREE\r\n");
#else
    (void)mode;
#endif
}

void G2_UI_SendFrame(const g2_result_t *res, g2_display_mode_t mode)
{
#if G2_UART_OUTPUT_MODE == G2_UART_MODE_DEBUG_CSV
    send_debug_summary(res, mode);
    send_debug_components(res);
    send_debug_values(res);
    send_debug_spectrum(res);
#if G2_DEBUG_SEND_WAVE
    if (res->valid)
        send_debug_wave(res, mode);
#endif
#else
    /* 数值每帧都刷, 保证 2s 内出结果; 曲线按分频刷, 控制串口占用 */
    send_values(res);

    if (!res->valid)
    {
        /* 有效->无效时只清一次 s0, 避免无信号状态也像 PPT 一样闪。 */
        if (wave_last_valid)
            send_wave_flat_once();
        if (spec_last_valid)
            send_spectrum_zero();
    }
    else
    {
        if ((ui_frame_count % G2_WAVE_SEND_DIV) == 0) send_wave(res, mode);
        if ((ui_frame_count % G2_SPEC_SEND_DIV) == 0) send_spectrum(res);
    }
    wave_last_valid = res->valid;
    spec_last_valid = res->valid;
#endif
    ui_frame_count++;
}

