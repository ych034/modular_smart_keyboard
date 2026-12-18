/* Hardware-independent routing, safety, failover, and polling state machines. */
#ifndef SMART_KEYBOARD_PROTOCOL_CORE_H
#define SMART_KEYBOARD_PROTOCOL_CORE_H

#include "shared_protocol.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Tri-mode HID link router (emits all-zero release before switching links or BLE slots) */
typedef struct {
    sk_link_mode_t active_mode;
    uint8_t        ble_slot;
    sk_os_mode_t   os_mode;
    uint8_t        last_sent_keys[SK_KEY_BYTES];
    uint32_t       last_switch_us;
    uint32_t       release_frames_emitted;
    uint32_t       switch_count;
} sk_mode_router_t;

void sk_router_init(sk_mode_router_t *router, sk_link_mode_t initial_mode);

/* Switch transport link; populates out_release_report if keys were active on the old link. */
void sk_router_switch_mode(
    sk_mode_router_t  *router,
    sk_link_mode_t     new_mode,
    uint32_t           now_us,
    sk_key_snapshot_t *out_release_report,
    bool              *out_need_release);

/* Switch BLE host pairing slot (0..2); emits release on active keys if already in BLE mode. */
bool sk_router_set_ble_slot(
    sk_mode_router_t  *router,
    uint8_t            new_slot,
    uint32_t           now_us,
    sk_key_snapshot_t *out_release_report,
    bool              *out_need_release);

bool sk_router_set_os_mode(sk_mode_router_t *router, sk_os_mode_t os_mode);

void sk_router_commit_report(sk_mode_router_t *router, const uint8_t keys[SK_KEY_BYTES]);

/* Isolated HIL automation gate (4-state: kill switch, human override + cooldown, 500 ms watchdog) */
typedef struct {
    sk_hil_state_t state;
    bool           kill_switch_active;
    bool           armed;
    bool           human_active;
    uint16_t       cooldown_ms; /* 0 = manual rearm after override; 500..10000 = auto resume */
    uint8_t        hil_keys[SK_KEY_BYTES];
    int8_t         mouse_dx;
    int8_t         mouse_dy;
    int8_t         wheel_delta;
    uint32_t       last_rx_ms;
    uint32_t       human_release_ms;
    uint32_t       emergency_releases;
    uint32_t       watchdog_releases;
    uint32_t       human_overrides;
    uint32_t       rejected_frames;
} sk_hil_gate_t;

void sk_hil_init(sk_hil_gate_t *gate, uint32_t now_ms);

void sk_hil_set_cooldown_ms(sk_hil_gate_t *gate, uint16_t cooldown_ms);

void sk_hil_set_kill_switch(
    sk_hil_gate_t *gate,
    bool           killed,
    uint32_t       now_ms,
    bool          *out_emergency_release);

bool sk_hil_rearm(sk_hil_gate_t *gate, uint32_t now_ms);

/* Notify gate of physical user input (0 ms preemption clears HIL keys and starts cooldown). */
void sk_hil_on_human_input(
    sk_hil_gate_t *gate,
    bool           human_active,
    uint32_t       now_ms,
    bool          *out_hil_cleared);

bool sk_hil_ingest_frame(
    sk_hil_gate_t         *gate,
    const sk_hil_inject_t *inject,
    uint32_t               now_ms);

void sk_hil_tick(sk_hil_gate_t *gate, uint32_t now_ms, bool *out_wdg_release);

sk_hil_led_mode_t sk_hil_get_led_mode(const sk_hil_gate_t *gate);
uint16_t          sk_hil_cooldown_remaining_ms(const sk_hil_gate_t *gate, uint32_t now_ms);

void sk_hil_merge_keys(
    const uint8_t        phys_keys[SK_KEY_BYTES],
    const sk_hil_gate_t *gate,
    uint8_t              out_merged[SK_KEY_BYTES]);

/* Mod A magnetic RS-485 link & wireless failover state machine */
typedef enum {
    SK_MOD_DETACHED           = 0u,
    SK_MOD_DOCKED_RS485       = 1u,
    SK_MOD_FAILOVER_PENDING   = 2u,
    SK_MOD_WIRELESS_DONGLE    = 3u,
    SK_MOD_WIRELESS_HOST_MPSL = 4u
} sk_mod_link_state_t;

typedef struct {
    sk_mod_link_state_t state;
    bool                has_valid_keys;
    uint8_t             host_local_key[SK_ESB_KEY_LEN];
    uint8_t             dongle_shared_key[SK_ESB_KEY_LEN];
    uint8_t             tdma_slot_id;
    uint8_t             rf_channel;
    uint16_t            key_epoch;
    uint16_t            mod_keypad_bitmap;
    uint32_t            last_rs485_ms;
    uint32_t            failover_start_ms;
    uint32_t            last_heal_duration_ms;
    uint32_t            heal_count;
    uint32_t            failover_timeouts;
    uint8_t             redock_good_frames;
    uint8_t             consecutive_crc_errs;
    uint32_t            noise_failovers;
} sk_mod_link_t;

void sk_mod_link_init(sk_mod_link_t *link);

bool sk_mod_on_rs485_sync(
    sk_mod_link_t            *link,
    const sk_dual_key_sync_t *sync_pkt,
    uint32_t                  now_ms);

void sk_mod_on_rs485_event(
    sk_mod_link_t          *link,
    const sk_mod_a_event_t *evt,
    uint32_t                now_ms);

void sk_mod_on_rs485_crc_error(
    sk_mod_link_t *link,
    uint32_t       now_ms,
    bool          *out_clear_mod_keys);

void sk_mod_tick(
    sk_mod_link_t *link,
    sk_link_mode_t host_mode,
    uint32_t       now_ms,
    bool          *out_clear_mod_keys);

bool sk_mod_on_wireless_ack(
    sk_mod_link_t *link,
    sk_link_mode_t host_mode,
    uint32_t       now_ms);

/* Adaptive ESB polling scheduler (1000/500/250/125 Hz, 3 s step-down, 30 s sleep) */
typedef enum {
    SK_PWR_ACTIVE    = 0u,
    SK_PWR_STEPDOWN  = 1u,
    SK_PWR_SLEEP     = 2u
} sk_esb_pwr_state_t;

typedef struct {
    sk_esb_rate_t      base_rate;
    sk_esb_pwr_state_t pwr_state;
    uint16_t           effective_hz;
    uint32_t           last_activity_ms;
} sk_esb_sched_t;

void sk_esb_sched_init(sk_esb_sched_t *sched, uint32_t now_ms);
bool sk_esb_sched_set_rate(sk_esb_sched_t *sched, uint8_t rate_enum, uint32_t now_ms);
void sk_esb_sched_on_activity(sk_esb_sched_t *sched, uint32_t now_ms);
void sk_esb_sched_tick(sk_esb_sched_t *sched, uint32_t now_ms);

/* FOC profile clamp (Kd <= 0.018 N*m/(rad/s), I_rms <= 450 mA) */
bool sk_foc_sanitize_profile(sk_foc_profile_t *prof);

/* 96-bit eager debouncer (instant trigger on valid edge, per-key lockout against chatter) */
typedef struct {
    uint8_t  stable[SK_KEY_BYTES];
    uint8_t  locking[SK_KEY_BYTES];
    uint32_t edge_ms[SK_KEY_BYTES * 8u];
    uint8_t  debounce_ms;
    uint32_t bounce_suppressed_count;
} sk_debounce_t;

void sk_debounce_init(sk_debounce_t *db, uint8_t debounce_ms);
void sk_debounce_set_ms(sk_debounce_t *db, uint8_t debounce_ms);
void sk_debounce_update(
    sk_debounce_t *db,
    const uint8_t  raw_keys[SK_KEY_BYTES],
    uint32_t       now_ms,
    uint8_t        out_stable[SK_KEY_BYTES]);

/* Smooth linear deadzone & WebHID device configuration sanitizer */
int8_t  sk_apply_deadzone_i8(int8_t raw, uint8_t deadzone);
int16_t sk_apply_deadzone_i16(int16_t raw, uint16_t deadzone);
bool    sk_cfg_sanitize(sk_device_cfg_t *cfg);

/* 103-key RGB automatic current-cap scaler */
uint32_t sk_rgb_apply_current_cap(
    const uint8_t *in_rgb,
    uint8_t       *out_rgb,
    uint8_t        led_count,
    uint8_t        brightness_pct,
    uint16_t       cap_ma);

/* Dual-priority coalescing TX arbiter (high-priority HID/FOC vs. low-priority RGB/OLED) */
#define SK_TX_LO_QUEUE_CAP 4u

typedef struct {
    bool          has_hi;
    sk_msg_type_t hi_type;
    uint8_t       hi_len;
    uint8_t       hi_payload[SK_MAX_PAYLOAD_LEN];
    uint32_t      hi_coalesced_count;

    uint8_t       lo_head;
    uint8_t       lo_tail;
    uint8_t       lo_count;
    sk_msg_type_t lo_type[SK_TX_LO_QUEUE_CAP];
    uint8_t       lo_len[SK_TX_LO_QUEUE_CAP];
    uint8_t       lo_payload[SK_TX_LO_QUEUE_CAP][SK_MAX_PAYLOAD_LEN];
    uint32_t      lo_dropped_count;
} sk_tx_arbiter_t;

void sk_tx_arbiter_init(sk_tx_arbiter_t *arb);
bool sk_tx_submit_hi(
    sk_tx_arbiter_t *arb,
    sk_msg_type_t    type,
    const uint8_t   *payload,
    uint8_t          len);
bool sk_tx_submit_lo(
    sk_tx_arbiter_t *arb,
    sk_msg_type_t    type,
    const uint8_t   *payload,
    uint8_t          len);
bool sk_tx_pop(
    sk_tx_arbiter_t *arb,
    sk_msg_type_t   *out_type,
    uint8_t         *out_payload,
    uint8_t         *out_len);

/* Dynamic QoS load shedder (protects 8 kHz key scan / 10 kHz FOC under multi-event bursts) */
#define SK_QOS_HOLD_MS 500u

typedef enum {
    SK_QOS_NORMAL    = 0u,
    SK_QOS_BUSY      = 1u,
    SK_QOS_SATURATED = 2u
} sk_qos_level_t;

typedef struct {
    sk_qos_level_t level;
    uint8_t        rgb_fps;
    uint8_t        oled_fps;
    uint8_t        audio_bins;
    uint8_t        scan_preserved;
    uint32_t       last_upgrade_ms;
} sk_qos_sched_t;

void sk_qos_init(sk_qos_sched_t *qos, uint32_t now_ms);
void sk_qos_update(
    sk_qos_sched_t *qos,
    uint8_t         events_per_ms,
    uint8_t         tx_queue_depth,
    uint32_t        now_ms);

/* Per-source key bitmap merger (isolates host, Mod A, HIL, and auxiliary slots) */
typedef enum {
    SK_SRC_HOST_PHYS = 0u,
    SK_SRC_MOD_A     = 1u,
    SK_SRC_HIL       = 2u,
    SK_SRC_AUX       = 3u,
    SK_SRC_COUNT     = 4u
} sk_key_source_t;

typedef struct {
    uint8_t src_bitmap[SK_SRC_COUNT][SK_KEY_BYTES];
} sk_key_merger_t;

void sk_merger_init(sk_key_merger_t *merger);
void sk_merger_set_source(
    sk_key_merger_t *merger,
    sk_key_source_t  src,
    const uint8_t    keys[SK_KEY_BYTES]);
void sk_merger_clear_source(sk_key_merger_t *merger, sk_key_source_t src);
void sk_merger_compose(const sk_key_merger_t *merger, uint8_t out_keys[SK_KEY_BYTES]);

/* Wired / wireless RGB power rail (VSYS + AO3401A) and current-cap arbiter */
typedef struct {
    bool     rail_enable;
    uint16_t effective_cap_ma;
} sk_rgb_power_decision_t;

sk_rgb_power_decision_t sk_rgb_power_policy(
    sk_link_mode_t link_mode,
    bool           wireless_rgb_en,
    uint32_t       idle_ms,
    uint16_t       vbatt_mv,
    bool           is_mod_a);

/* Global system power state machine & tiered low-battery protection */
typedef struct {
    sk_sys_pwr_state_t state;
    bool               rgb_allowed;
    bool               foc_boost_allowed;
    bool               screen_on;
    uint16_t           host_vbatt_mv;
    uint16_t           mod_vbatt_mv;
} sk_power_mgr_t;

void sk_power_init(sk_power_mgr_t *mgr);
void sk_power_update(
    sk_power_mgr_t *mgr,
    bool            usb_vbus_present,
    uint32_t        idle_ms,
    uint16_t        host_vbatt_mv,
    uint16_t        mod_vbatt_mv);

/* Multi-transport WebHID / protocol frame fit verification */
bool sk_transport_can_carry_frame(sk_transport_t transport, size_t frame_len);

/* A/B dual-page Flash configuration store (power-loss rollback + factory fallback) */
typedef struct {
    sk_cfg_page_t page_a;
    sk_cfg_page_t page_b;
    uint32_t      active_seq;
    uint8_t       active_slot; /* 0 = page_a, 1 = page_b, 255 = defaults */
    uint32_t      rollback_count;
} sk_cfg_store_t;

void sk_cfg_defaults(sk_device_cfg_t *cfg);
void sk_cfg_store_init(sk_cfg_store_t *store);
bool sk_cfg_store_commit(sk_cfg_store_t *store, const sk_device_cfg_t *cfg);
bool sk_cfg_store_load(sk_cfg_store_t *store, sk_device_cfg_t *out_cfg);

/* Trial USB enumeration handshake on VBUS plug-in (keeps wireless on timeout) */
typedef struct {
    sk_usb_hs_state_t state;
    bool              vbus_present;
    bool              usb_configured;
    uint32_t          vbus_rise_ms;
    sk_link_mode_t    fallback_mode;
} sk_usb_handshake_t;

void sk_usb_hs_init(sk_usb_handshake_t *hs);
void sk_usb_hs_on_vbus(
    sk_usb_handshake_t *hs,
    bool                vbus_present,
    sk_mode_router_t   *router,
    uint32_t            now_ms,
    sk_key_snapshot_t  *out_rel,
    bool               *out_need_rel);
void sk_usb_hs_on_enumerated(
    sk_usb_handshake_t *hs,
    sk_mode_router_t   *router,
    uint32_t            now_us,
    sk_key_snapshot_t  *out_rel,
    bool               *out_need_rel);
void sk_usb_hs_tick(sk_usb_handshake_t *hs, uint32_t now_ms);
sk_link_led_mode_t sk_usb_hs_get_link_led(
    const sk_usb_handshake_t *hs,
    sk_link_mode_t            link_mode,
    uint16_t                  host_vbatt_mv);

/* Extended RGBW power/current policy (supports wireless 3 tiers + wired drain throttle) */
typedef struct {
    bool     rail_enable;
    bool     pause_side_charge;
    uint16_t effective_cap_ma;
} sk_rgb_power_policy_ex_t;

sk_rgb_power_policy_ex_t sk_rgb_power_policy_ex(
    sk_link_mode_t   link_mode,
    bool             wireless_rgb_en,
    sk_rgb_wl_tier_t tier,
    uint32_t         idle_ms,
    uint16_t         vbatt_mv,
    bool             wired_net_discharging,
    bool             is_mod_a);

uint32_t sk_rgbw_apply_current_cap(
    const uint8_t *in_grbw,
    uint8_t       *out_grbw,
    uint8_t        led_count,
    uint8_t        brightness_pct,
    uint16_t       cap_ma);

/* Unified attach/detach module RGB transition & global animation phase lock */
typedef struct {
    sk_rgb_trans_phase_t phase;
    bool                 attach;
    uint8_t              slot_origin_mask;
    uint8_t              zone_mask;
    uint8_t              brightness_scale_pct;
    uint32_t             start_ms;
    uint16_t             duration_ms;
    uint32_t             anim_phase_ms;
} sk_rgb_trans_t;

void sk_rgb_trans_init(sk_rgb_trans_t *tr);
void sk_rgb_trans_trigger(
    sk_rgb_trans_t *tr,
    bool            attach,
    uint8_t         slot_origin_mask,
    uint8_t         zone_mask,
    uint32_t        now_ms,
    uint32_t        master_phase_ms);
void sk_rgb_trans_tick(
    sk_rgb_trans_t       *tr,
    uint32_t              now_ms,
    sk_rgb_transition_t  *out_pkt,
    bool                 *out_emit_sync);

/* TrackPoint adaptive thermal-drift auto-zero + smooth deadzone */
typedef struct {
    int16_t  bias_x;
    int16_t  bias_y;
    int8_t   cand_x;
    int8_t   cand_y;
    uint8_t  steady_count;
    uint8_t  deadzone;
    uint32_t autozero_updates;
} sk_tp_drift_t;

void sk_tp_drift_init(sk_tp_drift_t *tp, uint8_t deadzone);
void sk_tp_drift_reset(sk_tp_drift_t *tp);
void sk_tp_drift_filter(
    sk_tp_drift_t *tp,
    int8_t         raw_dx,
    int8_t         raw_dy,
    int8_t        *out_dx,
    int8_t        *out_dy);

/* Fn Lock key-behavior helper & dual-screen role/event-driven dirty-rect scheduler */
bool sk_fn_lock_is_media_active(bool fn_lock, bool fn_held);
void sk_screen_cfg_defaults(sk_screen_cfg_t *cfg);
bool sk_screen_cfg_sanitize(sk_screen_cfg_t *cfg);

typedef struct {
    uint32_t dirty_mask;
    uint32_t last_flush_ms;
    uint32_t popup_start_ms;
    uint16_t popup_duration_ms;
    uint8_t  fps_cap;
    bool     popup_active;
    bool     has_flushed;
} sk_screen_dirty_t;

void sk_screen_dirty_init(sk_screen_dirty_t *scr, uint8_t fps_cap);
void sk_screen_mark_dirty(sk_screen_dirty_t *scr, uint32_t region_mask);
void sk_screen_trigger_popup(
    sk_screen_dirty_t *scr,
    uint32_t           region_mask,
    uint16_t           duration_ms,
    uint32_t           now_ms);
bool sk_screen_should_flush(
    sk_screen_dirty_t *scr,
    uint32_t           now_ms,
    uint32_t          *out_flushed_mask);

#ifdef __cplusplus
}
#endif

#endif /* SMART_KEYBOARD_PROTOCOL_CORE_H */
