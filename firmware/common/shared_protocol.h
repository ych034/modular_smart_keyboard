/*
 * Shared binary wire protocol for Host (AT32F405), Mod A (STM32G431),
 * RF nodes (nRF52840), and isolated HIL UART. Multi-byte fields are little-endian.
 */
#ifndef SMART_KEYBOARD_SHARED_PROTOCOL_H
#define SMART_KEYBOARD_SHARED_PROTOCOL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Portable 1-byte packing across MSVC, GCC, and Clang */
#define SK_PACKED_BEGIN _Pragma("pack(push, 1)")
#define SK_PACKED_END _Pragma("pack(pop)")

#define SK_PROTO_SOF0               0xAAu
#define SK_PROTO_SOF1               0x55u
#define SK_PROTO_VERSION            0x01u
#define SK_MAX_PAYLOAD_LEN          64u
#define SK_FRAME_HEADER_LEN         8u
#define SK_FRAME_CRC_LEN            2u
#define SK_FRAME_OVERHEAD           (SK_FRAME_HEADER_LEN + SK_FRAME_CRC_LEN)
#define SK_MAX_FRAME_LEN            (SK_FRAME_OVERHEAD + SK_MAX_PAYLOAD_LEN)

/* Protocol limits and hardware timing bounds */
#define SK_KEY_BYTES                12u    /* 96-bit shift register snapshot (12x 74HC165) */
#define SK_ESB_KEY_LEN              16u    /* 128-bit ESB link key */
#define SK_MODE_SWITCH_BUDGET_US    500u   /* Target link switch budget (< 0.5 ms) */
#define SK_RS485_LOSS_TIMEOUT_MS    100u   /* RS-485 link loss detection threshold */
#define SK_WIRELESS_HEAL_BUDGET_MS  200u   /* Max wireless failover recovery time */
#define SK_HIL_WDG_TIMEOUT_MS       500u   /* Auto-release timeout for HIL injection */
#define SK_ESB_IDLE_STEPDOWN_MS     3000u  /* Idle time before ESB rate step-down */
#define SK_ESB_SLEEP_MS             30000u /* Idle time before light-sleep polling */
#define SK_FOC_MAX_CURRENT_MA       450u   /* Thermal RMS current limit (0.45 A) */
#define SK_FOC_MAX_KD_MILLI         18u    /* Damping stability ceiling (0.018 N*m/(rad/s)) */

#define SK_HOST_RGB_KEYS            84u    /* Host matrix per-key SK6812MINI-E count */
#define SK_MOD_A_RGB_KEYS           16u    /* Mod A per-key SK6812MINI-E count */
#define SK_TOTAL_RGB_KEYS           100u   /* Combined host + Mod A per-key RGB count */
#define SK_RGB_HOST_CAP_MA          700u   /* Host wired RGB current ceiling */
#define SK_RGB_MOD_A_CAP_MA         150u   /* Mod A wired RGB current ceiling */
#define SK_RGB_HOST_WL_ECO_MA       150u   /* Host wireless eco daylight cap */
#define SK_RGB_HOST_WL_BAL_MA       300u   /* Host wireless balanced daylight cap */
#define SK_RGB_HOST_WL_SUN_MA       450u   /* Host wireless high-brightness daylight cap */
#define SK_RGB_HOST_WIRELESS_CAP_MA SK_RGB_HOST_WL_ECO_MA
#define SK_RGB_MOD_A_WIRELESS_CAP_MA 60u   /* Mod A wireless eco RGB current ceiling */
#define SK_RGB_MOD_A_WL_MID_MA      100u   /* Mod A wireless balanced RGB current ceiling */
#define SK_RGB_MOD_A_WL_MAX_MA      150u   /* Mod A wireless sunlight RGB current ceiling */
#define SK_RGB_WIRELESS_IDLE_OFF_MS 30000u /* Auto cut RGB rail after 30 s idle in wireless */
#define SK_RGB_LED_FULL_MA          40u    /* Peak RGB current per LED (~40 mA) */
#define SK_RGB_LED_FULL_W_MA        14u    /* Dedicated 4000K W channel current (~14 mA) */
#define SK_RGB_CHANNELS_GRBW        4u     /* 32-bit GRBW channel count per LED */
#define SK_RGB_CHUNK_LEDS           16u    /* Max RGB triplets carried per WebHID packet */
#define SK_RGB_CHUNK_GRBW_LEDS      12u    /* Max GRBW LEDs carried per 52 B WebHID packet */
#define SK_MOD_LEFT_RGB_KEYS        16u    /* Reserved left magnetic module RGB count */
#define SK_TOP_CARD1_RGB_KEYS       8u     /* Reserved top expansion slot 1 LED count */
#define SK_TOP_CARD2_RGB_KEYS       8u     /* Reserved top expansion slot 2 LED count */
#define SK_PORT4_TP_RGB_KEYS        16u    /* Reserved Port 4 RGB touchpad edge LED count */

#define SK_RGB_ZONE_HOST            (1u << 0)
#define SK_RGB_ZONE_MOD_A           (1u << 1)
#define SK_RGB_ZONE_MOD_LEFT        (1u << 2)
#define SK_RGB_ZONE_TOP1            (1u << 3)
#define SK_RGB_ZONE_TOP2            (1u << 4)
#define SK_RGB_ZONE_PORT4_TP        (1u << 5)

#define SK_BATT_RGB_CUTOFF_MV       3500u  /* Cut RGB rail below 3.50 V to protect battery */
#define SK_BATT_WIRED_THROTTLE_MV   3550u  /* Throttle wired RGB if battery drains on weak USB */
#define SK_BATT_FOC_CUTOFF_MV       3350u  /* Disable 8 V FOC boost below 3.35 V */
#define SK_BATT_SLEEP_CUTOFF_MV     3200u  /* Enter low-battery shutdown below 3.20 V */
#define SK_BLE_SLOT_COUNT           3u     /* Number of BLE host pairing slots (0..2) */
#define SK_USB_HANDSHAKE_TIMEOUT_MS 1500u  /* Trial USB enumeration window on VBUS plug-in */
#define SK_HIL_COOLDOWN_DEFAULT_MS  2000u  /* Default human-override cooldown before HIL resumes */
#define SK_HIL_COOLDOWN_MIN_MS      500u   /* Minimum non-zero HIL resume cooldown */
#define SK_HIL_COOLDOWN_MAX_MS      10000u /* Maximum HIL resume cooldown */
#define SK_ESB_MAX_WIRE_PAYLOAD     80u    /* nRF52840 ESB DPL payload size (>= 74 B wire frame) */
#define SK_HOTPLUG_DEBOUNCE_MS      50u    /* Magnetic/slot hot-plug settle time before power-on */
#define SK_RGB_TRANSITION_ATTACH_MS 1000u  /* Attach fade-out + directional sweep + phase lock */
#define SK_RGB_TRANSITION_DETACH_MS 300u   /* Detach edge fade-out duration */
#define SK_TP_DRIFT_HOLD_SAMPLES    20u    /* Steady low-variance samples for TrackPoint auto-zero */
#define SK_CFG_STORE_MAGIC          0x534Bu /* 'SK' config page header magic */
#define SK_CFG_STORE_VERSION        1u     /* Config schema version */

#define SK_DEBOUNCE_MIN_MS          1u     /* Minimum configurable eager debounce window */
#define SK_DEBOUNCE_DEFAULT_MS      5u     /* Default eager debounce window */
#define SK_DEBOUNCE_MAX_MS          25u    /* Maximum configurable eager debounce window */
#define SK_TP_DEADZONE_MAX          15u    /* Max TrackPoint deadzone threshold (counts) */
#define SK_KNOB_DEADZONE_MAX_MDEG   500u   /* Max FOC detent jitter deadzone (mdeg) */
#define SK_RS485_REDOCK_CONFIRM     3u     /* Consecutive valid frames required to re-dock */
#define SK_RS485_NOISE_TRIP_ERRS    5u     /* Consecutive CRC errors before wireless failover */

typedef enum {
    SK_NODE_HOST_AT32  = 1u,
    SK_NODE_MOD_A_G431 = 2u,
    SK_NODE_RF_HOST    = 3u,
    SK_NODE_RF_MOD_A   = 4u,
    SK_NODE_HIL_CTRL   = 5u
} sk_node_id_t;

typedef enum {
    SK_MODE_WIRED_8K = 0u,
    SK_MODE_ESB_2G4  = 1u,
    SK_MODE_BLE_5    = 2u
} sk_link_mode_t;

typedef enum {
    SK_ESB_RATE_1000HZ = 0u,
    SK_ESB_RATE_500HZ  = 1u, /* Default rate */
    SK_ESB_RATE_250HZ  = 2u,
    SK_ESB_RATE_125HZ  = 3u
} sk_esb_rate_t;

typedef enum {
    SK_MSG_HEARTBEAT         = 0x01u,
    SK_MSG_KEY_SNAPSHOT      = 0x10u,
    SK_MSG_MOD_A_EVENT       = 0x11u,
    SK_MSG_SYS_TELEMETRY     = 0x12u,
    SK_MSG_FOC_PROFILE       = 0x20u,
    SK_MSG_DUAL_KEY_SYNC     = 0x30u,
    SK_MSG_ESB_RATE_CFG      = 0x31u,
    SK_MSG_HIL_INJECT        = 0x40u,
    SK_MSG_WEBHID_CFG_SET    = 0x50u,
    SK_MSG_WEBHID_CFG_GET    = 0x51u,
    SK_MSG_WEBHID_CFG_ACK    = 0x52u,
    SK_MSG_KEYMAP_ENTRY      = 0x53u,
    SK_MSG_RGB_EFFECT_CFG    = 0x54u,
    SK_MSG_RGB_PER_KEY_FRAME = 0x55u,
    SK_MSG_DEVICE_INFO        = 0x56u,
    SK_MSG_CFG_COMMIT         = 0x57u,
    SK_MSG_FACTORY_RESET      = 0x58u,
    SK_MSG_RGB_TRANSITION     = 0x59u,
    SK_MSG_RGBW_PER_KEY_FRAME = 0x5Au,
    SK_MSG_SCREEN_CFG         = 0x5Bu,
    SK_MSG_EMERGENCY_RELEASE  = 0xFFu
} sk_msg_type_t;

typedef enum {
    SK_SCR_ROLE_SYSTEM_OVERVIEW = 0u,
    SK_SCR_ROLE_MOD_A_GUIDE     = 1u,
    SK_SCR_ROLE_FOC_TELEMETRY   = 2u,
    SK_SCR_ROLE_KEYMAP_LEGEND   = 3u,
    SK_SCR_ROLE_CUSTOM_WIDGET   = 4u
} sk_screen_role_t;

typedef enum {
    SK_RGB_WL_ECO_150MA      = 0u,
    SK_RGB_WL_BALANCED_300MA = 1u,
    SK_RGB_WL_SUNLIGHT_450MA = 2u
} sk_rgb_wl_tier_t;

typedef enum {
    SK_USB_HS_DETACHED            = 0u,
    SK_USB_HS_TRYING_ENUM         = 1u,
    SK_USB_HS_USB_ACTIVE          = 2u,
    SK_USB_HS_CHARGE_ONLY_FALLBACK = 3u
} sk_usb_hs_state_t;

typedef enum {
    SK_LINK_LED_OFF            = 0u,
    SK_LINK_LED_USB_TRY_BREATHE = 1u,
    SK_LINK_LED_USB_READY      = 2u,
    SK_LINK_LED_ESB_GREEN      = 3u,
    SK_LINK_LED_BLE_BLUE_PULSE = 4u,
    SK_LINK_LED_LOW_BATT_WARN  = 5u
} sk_link_led_mode_t;

typedef enum {
    SK_RGB_TRANS_IDLE        = 0u,
    SK_RGB_TRANS_FADE_OUT    = 1u,
    SK_RGB_TRANS_WAVE_SWEEP  = 2u,
    SK_RGB_TRANS_SYNC_LOCKED = 3u
} sk_rgb_trans_phase_t;

typedef enum {
    SK_OS_WINDOWS = 0u,
    SK_OS_MACOS   = 1u
} sk_os_mode_t;

typedef enum {
    SK_SOCD_OFF        = 0u,
    SK_SOCD_LAST_INPUT = 1u,
    SK_SOCD_NEUTRAL    = 2u
} sk_socd_mode_t;

typedef enum {
    SK_CHG_DISCHARGING = 0u,
    SK_CHG_CHARGING    = 1u,
    SK_CHG_FULL        = 2u,
    SK_CHG_FAULT       = 3u
} sk_charge_state_t;

typedef enum {
    SK_SYS_PWR_ACTIVE            = 0u,
    SK_SYS_PWR_IDLE_DIM          = 1u,
    SK_SYS_PWR_LIGHT_SLEEP       = 2u,
    SK_SYS_PWR_DEEP_SLEEP        = 3u,
    SK_SYS_PWR_LOW_BATT_SHUTDOWN = 4u
} sk_sys_pwr_state_t;

typedef enum {
    SK_HIL_STATE_DISARMED                = 0u,
    SK_HIL_STATE_ARMED_ACTIVE            = 1u,
    SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN = 2u,
    SK_HIL_STATE_KILL_LOCKED             = 3u
} sk_hil_state_t;

typedef enum {
    SK_HIL_LED_OFF            = 0u,
    SK_HIL_LED_FAST_BLINK_5HZ = 1u,
    SK_HIL_LED_SLOW_BLINK_1HZ = 2u,
    SK_HIL_LED_SOLID_ON       = 3u
} sk_hil_led_mode_t;

typedef enum {
    SK_TRANSPORT_USB_WIRED  = 0u,
    SK_TRANSPORT_ESB_DONGLE = 1u,
    SK_TRANSPORT_BLE_GATT   = 2u,
    SK_TRANSPORT_RS485      = 3u
} sk_transport_t;

typedef enum {
    SK_RGB_MODE_OFF            = 0u,
    SK_RGB_MODE_STATIC         = 1u,
    SK_RGB_MODE_BREATHE        = 2u,
    SK_RGB_MODE_RAINBOW_WAVE   = 3u,
    SK_RGB_MODE_KEY_RIPPLE     = 4u,
    SK_RGB_MODE_KNOB_HALO      = 5u,
    SK_RGB_MODE_AUDIO_FFT      = 6u,
    SK_RGB_MODE_CUSTOM_PER_KEY = 7u
} sk_rgb_mode_t;

/* Status bitmask shared by sk_key_snapshot_t and sk_hil_inject_t */
#define SK_FLAG_ALL_RELEASE       (1u << 0)
#define SK_FLAG_KILL_SW_ACTIVE    (1u << 1)
#define SK_FLAG_CHARGING          (1u << 2)
#define SK_FLAG_MOD_A_DOCKED      (1u << 3)
#define SK_FLAG_RGB_ON            (1u << 4)
#define SK_FLAG_HIL_ACTIVE        (1u << 5)
#define SK_FLAG_HIL_COOLDOWN      (1u << 6)
#define SK_FLAG_WIN_LOCK          (1u << 7)

/* Host keyboard lock-LED indicators and physical expansion slot presence mask */
#define SK_LOCK_CAPS              (1u << 0)
#define SK_LOCK_NUM               (1u << 1)
#define SK_LOCK_SCROLL            (1u << 2)
#define SK_LOCK_WIN               (1u << 3)
#define SK_LOCK_FN                (1u << 4)

#define SK_SLOT_LEFT_MAG          (1u << 0)
#define SK_SLOT_RIGHT_MAG         (1u << 1)
#define SK_SLOT_TOP1              (1u << 2)
#define SK_SLOT_TOP2              (1u << 3)
#define SK_SLOT_PORT4             (1u << 4)

SK_PACKED_BEGIN

typedef struct {
    uint8_t sof0;
    uint8_t sof1;
    uint8_t ver;
    uint8_t msg_type;
    uint8_t src_node;
    uint8_t dst_node;
    uint8_t seq;
    uint8_t payload_len;
} sk_frame_hdr_t;

typedef struct {
    uint8_t key_bitmap[SK_KEY_BYTES];
    int8_t  mouse_dx;
    int8_t  mouse_dy;
    int8_t  wheel_delta;
    uint8_t flags;
} sk_key_snapshot_t;

typedef struct {
    uint16_t keypad_bitmap;
    int16_t  detent_delta;
    uint16_t angle_mdeg; /* Mechanical angle in 0.01 deg units (0..35999) */
    uint16_t vmotor_mv;  /* Motor supply voltage in mV (~8000 mV when boosted) */
    uint8_t  foc_mode;
    uint8_t  flags;
} sk_mod_a_event_t;

typedef struct {
    uint8_t  mode_id;
    uint8_t  detent_count;
    uint16_t kd_milli;        /* Damping in milli-N*m/(rad/s), clamped <= SK_FOC_MAX_KD_MILLI */
    uint16_t max_current_ma;  /* RMS current cap, clamped <= SK_FOC_MAX_CURRENT_MA */
    uint16_t stiffness_milli;
} sk_foc_profile_t;

typedef struct {
    uint8_t  host_local_key[SK_ESB_KEY_LEN];
    uint8_t  dongle_shared_key[SK_ESB_KEY_LEN];
    uint8_t  tdma_slot_id;
    uint8_t  rf_channel;
    uint16_t key_epoch;
} sk_dual_key_sync_t;

typedef struct {
    uint8_t base_rate; /* sk_esb_rate_t */
    uint8_t reserved;
} sk_esb_rate_cfg_t;

typedef struct {
    uint8_t key_bitmap[SK_KEY_BYTES];
    int8_t  mouse_dx;
    int8_t  mouse_dy;
    int8_t  wheel_delta;
    uint8_t flags;
} sk_hil_inject_t;

typedef struct {
    uint16_t usb_poll_hz;
    uint16_t esb_rate_hz;
    uint16_t knob_deadzone_mdeg;
    uint16_t hil_cooldown_ms; /* 0 = manual rearm required, 500..10000 = auto resume */
    uint8_t  debounce_ms;
    uint8_t  tp_deadzone;
    uint8_t  tp_sensitivity_q4;
    uint8_t  nkro_enable;
    uint8_t  rgb_brightness_pct;
    uint8_t  wireless_rgb_en;
    uint8_t  wireless_rgb_tier; /* sk_rgb_wl_tier_t */
    uint8_t  os_mode;
    uint8_t  ble_slot;
    uint8_t  socd_mode;
    uint8_t  win_lock;
    uint8_t  fn_lock;
} sk_device_cfg_t;

typedef struct {
    uint8_t  layer;
    uint8_t  key_index;
    uint16_t keycode;
    uint8_t  flags;
    uint8_t  reserved;
} sk_keymap_entry_t;

typedef struct {
    uint8_t  zone_mask;
    uint8_t  mode;
    uint8_t  speed;
    uint8_t  brightness;
    uint8_t  primary_r;
    uint8_t  primary_g;
    uint8_t  primary_b;
    uint8_t  primary_w;   /* Dedicated 4000K natural daylight white channel */
    uint8_t  secondary_r;
    uint8_t  secondary_g;
    uint8_t  secondary_b;
    uint8_t  secondary_w;
    uint8_t  color_mode;  /* 0 = legacy 24-bit RGB, 1 = 32-bit GRBW (4000K) */
    uint8_t  reserved;
    uint16_t frame_ms;
} sk_rgb_effect_cfg_t;

typedef struct {
    uint8_t start_index;
    uint8_t led_count;
    uint8_t apply_immediately;
    uint8_t reserved;
    uint8_t rgb_triplets[SK_RGB_CHUNK_LEDS * 3u];
} sk_rgb_chunk_t;

typedef struct {
    uint8_t  start_index;
    uint8_t  led_count;
    uint8_t  apply_immediately;
    uint8_t  zone_id;
    uint8_t  grbw_quads[SK_RGB_CHUNK_GRBW_LEDS * SK_RGB_CHANNELS_GRBW];
} sk_rgbw_chunk_t;

typedef struct {
    uint32_t anim_phase_ms;
    uint16_t duration_ms;
    uint8_t  zone_mask;
    uint8_t  slot_origin_mask;
    uint8_t  attach;      /* 1 = attach wave + sync, 0 = detach fade */
    uint8_t  effect_mode;
    uint8_t  brightness;
    uint8_t  reserved;
} sk_rgb_transition_t;

typedef struct {
    uint16_t host_vbatt_mv;
    uint16_t mod_vbatt_mv;
    uint16_t usb_poll_hz;
    uint16_t esb_rate_hz;
    uint16_t hil_cooldown_rem_ms;
    uint8_t  host_soc_pct;
    uint8_t  mod_soc_pct;
    uint8_t  host_chg_state;
    uint8_t  mod_chg_state;
    uint8_t  link_mode;
    uint8_t  ble_slot;
    uint8_t  os_mode;
    uint8_t  active_layer;
    uint8_t  sys_pwr_state;
    uint8_t  hil_state;
    uint8_t  foc_mode;
    uint8_t  lock_leds;
    uint8_t  slot_mask;
    uint8_t  rgb_flags;
} sk_sys_telemetry_t;

typedef struct {
    uint16_t cap_flags;
    uint16_t max_wire_frame;
    uint8_t  proto_ver;
    uint8_t  hw_rev;
    uint8_t  fw_major;
    uint8_t  fw_minor;
    uint8_t  fw_patch;
    uint8_t  slot_mask;
    uint8_t  ble_slots_total;
    uint8_t  reserved;
} sk_device_info_t;

typedef struct {
    uint32_t        seq;
    uint16_t        magic;
    uint8_t         version;
    uint8_t         reserved;
    sk_device_cfg_t cfg;
    uint16_t        crc16;
} sk_cfg_page_t;

typedef struct {
    uint8_t host_role;           /* sk_screen_role_t */
    uint8_t mod_a_role;          /* sk_screen_role_t */
    uint8_t host_brightness_pct;
    uint8_t mod_a_brightness_pct;
    uint8_t popup_ms_x100;       /* 20 => 2000 ms popup window */
    uint8_t dirty_fps_cap;       /* Event-driven dirty-rect max FPS (1..60) */
    uint8_t flags;
    uint8_t reserved;
} sk_screen_cfg_t;

SK_PACKED_END

_Static_assert(sizeof(sk_frame_hdr_t) == 8u, "sk_frame_hdr_t must be 8 bytes");
_Static_assert(sizeof(sk_key_snapshot_t) == 16u, "sk_key_snapshot_t must be 16 bytes");
_Static_assert(sizeof(sk_mod_a_event_t) == 10u, "sk_mod_a_event_t must be 10 bytes");
_Static_assert(sizeof(sk_foc_profile_t) == 8u, "sk_foc_profile_t must be 8 bytes");
_Static_assert(sizeof(sk_dual_key_sync_t) == 36u, "sk_dual_key_sync_t must be 36 bytes");
_Static_assert(sizeof(sk_esb_rate_cfg_t) == 2u, "sk_esb_rate_cfg_t must be 2 bytes");
_Static_assert(sizeof(sk_hil_inject_t) == 16u, "sk_hil_inject_t must be 16 bytes");
_Static_assert(sizeof(sk_device_cfg_t) == 20u, "sk_device_cfg_t must be 20 bytes");
_Static_assert(sizeof(sk_keymap_entry_t) == 6u, "sk_keymap_entry_t must be 6 bytes");
_Static_assert(sizeof(sk_rgb_effect_cfg_t) == 16u, "sk_rgb_effect_cfg_t must be 16 bytes");
_Static_assert(sizeof(sk_rgb_chunk_t) == 52u, "sk_rgb_chunk_t must be 52 bytes");
_Static_assert(sizeof(sk_rgbw_chunk_t) == 52u, "sk_rgbw_chunk_t must be 52 bytes");
_Static_assert(sizeof(sk_rgb_transition_t) == 12u, "sk_rgb_transition_t must be 12 bytes");
_Static_assert(sizeof(sk_sys_telemetry_t) == 24u, "sk_sys_telemetry_t must be 24 bytes");
_Static_assert(sizeof(sk_device_info_t) == 12u, "sk_device_info_t must be 12 bytes");
_Static_assert(sizeof(sk_cfg_page_t) == 30u, "sk_cfg_page_t must be 30 bytes");
_Static_assert(sizeof(sk_screen_cfg_t) == 8u, "sk_screen_cfg_t must be 8 bytes");

typedef enum {
    SK_PARSE_WAIT_SOF0 = 0u,
    SK_PARSE_WAIT_SOF1 = 1u,
    SK_PARSE_READ_HDR  = 2u,
    SK_PARSE_READ_BODY = 3u
} sk_parse_state_t;

typedef struct {
    sk_parse_state_t state;
    uint8_t          buf[SK_MAX_FRAME_LEN];
    uint16_t         idx;
    uint16_t         expected_len;
    uint32_t         frames_ok;
    uint32_t         crc_errors;
    uint32_t         len_errors;
} sk_parser_t;

typedef struct {
    sk_frame_hdr_t hdr;
    uint8_t        payload[SK_MAX_PAYLOAD_LEN];
    uint16_t       crc_rx;
} sk_frame_t;

/* CRC16-CCITT (poly 0x1021, init 0xFFFF). */
uint16_t sk_crc16_ccitt(const uint8_t *data, size_t len);

/* Encode a complete wire frame into out_buf. Returns total bytes or 0 on error. */
size_t sk_frame_encode(
    uint8_t        msg_type,
    uint8_t        src_node,
    uint8_t        dst_node,
    uint8_t        seq,
    const void    *payload,
    uint8_t        payload_len,
    uint8_t       *out_buf,
    size_t         out_cap);

void sk_parser_init(sk_parser_t *parser);

/* Reset partial frame state (e.g. on UART IDLE timeout) while preserving error counters. */
void sk_parser_reset(sk_parser_t *parser);

/* Feed one byte from UART/RS-485 RX stream; returns true when out_frame is valid. */
bool sk_parser_feed(sk_parser_t *parser, uint8_t byte, sk_frame_t *out_frame);

/* Compute dropped-frame count between 8-bit wrapping sequence numbers. */
uint8_t sk_seq_gap(uint8_t prev_seq, uint8_t cur_seq);

#ifdef __cplusplus
}
#endif

#endif /* SMART_KEYBOARD_SHARED_PROTOCOL_H */
