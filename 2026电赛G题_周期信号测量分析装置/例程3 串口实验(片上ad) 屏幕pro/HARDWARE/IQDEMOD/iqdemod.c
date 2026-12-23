#include "iqdemod.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846f
#endif

#define ADC_CENTER_CODE   2048.0f
#define ADC_FULL_SCALE_MV 10000.0f
#define ADC_TO_MV(code) ((((float)(code) - ADC_CENTER_CODE) * ADC_FULL_SCALE_MV) / 4095.0f / G2_FRONTEND_GAIN)

#define G2_INTADC_CENTER_CODE   2048.0f
#define G2_INTADC_FULL_SCALE_MV 3300.0f
#define G2_INTADC_FRONTEND_GAIN 1.0f
#define INTADC_TO_MV(code) ((((float)(code) - G2_INTADC_CENTER_CODE) * G2_INTADC_FULL_SCALE_MV) / 4095.0f / G2_INTADC_FRONTEND_GAIN)

#define G2_ENABLE_TIME_FIR       0
#define G2_RESULT_ALPHA_F0       0.25f
#define G2_RESULT_ALPHA_AMP      0.30f
#define G2_BAR_ALPHA_UP          0.55f
#define G2_BAR_ALPHA_DOWN        0.25f

typedef struct
{
    float re;
    float im;
} complex_t;

static float time_buf[AD9220_SAMPLE_LEN];
static float fft_re[G2_FFT_SIZE];
static float fft_im[G2_FFT_SIZE];
static float mag_buf[G2_FFT_SIZE / 2];
static float smooth_bars[G2_SPECTRUM_BARS];
static float smooth_f0;
static float smooth_upp;
static float smooth_ums;
static u8 smooth_valid;

static u16 raw_to_code(u16 idr)
{
    u16 d;
    d  = (u16)((idr >> 5) & 0x07FF);
    d |= (u16)(((idr >> 2) & 0x0001) << 11);
    return d;
}

static float my_fabs(float x)
{
    return x < 0.0f ? -x : x;
}

static void apply_window(float *x, u16 n)
{
    u16 i;
    if (n <= 1) return;
    for (i = 0; i < n; i++)
    {
        float a = (2.0f * M_PI * i) / (float)(n - 1);
        /* 4项 Blackman-Harris 窗: 旁瓣约 -92dB, 比 Hamming 更适合压低频谱泄露。
         * 代价是主瓣更宽, 后续峰值提取会按较宽 bin 簇合并, 避免一个频点显示成两条线。 */
        float w = 0.35875f
                - 0.48829f * cosf(a)
                + 0.14128f * cosf(2.0f * a)
                - 0.01168f * cosf(3.0f * a);
        x[i] *= w;
    }
}

static float remove_dc(float *x, u16 n)
{
    float sum = 0.0f;
    u16 i;
    for (i = 0; i < n; i++) sum += x[i];
    sum /= (float)n;
    for (i = 0; i < n; i++) x[i] -= sum;
    return sum;
}

static float measure_rms(const float *x, u16 n)
{
    float sum = 0.0f;
    u16 i;
    for (i = 0; i < n; i++) sum += x[i] * x[i];
    return sqrtf(sum / (float)n);
}

#if G2_ENABLE_TIME_FIR
/* 3点 [1 2 1]/4 FIR 只作实验预留。采样后的软件滤波不能替代
 * >1MHz 干扰的模拟抗混叠滤波, 默认关闭以避免压低 500kHz 附近幅值。 */
static void time_fir3(float *x, u16 n)
{
    u16 i;
    float prev, cur, next;
    if (n < 3) return;
    prev = x[0];
    cur = x[1];
    for (i = 1; i + 1 < n; i++)
    {
        next = x[i + 1];
        x[i] = (prev + 2.0f * cur + next) * 0.25f;
        prev = cur;
        cur = next;
    }
}
#endif

static void bit_reverse(float *re, float *im, u16 n)
{
    u16 i, j, k;
    for (i = 1, j = 0; i < n; i++)
    {
        k = n >> 1;
        while (j & k)
        {
            j ^= k;
            k >>= 1;
        }
        j ^= k;
        if (i < j)
        {
            float tr = re[i];
            float ti = im[i];
            re[i] = re[j];
            im[i] = im[j];
            re[j] = tr;
            im[j] = ti;
        }
    }
}

static void fft_run(float *re, float *im, u16 n)
{
    u16 len;
    bit_reverse(re, im, n);
    for (len = 2; len <= n; len <<= 1)
    {
        u16 i, j;
        float ang = -2.0f * M_PI / (float)len;
        float wlen_re = cosf(ang);
        float wlen_im = sinf(ang);
        for (i = 0; i < n; i += len)
        {
            float w_re = 1.0f;
            float w_im = 0.0f;
            for (j = 0; j < (len >> 1); j++)
            {
                u16 u = i + j;
                u16 v = u + (len >> 1);
                float vr = re[v] * w_re - im[v] * w_im;
                float vi = re[v] * w_im + im[v] * w_re;
                float ur = re[u];
                float ui = im[u];
                re[u] = ur + vr;
                im[u] = ui + vi;
                re[v] = ur - vr;
                im[v] = ui - vi;
                {
                    float next_re = w_re * wlen_re - w_im * wlen_im;
                    float next_im = w_re * wlen_im + w_im * wlen_re;
                    w_re = next_re;
                    w_im = next_im;
                }
            }
        }
    }
}

static void build_spectrum(const float *x, u16 n)
{
    u16 i;
    for (i = 0; i < G2_FFT_SIZE; i++)
    {
        fft_re[i] = 0.0f;
        fft_im[i] = 0.0f;
    }
    for (i = 0; i < n; i++) fft_re[i] = x[i];
    fft_run(fft_re, fft_im, G2_FFT_SIZE);
    for (i = 0; i < (G2_FFT_SIZE >> 1); i++)
    {
        mag_buf[i] = sqrtf(fft_re[i] * fft_re[i] + fft_im[i] * fft_im[i]);
    }
}

static u16 freq_to_bin(float freq)
{
    u16 bin = (u16)((freq * G2_FFT_SIZE / G2_FS_HZ) + 0.5f);
    if (bin >= (G2_FFT_SIZE >> 1)) bin = (G2_FFT_SIZE >> 1) - 1;
    return bin;
}

static float bin_to_freq(u16 bin)
{
    return (float)bin * G2_FS_HZ / (float)G2_FFT_SIZE;
}

static complex_t dft_at(const float *x, u16 n, float freq_hz)
{
    complex_t out;
    u16 i;
    float w = 2.0f * M_PI * freq_hz / G2_FS_HZ;
    out.re = 0.0f;
    out.im = 0.0f;
    for (i = 0; i < n; i++)
    {
        float ang = w * i;
        out.re += x[i] * cosf(ang);
        out.im -= x[i] * sinf(ang);
    }
    return out;
}

static float estimate_peak_mv(complex_t c, u16 n)
{
    float cg = 0.35875f;
    float mag = sqrtf(c.re * c.re + c.im * c.im);
    if (n == 0) return 0.0f;
    return 2.0f * mag / ((float)n * cg);
}

static void smooth_spectrum_bars(g2_result_t *res)
{
    u8 i;
    if (!smooth_valid)
    {
        for (i = 0; i < G2_SPECTRUM_BARS; i++)
            smooth_bars[i] = (float)res->spectrum_bars[i];
        return;
    }
    for (i = 0; i < G2_SPECTRUM_BARS; i++)
    {
        float now = (float)res->spectrum_bars[i];
        float alpha = now > smooth_bars[i] ? G2_BAR_ALPHA_UP : G2_BAR_ALPHA_DOWN;
        smooth_bars[i] += (now - smooth_bars[i]) * alpha;
        if (smooth_bars[i] < 0.0f) smooth_bars[i] = 0.0f;
        if (smooth_bars[i] > 63.0f) smooth_bars[i] = 63.0f;
        res->spectrum_bars[i] = (u8)(smooth_bars[i] + 0.5f);
    }
}

static void fill_spectrum_bars_from_components(g2_result_t *res)
{
    u8 i, k;
    float max_amp = 1.0f;
    for (i = 0; i < G2_SPECTRUM_BARS; i++)
        res->spectrum_bars[i] = 0;

    for (k = 0; k < res->component_count; k++)
    {
        if (res->components[k].amp_peak_mv > max_amp)
            max_amp = res->components[k].amp_peak_mv;
    }

    for (k = 0; k < res->component_count; k++)
    {
        float pos, scaled;
        u8 bar;
        float f = res->components[k].freq_hz;
        if (f < G2_FREQ_MIN_HZ || f > G2_FREQ_MAX_HZ) continue;
        pos = (f - G2_FREQ_MIN_HZ) / (G2_FREQ_MAX_HZ - G2_FREQ_MIN_HZ);
        bar = (u8)(pos * (float)G2_SPECTRUM_BARS + 0.5f);
        if (bar >= G2_SPECTRUM_BARS) bar = G2_SPECTRUM_BARS - 1;
        scaled = res->components[k].amp_peak_mv * 63.0f / max_amp;
        if (scaled > 63.0f) scaled = 63.0f;
        if (scaled < 1.0f) scaled = 1.0f;
        if ((u8)(scaled + 0.5f) > res->spectrum_bars[bar])
            res->spectrum_bars[bar] = (u8)(scaled + 0.5f);
    }
}

static void render_wave(const g2_component_t *components, u8 count, u16 *dst, u16 points, u8 cycles)
{
    u16 i;
    float max_abs = 1.0f;
    for (i = 0; i < points; i++)
    {
        float t = (float)i / (float)points;
        float value = 0.0f;
        u8 k;
        for (k = 0; k < count; k++)
        {
            float harmonic = (float)components[k].harmonic_index * (float)cycles;
            value += components[k].amp_peak_mv * sinf(2.0f * M_PI * harmonic * t + components[k].phase_rad);
        }
        if (my_fabs(value) > max_abs) max_abs = my_fabs(value);
        time_buf[i % AD9220_SAMPLE_LEN] = value;
    }
    for (i = 0; i < points; i++)
    {
        float norm = time_buf[i % AD9220_SAMPLE_LEN] / max_abs;
        float code = norm * 1800.0f + 2048.0f;
        if (code < 248.0f) code = 248.0f;
        if (code > 3848.0f) code = 3848.0f;
        dst[i] = (u16)(code + 0.5f);
    }
}

/* 抛物线插值: 用峰值 bin 及其左右邻点, 把频率精度提升到远小于 bin 间隔。
 * 返回精确频率(Hz)。三点幅度 y1,y0,y2 -> 亚bin偏移 delta。 */
static float interp_peak_freq(u16 bin)
{
    float y0, y1, y2, denom, delta;
    if (bin == 0 || bin + 1 >= (G2_FFT_SIZE >> 1)) return bin_to_freq(bin);
    y1 = mag_buf[bin - 1];
    y0 = mag_buf[bin];
    y2 = mag_buf[bin + 1];
    denom = (y1 - 2.0f * y0 + y2);
    if (my_fabs(denom) < 1e-9f) return bin_to_freq(bin);
    delta = 0.5f * (y1 - y2) / denom;      /* 范围约 [-0.5, 0.5] */
    if (delta > 0.5f) delta = 0.5f;
    if (delta < -0.5f) delta = -0.5f;
    return ((float)bin + delta) * G2_FS_HZ / (float)G2_FFT_SIZE;
}

static void find_components(const float *x, u16 n, g2_result_t *res)
{
    u16 start_bin = freq_to_bin(G2_FREQ_MIN_HZ);
    u16 end_bin = freq_to_bin(G2_FREQ_MAX_HZ);
    u16 peak_bins[8];
    float peak_freqs[8];
    u8 peak_count = 0;
    u16 bin;
    float best_mag = 0.0f;
    float f0;
    u8 i;

    /* 1. 找带内最大谱线, 作为幅度基准 */
    for (bin = start_bin + 1; bin + 1 <= end_bin; bin++)
    {
        if (mag_buf[bin] > best_mag) best_mag = mag_buf[bin];
    }
    if (best_mag < 1e-3f) return;

    /* 2. 提取局部峰。Blackman-Harris 主瓣较宽, 相邻 <= 8 bin 视作同一峰簇,
     * 只留最强 bin, 避免同一频点在主瓣两侧被识别成两条谱线。 */
    for (bin = start_bin + 1; bin + 1 <= end_bin && peak_count < 8; bin++)
    {
        if (mag_buf[bin] >= best_mag * 0.18f &&
            mag_buf[bin] >= mag_buf[bin - 1] &&
            mag_buf[bin] >= mag_buf[bin + 1])
        {
            if (peak_count == 0 || (bin - peak_bins[peak_count - 1]) > 8)
            {
                peak_bins[peak_count++] = bin;
            }
            else if (mag_buf[bin] > mag_buf[peak_bins[peak_count - 1]])
            {
                peak_bins[peak_count - 1] = bin;
            }
        }
    }
    if (peak_count == 0) return;

    /* 3. 抛物线插值精确定位每个峰的频率 */
    for (i = 0; i < peak_count; i++)
    {
        peak_freqs[i] = interp_peak_freq(peak_bins[i]);
    }

    /* 4. 基波 = 最低频率的峰(题目信号由基波+谐波组成) */
    f0 = peak_freqs[0];
    for (i = 1; i < peak_count; i++)
    {
        if (peak_freqs[i] < f0) f0 = peak_freqs[i];
    }
    if (f0 < 1.0f) return;
    res->fundamental_hz = f0;

    /* 5. 遍历每个峰, 判断它是几次谐波(round(f/f0)), 只接受接近整数倍的峰。
     *    这样 f0 + 3f0 + 4f0 这类"跳过2次谐波"的组合也能全部识别。 */
    for (i = 0; i < peak_count; i++)
    {
        float ratio = peak_freqs[i] / f0;
        u8 k = (u8)(ratio + 0.5f);          /* 最近的谐波阶次 */
        float ideal, err, amp, phase;
        complex_t c;
        u8 j, same = 0xFF;
        if (k < 1) k = 1;
        ideal = (float)k * f0;
        err = my_fabs(peak_freqs[i] - ideal);
        /* 容差: 谐波频率相对基波偏差不超过 f0 的 15% 或 G2_FREQ_TOL_HZ */
        if (err > G2_FREQ_TOL_HZ && err > f0 * 0.15f) continue;

        c = dft_at(x, n, peak_freqs[i]);
        amp = estimate_peak_mv(c, n);
        if (amp < G2_MIN_COMPONENT_PEAK_MV) continue;
        phase = atan2f(-c.im, c.re);

        for (j = 0; j < res->component_count; j++)
        {
            if (res->components[j].harmonic_index == k)
            {
                same = j;
                break;
            }
        }

        if (same != 0xFF)
        {
            if (amp > res->components[same].amp_peak_mv)
            {
                res->components[same].freq_hz = peak_freqs[i];
                res->components[same].amp_peak_mv = amp;
                res->components[same].phase_rad = phase;
            }
        }
        else if (res->component_count < G2_COMPONENT_MAX)
        {
            u8 idx = res->component_count;
            res->components[idx].harmonic_index = k;
            res->components[idx].freq_hz = peak_freqs[i];
            res->components[idx].amp_peak_mv = amp;
            res->components[idx].phase_rad = phase;
            res->component_count++;
        }
    }

    /* 6. 兜底: 基波幅值达到门限时才输出, 避免空载噪声生成假分量。 */
    if (res->component_count == 0)
    {
        complex_t c = dft_at(x, n, f0);
        float amp = estimate_peak_mv(c, n);
        if (amp >= G2_MIN_COMPONENT_PEAK_MV)
        {
            res->components[0].harmonic_index = 1;
            res->components[0].freq_hz = f0;
            res->components[0].amp_peak_mv = amp;
            res->components[0].phase_rad = atan2f(-c.im, c.re);
            res->component_count = 1;
        }
    }
}

static void smooth_result(g2_result_t *res)
{
    if (!res->valid && res->component_count == 0)
    {
        smooth_valid = 0;
        return;
    }

    if (!smooth_valid)
    {
        smooth_f0 = res->fundamental_hz;
        smooth_upp = res->upp_mv;
        smooth_ums = res->ums_mv;
        smooth_valid = 1;
    }
    else
    {
        smooth_f0 += (res->fundamental_hz - smooth_f0) * G2_RESULT_ALPHA_F0;
        smooth_upp += (res->upp_mv - smooth_upp) * G2_RESULT_ALPHA_AMP;
        smooth_ums += (res->ums_mv - smooth_ums) * G2_RESULT_ALPHA_AMP;
    }

    res->fundamental_hz = smooth_f0;
    res->upp_mv = smooth_upp;
    res->ums_mv = smooth_ums;
}

static void compute_metrics(g2_result_t *res)
{
    float sum_sq = 0.0f;
    float vmax = -1e30f;
    float vmin =  1e30f;
    u16 i;
    for (i = 0; i < G2_WAVE_ONE_POINTS; i++)
    {
        float t = (float)i / (float)G2_WAVE_ONE_POINTS;
        float value = 0.0f;
        u8 k;
        for (k = 0; k < res->component_count; k++)
        {
            value += res->components[k].amp_peak_mv * sinf(2.0f * M_PI * (float)res->components[k].harmonic_index * t + res->components[k].phase_rad);
        }
        if (value > vmax) vmax = value;
        if (value < vmin) vmin = value;
        sum_sq += value * value;
    }
    res->upp_mv = vmax - vmin;
    res->ums_mv = sqrtf(sum_sq / (float)G2_WAVE_ONE_POINTS);
}

static void analyze_time_buffer(u16 n, g2_result_t *res)
{
    remove_dc(time_buf, n);
#if G2_ENABLE_TIME_FIR
    time_fir3(time_buf, n);
#endif
    if (measure_rms(time_buf, n) < 5.0f)
    {
        smooth_valid = 0;
        return;
    }
    apply_window(time_buf, n);
    build_spectrum(time_buf, n);
    find_components(time_buf, n, res);

    if (res->component_count == 0)
    {
        smooth_valid = 0;
        return;
    }

    fill_spectrum_bars_from_components(res);
    smooth_spectrum_bars(res);
    render_wave(res->components, res->component_count, res->wave_one, G2_WAVE_ONE_POINTS, 1);
    render_wave(res->components, res->component_count, res->wave_three, G2_WAVE_THREE_POINTS, 3);
    res->wave_one_len = G2_WAVE_ONE_POINTS;
    res->wave_three_len = G2_WAVE_THREE_POINTS;
    compute_metrics(res);
    smooth_result(res);
    res->valid = 1;
}

void G2_Analyze(const u16 *raw, u16 n, g2_result_t *res)
{
    u16 i;
    memset(res, 0, sizeof(*res));
    res->frontend_gain = G2_FRONTEND_GAIN;

    if (n > AD9220_SAMPLE_LEN) n = AD9220_SAMPLE_LEN;

    for (i = 0; i < n; i++)
    {
        time_buf[i] = ADC_TO_MV(raw_to_code(raw[i]));
    }

    analyze_time_buffer(n, res);
}

void G2_AnalyzeAdcCodes(const u16 *raw, u16 n, g2_result_t *res)
{
    u16 i;
    memset(res, 0, sizeof(*res));
    res->frontend_gain = G2_INTADC_FRONTEND_GAIN;

    if (n > INTADC_SAMPLE_LEN) n = INTADC_SAMPLE_LEN;

    for (i = 0; i < n; i++)
    {
        time_buf[i] = INTADC_TO_MV(raw[i] & 0x0FFF);
    }

    analyze_time_buffer(n, res);
}
