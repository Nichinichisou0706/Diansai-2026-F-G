#ifndef __G2_UI_H
#define __G2_UI_H

#include "sys.h"
#include "iqdemod.h"

/* ==================== 输出模式 ====================
 * DEBUG_CSV    : 老的 CSV 调试输出(G2/CP/SP/XV/W1/W3), 用串口助手看数值
 * SCREEN_DRYRUN: 把屏幕指令以 "[SCR] xxx" 可读文本打印, 无 FF FF FF, 便于串口调试
 * SCREEN_REAL  : 真正驱动陶晶驰屏, 指令带 0xFF 0xFF 0xFF 结尾
 */
#define G2_UART_MODE_DEBUG_CSV      0
#define G2_UART_MODE_SCREEN_DRYRUN  1
#define G2_UART_MODE_SCREEN_REAL    2

#ifndef G2_UART_OUTPUT_MODE
#define G2_UART_OUTPUT_MODE G2_UART_MODE_SCREEN_REAL
#endif

#ifndef G2_DEBUG_SEND_WAVE
#define G2_DEBUG_SEND_WAVE 1
#endif

/* 控件名前缀。空串 = 直接用 s0/x0 这类裸名, 要求当前显示页就是控件所在页。
 * 若屏幕启动页不是控件所在页, 裸名会报"变量名无效";
 * 此时把控件 vscope 设为"全局", 并把这里改成 "main." 之类的页名前缀。 */
#ifndef G2_OBJ_PREFIX
#define G2_OBJ_PREFIX ""
#endif

/* ==================== 控件名 ====================
 * s0 : 时域波形曲线    s1 : 频域(频谱)曲线
 * x0 : 峰峰值 Upp[mV]  x1 : 有效值 Ums[mV]
 * x2..x6  : 基波~5次谐波 频率[kHz]
 * x7..x11 : 基波~5次谐波 幅值[mV]
 * 以上虚拟浮点数控件 vvs1 均为 1 位小数, 故发送值 = 实际值 x 10
 */
/* 曲线控件不能带页名前缀: add/addt 不支持跨页面, 写成 "main.s0.id" 会直接失效。
 * 曲线必须在当前显示页上操作。 */
#define G2_OBJ_WAVE   "s0"
#define G2_OBJ_SPEC   "s1"
/* 数值控件可跨页(需把 vscope 设为全局), 故允许加前缀 */
#define G2_OBJ_UPP    G2_OBJ_PREFIX "x0"
#define G2_OBJ_UMS    G2_OBJ_PREFIX "x1"
#define G2_SLOT_MAX   5     /* 显示槽位: 基波 + 2~5 次谐波 */

/* 上电下发 xN.vvs1=1。默认关闭:
 * 小数位数已在 HMI 工程里设为 1 位, 无需运行时再改;
 * 且部分屏固件不接受串口写 vvs1 属性, 会回"变量名无效"。
 * 只有在 HMI 工程里没统一设好小数位时才打开试。 */
#ifndef G2_SCREEN_FORCE_VVS1
#define G2_SCREEN_FORCE_VVS1 0
#endif

/* 上电时是否切页, 不需要就设为 0 */
#ifndef G2_SCREEN_SEND_PAGE
#define G2_SCREEN_SEND_PAGE 0
#endif
#define G2_SCREEN_PAGE "main"

/* ==================== 曲线控件尺寸(像素) ====================
 * 必须填控件的真实像素宽高。曲线控件 add/addt 的值域是 0~255,
 * 且必须小于控件高度, 所以 HEIGHT 不能超过 255。
 * 默认按 "高 5 格 x 宽 12 格, 每格 40px" 推算。
 */
#define G2_WAVE_W   480     /* s0 宽度 = 12 格 x 40px */
#define G2_WAVE_H   200     /* s0 高度 =  5 格 x 40px */
#define G2_SPEC_W   480     /* s1 宽度 = 12 格 x 40px */
#define G2_SPEC_H   200     /* s1 高度 =  5 格 x 40px */

#define G2_WAVE_DIV_V   5   /* s0 纵向格数 */
#define G2_SPEC_DIV_H   12  /* s1 横向格数 */

/* ==================== s0 纵向量程 ====================
 * 固定 60mV/格 x 5 格 = 满量程 300mVpp, 零基准在正中(第 2.5 格, 不在格线上)。
 * 题目 50~250mVpp 全部落在量程内: 250mVpp 占 4.17 格, 不削顶。
 * 屏幕背景刻度按 "每格 60mV, 中线为 0" 标即可。
 */
#define G2_WAVE_MV_PER_DIV  60.0f

/* 自动量程(默认关): 开了以后纵向按 1-2-5 档自动切换, 好看但背景刻度就没法标死了。
 * 前端增益未标定、Upp 远超 300mV 时可临时打开看波形。 */
#ifndef G2_WAVE_AUTORANGE
#define G2_WAVE_AUTORANGE 0
#endif

/* ==================== s1 横轴量程 ====================
 * 50kHz/格 x 12 格 = 0~600kHz, 覆盖题目 500kHz 上限。
 * 纵轴为相对幅度(满格 = 当前最强分量), 题目只要求定性显示频谱图;
 * 定量幅值看 x7~x11。
 */
#define G2_SPEC_KHZ_PER_DIV 50.0f

/* ==================== 分量幅值定义 ====================
 * 0 = 峰值 Am (默认)   1 = 峰峰值 2Am   2 = 有效值 Am/sqrt(2)
 * 题目"各频率分量的幅值"含义有歧义, 现场按评分口径改这一个宏即可。
 */
#ifndef G2_UI_AMP_MODE
#define G2_UI_AMP_MODE 0
#endif

/* ==================== 传输方式 ====================
 * 1 = addt 透传(1 字节/点, 快, 默认)
 * 0 = add  逐点 ASCII(约 18 字节/点, 慢, 但串口助手里全是可读文本)
 */
#ifndef G2_SCREEN_USE_ADDT
#define G2_SCREEN_USE_ADDT 1
#endif

/* 单次 addt 点数。官方例程用 100, 这里保守取 120:
 * 480 点 = 4 个 chunk。太大容易超屏幕接收缓冲导致后半段丢失。 */
#define G2_ADDT_CHUNK   120

/* addt 头指令发出后, 等屏幕进入透传状态的时间。
 * 官方例程用 100ms; 这里取 40ms —— 实测过的时间预算显示整帧最坏约 0.9s,
 * 距题目 2s 仍有余量, 所以优先保稳而不是压时间。稳定后想提刷新率再往下调。 */
#ifndef G2_ADDT_WAIT_MS
#define G2_ADDT_WAIT_MS 40
#endif

/* 透传数据发完 + 0x01 收尾后, 等屏幕退出透传状态的时间。
 * 这个不能省: 屏幕还没退出透传就发下一条 addt, 该条会被当成数据吞掉,
 * 后续 240 个裸字节又被当指令解析 -> 波形只画出前半屏 + 一堆"变量名无效"。 */
#ifndef G2_ADDT_POST_MS
#define G2_ADDT_POST_MS 20
#endif

/* 刷新分频: 数值每帧都发, 曲线按分频发, 降低串口占用 */
#define G2_WAVE_SEND_DIV  1
#define G2_SPEC_SEND_DIV  2

/* 更新整屏波形时先暂停屏幕刷新, 发完 480 点后再恢复刷新。
 * 这样仍能保持一屏严格 1/3 周期, 但用户看不到 cle + addt 从左进入的过程。 */
#ifndef G2_SCREEN_HIDE_WAVE_UPDATE
#define G2_SCREEN_HIDE_WAVE_UPDATE 1
#endif

/* 更新频谱时同样隐藏 cle + addt 过程, 避免 s1 像 PPT 一样从左刷新。 */
#ifndef G2_SCREEN_HIDE_SPEC_UPDATE
#define G2_SCREEN_HIDE_SPEC_UPDATE 1
#endif

/* 屏幕波形显示相位。
 * 0: 忽略 ADC 采样块测得的绝对相位, 所有分量用固定显示相位, 同一信号不横向漂移。
 * 1: 保留谐波相对相位, 但以基波为锚点消掉采样块起点导致的绝对相位漂移。 */
#ifndef G2_WAVE_USE_REL_PHASE
#define G2_WAVE_USE_REL_PHASE 0
#endif

void G2_UI_Init(void);
void G2_UI_SendReady(void);
void G2_UI_SendMode(g2_display_mode_t mode);
void G2_UI_SendFrame(const g2_result_t *res, g2_display_mode_t mode);

#endif
