#ifndef __IQDEMOD_H
#define __IQDEMOD_H
#include "sys.h"
#include "ad9220.h"
#include "adc.h"

#define G2_FS_HZ               INTADC_FS_HZ
#define G2_FRONTEND_GAIN       12.0f
#define G2_FFT_SIZE            4096
#define G2_FREQ_MIN_HZ         10000.0f
#define G2_FREQ_MAX_HZ         500000.0f
#define G2_FREQ_TOL_HZ         1200.0f
#define G2_MIN_COMPONENT_PEAK_MV 8.0f
#define G2_COMPONENT_MAX       3
#define G2_SPECTRUM_BARS       64
#define G2_WAVE_ONE_POINTS     256
#define G2_WAVE_THREE_POINTS   768

typedef enum
{
    G2_MODE_ONE_CYCLE = 0,
    G2_MODE_THREE_CYCLE = 1
} g2_display_mode_t;

typedef struct
{
    u8    harmonic_index;
    float freq_hz;
    float amp_peak_mv;
    float phase_rad;
} g2_component_t;

typedef struct
{
    u8    valid;
    float frontend_gain;
    float upp_mv;
    float ums_mv;
    float fundamental_hz;
    u8    component_count;
    g2_component_t components[G2_COMPONENT_MAX];
    u8    spectrum_bars[G2_SPECTRUM_BARS];
    u16   wave_one[G2_WAVE_ONE_POINTS];
    u16   wave_three[G2_WAVE_THREE_POINTS];
    u16   wave_one_len;
    u16   wave_three_len;
} g2_result_t;

void G2_Analyze(const u16 *raw, u16 n, g2_result_t *res);
void G2_AnalyzeAdcCodes(const u16 *raw, u16 n, g2_result_t *res);

#endif
