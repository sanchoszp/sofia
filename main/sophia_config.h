#pragma once

/* ============================================================================
 * USER CONFIGURATION (overridable via /sdcard/config.json or GitHub Actions)
 * ============================================================================ */
#ifndef SOPHIA_WIFI_SSID
#define SOPHIA_WIFI_SSID       "YOUR_WIFI_SSID"
#endif

#ifndef SOPHIA_WIFI_PASS
#define SOPHIA_WIFI_PASS       "YOUR_WIFI_PASSWORD"
#endif

#ifndef SOPHIA_HUB_HOST
#define SOPHIA_HUB_HOST        "192.168.1.10"
#endif

#ifndef SOPHIA_HUB_PORT
#define SOPHIA_HUB_PORT        8787
#endif

#define SOPHIA_POLL_MS         4000
#define SOPHIA_TZ_KYIV         "EET-2EEST,M3.5.0/3,M10.5.0/4"
#define SOPHIA_SD_MOUNT_POINT  "/sdcard"

/* ============================================================================
 * GUITION JC1060P470C-I-W-Y (Hardware Revision V3) VERIFIED PINOUT
 * (Confirmed against biishop/NucleoOS-P4-v3.8 & working ESPHome config)
 * ============================================================================ */
#define BOARD_LCD_H_RES        1024
#define BOARD_LCD_V_RES        600
#define BOARD_LCD_RST_GPIO     0
#define BOARD_LCD_BL_GPIO      23
#define BOARD_MIPI_LDO_CHAN    3
#define BOARD_MIPI_LDO_MV      2500

/* Shared I2C Bus (GT911 Touch, ES8311 Audio Codec, OV02C10 Camera) */
#define BOARD_I2C_PORT         0
#define BOARD_I2C_SDA_GPIO     7
#define BOARD_I2C_SCL_GPIO     8
#define BOARD_I2C_FREQ_HZ      400000

/* GT911 Capacitive Touch */
#define BOARD_TOUCH_RST_GPIO   22
#define BOARD_TOUCH_INT_GPIO   21

/* ES8311 Full-Duplex Audio Codec (Speaker DAC + Onboard MIC1 ADC) + NS4150 PA */
#define BOARD_ES8311_I2C_ADDR  0x18
#define BOARD_AUDIO_PA_GPIO    11
#define BOARD_I2S_MCLK_GPIO    13
#define BOARD_I2S_BCLK_GPIO    12
#define BOARD_I2S_WS_GPIO      10
#define BOARD_I2S_DOUT_GPIO    9
#define BOARD_I2S_DIN_GPIO     48
#define BOARD_AUDIO_SAMPLE_HZ  24000

/* microSD Card (SDMMC 4-bit Slot 0 + On-chip LDO VO4 3.3V) */
#define BOARD_SD_LDO_CHAN      4
#define BOARD_SD_LDO_MV        3300
#define BOARD_SD_CLK_GPIO      43
#define BOARD_SD_CMD_GPIO      44
#define BOARD_SD_D0_GPIO       39
#define BOARD_SD_D1_GPIO       40
#define BOARD_SD_D2_GPIO       41
#define BOARD_SD_D3_GPIO       42

/* OV02C10 2MP MIPI-CSI Camera (shared I2C bus) */
#define BOARD_OV02C10_I2C_ADDR 0x36
