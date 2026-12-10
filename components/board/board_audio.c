/*
 * board_audio.c — 音频硬件层（I2S + ES8311 放音）
 *
 * 参数来源（按可信度排序）：
 *   ① **出厂固件**（在这块板上真放过歌）：ref/waveshare-7b/firmware/brookesia/
 *      components/brookesia_core/ai_framework/agent/esp_gmf_setup_peripheral.c
 *      ⇒ 确证语义：use_mclk = **false**、pa_pin = GPIO53、ES7210 选 MIC1|2|3
 *   ② 微雪 BSP 3.0.1 的 bsp_audio_init()/bsp_audio_codec_speaker_init()
 *   ③ 本板原理图（引脚网络名）+ 用户确认（功放供 3.3V）
 *
 * ★★ 但**字段名不能照抄**：我们拉到的是 esp_codec_dev **2.0.0-beta5**
 *   （gmf_io 硬性要求 ~2.0.0-beta1，降不回 1.x），模型换成了 sys/adc/dac/pa 分组。
 *   映射见组件内 docs/api_migration_guide.md §3.2。
 *
 * ★★ 引脚命名陷阱：原理图站在器件视角，i2s_std_gpio_config_t 站在 P4 视角：
 *     GPIO9  = 原理图 DSDIN（进 codec）= P4 **输出** ⇒ .dout
 *     GPIO11 = 原理图 ASDOUT（出 codec） = P4 **输入** ⇒ .din
 */
#include "board.h"
#include "esp_log.h"
#include "esp_check.h"

#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"

static const char *TAG = "board.audio";

static i2s_chan_handle_t s_tx = NULL;
static i2s_chan_handle_t s_rx = NULL;
static const audio_codec_data_if_t *s_data_if = NULL;
static esp_codec_dev_handle_t s_spk = NULL;
/* 目标音量（0-100）。存起来是为了"重开 codec 之后还能恢复" ——
 * esp_codec_dev 每次 open 都可能回到 codec 的默认音量，不记住就会一换流就变响。 */
static uint8_t s_vol = CONFIG_BOARD_AUDIO_DEFAULT_VOL;

esp_err_t board_audio_init(void)
{
    if (s_spk != NULL) {
        return ESP_OK;                          /* 幂等 */
    }

    ESP_RETURN_ON_ERROR(board_i2c_init(), TAG, "i2c bus init");

    /* ---- 1) I2S：一条总线、两个 channel（全双工），P4 做 master ---- */
    i2s_chan_config_t chan_cfg =
        I2S_CHANNEL_DEFAULT_CONFIG(BOARD_I2S_PORT_NUM, I2S_ROLE_MASTER);
    chan_cfg.auto_clear = true;                 /* 清 DMA 里的旧数据，防开机爆音 */
    ESP_RETURN_ON_ERROR(i2s_new_channel(&chan_cfg, &s_tx, &s_rx), TAG, "i2s_new_channel");

    const i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(BOARD_AUDIO_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT,
                                                        I2S_SLOT_MODE_MONO),
        .gpio_cfg = {
            /* ★ 出厂固件即使 codec 不用 MCLK 也照样给引脚赋值（I2S 照常输出时钟），照做 */
            .mclk = (gpio_num_t)BOARD_I2S_MCLK_GPIO,
            .bclk = (gpio_num_t)BOARD_I2S_SCLK_GPIO,
            .ws   = (gpio_num_t)BOARD_I2S_LRCK_GPIO,
            .dout = (gpio_num_t)BOARD_I2S_DIN_GPIO,   /* ★ GPIO9  = P4 TX */
            .din  = (gpio_num_t)BOARD_I2S_DOUT_GPIO,  /* ★ GPIO11 = P4 RX */
        },
    };

    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_tx, &std_cfg), TAG, "i2s tx init");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_tx), TAG, "i2s tx enable");
    ESP_RETURN_ON_ERROR(i2s_channel_init_std_mode(s_rx, &std_cfg), TAG, "i2s rx init");
    ESP_RETURN_ON_ERROR(i2s_channel_enable(s_rx), TAG, "i2s rx enable");

    audio_codec_i2s_cfg_t i2s_data_cfg = {
        .port      = BOARD_I2S_PORT_NUM,   /* v2.0 里这是 uint8_t，不是 i2s_port_t */
        .rx_handle = s_rx,
        .tx_handle = s_tx,
    };
    s_data_if = audio_codec_new_i2s_data(&i2s_data_cfg);
    ESP_RETURN_ON_FALSE(s_data_if != NULL, ESP_FAIL, TAG, "audio_codec_new_i2s_data");

    /* ---- 2) ES8311：v2.0 的 ctrl 配置只有 addr / bus_handle / clock_speed_hz ---- */
    const audio_codec_gpio_if_t *gpio_if = audio_codec_new_gpio();
    audio_codec_i2c_cfg_t i2c_cfg = {
        .addr       = ES8311_CODEC_DEFAULT_ADDR,   /* 本版头文件里是 0x30，不是 0x18 */
        .bus_handle = board_i2c_bus(),
        .clock_speed_hz = BOARD_I2C_SPEED_HZ,
    };
    const audio_codec_ctrl_if_t *ctrl_if = audio_codec_new_i2c_ctrl(&i2c_cfg);
    ESP_RETURN_ON_FALSE(ctrl_if != NULL, ESP_FAIL, TAG, "audio_codec_new_i2c_ctrl");

    /* ★ hw_gain：BSP 写 pa_voltage=5.0，本板功放是 **3.3V**（用户确认）。照抄 5.0 会偏 3.6dB。 */
    const esp_codec_dev_hw_gain_t hw_gain = {
        .pa_voltage        = 3.3,
        .codec_dac_voltage = 3.3,
    };

    es8311_codec_cfg_t es_cfg = {
        .ctrl_if = ctrl_if,
        .gpio_if = gpio_if,
        .sys_cfg = {
            .is_master = false,      /* P4 是 I2S master */
            /* ★ 用外部 MCLK（GPIO13 已接、原理图确认）。
             *   2026-12-07 第一轮听不到声：曾按出厂固件设 no_mclk=1，让 codec 用 BCLK 当时钟源，
             *   但 mono 16bit 时 BCLK 只有 768 kHz（= 48k × 16），ES8311 的 PLL 大概率锁不住。
             *   BSP 的 06_i2s_codec（确定给 7B 的示例）用的是 use_mclk = true ⇒ 改回 false。 */
            .no_mclk   = false,
        },
        .adc_cfg = {
            .digital_mic = false,
            .label       = NULL,     /* 放音路径不用 ADC */
        },
        .dac_cfg = {
            .ref_enable       = true,   /* = 旧 API 的 no_dac_ref = false */
            .ref_dac_ch       = -1,
            .real_adc_data_ch = -1,
            .headphone        = AUDIO_HW_HEADPHONE_AUTO,
        },
        .pa_cfg = {
            .pa_pin        = BOARD_PA_CTRL_GPIO,   /* PA 由 codec 驱动自己拉，别手动拉 */
            .pa_active_low = false,                /* 高电平使能 */
            .hw_gain       = hw_gain,
        },
    };
    const audio_codec_if_t *es8311 = es8311_codec_new(&es_cfg);
    ESP_RETURN_ON_FALSE(es8311 != NULL, ESP_FAIL, TAG, "es8311_codec_new");

    esp_codec_dev_cfg_t dev_cfg = {
        .dev_type = ESP_CODEC_DEV_TYPE_OUT,
        .codec_if = es8311,
        .data_if  = s_data_if,
    };
    s_spk = esp_codec_dev_new(&dev_cfg);
    ESP_RETURN_ON_FALSE(s_spk != NULL, ESP_FAIL, TAG, "esp_codec_dev_new");

    /* ★★ 必须 open + unmute，否则 DAC 不工作、且默认可能是静音（2026-12-07 空听一轮才查到）。
     *   官方 06_i2s_codec 示例和出厂固件都是"new → open → unmute → set_vol → write"这个顺序，
     *   我最初漏了 open/unmute ⇒ 日志全对、I2S 也在写，但喇叭没声。 */
    esp_codec_dev_sample_info_t fs = {
        .sample_rate     = BOARD_AUDIO_SAMPLE_RATE,
        .channel         = 1,               /* 单声道 */
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_spk, &fs), TAG, "codec open");
    esp_codec_dev_set_out_mute(s_spk, false);
    esp_codec_dev_set_out_vol(s_spk, s_vol);

    ESP_LOGI(TAG, "ES8311 ready (%dHz/16bit/mono, PA=GPIO%d, pa_voltage=3.3V, clk=MCLK, vol=%u)",
             BOARD_AUDIO_SAMPLE_RATE, BOARD_PA_CTRL_GPIO, s_vol);
    return ESP_OK;
}

esp_codec_dev_handle_t board_audio_speaker(void)
{
    return s_spk;
}

/* ★ PCM 旁路：频谱等"看音频"的功能在这里挂，硬件层不依赖 UI/频谱组件 */
static void (*s_pcm_tap)(const int16_t *pcm, int frames);

void board_audio_set_tap(void (*fn)(const int16_t *pcm, int frames))
{
    s_pcm_tap = fn;
}

size_t board_audio_write(const void *pcm, size_t bytes)
{
    if (s_spk == NULL || pcm == NULL) {
        return 0;
    }
    if (s_pcm_tap != NULL) {
        s_pcm_tap((const int16_t *)pcm, (int)(bytes / 2));   /* mono 16bit */
    }
    int ret = esp_codec_dev_write(s_spk, (void *)pcm, (int)bytes);
    return ret == ESP_CODEC_DEV_OK ? bytes : 0;
}

void board_audio_set_volume(uint8_t vol_0_100)
{
    s_vol = (vol_0_100 > 100) ? 100 : vol_0_100;   /* 记下来，重开 codec 时要用 */
    if (s_spk != NULL) {
        esp_codec_dev_set_out_vol(s_spk, s_vol);
    }
}

uint8_t board_audio_get_volume(void)
{
    return s_vol;          /* ★ 单一数据源：播放器 / 设置页都读这个，别再各存一份 */
}

esp_err_t board_audio_set_fs(uint32_t rate)
{
    if (s_spk == NULL) {
        return ESP_ERR_INVALID_STATE;
    }
    if (rate == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    /* 顺序：先关 codec → 改 I2S 时钟 → 按新 fs 重开 codec（出厂固件也是这个顺序）。
     * ★★ 只重配 **tx**（2026-12-07 踩过）：全双工时 rx 与 tx 共用同一端口的时钟，
     *   对 rx 再调 i2s_channel_reconfig_std_clock 会返回错误，导致整个 set_fs 失败
     *   ⇒ codec 停在"已关闭"状态 ⇒ 之后写进去的 PCM 全被丢掉，表现是完全没声。 */
    esp_codec_dev_close(s_spk);

    const i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    ESP_RETURN_ON_ERROR(i2s_channel_reconfig_std_clock(s_tx, &clk), TAG, "reclock tx");

    esp_codec_dev_sample_info_t fs = {
        .sample_rate     = rate,
        .channel         = 1,
        .bits_per_sample = 16,
    };
    ESP_RETURN_ON_ERROR(esp_codec_dev_open(s_spk, &fs), TAG, "codec reopen");
    esp_codec_dev_set_out_mute(s_spk, false);
    esp_codec_dev_set_out_vol(s_spk, s_vol);   /* ★ 重开后会回落到默认音量，必须重新应用 */

    ESP_LOGI(TAG, "fs -> %u Hz / 16bit / mono", (unsigned)rate);
    return ESP_OK;
}
