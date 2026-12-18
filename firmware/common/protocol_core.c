#include "protocol_core.h"

#include <string.h>

static bool any_byte_nonzero(const uint8_t *buf, size_t len)
{
    size_t i;
    for (i = 0u; i < len; ++i) {
        if (buf[i] != 0u) {
            return true;
        }
    }
    return false;
}

static bool any_key_nonzero(const uint8_t keys[SK_KEY_BYTES])
{
    return any_byte_nonzero(keys, SK_KEY_BYTES);
}

static uint16_t read_u16_le(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static void write_u16_le(uint8_t *p, uint16_t val)
{
    p[0] = (uint8_t)(val & 0xFFu);
    p[1] = (uint8_t)((val >> 8) & 0xFFu);
}

static uint16_t esb_rate_to_hz(sk_esb_rate_t rate)
{
    switch (rate) {
    case SK_ESB_RATE_1000HZ:
        return 1000u;
    case SK_ESB_RATE_500HZ:
        return 500u;
    case SK_ESB_RATE_250HZ:
        return 250u;
    case SK_ESB_RATE_125HZ:
        return 125u;
    default:
        return 500u;
    }
}

uint16_t sk_crc16_ccitt(const uint8_t *data, size_t len)
{
    uint16_t crc = 0xFFFFu;
    size_t i;
    uint8_t bit;

    if (data == NULL) {
        return crc;
    }

    for (i = 0u; i < len; ++i) {
        crc ^= (uint16_t)((uint16_t)data[i] << 8);
        for (bit = 0u; bit < 8u; ++bit) {
            if ((crc & 0x8000u) != 0u) {
                crc = (uint16_t)((crc << 1) ^ 0x1021u);
            } else {
                crc = (uint16_t)(crc << 1);
            }
        }
    }
    return crc;
}

size_t sk_frame_encode(
    uint8_t        msg_type,
    uint8_t        src_node,
    uint8_t        dst_node,
    uint8_t        seq,
    const void    *payload,
    uint8_t        payload_len,
    uint8_t       *out_buf,
    size_t         out_cap)
{
    sk_frame_hdr_t hdr;
    size_t total_len;
    uint16_t crc;

    if (out_buf == NULL) {
        return 0u;
    }
    if (payload_len > SK_MAX_PAYLOAD_LEN) {
        return 0u;
    }
    if ((payload_len > 0u) && (payload == NULL)) {
        return 0u;
    }

    total_len = (size_t)SK_FRAME_OVERHEAD + (size_t)payload_len;
    if (out_cap < total_len) {
        return 0u;
    }

    hdr.sof0 = SK_PROTO_SOF0;
    hdr.sof1 = SK_PROTO_SOF1;
    hdr.ver = SK_PROTO_VERSION;
    hdr.msg_type = msg_type;
    hdr.src_node = src_node;
    hdr.dst_node = dst_node;
    hdr.seq = seq;
    hdr.payload_len = payload_len;

    memcpy(out_buf, &hdr, SK_FRAME_HEADER_LEN);
    if (payload_len > 0u) {
        memcpy(out_buf + SK_FRAME_HEADER_LEN, payload, payload_len);
    }

    /* CRC covers ver..payload_len plus payload (excludes SOF0/SOF1) and is stored little-endian. */
    crc = sk_crc16_ccitt(out_buf + 2u, (size_t)(SK_FRAME_HEADER_LEN - 2u) + (size_t)payload_len);
    write_u16_le(&out_buf[SK_FRAME_HEADER_LEN + payload_len], crc);

    return total_len;
}

void sk_parser_init(sk_parser_t *parser)
{
    if (parser == NULL) {
        return;
    }
    memset(parser, 0, sizeof(*parser));
    parser->state = SK_PARSE_WAIT_SOF0;
}

void sk_parser_reset(sk_parser_t *parser)
{
    if (parser == NULL) {
        return;
    }
    parser->state = SK_PARSE_WAIT_SOF0;
    parser->idx = 0u;
    parser->expected_len = 0u;
}

uint8_t sk_seq_gap(uint8_t prev_seq, uint8_t cur_seq)
{
    return (uint8_t)(cur_seq - (uint8_t)(prev_seq + 1u));
}

bool sk_parser_feed(sk_parser_t *parser, uint8_t byte, sk_frame_t *out_frame)
{
    uint16_t rx_crc;
    uint16_t calc_crc;
    uint8_t payload_len;

    if ((parser == NULL) || (out_frame == NULL)) {
        return false;
    }

    switch (parser->state) {
    case SK_PARSE_WAIT_SOF0:
        if (byte == SK_PROTO_SOF0) {
            parser->buf[0] = byte;
            parser->idx = 1u;
            parser->state = SK_PARSE_WAIT_SOF1;
        }
        return false;

    case SK_PARSE_WAIT_SOF1:
        if (byte == SK_PROTO_SOF1) {
            parser->buf[1] = byte;
            parser->idx = 2u;
            parser->state = SK_PARSE_READ_HDR;
        } else if (byte == SK_PROTO_SOF0) {
            /* Keep resynced if a stray 0xAA precedes the real 0xAA 0x55 preamble. */
            parser->buf[0] = byte;
            parser->idx = 1u;
        } else {
            parser->state = SK_PARSE_WAIT_SOF0;
            parser->idx = 0u;
        }
        return false;

    case SK_PARSE_READ_HDR:
        parser->buf[parser->idx++] = byte;
        if (parser->idx == SK_FRAME_HEADER_LEN) {
            payload_len = parser->buf[7];
            if ((parser->buf[2] != SK_PROTO_VERSION) || (payload_len > SK_MAX_PAYLOAD_LEN)) {
                parser->len_errors++;
                parser->state = SK_PARSE_WAIT_SOF0;
                parser->idx = 0u;
                return false;
            }
            parser->expected_len = (uint16_t)(SK_FRAME_OVERHEAD + (uint16_t)payload_len);
            parser->state = SK_PARSE_READ_BODY;
        }
        return false;

    case SK_PARSE_READ_BODY:
        parser->buf[parser->idx++] = byte;
        if (parser->idx >= parser->expected_len) {
            payload_len = parser->buf[7];
            calc_crc = sk_crc16_ccitt(
                parser->buf + 2u,
                (size_t)(SK_FRAME_HEADER_LEN - 2u) + (size_t)payload_len);
            rx_crc = read_u16_le(&parser->buf[SK_FRAME_HEADER_LEN + payload_len]);

            parser->state = SK_PARSE_WAIT_SOF0;
            parser->idx = 0u;

            if (calc_crc != rx_crc) {
                parser->crc_errors++;
                return false;
            }

            memcpy(&out_frame->hdr, parser->buf, SK_FRAME_HEADER_LEN);
            if (payload_len > 0u) {
                memcpy(out_frame->payload, parser->buf + SK_FRAME_HEADER_LEN, payload_len);
            }
            out_frame->crc_rx = rx_crc;
            parser->frames_ok++;
            return true;
        }
        return false;

    default:
        sk_parser_init(parser);
        return false;
    }
}

void sk_router_init(sk_mode_router_t *router, sk_link_mode_t initial_mode)
{
    if (router == NULL) {
        return;
    }
    memset(router, 0, sizeof(*router));
    router->active_mode = initial_mode;
    router->ble_slot = 0u;
    router->os_mode = SK_OS_WINDOWS;
}

void sk_router_switch_mode(
    sk_mode_router_t  *router,
    sk_link_mode_t     new_mode,
    uint32_t           now_us,
    sk_key_snapshot_t *out_release_report,
    bool              *out_need_release)
{
    if ((router == NULL) || (out_release_report == NULL) || (out_need_release == NULL)) {
        return;
    }

    *out_need_release = false;
    memset(out_release_report, 0, sizeof(*out_release_report));

    if (router->active_mode == new_mode) {
        return;
    }

    if (any_key_nonzero(router->last_sent_keys)) {
        out_release_report->flags = SK_FLAG_ALL_RELEASE;
        *out_need_release = true;
        router->release_frames_emitted++;
        memset(router->last_sent_keys, 0, SK_KEY_BYTES);
    }

    router->active_mode = new_mode;
    router->last_switch_us = now_us;
    router->switch_count++;
}

bool sk_router_set_ble_slot(
    sk_mode_router_t  *router,
    uint8_t            new_slot,
    uint32_t           now_us,
    sk_key_snapshot_t *out_release_report,
    bool              *out_need_release)
{
    if ((router == NULL) || (out_release_report == NULL) || (out_need_release == NULL)) {
        return false;
    }
    *out_need_release = false;
    memset(out_release_report, 0, sizeof(*out_release_report));

    if (new_slot >= SK_BLE_SLOT_COUNT) {
        return false;
    }
    if ((router->active_mode == SK_MODE_BLE_5) && (router->ble_slot == new_slot)) {
        return true;
    }

    if (any_key_nonzero(router->last_sent_keys)) {
        out_release_report->flags = SK_FLAG_ALL_RELEASE;
        *out_need_release = true;
        router->release_frames_emitted++;
        memset(router->last_sent_keys, 0, SK_KEY_BYTES);
    }

    router->active_mode = SK_MODE_BLE_5;
    router->ble_slot = new_slot;
    router->last_switch_us = now_us;
    router->switch_count++;
    return true;
}

bool sk_router_set_os_mode(sk_mode_router_t *router, sk_os_mode_t os_mode)
{
    if ((router == NULL) || ((uint8_t)os_mode > (uint8_t)SK_OS_MACOS)) {
        return false;
    }
    router->os_mode = os_mode;
    return true;
}

void sk_router_commit_report(sk_mode_router_t *router, const uint8_t keys[SK_KEY_BYTES])
{
    if ((router == NULL) || (keys == NULL)) {
        return;
    }
    memcpy(router->last_sent_keys, keys, SK_KEY_BYTES);
}

static bool hil_has_active_output(const sk_hil_gate_t *gate)
{
    return any_key_nonzero(gate->hil_keys) || (gate->mouse_dx != 0) ||
           (gate->mouse_dy != 0) || (gate->wheel_delta != 0);
}

static void hil_clear_output(sk_hil_gate_t *gate)
{
    memset(gate->hil_keys, 0, SK_KEY_BYTES);
    gate->mouse_dx = 0;
    gate->mouse_dy = 0;
    gate->wheel_delta = 0;
}

static uint16_t clamp_hil_cooldown_ms(uint16_t ms)
{
    if (ms == 0u) {
        return 0u;
    }
    if (ms < SK_HIL_COOLDOWN_MIN_MS) {
        return SK_HIL_COOLDOWN_MIN_MS;
    }
    if (ms > SK_HIL_COOLDOWN_MAX_MS) {
        return SK_HIL_COOLDOWN_MAX_MS;
    }
    return ms;
}

void sk_hil_init(sk_hil_gate_t *gate, uint32_t now_ms)
{
    if (gate == NULL) {
        return;
    }
    memset(gate, 0, sizeof(*gate));
    gate->armed = true;
    gate->state = SK_HIL_STATE_ARMED_ACTIVE;
    gate->cooldown_ms = SK_HIL_COOLDOWN_DEFAULT_MS;
    gate->last_rx_ms = now_ms;
}

void sk_hil_set_cooldown_ms(sk_hil_gate_t *gate, uint16_t cooldown_ms)
{
    if (gate == NULL) {
        return;
    }
    gate->cooldown_ms = clamp_hil_cooldown_ms(cooldown_ms);
}

void sk_hil_set_kill_switch(
    sk_hil_gate_t *gate,
    bool           killed,
    uint32_t       now_ms,
    bool          *out_emergency_release)
{
    if ((gate == NULL) || (out_emergency_release == NULL)) {
        return;
    }

    *out_emergency_release = false;
    gate->kill_switch_active = killed;

    if (killed) {
        if (hil_has_active_output(gate)) {
            *out_emergency_release = true;
        }
        hil_clear_output(gate);
        /* Latch disarmed so releasing the hardware switch requires an explicit re-arm. */
        gate->armed = false;
        gate->state = SK_HIL_STATE_KILL_LOCKED;
        gate->emergency_releases++;
    } else {
        gate->state = SK_HIL_STATE_DISARMED;
        gate->last_rx_ms = now_ms;
    }
}

bool sk_hil_rearm(sk_hil_gate_t *gate, uint32_t now_ms)
{
    if ((gate == NULL) || gate->kill_switch_active) {
        return false;
    }
    gate->armed = true;
    gate->human_active = false;
    gate->state = SK_HIL_STATE_ARMED_ACTIVE;
    gate->last_rx_ms = now_ms;
    return true;
}

void sk_hil_on_human_input(
    sk_hil_gate_t *gate,
    bool           human_active,
    uint32_t       now_ms,
    bool          *out_hil_cleared)
{
    if ((gate == NULL) || (out_hil_cleared == NULL)) {
        return;
    }

    *out_hil_cleared = false;
    if (human_active) {
        gate->human_active = true;
        gate->human_release_ms = now_ms;
        if (gate->state == SK_HIL_STATE_ARMED_ACTIVE) {
            if (hil_has_active_output(gate)) {
                hil_clear_output(gate);
                *out_hil_cleared = true;
            }
            gate->human_overrides++;
            if (gate->cooldown_ms == 0u) {
                gate->armed = false;
                gate->state = SK_HIL_STATE_DISARMED;
            } else {
                gate->state = SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN;
            }
        }
    } else {
        if (gate->human_active) {
            gate->human_active = false;
            gate->human_release_ms = now_ms;
        }
    }
}

bool sk_hil_ingest_frame(
    sk_hil_gate_t         *gate,
    const sk_hil_inject_t *inject,
    uint32_t               now_ms)
{
    if ((gate == NULL) || (inject == NULL)) {
        return false;
    }
    if (gate->kill_switch_active || !gate->armed ||
        (gate->state != SK_HIL_STATE_ARMED_ACTIVE)) {
        gate->rejected_frames++;
        return false;
    }

    if ((inject->flags & SK_FLAG_ALL_RELEASE) != 0u) {
        hil_clear_output(gate);
    } else {
        memcpy(gate->hil_keys, inject->key_bitmap, SK_KEY_BYTES);
        gate->mouse_dx = inject->mouse_dx;
        gate->mouse_dy = inject->mouse_dy;
        gate->wheel_delta = inject->wheel_delta;
    }
    gate->last_rx_ms = now_ms;
    return true;
}

void sk_hil_tick(sk_hil_gate_t *gate, uint32_t now_ms, bool *out_wdg_release)
{
    if ((gate == NULL) || (out_wdg_release == NULL)) {
        return;
    }

    *out_wdg_release = false;

    if ((gate->state == SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN) &&
        !gate->human_active && (gate->cooldown_ms > 0u)) {
        if ((now_ms - gate->human_release_ms) >= (uint32_t)gate->cooldown_ms) {
            gate->state = SK_HIL_STATE_ARMED_ACTIVE;
            gate->last_rx_ms = now_ms;
        }
    }

    /* Unsigned subtraction handles 32-bit tick wrap-around cleanly. */
    if (hil_has_active_output(gate) &&
        ((now_ms - gate->last_rx_ms) >= SK_HIL_WDG_TIMEOUT_MS)) {
        hil_clear_output(gate);
        gate->watchdog_releases++;
        *out_wdg_release = true;
    }
}

sk_hil_led_mode_t sk_hil_get_led_mode(const sk_hil_gate_t *gate)
{
    if (gate == NULL) {
        return SK_HIL_LED_OFF;
    }
    switch (gate->state) {
    case SK_HIL_STATE_KILL_LOCKED:
        return SK_HIL_LED_SOLID_ON;
    case SK_HIL_STATE_ARMED_ACTIVE:
        return SK_HIL_LED_FAST_BLINK_5HZ;
    case SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN:
        return SK_HIL_LED_SLOW_BLINK_1HZ;
    case SK_HIL_STATE_DISARMED:
    default:
        return SK_HIL_LED_OFF;
    }
}

uint16_t sk_hil_cooldown_remaining_ms(const sk_hil_gate_t *gate, uint32_t now_ms)
{
    uint32_t elapsed;

    if ((gate == NULL) || (gate->state != SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN)) {
        return 0u;
    }
    if (gate->human_active) {
        return gate->cooldown_ms;
    }
    elapsed = now_ms - gate->human_release_ms;
    if (elapsed >= (uint32_t)gate->cooldown_ms) {
        return 0u;
    }
    return (uint16_t)((uint32_t)gate->cooldown_ms - elapsed);
}

void sk_hil_merge_keys(
    const uint8_t        phys_keys[SK_KEY_BYTES],
    const sk_hil_gate_t *gate,
    uint8_t              out_merged[SK_KEY_BYTES])
{
    size_t i;
    if ((phys_keys == NULL) || (gate == NULL) || (out_merged == NULL)) {
        return;
    }

    for (i = 0u; i < SK_KEY_BYTES; ++i) {
        out_merged[i] = (uint8_t)(phys_keys[i] | gate->hil_keys[i]);
    }
}

void sk_mod_link_init(sk_mod_link_t *link)
{
    if (link == NULL) {
        return;
    }
    memset(link, 0, sizeof(*link));
    link->state = SK_MOD_DETACHED;
}

bool sk_mod_on_rs485_sync(
    sk_mod_link_t            *link,
    const sk_dual_key_sync_t *sync_pkt,
    uint32_t                  now_ms)
{
    if ((link == NULL) || (sync_pkt == NULL)) {
        return false;
    }
    if (!any_byte_nonzero(sync_pkt->host_local_key, SK_ESB_KEY_LEN) ||
        !any_byte_nonzero(sync_pkt->dongle_shared_key, SK_ESB_KEY_LEN)) {
        return false;
    }

    memcpy(link->host_local_key, sync_pkt->host_local_key, SK_ESB_KEY_LEN);
    memcpy(link->dongle_shared_key, sync_pkt->dongle_shared_key, SK_ESB_KEY_LEN);
    link->tdma_slot_id = sync_pkt->tdma_slot_id;
    link->rf_channel = sync_pkt->rf_channel;
    link->key_epoch = sync_pkt->key_epoch;
    link->has_valid_keys = true;
    link->state = SK_MOD_DOCKED_RS485;
    link->last_rs485_ms = now_ms;
    link->redock_good_frames = SK_RS485_REDOCK_CONFIRM;
    link->consecutive_crc_errs = 0u;
    return true;
}

void sk_mod_on_rs485_event(
    sk_mod_link_t          *link,
    const sk_mod_a_event_t *evt,
    uint32_t                now_ms)
{
    if ((link == NULL) || (evt == NULL)) {
        return;
    }

    link->mod_keypad_bitmap = evt->keypad_bitmap;
    link->last_rs485_ms = now_ms;
    link->consecutive_crc_errs = 0u;

    if (!link->has_valid_keys) {
        return;
    }

    if (link->state == SK_MOD_DOCKED_RS485) {
        link->redock_good_frames = SK_RS485_REDOCK_CONFIRM;
    } else {
        if (link->redock_good_frames < SK_RS485_REDOCK_CONFIRM) {
            link->redock_good_frames++;
        }
        if (link->redock_good_frames >= SK_RS485_REDOCK_CONFIRM) {
            link->state = SK_MOD_DOCKED_RS485;
        }
    }
}

void sk_mod_on_rs485_crc_error(
    sk_mod_link_t *link,
    uint32_t       now_ms,
    bool          *out_clear_mod_keys)
{
    if ((link == NULL) || (out_clear_mod_keys == NULL)) {
        return;
    }

    *out_clear_mod_keys = false;
    link->redock_good_frames = 0u;
    if (link->consecutive_crc_errs < 255u) {
        link->consecutive_crc_errs++;
    }

    if ((link->state == SK_MOD_DOCKED_RS485) &&
        (link->consecutive_crc_errs >= SK_RS485_NOISE_TRIP_ERRS)) {
        if (link->mod_keypad_bitmap != 0u) {
            link->mod_keypad_bitmap = 0u;
            *out_clear_mod_keys = true;
        }
        link->failover_start_ms = now_ms;
        link->state = SK_MOD_FAILOVER_PENDING;
        link->noise_failovers++;
    }
}

void sk_mod_tick(
    sk_mod_link_t *link,
    sk_link_mode_t host_mode,
    uint32_t       now_ms,
    bool          *out_clear_mod_keys)
{
    (void)host_mode;
    if ((link == NULL) || (out_clear_mod_keys == NULL)) {
        return;
    }

    *out_clear_mod_keys = false;
    if (link->state == SK_MOD_DOCKED_RS485) {
        if ((now_ms - link->last_rs485_ms) >= SK_RS485_LOSS_TIMEOUT_MS) {
            if (link->mod_keypad_bitmap != 0u) {
                link->mod_keypad_bitmap = 0u;
                *out_clear_mod_keys = true;
            }
            /* Anchor failover start to last valid RX so total heal time includes the 100 ms detect window. */
            link->failover_start_ms = link->last_rs485_ms;
            link->redock_good_frames = 0u;
            link->state = SK_MOD_FAILOVER_PENDING;
        }
    } else if (link->state == SK_MOD_FAILOVER_PENDING) {
        if ((now_ms - link->failover_start_ms) > SK_WIRELESS_HEAL_BUDGET_MS) {
            link->state = SK_MOD_DETACHED;
            link->failover_timeouts++;
        }
    }
}

bool sk_mod_on_wireless_ack(
    sk_mod_link_t *link,
    sk_link_mode_t host_mode,
    uint32_t       now_ms)
{
    uint32_t elapsed_ms;

    if ((link == NULL) || !link->has_valid_keys) {
        return false;
    }

    if (link->state != SK_MOD_FAILOVER_PENDING) {
        return false;
    }

    elapsed_ms = now_ms - link->failover_start_ms;
    if (elapsed_ms > SK_WIRELESS_HEAL_BUDGET_MS) {
        return false;
    }

    link->last_heal_duration_ms = elapsed_ms;
    link->heal_count++;
    if (host_mode == SK_MODE_BLE_5) {
        link->state = SK_MOD_WIRELESS_HOST_MPSL;
    } else {
        link->state = SK_MOD_WIRELESS_DONGLE;
    }
    return true;
}

void sk_esb_sched_init(sk_esb_sched_t *sched, uint32_t now_ms)
{
    if (sched == NULL) {
        return;
    }
    sched->base_rate = SK_ESB_RATE_500HZ;
    sched->pwr_state = SK_PWR_ACTIVE;
    sched->effective_hz = 500u;
    sched->last_activity_ms = now_ms;
}

bool sk_esb_sched_set_rate(sk_esb_sched_t *sched, uint8_t rate_enum, uint32_t now_ms)
{
    if ((sched == NULL) || (rate_enum > (uint8_t)SK_ESB_RATE_125HZ)) {
        return false;
    }
    sched->base_rate = (sk_esb_rate_t)rate_enum;
    sched->pwr_state = SK_PWR_ACTIVE;
    sched->effective_hz = esb_rate_to_hz(sched->base_rate);
    sched->last_activity_ms = now_ms;
    return true;
}

void sk_esb_sched_on_activity(sk_esb_sched_t *sched, uint32_t now_ms)
{
    if (sched == NULL) {
        return;
    }
    sched->last_activity_ms = now_ms;
    sched->pwr_state = SK_PWR_ACTIVE;
    sched->effective_hz = esb_rate_to_hz(sched->base_rate);
}

void sk_esb_sched_tick(sk_esb_sched_t *sched, uint32_t now_ms)
{
    uint32_t idle_ms;
    uint16_t base_hz;

    if (sched == NULL) {
        return;
    }

    idle_ms = now_ms - sched->last_activity_ms;
    base_hz = esb_rate_to_hz(sched->base_rate);

    if (idle_ms >= SK_ESB_SLEEP_MS) {
        sched->pwr_state = SK_PWR_SLEEP;
        sched->effective_hz = 40u; /* 25 ms light-sleep polling */
    } else if (idle_ms >= SK_ESB_IDLE_STEPDOWN_MS) {
        sched->pwr_state = SK_PWR_STEPDOWN;
        sched->effective_hz = (base_hz > 125u) ? 125u : 62u;
    } else {
        sched->pwr_state = SK_PWR_ACTIVE;
        sched->effective_hz = base_hz;
    }
}

bool sk_foc_sanitize_profile(sk_foc_profile_t *prof)
{
    bool clamped = false;
    if (prof == NULL) {
        return false;
    }

    if (prof->kd_milli > SK_FOC_MAX_KD_MILLI) {
        prof->kd_milli = SK_FOC_MAX_KD_MILLI;
        clamped = true;
    }
    if (prof->max_current_ma > SK_FOC_MAX_CURRENT_MA) {
        prof->max_current_ma = SK_FOC_MAX_CURRENT_MA;
        clamped = true;
    }
    return clamped;
}

static uint8_t clamp_debounce_ms(uint8_t ms)
{
    if (ms < SK_DEBOUNCE_MIN_MS) {
        return SK_DEBOUNCE_MIN_MS;
    }
    if (ms > SK_DEBOUNCE_MAX_MS) {
        return SK_DEBOUNCE_MAX_MS;
    }
    return ms;
}

void sk_debounce_init(sk_debounce_t *db, uint8_t debounce_ms)
{
    if (db == NULL) {
        return;
    }
    memset(db, 0, sizeof(*db));
    db->debounce_ms = clamp_debounce_ms(debounce_ms);
}

void sk_debounce_set_ms(sk_debounce_t *db, uint8_t debounce_ms)
{
    if (db == NULL) {
        return;
    }
    db->debounce_ms = clamp_debounce_ms(debounce_ms);
}

void sk_debounce_update(
    sk_debounce_t *db,
    const uint8_t  raw_keys[SK_KEY_BYTES],
    uint32_t       now_ms,
    uint8_t        out_stable[SK_KEY_BYTES])
{
    size_t byte_idx;
    uint8_t bit_idx;

    if ((db == NULL) || (raw_keys == NULL) || (out_stable == NULL)) {
        return;
    }

    for (byte_idx = 0u; byte_idx < SK_KEY_BYTES; ++byte_idx) {
        uint8_t raw_byte = raw_keys[byte_idx];
        uint8_t stb_byte = db->stable[byte_idx];
        uint8_t lck_byte = db->locking[byte_idx];

        for (bit_idx = 0u; bit_idx < 8u; ++bit_idx) {
            uint8_t mask = (uint8_t)(1u << bit_idx);
            size_t key_id = (byte_idx * 8u) + bit_idx;
            bool raw_on = ((raw_byte & mask) != 0u);
            bool stb_on = ((stb_byte & mask) != 0u);
            bool locked = ((lck_byte & mask) != 0u);

            if (locked && ((now_ms - db->edge_ms[key_id]) >= (uint32_t)db->debounce_ms)) {
                lck_byte = (uint8_t)(lck_byte & (uint8_t)(~mask));
                locked = false;
            }

            if (raw_on != stb_on) {
                if (locked) {
                    db->bounce_suppressed_count++;
                } else {
                    if (raw_on) {
                        stb_byte = (uint8_t)(stb_byte | mask);
                    } else {
                        stb_byte = (uint8_t)(stb_byte & (uint8_t)(~mask));
                    }
                    lck_byte = (uint8_t)(lck_byte | mask);
                    db->edge_ms[key_id] = now_ms;
                }
            }
        }

        db->stable[byte_idx] = stb_byte;
        db->locking[byte_idx] = lck_byte;
        out_stable[byte_idx] = stb_byte;
    }
}

int8_t sk_apply_deadzone_i8(int8_t raw, uint8_t deadzone)
{
    int32_t val = (int32_t)raw;
    int32_t abs_v = (val < 0) ? -val : val;
    int32_t dz = (int32_t)deadzone;
    int32_t scaled;

    if (dz >= 127) {
        return 0;
    }
    if (dz == 0) {
        return raw;
    }
    if (abs_v <= dz) {
        return 0;
    }
    if (abs_v > 127) {
        abs_v = 127;
    }

    scaled = ((abs_v - dz) * 127) / (127 - dz);
    if (scaled < 1) {
        scaled = 1;
    }
    if (scaled > 127) {
        scaled = 127;
    }
    return (val < 0) ? (int8_t)(-scaled) : (int8_t)scaled;
}

int16_t sk_apply_deadzone_i16(int16_t raw, uint16_t deadzone)
{
    int32_t val = (int32_t)raw;
    int32_t abs_v = (val < 0) ? -val : val;
    int32_t dz = (int32_t)deadzone;
    int32_t scaled;

    if (dz >= 32767) {
        return 0;
    }
    if (dz == 0) {
        return raw;
    }
    if (abs_v <= dz) {
        return 0;
    }
    if (abs_v > 32767) {
        abs_v = 32767;
    }

    scaled = ((abs_v - dz) * 32767) / (32767 - dz);
    if (scaled < 1) {
        scaled = 1;
    }
    if (scaled > 32767) {
        scaled = 32767;
    }
    return (val < 0) ? (int16_t)(-scaled) : (int16_t)scaled;
}

static uint16_t snap_usb_poll_hz(uint16_t hz)
{
    if (hz >= 8000u) {
        return 8000u;
    }
    if (hz >= 4000u) {
        return 4000u;
    }
    if (hz >= 2000u) {
        return 2000u;
    }
    return 1000u;
}

static uint16_t snap_esb_rate_hz(uint16_t hz)
{
    if (hz >= 1000u) {
        return 1000u;
    }
    if (hz >= 500u) {
        return 500u;
    }
    if (hz >= 250u) {
        return 250u;
    }
    return 125u;
}

bool sk_cfg_sanitize(sk_device_cfg_t *cfg)
{
    bool modified = false;
    uint16_t valid_usb;
    uint16_t valid_esb;

    if (cfg == NULL) {
        return false;
    }

    valid_usb = snap_usb_poll_hz(cfg->usb_poll_hz);
    if (cfg->usb_poll_hz != valid_usb) {
        cfg->usb_poll_hz = valid_usb;
        modified = true;
    }

    valid_esb = snap_esb_rate_hz(cfg->esb_rate_hz);
    if (cfg->esb_rate_hz != valid_esb) {
        cfg->esb_rate_hz = valid_esb;
        modified = true;
    }

    if (cfg->knob_deadzone_mdeg > SK_KNOB_DEADZONE_MAX_MDEG) {
        cfg->knob_deadzone_mdeg = SK_KNOB_DEADZONE_MAX_MDEG;
        modified = true;
    }

    if (cfg->hil_cooldown_ms != clamp_hil_cooldown_ms(cfg->hil_cooldown_ms)) {
        cfg->hil_cooldown_ms = clamp_hil_cooldown_ms(cfg->hil_cooldown_ms);
        modified = true;
    }

    if ((cfg->debounce_ms < SK_DEBOUNCE_MIN_MS) ||
        (cfg->debounce_ms > SK_DEBOUNCE_MAX_MS)) {
        cfg->debounce_ms = clamp_debounce_ms(cfg->debounce_ms);
        modified = true;
    }

    if (cfg->tp_deadzone > SK_TP_DEADZONE_MAX) {
        cfg->tp_deadzone = SK_TP_DEADZONE_MAX;
        modified = true;
    }

    if (cfg->tp_sensitivity_q4 < 4u) {
        cfg->tp_sensitivity_q4 = 4u;
        modified = true;
    } else if (cfg->tp_sensitivity_q4 > 48u) {
        cfg->tp_sensitivity_q4 = 48u;
        modified = true;
    }

    if (cfg->nkro_enable > 1u) {
        cfg->nkro_enable = 1u;
        modified = true;
    }

    if (cfg->rgb_brightness_pct > 100u) {
        cfg->rgb_brightness_pct = 100u;
        modified = true;
    }

    if (cfg->wireless_rgb_en > 1u) {
        cfg->wireless_rgb_en = 1u;
        modified = true;
    }

    if (cfg->os_mode > (uint8_t)SK_OS_MACOS) {
        cfg->os_mode = (uint8_t)SK_OS_WINDOWS;
        modified = true;
    }

    if (cfg->ble_slot >= SK_BLE_SLOT_COUNT) {
        cfg->ble_slot = 0u;
        modified = true;
    }

    if (cfg->socd_mode > (uint8_t)SK_SOCD_NEUTRAL) {
        cfg->socd_mode = (uint8_t)SK_SOCD_OFF;
        modified = true;
    }

    if (cfg->win_lock > 1u) {
        cfg->win_lock = 1u;
        modified = true;
    }

    if (cfg->wireless_rgb_tier > (uint8_t)SK_RGB_WL_SUNLIGHT_450MA) {
        cfg->wireless_rgb_tier = (uint8_t)SK_RGB_WL_BALANCED_300MA;
        modified = true;
    }

    if (cfg->fn_lock > 1u) {
        cfg->fn_lock = 1u;
        modified = true;
    }

    return modified;
}

uint32_t sk_rgb_apply_current_cap(
    const uint8_t *in_rgb,
    uint8_t       *out_rgb,
    uint8_t        led_count,
    uint8_t        brightness_pct,
    uint16_t       cap_ma)
{
    uint32_t total_channels = (uint32_t)led_count * 3u;
    uint32_t br = (brightness_pct > 100u) ? 100u : (uint32_t)brightness_pct;
    uint32_t br_sum = 0u;
    uint32_t out_sum = 0u;
    uint32_t num;
    uint32_t den;
    uint32_t i;

    if ((in_rgb == NULL) || (out_rgb == NULL) || (led_count == 0u) ||
        (br == 0u) || (cap_ma == 0u)) {
        if ((out_rgb != NULL) && (led_count > 0u)) {
            memset(out_rgb, 0, total_channels);
        }
        return 0u;
    }

    for (i = 0u; i < total_channels; ++i) {
        uint32_t v = ((uint32_t)in_rgb[i] * br) / 100u;
        out_rgb[i] = (uint8_t)v;
        br_sum += v;
    }

    den = br_sum * (uint32_t)SK_RGB_LED_FULL_MA;
    num = (uint32_t)cap_ma * 765u;
    if ((den > num) && (den > 0u)) {
        for (i = 0u; i < total_channels; ++i) {
            uint32_t scaled = ((uint32_t)out_rgb[i] * num) / den;
            if (scaled > 255u) {
                scaled = 255u;
            }
            out_rgb[i] = (uint8_t)scaled;
            out_sum += scaled;
        }
    } else {
        out_sum = br_sum;
    }

    return ((out_sum * (uint32_t)SK_RGB_LED_FULL_MA) + 764u) / 765u;
}

void sk_tx_arbiter_init(sk_tx_arbiter_t *arb)
{
    if (arb == NULL) {
        return;
    }
    memset(arb, 0, sizeof(*arb));
}

bool sk_tx_submit_hi(
    sk_tx_arbiter_t *arb,
    sk_msg_type_t    type,
    const uint8_t   *payload,
    uint8_t          len)
{
    if ((arb == NULL) || (len > SK_MAX_PAYLOAD_LEN) ||
        ((len > 0u) && (payload == NULL))) {
        return false;
    }

    if (arb->has_hi) {
        arb->hi_coalesced_count++;
    }
    arb->has_hi = true;
    arb->hi_type = type;
    arb->hi_len = len;
    if (len > 0u) {
        memcpy(arb->hi_payload, payload, len);
    }
    return true;
}

bool sk_tx_submit_lo(
    sk_tx_arbiter_t *arb,
    sk_msg_type_t    type,
    const uint8_t   *payload,
    uint8_t          len)
{
    uint8_t slot;

    if ((arb == NULL) || (len > SK_MAX_PAYLOAD_LEN) ||
        ((len > 0u) && (payload == NULL))) {
        return false;
    }

    if (arb->lo_count >= SK_TX_LO_QUEUE_CAP) {
        arb->lo_dropped_count++;
        return false;
    }

    slot = arb->lo_tail;
    arb->lo_type[slot] = type;
    arb->lo_len[slot] = len;
    if (len > 0u) {
        memcpy(arb->lo_payload[slot], payload, len);
    }
    arb->lo_tail = (uint8_t)((slot + 1u) % SK_TX_LO_QUEUE_CAP);
    arb->lo_count++;
    return true;
}

bool sk_tx_pop(
    sk_tx_arbiter_t *arb,
    sk_msg_type_t   *out_type,
    uint8_t         *out_payload,
    uint8_t         *out_len)
{
    uint8_t slot;

    if ((arb == NULL) || (out_type == NULL) || (out_len == NULL)) {
        return false;
    }

    if (arb->has_hi) {
        *out_type = arb->hi_type;
        *out_len = arb->hi_len;
        if ((arb->hi_len > 0u) && (out_payload != NULL)) {
            memcpy(out_payload, arb->hi_payload, arb->hi_len);
        }
        arb->has_hi = false;
        return true;
    }

    if (arb->lo_count == 0u) {
        return false;
    }

    slot = arb->lo_head;
    *out_type = arb->lo_type[slot];
    *out_len = arb->lo_len[slot];
    if ((arb->lo_len[slot] > 0u) && (out_payload != NULL)) {
        memcpy(out_payload, arb->lo_payload[slot], arb->lo_len[slot]);
    }
    arb->lo_head = (uint8_t)((slot + 1u) % SK_TX_LO_QUEUE_CAP);
    arb->lo_count--;
    return true;
}

static void apply_qos_profile(sk_qos_sched_t *qos, sk_qos_level_t lvl)
{
    qos->level = lvl;
    qos->scan_preserved = 1u;
    if (lvl == SK_QOS_SATURATED) {
        qos->rgb_fps = 15u;
        qos->oled_fps = 20u;
        qos->audio_bins = 2u;
    } else if (lvl == SK_QOS_BUSY) {
        qos->rgb_fps = 30u;
        qos->oled_fps = 30u;
        qos->audio_bins = 4u;
    } else {
        qos->rgb_fps = 60u;
        qos->oled_fps = 60u;
        qos->audio_bins = 10u;
    }
}

void sk_qos_init(sk_qos_sched_t *qos, uint32_t now_ms)
{
    if (qos == NULL) {
        return;
    }
    memset(qos, 0, sizeof(*qos));
    qos->last_upgrade_ms = now_ms;
    apply_qos_profile(qos, SK_QOS_NORMAL);
}

void sk_qos_update(
    sk_qos_sched_t *qos,
    uint8_t         events_per_ms,
    uint8_t         tx_queue_depth,
    uint32_t        now_ms)
{
    sk_qos_level_t target = SK_QOS_NORMAL;

    if (qos == NULL) {
        return;
    }

    if ((events_per_ms >= 8u) || (tx_queue_depth >= 4u)) {
        target = SK_QOS_SATURATED;
    } else if ((events_per_ms >= 4u) || (tx_queue_depth >= 2u)) {
        target = SK_QOS_BUSY;
    }

    if (target >= qos->level) {
        if (target > qos->level) {
            apply_qos_profile(qos, target);
        }
        if (target > SK_QOS_NORMAL) {
            qos->last_upgrade_ms = now_ms;
        }
    } else {
        if ((now_ms - qos->last_upgrade_ms) >= SK_QOS_HOLD_MS) {
            apply_qos_profile(qos, target);
        }
    }
}

void sk_merger_init(sk_key_merger_t *merger)
{
    if (merger == NULL) {
        return;
    }
    memset(merger, 0, sizeof(*merger));
}

void sk_merger_set_source(
    sk_key_merger_t *merger,
    sk_key_source_t  src,
    const uint8_t    keys[SK_KEY_BYTES])
{
    if ((merger == NULL) || (keys == NULL) || ((uint8_t)src >= (uint8_t)SK_SRC_COUNT)) {
        return;
    }
    memcpy(merger->src_bitmap[src], keys, SK_KEY_BYTES);
}

void sk_merger_clear_source(sk_key_merger_t *merger, sk_key_source_t src)
{
    if ((merger == NULL) || ((uint8_t)src >= (uint8_t)SK_SRC_COUNT)) {
        return;
    }
    memset(merger->src_bitmap[src], 0, SK_KEY_BYTES);
}

void sk_merger_compose(const sk_key_merger_t *merger, uint8_t out_keys[SK_KEY_BYTES])
{
    size_t i;
    uint8_t s;

    if ((merger == NULL) || (out_keys == NULL)) {
        return;
    }
    memset(out_keys, 0, SK_KEY_BYTES);
    for (s = 0u; s < (uint8_t)SK_SRC_COUNT; ++s) {
        for (i = 0u; i < SK_KEY_BYTES; ++i) {
            out_keys[i] = (uint8_t)(out_keys[i] | merger->src_bitmap[s][i]);
        }
    }
}

sk_rgb_power_decision_t sk_rgb_power_policy(
    sk_link_mode_t link_mode,
    bool           wireless_rgb_en,
    uint32_t       idle_ms,
    uint16_t       vbatt_mv,
    bool           is_mod_a)
{
    sk_rgb_power_decision_t dec;
    dec.rail_enable = false;
    dec.effective_cap_ma = 0u;

    if (link_mode == SK_MODE_WIRED_8K) {
        dec.rail_enable = true;
        dec.effective_cap_ma = is_mod_a ? SK_RGB_MOD_A_CAP_MA : SK_RGB_HOST_CAP_MA;
        return dec;
    }

    if (!wireless_rgb_en || (idle_ms >= SK_RGB_WIRELESS_IDLE_OFF_MS) ||
        (vbatt_mv < SK_BATT_RGB_CUTOFF_MV)) {
        return dec;
    }

    dec.rail_enable = true;
    dec.effective_cap_ma = is_mod_a ? SK_RGB_MOD_A_WIRELESS_CAP_MA : SK_RGB_HOST_WIRELESS_CAP_MA;
    return dec;
}

void sk_power_init(sk_power_mgr_t *mgr)
{
    if (mgr == NULL) {
        return;
    }
    memset(mgr, 0, sizeof(*mgr));
    mgr->state = SK_SYS_PWR_ACTIVE;
    mgr->rgb_allowed = true;
    mgr->foc_boost_allowed = true;
    mgr->screen_on = true;
}

void sk_power_update(
    sk_power_mgr_t *mgr,
    bool            usb_vbus_present,
    uint32_t        idle_ms,
    uint16_t        host_vbatt_mv,
    uint16_t        mod_vbatt_mv)
{
    if (mgr == NULL) {
        return;
    }

    mgr->host_vbatt_mv = host_vbatt_mv;
    mgr->mod_vbatt_mv = mod_vbatt_mv;

    if (!usb_vbus_present && (host_vbatt_mv < SK_BATT_SLEEP_CUTOFF_MV)) {
        mgr->state = SK_SYS_PWR_LOW_BATT_SHUTDOWN;
        mgr->rgb_allowed = false;
        mgr->foc_boost_allowed = false;
        mgr->screen_on = false;
        return;
    }

    if (usb_vbus_present) {
        mgr->state = (idle_ms >= 300000u) ? SK_SYS_PWR_IDLE_DIM : SK_SYS_PWR_ACTIVE;
        mgr->screen_on = true;
        mgr->rgb_allowed = (mgr->state == SK_SYS_PWR_ACTIVE);
        mgr->foc_boost_allowed = true;
        return;
    }

    if (idle_ms >= 900000u) {
        mgr->state = SK_SYS_PWR_DEEP_SLEEP;
        mgr->screen_on = false;
    } else if (idle_ms >= 180000u) {
        mgr->state = SK_SYS_PWR_LIGHT_SLEEP;
        mgr->screen_on = false;
    } else if (idle_ms >= SK_RGB_WIRELESS_IDLE_OFF_MS) {
        mgr->state = SK_SYS_PWR_IDLE_DIM;
        mgr->screen_on = true;
    } else {
        mgr->state = SK_SYS_PWR_ACTIVE;
        mgr->screen_on = true;
    }

    mgr->rgb_allowed = (mgr->state == SK_SYS_PWR_ACTIVE) &&
                       (host_vbatt_mv >= SK_BATT_RGB_CUTOFF_MV);
    mgr->foc_boost_allowed = (mgr->state != SK_SYS_PWR_DEEP_SLEEP) &&
                             (mod_vbatt_mv >= SK_BATT_FOC_CUTOFF_MV);
}

bool sk_transport_can_carry_frame(sk_transport_t transport, size_t frame_len)
{
    if ((frame_len < SK_FRAME_OVERHEAD) || (frame_len > SK_MAX_FRAME_LEN)) {
        return false;
    }
    switch (transport) {
    case SK_TRANSPORT_USB_WIRED:
        return frame_len <= SK_MAX_FRAME_LEN;
    case SK_TRANSPORT_ESB_DONGLE:
        return frame_len <= SK_ESB_MAX_WIRE_PAYLOAD;
    case SK_TRANSPORT_BLE_GATT:
        return frame_len <= 244u; /* BLE 5.0 DLE ATT payload (MTU 247 - 3) */
    case SK_TRANSPORT_RS485:
        return frame_len <= SK_MAX_FRAME_LEN;
    default:
        return false;
    }
}

void sk_cfg_defaults(sk_device_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->usb_poll_hz = 8000u;
    cfg->esb_rate_hz = 500u;
    cfg->knob_deadzone_mdeg = 100u;
    cfg->hil_cooldown_ms = SK_HIL_COOLDOWN_DEFAULT_MS;
    cfg->debounce_ms = SK_DEBOUNCE_DEFAULT_MS;
    cfg->tp_deadzone = 3u;
    cfg->tp_sensitivity_q4 = 16u; /* 1.0x */
    cfg->nkro_enable = 1u;
    cfg->rgb_brightness_pct = 60u;
    cfg->wireless_rgb_en = 0u;
    cfg->wireless_rgb_tier = (uint8_t)SK_RGB_WL_BALANCED_300MA;
    cfg->os_mode = (uint8_t)SK_OS_WINDOWS;
    cfg->ble_slot = 0u;
    cfg->socd_mode = (uint8_t)SK_SOCD_OFF;
    cfg->win_lock = 0u;
}

static bool cfg_page_valid(const sk_cfg_page_t *page)
{
    uint16_t calc_crc;

    if ((page == NULL) || (page->magic != SK_CFG_STORE_MAGIC) ||
        (page->version != SK_CFG_STORE_VERSION) || (page->seq == 0u)) {
        return false;
    }
    calc_crc = sk_crc16_ccitt((const uint8_t *)page, sizeof(sk_cfg_page_t) - 2u);
    return calc_crc == page->crc16;
}

void sk_cfg_store_init(sk_cfg_store_t *store)
{
    if (store == NULL) {
        return;
    }
    memset(store, 0, sizeof(*store));
    store->active_slot = 255u;
}

bool sk_cfg_store_commit(sk_cfg_store_t *store, const sk_device_cfg_t *cfg)
{
    sk_cfg_page_t page;
    uint8_t next_slot;

    if ((store == NULL) || (cfg == NULL)) {
        return false;
    }

    memset(&page, 0, sizeof(page));
    page.seq = store->active_seq + 1u;
    if (page.seq == 0u) {
        page.seq = 1u;
    }
    page.magic = SK_CFG_STORE_MAGIC;
    page.version = SK_CFG_STORE_VERSION;
    page.cfg = *cfg;
    (void)sk_cfg_sanitize(&page.cfg);
    page.crc16 = sk_crc16_ccitt((const uint8_t *)&page, sizeof(sk_cfg_page_t) - 2u);

    next_slot = (store->active_slot == 0u) ? 1u : 0u;
    if (next_slot == 0u) {
        store->page_a = page;
    } else {
        store->page_b = page;
    }
    store->active_seq = page.seq;
    store->active_slot = next_slot;
    return true;
}

bool sk_cfg_store_load(sk_cfg_store_t *store, sk_device_cfg_t *out_cfg)
{
    bool a_ok;
    bool b_ok;
    const sk_cfg_page_t *chosen = NULL;
    uint8_t chosen_slot = 255u;

    if ((store == NULL) || (out_cfg == NULL)) {
        return false;
    }

    a_ok = cfg_page_valid(&store->page_a);
    b_ok = cfg_page_valid(&store->page_b);

    if (a_ok && b_ok) {
        if ((int32_t)(store->page_a.seq - store->page_b.seq) >= 0) {
            chosen = &store->page_a;
            chosen_slot = 0u;
        } else {
            chosen = &store->page_b;
            chosen_slot = 1u;
        }
    } else if (a_ok) {
        chosen = &store->page_a;
        chosen_slot = 0u;
        if (any_byte_nonzero((const uint8_t *)&store->page_b, sizeof(store->page_b))) {
            store->rollback_count++;
        }
    } else if (b_ok) {
        chosen = &store->page_b;
        chosen_slot = 1u;
        if (any_byte_nonzero((const uint8_t *)&store->page_a, sizeof(store->page_a))) {
            store->rollback_count++;
        }
    } else {
        sk_cfg_defaults(out_cfg);
        store->active_slot = 255u;
        store->active_seq = 0u;
        return false;
    }

    *out_cfg = chosen->cfg;
    (void)sk_cfg_sanitize(out_cfg);
    store->active_seq = chosen->seq;
    store->active_slot = chosen_slot;
    return true;
}

void sk_usb_hs_init(sk_usb_handshake_t *hs)
{
    if (hs == NULL) {
        return;
    }
    memset(hs, 0, sizeof(*hs));
    hs->state = SK_USB_HS_DETACHED;
    hs->fallback_mode = SK_MODE_ESB_2G4;
}

void sk_usb_hs_on_vbus(
    sk_usb_handshake_t *hs,
    bool                vbus_present,
    sk_mode_router_t   *router,
    uint32_t            now_ms,
    sk_key_snapshot_t  *out_rel,
    bool               *out_need_rel)
{
    if (out_need_rel != NULL) {
        *out_need_rel = false;
    }
    if (out_rel != NULL) {
        memset(out_rel, 0, sizeof(*out_rel));
    }
    if (hs == NULL) {
        return;
    }

    if (vbus_present) {
        if (!hs->vbus_present) {
            hs->vbus_present = true;
            hs->usb_configured = false;
            hs->vbus_rise_ms = now_ms;
            hs->fallback_mode = (router != NULL) ? router->active_mode : SK_MODE_ESB_2G4;
            hs->state = SK_USB_HS_TRYING_ENUM;
        }
    } else {
        hs->vbus_present = false;
        hs->usb_configured = false;
        hs->state = SK_USB_HS_DETACHED;
        if ((router != NULL) && (router->active_mode == SK_MODE_WIRED_8K) &&
            (out_rel != NULL) && (out_need_rel != NULL)) {
            sk_link_mode_t back = (hs->fallback_mode == SK_MODE_WIRED_8K)
                                  ? SK_MODE_ESB_2G4
                                  : hs->fallback_mode;
            sk_router_switch_mode(router, back, now_ms * 1000u, out_rel, out_need_rel);
        }
    }
}

void sk_usb_hs_on_enumerated(
    sk_usb_handshake_t *hs,
    sk_mode_router_t   *router,
    uint32_t            now_us,
    sk_key_snapshot_t  *out_rel,
    bool               *out_need_rel)
{
    if (out_need_rel != NULL) {
        *out_need_rel = false;
    }
    if (out_rel != NULL) {
        memset(out_rel, 0, sizeof(*out_rel));
    }
    if ((hs == NULL) || !hs->vbus_present) {
        return;
    }

    hs->usb_configured = true;
    hs->state = SK_USB_HS_USB_ACTIVE;
    if ((router != NULL) && (out_rel != NULL) && (out_need_rel != NULL)) {
        sk_router_switch_mode(router, SK_MODE_WIRED_8K, now_us, out_rel, out_need_rel);
    }
}

void sk_usb_hs_tick(sk_usb_handshake_t *hs, uint32_t now_ms)
{
    if (hs == NULL) {
        return;
    }
    if ((hs->state == SK_USB_HS_TRYING_ENUM) && !hs->usb_configured &&
        ((now_ms - hs->vbus_rise_ms) >= SK_USB_HANDSHAKE_TIMEOUT_MS)) {
        hs->state = SK_USB_HS_CHARGE_ONLY_FALLBACK;
    }
}

sk_link_led_mode_t sk_usb_hs_get_link_led(
    const sk_usb_handshake_t *hs,
    sk_link_mode_t            link_mode,
    uint16_t                  host_vbatt_mv)
{
    if ((hs != NULL) && (hs->state == SK_USB_HS_TRYING_ENUM)) {
        return SK_LINK_LED_USB_TRY_BREATHE;
    }
    if ((host_vbatt_mv < SK_BATT_RGB_CUTOFF_MV) &&
        ((hs == NULL) || (hs->state != SK_USB_HS_USB_ACTIVE))) {
        return SK_LINK_LED_LOW_BATT_WARN;
    }
    if ((link_mode == SK_MODE_WIRED_8K) ||
        ((hs != NULL) && (hs->state == SK_USB_HS_USB_ACTIVE))) {
        return SK_LINK_LED_USB_READY;
    }
    if (link_mode == SK_MODE_BLE_5) {
        return SK_LINK_LED_BLE_BLUE_PULSE;
    }
    if (link_mode == SK_MODE_ESB_2G4) {
        return SK_LINK_LED_ESB_GREEN;
    }
    return SK_LINK_LED_OFF;
}

sk_rgb_power_policy_ex_t sk_rgb_power_policy_ex(
    sk_link_mode_t   link_mode,
    bool             wireless_rgb_en,
    sk_rgb_wl_tier_t tier,
    uint32_t         idle_ms,
    uint16_t         vbatt_mv,
    bool             wired_net_discharging,
    bool             is_mod_a)
{
    sk_rgb_power_policy_ex_t dec;
    dec.rail_enable = false;
    dec.pause_side_charge = false;
    dec.effective_cap_ma = 0u;

    if (link_mode == SK_MODE_WIRED_8K) {
        dec.rail_enable = true;
        if (wired_net_discharging || (vbatt_mv < SK_BATT_WIRED_THROTTLE_MV)) {
            dec.pause_side_charge = true;
            if (is_mod_a) {
                dec.effective_cap_ma = SK_RGB_MOD_A_WIRELESS_CAP_MA;
            } else {
                dec.effective_cap_ma = (vbatt_mv < SK_BATT_RGB_CUTOFF_MV)
                                       ? SK_RGB_HOST_WL_ECO_MA
                                       : SK_RGB_HOST_WL_BAL_MA;
            }
        } else {
            dec.effective_cap_ma = is_mod_a ? SK_RGB_MOD_A_CAP_MA : SK_RGB_HOST_CAP_MA;
        }
        return dec;
    }

    if (!wireless_rgb_en || (idle_ms >= SK_RGB_WIRELESS_IDLE_OFF_MS) ||
        (vbatt_mv < SK_BATT_RGB_CUTOFF_MV)) {
        return dec;
    }

    dec.rail_enable = true;
    switch (tier) {
    case SK_RGB_WL_SUNLIGHT_450MA:
        dec.effective_cap_ma = is_mod_a ? SK_RGB_MOD_A_WL_MAX_MA : SK_RGB_HOST_WL_SUN_MA;
        break;
    case SK_RGB_WL_BALANCED_300MA:
        dec.effective_cap_ma = is_mod_a ? SK_RGB_MOD_A_WL_MID_MA : SK_RGB_HOST_WL_BAL_MA;
        break;
    case SK_RGB_WL_ECO_150MA:
    default:
        dec.effective_cap_ma = is_mod_a ? SK_RGB_MOD_A_WIRELESS_CAP_MA : SK_RGB_HOST_WL_ECO_MA;
        break;
    }
    return dec;
}

uint32_t sk_rgbw_apply_current_cap(
    const uint8_t *in_grbw,
    uint8_t       *out_grbw,
    uint8_t        led_count,
    uint8_t        brightness_pct,
    uint16_t       cap_ma)
{
    uint32_t total_channels = (uint32_t)led_count * SK_RGB_CHANNELS_GRBW;
    uint32_t br = (brightness_pct > 100u) ? 100u : (uint32_t)brightness_pct;
    uint32_t rgb_sum = 0u;
    uint32_t w_sum = 0u;
    uint32_t out_rgb_sum = 0u;
    uint32_t out_w_sum = 0u;
    uint32_t den;
    uint32_t num;
    uint32_t i;

    if ((in_grbw == NULL) || (out_grbw == NULL) || (led_count == 0u) ||
        (br == 0u) || (cap_ma == 0u)) {
        if ((out_grbw != NULL) && (led_count > 0u)) {
            memset(out_grbw, 0, total_channels);
        }
        return 0u;
    }

    for (i = 0u; i < total_channels; ++i) {
        uint32_t v = ((uint32_t)in_grbw[i] * br) / 100u;
        out_grbw[i] = (uint8_t)v;
        if ((i % SK_RGB_CHANNELS_GRBW) == 3u) {
            w_sum += v;
        } else {
            rgb_sum += v;
        }
    }

    den = (rgb_sum * (uint32_t)SK_RGB_LED_FULL_MA) +
          (w_sum * 3u * (uint32_t)SK_RGB_LED_FULL_W_MA);
    num = (uint32_t)cap_ma * 765u;
    if ((den > num) && (den > 0u)) {
        for (i = 0u; i < total_channels; ++i) {
            uint32_t scaled = ((uint32_t)out_grbw[i] * num) / den;
            if (scaled > 255u) {
                scaled = 255u;
            }
            out_grbw[i] = (uint8_t)scaled;
            if ((i % SK_RGB_CHANNELS_GRBW) == 3u) {
                out_w_sum += scaled;
            } else {
                out_rgb_sum += scaled;
            }
        }
    } else {
        out_rgb_sum = rgb_sum;
        out_w_sum = w_sum;
    }

    return ((out_rgb_sum * (uint32_t)SK_RGB_LED_FULL_MA) +
            (out_w_sum * 3u * (uint32_t)SK_RGB_LED_FULL_W_MA) + 764u) / 765u;
}

void sk_rgb_trans_init(sk_rgb_trans_t *tr)
{
    if (tr == NULL) {
        return;
    }
    memset(tr, 0, sizeof(*tr));
    tr->phase = SK_RGB_TRANS_IDLE;
    tr->brightness_scale_pct = 100u;
}

void sk_rgb_trans_trigger(
    sk_rgb_trans_t *tr,
    bool            attach,
    uint8_t         slot_origin_mask,
    uint8_t         zone_mask,
    uint32_t        now_ms,
    uint32_t        master_phase_ms)
{
    if (tr == NULL) {
        return;
    }
    tr->attach = attach;
    tr->slot_origin_mask = slot_origin_mask;
    tr->zone_mask = zone_mask;
    tr->start_ms = now_ms;
    tr->anim_phase_ms = master_phase_ms;
    tr->duration_ms = attach ? SK_RGB_TRANSITION_ATTACH_MS : SK_RGB_TRANSITION_DETACH_MS;
    tr->phase = SK_RGB_TRANS_FADE_OUT;
    tr->brightness_scale_pct = 100u;
}

void sk_rgb_trans_tick(
    sk_rgb_trans_t       *tr,
    uint32_t              now_ms,
    sk_rgb_transition_t  *out_pkt,
    bool                 *out_emit_sync)
{
    uint32_t elapsed;

    if (out_emit_sync != NULL) {
        *out_emit_sync = false;
    }
    if ((tr == NULL) || (tr->phase == SK_RGB_TRANS_IDLE) ||
        (tr->phase == SK_RGB_TRANS_SYNC_LOCKED)) {
        return;
    }

    elapsed = now_ms - tr->start_ms;
    if (tr->attach) {
        if (elapsed < 250u) {
            tr->phase = SK_RGB_TRANS_FADE_OUT;
            tr->brightness_scale_pct = (uint8_t)(100u - ((85u * elapsed) / 250u));
        } else if (elapsed < 650u) {
            tr->phase = SK_RGB_TRANS_WAVE_SWEEP;
            tr->brightness_scale_pct = (uint8_t)(15u + ((85u * (elapsed - 250u)) / 400u));
        } else {
            tr->phase = SK_RGB_TRANS_SYNC_LOCKED;
            tr->brightness_scale_pct = 100u;
            if (out_emit_sync != NULL) {
                *out_emit_sync = true;
            }
            if (out_pkt != NULL) {
                memset(out_pkt, 0, sizeof(*out_pkt));
                out_pkt->anim_phase_ms = tr->anim_phase_ms + elapsed;
                out_pkt->duration_ms = tr->duration_ms;
                out_pkt->zone_mask = tr->zone_mask;
                out_pkt->slot_origin_mask = tr->slot_origin_mask;
                out_pkt->attach = 1u;
                out_pkt->brightness = 100u;
            }
        }
    } else {
        if (elapsed < SK_RGB_TRANSITION_DETACH_MS) {
            tr->phase = SK_RGB_TRANS_FADE_OUT;
            tr->brightness_scale_pct = (uint8_t)(100u - ((85u * elapsed) / SK_RGB_TRANSITION_DETACH_MS));
        } else {
            tr->phase = SK_RGB_TRANS_SYNC_LOCKED;
            tr->brightness_scale_pct = 100u;
            if (out_emit_sync != NULL) {
                *out_emit_sync = true;
            }
            if (out_pkt != NULL) {
                memset(out_pkt, 0, sizeof(*out_pkt));
                out_pkt->anim_phase_ms = tr->anim_phase_ms + elapsed;
                out_pkt->duration_ms = tr->duration_ms;
                out_pkt->zone_mask = tr->zone_mask;
                out_pkt->slot_origin_mask = tr->slot_origin_mask;
                out_pkt->attach = 0u;
                out_pkt->brightness = 100u;
            }
        }
    }
}

void sk_tp_drift_init(sk_tp_drift_t *tp, uint8_t deadzone)
{
    if (tp == NULL) {
        return;
    }
    memset(tp, 0, sizeof(*tp));
    tp->deadzone = (deadzone > SK_TP_DEADZONE_MAX) ? SK_TP_DEADZONE_MAX : deadzone;
}

void sk_tp_drift_reset(sk_tp_drift_t *tp)
{
    uint8_t dz;
    if (tp == NULL) {
        return;
    }
    dz = tp->deadzone;
    memset(tp, 0, sizeof(*tp));
    tp->deadzone = dz;
}

static int8_t clamp_i32_to_i8(int32_t v)
{
    if (v > 127) {
        return 127;
    }
    if (v < -127) {
        return -127;
    }
    return (int8_t)v;
}

void sk_tp_drift_filter(
    sk_tp_drift_t *tp,
    int8_t         raw_dx,
    int8_t         raw_dy,
    int8_t        *out_dx,
    int8_t        *out_dy)
{
    int32_t rel_x;
    int32_t rel_y;
    int32_t abs_rx;
    int32_t abs_ry;

    if ((tp == NULL) || (out_dx == NULL) || (out_dy == NULL)) {
        return;
    }

    rel_x = (int32_t)raw_dx - (int32_t)tp->bias_x;
    rel_y = (int32_t)raw_dy - (int32_t)tp->bias_y;
    abs_rx = (rel_x < 0) ? -rel_x : rel_x;
    abs_ry = (rel_y < 0) ? -rel_y : rel_y;

    if ((abs_rx <= 4) && (abs_ry <= 4) && ((rel_x != 0) || (rel_y != 0))) {
        if ((raw_dx == tp->cand_x) && (raw_dy == tp->cand_y)) {
            if (tp->steady_count < 255u) {
                tp->steady_count++;
            }
            if (tp->steady_count >= SK_TP_DRIFT_HOLD_SAMPLES) {
                tp->bias_x = (int16_t)raw_dx;
                tp->bias_y = (int16_t)raw_dy;
                tp->steady_count = 0u;
                tp->autozero_updates++;
                rel_x = 0;
                rel_y = 0;
            }
        } else {
            tp->cand_x = raw_dx;
            tp->cand_y = raw_dy;
            tp->steady_count = 1u;
        }
    } else {
        tp->steady_count = 0u;
    }

    *out_dx = sk_apply_deadzone_i8(clamp_i32_to_i8(rel_x), tp->deadzone);
    *out_dy = sk_apply_deadzone_i8(clamp_i32_to_i8(rel_y), tp->deadzone);
}

bool sk_fn_lock_is_media_active(bool fn_lock, bool fn_held)
{
    return (fn_lock != fn_held);
}

void sk_screen_cfg_defaults(sk_screen_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->host_role = (uint8_t)SK_SCR_ROLE_SYSTEM_OVERVIEW;
    cfg->mod_a_role = (uint8_t)SK_SCR_ROLE_MOD_A_GUIDE;
    cfg->host_brightness_pct = 80u;
    cfg->mod_a_brightness_pct = 80u;
    cfg->popup_ms_x100 = 20u; /* 2.0 s Fn/Win Lock notification popup */
    cfg->dirty_fps_cap = 30u;
    cfg->flags = 0u;
    cfg->reserved = 0u;
}

bool sk_screen_cfg_sanitize(sk_screen_cfg_t *cfg)
{
    bool modified = false;

    if (cfg == NULL) {
        return false;
    }

    if (cfg->host_role > (uint8_t)SK_SCR_ROLE_CUSTOM_WIDGET) {
        cfg->host_role = (uint8_t)SK_SCR_ROLE_SYSTEM_OVERVIEW;
        modified = true;
    }
    if (cfg->mod_a_role > (uint8_t)SK_SCR_ROLE_CUSTOM_WIDGET) {
        cfg->mod_a_role = (uint8_t)SK_SCR_ROLE_MOD_A_GUIDE;
        modified = true;
    }
    if (cfg->host_brightness_pct > 100u) {
        cfg->host_brightness_pct = 100u;
        modified = true;
    }
    if (cfg->mod_a_brightness_pct > 100u) {
        cfg->mod_a_brightness_pct = 100u;
        modified = true;
    }
    if (cfg->popup_ms_x100 < 5u) {
        cfg->popup_ms_x100 = 5u;
        modified = true;
    } else if (cfg->popup_ms_x100 > 50u) {
        cfg->popup_ms_x100 = 50u;
        modified = true;
    }
    if (cfg->dirty_fps_cap < 1u) {
        cfg->dirty_fps_cap = 1u;
        modified = true;
    } else if (cfg->dirty_fps_cap > 60u) {
        cfg->dirty_fps_cap = 60u;
        modified = true;
    }

    return modified;
}

void sk_screen_dirty_init(sk_screen_dirty_t *scr, uint8_t fps_cap)
{
    if (scr == NULL) {
        return;
    }
    memset(scr, 0, sizeof(*scr));
    if (fps_cap < 1u) {
        scr->fps_cap = 1u;
    } else if (fps_cap > 60u) {
        scr->fps_cap = 60u;
    } else {
        scr->fps_cap = fps_cap;
    }
}

void sk_screen_mark_dirty(sk_screen_dirty_t *scr, uint32_t region_mask)
{
    if (scr == NULL) {
        return;
    }
    scr->dirty_mask |= region_mask;
}

void sk_screen_trigger_popup(
    sk_screen_dirty_t *scr,
    uint32_t           region_mask,
    uint16_t           duration_ms,
    uint32_t           now_ms)
{
    if (scr == NULL) {
        return;
    }
    scr->popup_active = true;
    scr->popup_start_ms = now_ms;
    scr->popup_duration_ms = (duration_ms == 0u) ? 2000u : duration_ms;
    scr->dirty_mask |= region_mask;
}

bool sk_screen_should_flush(
    sk_screen_dirty_t *scr,
    uint32_t           now_ms,
    uint32_t          *out_flushed_mask)
{
    uint32_t min_interval_ms;

    if (out_flushed_mask != NULL) {
        *out_flushed_mask = 0u;
    }
    if (scr == NULL) {
        return false;
    }

    if (scr->popup_active &&
        ((now_ms - scr->popup_start_ms) >= (uint32_t)scr->popup_duration_ms)) {
        scr->popup_active = false;
        scr->dirty_mask |= 1u;
    }

    if (scr->dirty_mask == 0u) {
        return false;
    }

    min_interval_ms = 1000u / (uint32_t)((scr->fps_cap < 1u) ? 1u : scr->fps_cap);
    if (scr->has_flushed && ((now_ms - scr->last_flush_ms) < min_interval_ms)) {
        return false;
    }

    if (out_flushed_mask != NULL) {
        *out_flushed_mask = scr->dirty_mask;
    }
    scr->dirty_mask = 0u;
    scr->last_flush_ms = now_ms;
    scr->has_flushed = true;
    return true;
}
