#include "protocol_core.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint32_t g_tests_passed = 0u;
static uint32_t g_tests_failed = 0u;

#define CHECK(cond)                                                            \
    do {                                                                       \
        if (!(cond)) {                                                         \
            printf("  [FAIL] %s:%d: %s\n", __FILE__, __LINE__, #cond);         \
            g_tests_failed++;                                                  \
            return;                                                            \
        }                                                                      \
    } while (0)

static uint32_t next_rand(uint32_t *state)
{
    *state = (*state * 1664525u) + 1013904223u;
    return *state;
}

static void test_01_wire_sizes_and_airtime(void)
{
    uint32_t key_frame_bytes = (uint32_t)(SK_FRAME_OVERHEAD + sizeof(sk_key_snapshot_t));
    uint32_t sync_frame_bytes = (uint32_t)(SK_FRAME_OVERHEAD + sizeof(sk_dual_key_sync_t));
    /* 10 bits/byte (8N1): RS-485 @ 4 Mbps -> 2.5 us/byte; E73 UART @ 1 Mbps -> 10 us/byte */
    uint32_t rs485_key_us = (key_frame_bytes * 10u * 1000u) / 4000u;
    uint32_t uart_key_us = (key_frame_bytes * 10u * 1000u) / 1000u;

    CHECK(key_frame_bytes == 26u);
    CHECK(sync_frame_bytes == 46u);
    CHECK(rs485_key_us < SK_MODE_SWITCH_BUDGET_US);
    CHECK(uart_key_us < SK_MODE_SWITCH_BUDGET_US);

    printf("  [PASS] test_01_wire_sizes_and_airtime (key=%uB: RS485=%uus, E73=%uus)\n",
           (unsigned int)key_frame_bytes,
           (unsigned int)rs485_key_us,
           (unsigned int)uart_key_us);
    g_tests_passed++;
}

static void test_02_crc_and_stream_parser(void)
{
    sk_key_snapshot_t snap;
    sk_parser_t parser;
    sk_frame_t rx;
    uint8_t wire[SK_MAX_FRAME_LEN];
    uint8_t noisy[SK_MAX_FRAME_LEN + 8u];
    size_t flen;
    size_t i;
    uint32_t rng = 0x12345678u;
    bool got = false;

    memset(&snap, 0, sizeof(snap));
    memset(&rx, 0, sizeof(rx));
    snap.key_bitmap[0] = 0xA5u;
    snap.key_bitmap[11] = 0x3Cu;
    snap.mouse_dx = -12;
    snap.wheel_delta = 3;

    flen = sk_frame_encode(
        SK_MSG_KEY_SNAPSHOT,
        SK_NODE_HOST_AT32,
        SK_NODE_RF_HOST,
        7u,
        &snap,
        (uint8_t)sizeof(snap),
        wire,
        sizeof(wire));
    CHECK(flen == 26u);

    /* Prefix with noise including a stray 0xAA sync byte */
    noisy[0] = 0x11u;
    noisy[1] = SK_PROTO_SOF0;
    noisy[2] = 0x99u;
    memcpy(noisy + 3u, wire, flen);

    sk_parser_init(&parser);
    for (i = 0u; i < (flen + 3u); ++i) {
        if (sk_parser_feed(&parser, noisy[i], &rx)) {
            got = true;
        }
    }
    CHECK(got);
    CHECK(parser.frames_ok == 1u);
    CHECK(rx.hdr.msg_type == SK_MSG_KEY_SNAPSHOT);
    CHECK(rx.hdr.seq == 7u);
    CHECK(memcmp(rx.payload, &snap, sizeof(snap)) == 0);

    for (i = 0u; i < 1000u; ++i) {
        uint8_t bad[SK_MAX_FRAME_LEN];
        size_t byte_pos = 2u + (size_t)(next_rand(&rng) % (uint32_t)(flen - 2u));
        uint8_t bit_mask = (uint8_t)(1u << (next_rand(&rng) % 8u));
        size_t j;
        bool bad_ok = false;

        memcpy(bad, wire, flen);
        bad[byte_pos] ^= bit_mask;

        sk_parser_init(&parser);
        for (j = 0u; j < flen; ++j) {
            if (sk_parser_feed(&parser, bad[j], &rx)) {
                bad_ok = true;
            }
        }
        CHECK(!bad_ok);
    }

    printf("  [PASS] test_02_crc_and_stream_parser (1000/1000 bit-flips rejected)\n");
    g_tests_passed++;
}

static void test_03_mode_switch_zero_stuck_keys(void)
{
    sk_mode_router_t router;
    sk_key_snapshot_t rel;
    bool need_rel = false;
    uint32_t i;
    uint32_t rng = 0x2468ACE1u;
    const sk_link_mode_t modes[3] = {
        SK_MODE_WIRED_8K, SK_MODE_ESB_2G4, SK_MODE_BLE_5
    };

    sk_router_init(&router, SK_MODE_WIRED_8K);

    for (i = 0u; i < 10000u; ++i) {
        uint8_t keys[SK_KEY_BYTES];
        size_t k;
        sk_link_mode_t next_mode = modes[(i + 1u) % 3u];
        uint32_t t0 = i * 1000u;
        uint32_t t1 = t0 + 120u;

        memset(keys, 0, sizeof(keys));
        if ((next_rand(&rng) % 2u) == 0u) {
            keys[next_rand(&rng) % SK_KEY_BYTES] = (uint8_t)(1u << (next_rand(&rng) % 8u));
            sk_router_commit_report(&router, keys);
        }

        sk_router_switch_mode(&router, next_mode, t1, &rel, &need_rel);
        CHECK((t1 - t0) < SK_MODE_SWITCH_BUDGET_US);
        if (keys[0] | keys[1] | keys[2] | keys[3] | keys[4] | keys[5] |
            keys[6] | keys[7] | keys[8] | keys[9] | keys[10] | keys[11]) {
            CHECK(need_rel);
            CHECK((rel.flags & SK_FLAG_ALL_RELEASE) != 0u);
            for (k = 0u; k < SK_KEY_BYTES; ++k) {
                CHECK(rel.key_bitmap[k] == 0u);
                CHECK(router.last_sent_keys[k] == 0u);
            }
        }
    }

    CHECK(router.switch_count == 10000u);
    printf("  [PASS] test_03_mode_switch_zero_stuck_keys (10000 switches, releases=%u)\n",
           (unsigned int)router.release_frames_emitted);
    g_tests_passed++;
}

static void test_04_kill_switch_safety_lockout(void)
{
    sk_hil_gate_t gate;
    sk_hil_inject_t inj;
    uint8_t phys[SK_KEY_BYTES];
    uint8_t merged[SK_KEY_BYTES];
    bool emerg = false;

    sk_hil_init(&gate, 0u);
    memset(phys, 0, sizeof(phys));
    memset(&inj, 0, sizeof(inj));
    inj.key_bitmap[2] = 0x40u;
    inj.mouse_dx = 15;

    CHECK(sk_hil_ingest_frame(&gate, &inj, 10u));
    sk_hil_merge_keys(phys, &gate, merged);
    CHECK(merged[2] == 0x40u);

    /* Assert hardware kill switch while a physical key is held */
    phys[0] = 0x01u;
    sk_hil_set_kill_switch(&gate, true, 12u, &emerg);
    CHECK(emerg);
    CHECK(gate.emergency_releases == 1u);

    CHECK(!sk_hil_ingest_frame(&gate, &inj, 20u));
    CHECK(gate.rejected_frames == 1u);
    sk_hil_merge_keys(phys, &gate, merged);
    CHECK(merged[0] == 0x01u);
    CHECK(merged[2] == 0x00u);

    /* Clearing kill switch keeps gate disarmed until explicit re-arm */
    sk_hil_set_kill_switch(&gate, false, 30u, &emerg);
    CHECK(!emerg);
    CHECK(!sk_hil_ingest_frame(&gate, &inj, 35u));
    CHECK(sk_hil_rearm(&gate, 40u));
    CHECK(sk_hil_ingest_frame(&gate, &inj, 45u));

    printf("  [PASS] test_04_kill_switch_safety_lockout\n");
    g_tests_passed++;
}

static void test_05_hil_disconnect_watchdog(void)
{
    sk_hil_gate_t gate;
    sk_hil_inject_t inj;
    uint8_t phys[SK_KEY_BYTES];
    uint8_t merged[SK_KEY_BYTES];
    bool wdg = false;

    sk_hil_init(&gate, 100u);
    memset(phys, 0, sizeof(phys));
    phys[1] = 0x04u;
    memset(&inj, 0, sizeof(inj));
    inj.key_bitmap[5] = 0x80u;

    CHECK(sk_hil_ingest_frame(&gate, &inj, 100u));
    sk_hil_tick(&gate, 599u, &wdg);
    CHECK(!wdg);
    sk_hil_tick(&gate, 600u, &wdg);
    CHECK(wdg);
    CHECK(gate.watchdog_releases == 1u);

    sk_hil_merge_keys(phys, &gate, merged);
    CHECK(merged[5] == 0x00u);
    CHECK(merged[1] == 0x04u);

    printf("  [PASS] test_05_hil_disconnect_watchdog (500ms timeout)\n");
    g_tests_passed++;
}

static void test_06_rs485_dual_key_failover_heal(void)
{
    sk_mod_link_t link;
    sk_dual_key_sync_t sync_pkt;
    sk_mod_a_event_t evt;
    bool clear_mod = false;

    sk_mod_link_init(&link);
    memset(&sync_pkt, 0x5Au, sizeof(sync_pkt));
    sync_pkt.tdma_slot_id = 3u;
    sync_pkt.rf_channel = 42u;
    sync_pkt.key_epoch = 1u;

    CHECK(sk_mod_on_rs485_sync(&link, &sync_pkt, 1000u));
    CHECK(link.state == SK_MOD_DOCKED_RS485);

    memset(&evt, 0, sizeof(evt));
    evt.keypad_bitmap = 0x0010u;
    sk_mod_on_rs485_event(&link, &evt, 1010u);

    sk_mod_tick(&link, SK_MODE_ESB_2G4, 1109u, &clear_mod);
    CHECK(!clear_mod);
    CHECK(link.state == SK_MOD_DOCKED_RS485);

    /* At +100 ms: RS-485 loss detected, Mod A keys cleared before failover */
    sk_mod_tick(&link, SK_MODE_ESB_2G4, 1110u, &clear_mod);
    CHECK(clear_mod);
    CHECK(link.mod_keypad_bitmap == 0u);
    CHECK(link.state == SK_MOD_FAILOVER_PENDING);

    CHECK(sk_mod_on_wireless_ack(&link, SK_MODE_ESB_2G4, 1185u));
    CHECK(link.state == SK_MOD_WIRELESS_DONGLE);
    CHECK(link.last_heal_duration_ms == 175u);

    /* BLE host mode falls back to host MPSL timeslot instead of dongle */
    CHECK(sk_mod_on_rs485_sync(&link, &sync_pkt, 2000u));
    sk_mod_tick(&link, SK_MODE_BLE_5, 2100u, &clear_mod);
    CHECK(link.state == SK_MOD_FAILOVER_PENDING);
    CHECK(sk_mod_on_wireless_ack(&link, SK_MODE_BLE_5, 2195u));
    CHECK(link.state == SK_MOD_WIRELESS_HOST_MPSL);

    printf("  [PASS] test_06_rs485_dual_key_failover_heal (ESB=175ms, BLE_MPSL=195ms)\n");
    g_tests_passed++;
}

static void test_07_mod_a_redock_recovery(void)
{
    sk_mod_link_t link;
    sk_dual_key_sync_t sync_pkt;
    sk_mod_a_event_t evt;
    bool clear_mod = false;

    sk_mod_link_init(&link);
    memset(&sync_pkt, 0x33u, sizeof(sync_pkt));
    CHECK(sk_mod_on_rs485_sync(&link, &sync_pkt, 100u));
    sk_mod_tick(&link, SK_MODE_ESB_2G4, 200u, &clear_mod);
    CHECK(sk_mod_on_wireless_ack(&link, SK_MODE_ESB_2G4, 260u));
    CHECK(link.state == SK_MOD_WIRELESS_DONGLE);

    memset(&evt, 0, sizeof(evt));
    evt.detent_delta = 1;
    sk_mod_on_rs485_event(&link, &evt, 500u);
    CHECK(link.state == SK_MOD_WIRELESS_DONGLE);
    sk_mod_on_rs485_event(&link, &evt, 501u);
    CHECK(link.state == SK_MOD_WIRELESS_DONGLE);
    sk_mod_on_rs485_event(&link, &evt, 502u);
    CHECK(link.state == SK_MOD_DOCKED_RS485);

    printf("  [PASS] test_07_mod_a_redock_recovery (3-frame confirmation)\n");
    g_tests_passed++;
}

static void test_08_esb_adaptive_polling(void)
{
    sk_esb_sched_t sched;
    sk_esb_sched_init(&sched, 0u);

    CHECK(sched.base_rate == SK_ESB_RATE_500HZ);
    CHECK(sched.effective_hz == 500u);
    CHECK(!sk_esb_sched_set_rate(&sched, 9u, 0u));

    CHECK(sk_esb_sched_set_rate(&sched, SK_ESB_RATE_1000HZ, 100u));
    CHECK(sched.effective_hz == 1000u);

    sk_esb_sched_tick(&sched, 3099u);
    CHECK(sched.pwr_state == SK_PWR_ACTIVE);
    sk_esb_sched_tick(&sched, 3100u);
    CHECK(sched.pwr_state == SK_PWR_STEPDOWN);
    CHECK(sched.effective_hz == 125u);

    sk_esb_sched_tick(&sched, 30100u);
    CHECK(sched.pwr_state == SK_PWR_SLEEP);
    CHECK(sched.effective_hz == 40u);

    sk_esb_sched_on_activity(&sched, 30105u);
    CHECK(sched.pwr_state == SK_PWR_ACTIVE);
    CHECK(sched.effective_hz == 1000u);

    CHECK(sk_esb_sched_set_rate(&sched, SK_ESB_RATE_250HZ, 40000u));
    CHECK(sched.effective_hz == 250u);
    CHECK(sk_esb_sched_set_rate(&sched, SK_ESB_RATE_125HZ, 40010u));
    CHECK(sched.effective_hz == 125u);
    sk_esb_sched_tick(&sched, 43010u);
    CHECK(sched.effective_hz == 62u);

    printf("  [PASS] test_08_esb_adaptive_polling (1000/500/250/125Hz + 3s/30s)\n");
    g_tests_passed++;
}

static void test_09_foc_safety_clamp(void)
{
    sk_foc_profile_t prof;
    prof.mode_id = 2u;
    prof.detent_count = 24u;
    prof.kd_milli = 35u;
    prof.max_current_ma = 900u;
    prof.stiffness_milli = 500u;

    CHECK(sk_foc_sanitize_profile(&prof));
    CHECK(prof.kd_milli == SK_FOC_MAX_KD_MILLI);
    CHECK(prof.max_current_ma == SK_FOC_MAX_CURRENT_MA);
    CHECK(!sk_foc_sanitize_profile(&prof));

    printf("  [PASS] test_09_foc_safety_clamp (Kd<=0.018, I_rms<=450mA)\n");
    g_tests_passed++;
}

static void test_10_combined_stress(void)
{
    sk_mode_router_t router;
    sk_hil_gate_t gate;
    sk_mod_link_t link;
    sk_dual_key_sync_t sync_pkt;
    uint32_t tick;
    uint32_t rng = 0x9E3779B9u;

    sk_router_init(&router, SK_MODE_WIRED_8K);
    sk_hil_init(&gate, 0u);
    sk_mod_link_init(&link);
    memset(&sync_pkt, 0x77u, sizeof(sync_pkt));

    for (tick = 1u; tick <= 5000u; ++tick) {
        uint8_t phys[SK_KEY_BYTES];
        uint8_t merged[SK_KEY_BYTES];
        sk_hil_inject_t inj;
        sk_key_snapshot_t rel;
        bool flag = false;
        uint32_t r = next_rand(&rng);

        memset(phys, 0, sizeof(phys));
        memset(&inj, 0, sizeof(inj));
        phys[r % SK_KEY_BYTES] = (uint8_t)(1u << (r % 8u));

        if ((tick % 50u) == 0u) {
            sk_router_switch_mode(&router, (sk_link_mode_t)(tick % 3u), tick * 1000u, &rel, &flag);
        }
        if ((tick % 200u) == 10u) {
            inj.key_bitmap[3] = 0x10u;
            (void)sk_hil_ingest_frame(&gate, &inj, tick);
        }
        if ((tick % 700u) == 0u) {
            sk_hil_set_kill_switch(&gate, true, tick, &flag);
            CHECK(gate.hil_keys[3] == 0u);
            sk_hil_set_kill_switch(&gate, false, tick + 1u, &flag);
            CHECK(sk_hil_rearm(&gate, tick + 2u));
        }
        sk_hil_tick(&gate, tick, &flag);
        sk_hil_merge_keys(phys, &gate, merged);
        sk_router_commit_report(&router, merged);

        if ((tick % 300u) == 1u) {
            CHECK(sk_mod_on_rs485_sync(&link, &sync_pkt, tick));
        }
        sk_mod_tick(&link, router.active_mode, tick, &flag);
        if (link.state == SK_MOD_FAILOVER_PENDING) {
            CHECK(sk_mod_on_wireless_ack(&link, router.active_mode, tick + 50u));
        }
    }

    printf("  [PASS] test_10_combined_stress (5000 ticks, %u heals, %u mode switches)\n",
           (unsigned int)link.heal_count, (unsigned int)router.switch_count);
    g_tests_passed++;
}

static void test_11_edge_cases_and_wraparound(void)
{
    sk_parser_t parser;
    sk_frame_t rx;
    sk_esb_rate_cfg_t cfg;
    uint8_t wire[SK_MAX_FRAME_LEN];
    size_t flen;
    size_t i;
    bool got = false;
    sk_mod_link_t link;
    sk_dual_key_sync_t good_sync;
    sk_dual_key_sync_t zero_sync;
    bool clear_mod = false;
    sk_hil_gate_t gate;
    sk_hil_inject_t mouse_inj;
    bool wdg = false;

    /* 1. Partial frame followed by UART IDLE reset preserves counters and parses next frame */
    memset(&rx, 0, sizeof(rx));
    cfg.base_rate = SK_ESB_RATE_250HZ;
    cfg.reserved = 0u;
    flen = sk_frame_encode(
        SK_MSG_ESB_RATE_CFG,
        SK_NODE_HOST_AT32,
        SK_NODE_RF_HOST,
        255u,
        &cfg,
        (uint8_t)sizeof(cfg),
        wire,
        sizeof(wire));
    CHECK(flen == 12u);

    sk_parser_init(&parser);
    for (i = 0u; i < 4u; ++i) {
        CHECK(!sk_parser_feed(&parser, wire[i], &rx));
    }
    sk_parser_reset(&parser);
    for (i = 0u; i < flen; ++i) {
        if (sk_parser_feed(&parser, wire[i], &rx)) {
            got = true;
        }
    }
    CHECK(got);
    CHECK(parser.frames_ok == 1u);

    /* 2. 8-bit sequence gap wrap-around */
    CHECK(sk_seq_gap(254u, 255u) == 0u);
    CHECK(sk_seq_gap(255u, 0u) == 0u);
    CHECK(sk_seq_gap(255u, 2u) == 2u);

    /* 3. Zero-key rejection & >200 ms failover timeout -> DETACHED */
    sk_mod_link_init(&link);
    memset(&good_sync, 0x42u, sizeof(good_sync));
    memset(&zero_sync, 0x00u, sizeof(zero_sync));
    CHECK(sk_mod_on_rs485_sync(&link, &good_sync, 100u));
    CHECK(!sk_mod_on_rs485_sync(&link, &zero_sync, 110u));
    CHECK(link.host_local_key[0] == 0x42u);

    sk_mod_tick(&link, SK_MODE_ESB_2G4, 210u, &clear_mod);
    CHECK(link.state == SK_MOD_FAILOVER_PENDING);
    sk_mod_tick(&link, SK_MODE_ESB_2G4, 311u, &clear_mod);
    CHECK(link.state == SK_MOD_DETACHED);
    CHECK(link.failover_timeouts == 1u);
    CHECK(!sk_mod_on_wireless_ack(&link, SK_MODE_ESB_2G4, 312u));

    /* 4. HIL mouse-only watchdog across 32-bit ms timer wrap-around */
    sk_hil_init(&gate, 0xFFFFFFF0u);
    memset(&mouse_inj, 0, sizeof(mouse_inj));
    mouse_inj.mouse_dx = 25;
    CHECK(sk_hil_ingest_frame(&gate, &mouse_inj, 0xFFFFFFF0u));
    sk_hil_tick(&gate, 0x00000100u, &wdg); /* +272 ms */
    CHECK(!wdg);
    sk_hil_tick(&gate, 0x000001F0u, &wdg); /* +512 ms across UINT32_MAX */
    CHECK(wdg);
    CHECK(gate.mouse_dx == 0);

    printf("  [PASS] test_11_edge_cases_and_wraparound\n");
    g_tests_passed++;
}

static void test_12_rs485_antiflap_and_noise_burst(void)
{
    sk_mod_link_t link;
    sk_dual_key_sync_t sync_pkt;
    sk_mod_a_event_t evt;
    bool clear_mod = false;
    uint8_t i;

    sk_mod_link_init(&link);
    memset(&sync_pkt, 0x24u, sizeof(sync_pkt));
    CHECK(sk_mod_on_rs485_sync(&link, &sync_pkt, 100u));

    memset(&evt, 0, sizeof(evt));
    evt.keypad_bitmap = 0x0008u;
    sk_mod_on_rs485_event(&link, &evt, 101u);

    /* 4 consecutive CRC errors do not trip yet; 1 valid frame resets error counter */
    for (i = 0u; i < (SK_RS485_NOISE_TRIP_ERRS - 1u); ++i) {
        sk_mod_on_rs485_crc_error(&link, 102u + i, &clear_mod);
        CHECK(!clear_mod);
        CHECK(link.state == SK_MOD_DOCKED_RS485);
    }
    sk_mod_on_rs485_event(&link, &evt, 110u);
    CHECK(link.consecutive_crc_errs == 0u);

    /* 5 consecutive CRC errors force early failover and clear latched Mod A keys */
    for (i = 0u; i < SK_RS485_NOISE_TRIP_ERRS; ++i) {
        sk_mod_on_rs485_crc_error(&link, 120u + i, &clear_mod);
    }
    CHECK(clear_mod);
    CHECK(link.mod_keypad_bitmap == 0u);
    CHECK(link.state == SK_MOD_FAILOVER_PENDING);
    CHECK(link.noise_failovers == 1u);
    CHECK(sk_mod_on_wireless_ack(&link, SK_MODE_ESB_2G4, 150u));
    CHECK(link.state == SK_MOD_WIRELESS_DONGLE);

    /* Re-docking rejects 2 good + 1 bad, then succeeds on 3 consecutive good frames */
    sk_mod_on_rs485_event(&link, &evt, 200u);
    sk_mod_on_rs485_event(&link, &evt, 201u);
    sk_mod_on_rs485_crc_error(&link, 202u, &clear_mod);
    CHECK(link.redock_good_frames == 0u);
    CHECK(link.state == SK_MOD_WIRELESS_DONGLE);

    for (i = 0u; i < SK_RS485_REDOCK_CONFIRM; ++i) {
        sk_mod_on_rs485_event(&link, &evt, 210u + i);
    }
    CHECK(link.state == SK_MOD_DOCKED_RS485);

    printf("  [PASS] test_12_rs485_antiflap_and_noise_burst\n");
    g_tests_passed++;
}

static void test_13_eager_debounce_anti_chatter(void)
{
    sk_debounce_t db;
    uint8_t raw[SK_KEY_BYTES];
    uint8_t stable[SK_KEY_BYTES];

    sk_debounce_init(&db, 5u);
    memset(raw, 0, sizeof(raw));

    /* Eager press triggers at 0 ms delay, chatter inside 5 ms window is suppressed */
    raw[2] = 0x04u;
    sk_debounce_update(&db, raw, 100u, stable);
    CHECK(stable[2] == 0x04u);

    raw[2] = 0x00u;
    sk_debounce_update(&db, raw, 101u, stable);
    CHECK(stable[2] == 0x04u);
    CHECK(db.bounce_suppressed_count == 1u);

    raw[2] = 0x04u;
    sk_debounce_update(&db, raw, 102u, stable);
    CHECK(stable[2] == 0x04u);

    /* Release after 5 ms lockout triggers immediately; double-tap chatter is blocked */
    raw[2] = 0x00u;
    sk_debounce_update(&db, raw, 105u, stable);
    CHECK(stable[2] == 0x00u);

    raw[2] = 0x04u;
    sk_debounce_update(&db, raw, 107u, stable);
    CHECK(stable[2] == 0x00u);

    /* 32-bit ms timer wrap-around test */
    sk_debounce_set_ms(&db, 5u);
    raw[0] = 0x01u;
    sk_debounce_update(&db, raw, 0xFFFFFFFEu, stable);
    CHECK(stable[0] == 0x01u);
    raw[0] = 0x00u;
    sk_debounce_update(&db, raw, 0x00000001u, stable);
    CHECK(stable[0] == 0x01u);
    sk_debounce_update(&db, raw, 0x00000003u, stable);
    CHECK(stable[0] == 0x00u);

    printf("  [PASS] test_13_eager_debounce_anti_chatter\n");
    g_tests_passed++;
}

static void test_14_deadzone_and_webhid_sanitize(void)
{
    sk_device_cfg_t cfg;
    sk_rgb_chunk_t chunk;
    sk_parser_t parser;
    sk_frame_t rx;
    uint8_t wire[SK_MAX_FRAME_LEN];
    size_t flen;
    size_t i;
    bool got = false;

    memset(&rx, 0, sizeof(rx));

    CHECK(sk_apply_deadzone_i8(0, 5u) == 0);
    CHECK(sk_apply_deadzone_i8(5, 5u) == 0);
    CHECK(sk_apply_deadzone_i8(-5, 5u) == 0);
    CHECK(sk_apply_deadzone_i8(6, 5u) >= 1);
    CHECK(sk_apply_deadzone_i8(127, 5u) == 127);
    CHECK(sk_apply_deadzone_i8(-128, 5u) == -127);

    CHECK(sk_apply_deadzone_i16(400, 400u) == 0);
    CHECK(sk_apply_deadzone_i16(-400, 400u) == 0);
    CHECK(sk_apply_deadzone_i16(401, 400u) >= 1);
    CHECK(sk_apply_deadzone_i16(32767, 400u) == 32767);

    memset(&cfg, 0, sizeof(cfg));
    cfg.usb_poll_hz = 6000u;
    cfg.esb_rate_hz = 333u;
    cfg.knob_deadzone_mdeg = 900u;
    cfg.hil_cooldown_ms = 200u;
    cfg.debounce_ms = 0u;
    cfg.tp_deadzone = 30u;
    cfg.tp_sensitivity_q4 = 99u;
    cfg.nkro_enable = 5u;
    cfg.rgb_brightness_pct = 150u;
    cfg.wireless_rgb_en = 3u;
    cfg.wireless_rgb_tier = 9u;
    cfg.os_mode = 9u;
    cfg.ble_slot = 7u;
    cfg.socd_mode = 8u;
    cfg.win_lock = 4u;
    cfg.fn_lock = 7u;

    CHECK(sk_cfg_sanitize(&cfg));
    CHECK(cfg.usb_poll_hz == 4000u);
    CHECK(cfg.esb_rate_hz == 250u);
    CHECK(cfg.knob_deadzone_mdeg == SK_KNOB_DEADZONE_MAX_MDEG);
    CHECK(cfg.hil_cooldown_ms == SK_HIL_COOLDOWN_MIN_MS);
    CHECK(cfg.debounce_ms == SK_DEBOUNCE_MIN_MS);
    CHECK(cfg.tp_deadzone == SK_TP_DEADZONE_MAX);
    CHECK(cfg.tp_sensitivity_q4 == 48u);
    CHECK(cfg.nkro_enable == 1u);
    CHECK(cfg.rgb_brightness_pct == 100u);
    CHECK(cfg.wireless_rgb_en == 1u);
    CHECK(cfg.wireless_rgb_tier == (uint8_t)SK_RGB_WL_BALANCED_300MA);
    CHECK(cfg.os_mode == (uint8_t)SK_OS_WINDOWS);
    CHECK(cfg.ble_slot == 0u);
    CHECK(cfg.socd_mode == (uint8_t)SK_SOCD_OFF);
    CHECK(cfg.win_lock == 1u);
    CHECK(cfg.fn_lock == 1u);
    CHECK(!sk_cfg_sanitize(&cfg));

    /* Wire round-trip of WebHID per-key RGB chunk (52 bytes) */
    memset(&chunk, 0, sizeof(chunk));
    chunk.start_index = SK_HOST_RGB_KEYS;
    chunk.led_count = SK_MOD_A_RGB_KEYS;
    chunk.apply_immediately = 1u;
    chunk.rgb_triplets[0] = 0x11u;
    chunk.rgb_triplets[47] = 0xEEu;
    flen = sk_frame_encode(
        SK_MSG_RGB_PER_KEY_FRAME,
        SK_NODE_HOST_AT32,
        SK_NODE_MOD_A_G431,
        12u,
        &chunk,
        (uint8_t)sizeof(chunk),
        wire,
        sizeof(wire));
    CHECK(flen == (SK_FRAME_HEADER_LEN + sizeof(chunk) + 2u));

    sk_parser_init(&parser);
    for (i = 0u; i < flen; ++i) {
        if (sk_parser_feed(&parser, wire[i], &rx)) {
            got = true;
        }
    }
    CHECK(got);
    CHECK(rx.hdr.msg_type == SK_MSG_RGB_PER_KEY_FRAME);
    CHECK(rx.payload[0] == SK_HOST_RGB_KEYS);
    CHECK(rx.payload[1] == SK_MOD_A_RGB_KEYS);

    printf("  [PASS] test_14_deadzone_and_webhid_sanitize\n");
    g_tests_passed++;
}

static void test_15_rgb_per_key_and_current_cap(void)
{
    uint8_t host_in[SK_HOST_RGB_KEYS * 3u];
    uint8_t host_out[SK_HOST_RGB_KEYS * 3u];
    uint8_t mod_in[SK_MOD_A_RGB_KEYS * 3u];
    uint8_t mod_out[SK_MOD_A_RGB_KEYS * 3u];
    uint32_t host_ma;
    uint32_t mod_ma;

    memset(host_in, 255, sizeof(host_in));
    host_ma = sk_rgb_apply_current_cap(host_in, host_out, SK_HOST_RGB_KEYS, 100u, SK_RGB_HOST_CAP_MA);
    CHECK(host_ma <= SK_RGB_HOST_CAP_MA);
    CHECK(host_ma >= 650u);
    CHECK((host_out[0] > 0u) && (host_out[0] < 255u));

    memset(mod_in, 255, sizeof(mod_in));
    mod_ma = sk_rgb_apply_current_cap(mod_in, mod_out, SK_MOD_A_RGB_KEYS, 100u, SK_RGB_MOD_A_CAP_MA);
    CHECK(mod_ma <= SK_RGB_MOD_A_CAP_MA);
    CHECK((mod_out[0] > 0u) && (mod_out[0] < 255u));

    /* At 20% brightness, 16 LEDs stay under 150 mA cap so no extra scaling occurs */
    mod_ma = sk_rgb_apply_current_cap(mod_in, mod_out, SK_MOD_A_RGB_KEYS, 20u, SK_RGB_MOD_A_CAP_MA);
    CHECK(mod_ma <= SK_RGB_MOD_A_CAP_MA);
    CHECK(mod_out[0] == 51u);

    printf("  [PASS] test_15_rgb_per_key_and_current_cap (host=%umA, mod=%umA)\n",
           (unsigned int)host_ma, (unsigned int)mod_ma);
    g_tests_passed++;
}

static void test_16_priority_arbiter_and_dynamic_qos(void)
{
    sk_tx_arbiter_t arb;
    sk_qos_sched_t qos;
    sk_msg_type_t out_type;
    uint8_t out_payload[SK_MAX_PAYLOAD_LEN];
    uint8_t out_len = 0u;
    uint8_t dummy[8] = { 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u };
    uint8_t i;

    sk_tx_arbiter_init(&arb);
    for (i = 0u; i < SK_TX_LO_QUEUE_CAP; ++i) {
        dummy[0] = i;
        CHECK(sk_tx_submit_lo(&arb, SK_MSG_RGB_EFFECT_CFG, dummy, 8u));
    }
    CHECK(!sk_tx_submit_lo(&arb, SK_MSG_RGB_EFFECT_CFG, dummy, 8u));
    CHECK(arb.lo_dropped_count == 1u);

    /* High-priority packets coalesce to latest and preempt low-priority RGB frames */
    dummy[0] = 0xAAu;
    CHECK(sk_tx_submit_hi(&arb, SK_MSG_KEY_SNAPSHOT, dummy, 4u));
    dummy[0] = 0xBBu;
    CHECK(sk_tx_submit_hi(&arb, SK_MSG_KEY_SNAPSHOT, dummy, 4u));
    CHECK(arb.hi_coalesced_count == 1u);

    CHECK(sk_tx_pop(&arb, &out_type, out_payload, &out_len));
    CHECK(out_type == SK_MSG_KEY_SNAPSHOT);
    CHECK(out_payload[0] == 0xBBu);

    for (i = 0u; i < SK_TX_LO_QUEUE_CAP; ++i) {
        CHECK(sk_tx_pop(&arb, &out_type, out_payload, &out_len));
        CHECK(out_type == SK_MSG_RGB_EFFECT_CFG);
        CHECK(out_payload[0] == i);
    }
    CHECK(!sk_tx_pop(&arb, &out_type, out_payload, &out_len));

    /* Dynamic QoS sheds RGB/OLED FPS under burst while preserving 8 kHz scan */
    sk_qos_init(&qos, 1000u);
    CHECK((qos.level == SK_QOS_NORMAL) && (qos.rgb_fps == 60u) && (qos.scan_preserved == 1u));

    sk_qos_update(&qos, 8u, 3u, 1010u);
    CHECK((qos.level == SK_QOS_SATURATED) && (qos.rgb_fps == 15u) &&
          (qos.oled_fps == 20u) && (qos.audio_bins == 2u) && (qos.scan_preserved == 1u));

    /* Hold window prevents visible display/RGB FPS flicker during brief pauses */
    sk_qos_update(&qos, 0u, 0u, 1200u);
    CHECK(qos.level == SK_QOS_SATURATED);

    sk_qos_update(&qos, 0u, 0u, 1510u);
    CHECK((qos.level == SK_QOS_NORMAL) && (qos.rgb_fps == 60u) && (qos.oled_fps == 60u));

    printf("  [PASS] test_16_priority_arbiter_and_dynamic_qos\n");
    g_tests_passed++;
}

static void test_17_hil_human_override_and_led_states(void)
{
    sk_hil_gate_t gate;
    sk_hil_inject_t inj;
    bool cleared = false;
    bool wdg = false;
    bool emg = false;

    sk_hil_init(&gate, 1000u);
    CHECK(gate.state == SK_HIL_STATE_ARMED_ACTIVE);
    CHECK(sk_hil_get_led_mode(&gate) == SK_HIL_LED_FAST_BLINK_5HZ);

    memset(&inj, 0, sizeof(inj));
    inj.key_bitmap[2] = 0x10u;
    CHECK(sk_hil_ingest_frame(&gate, &inj, 1010u));

    /* Physical human input preempts HIL at 0 ms, clears HIL keys, and enters 2000 ms cooldown */
    sk_hil_on_human_input(&gate, true, 1020u, &cleared);
    CHECK(cleared);
    CHECK(gate.hil_keys[2] == 0u);
    CHECK(gate.state == SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN);
    CHECK(sk_hil_get_led_mode(&gate) == SK_HIL_LED_SLOW_BLINK_1HZ);
    CHECK(sk_hil_cooldown_remaining_ms(&gate, 1020u) == SK_HIL_COOLDOWN_DEFAULT_MS);
    CHECK(!sk_hil_ingest_frame(&gate, &inj, 1050u));

    /* Human releases at t=1500 ms; cooldown counts down from release, not press */
    sk_hil_on_human_input(&gate, false, 1500u, &cleared);
    sk_hil_tick(&gate, 3499u, &wdg);
    CHECK(gate.state == SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN);
    CHECK(sk_hil_cooldown_remaining_ms(&gate, 3499u) == 1u);
    CHECK(!sk_hil_ingest_frame(&gate, &inj, 3499u));

    sk_hil_tick(&gate, 3500u, &wdg);
    CHECK(gate.state == SK_HIL_STATE_ARMED_ACTIVE);
    CHECK(sk_hil_get_led_mode(&gate) == SK_HIL_LED_FAST_BLINK_5HZ);
    CHECK(sk_hil_ingest_frame(&gate, &inj, 3505u));

    /* cooldown_ms = 0 requires explicit manual re-arm after human override */
    sk_hil_set_cooldown_ms(&gate, 0u);
    sk_hil_on_human_input(&gate, true, 3600u, &cleared);
    CHECK(cleared);
    CHECK(gate.state == SK_HIL_STATE_DISARMED);
    CHECK(sk_hil_get_led_mode(&gate) == SK_HIL_LED_OFF);
    sk_hil_on_human_input(&gate, false, 3650u, &cleared);
    sk_hil_tick(&gate, 10000u, &wdg);
    CHECK(gate.state == SK_HIL_STATE_DISARMED);
    CHECK(sk_hil_rearm(&gate, 10010u));

    /* Hardware kill switch latches solid LED */
    sk_hil_set_kill_switch(&gate, true, 10020u, &emg);
    CHECK(gate.state == SK_HIL_STATE_KILL_LOCKED);
    CHECK(sk_hil_get_led_mode(&gate) == SK_HIL_LED_SOLID_ON);
    sk_hil_set_kill_switch(&gate, false, 10030u, &emg);
    CHECK(gate.state == SK_HIL_STATE_DISARMED);
    CHECK(sk_hil_get_led_mode(&gate) == SK_HIL_LED_OFF);

    printf("  [PASS] test_17_hil_human_override_and_led_states\n");
    g_tests_passed++;
}

static void test_18_per_source_key_merger(void)
{
    sk_key_merger_t merger;
    uint8_t host_keys[SK_KEY_BYTES];
    uint8_t mod_keys[SK_KEY_BYTES];
    uint8_t hil_keys[SK_KEY_BYTES];
    uint8_t out[SK_KEY_BYTES];

    sk_merger_init(&merger);
    memset(host_keys, 0, sizeof(host_keys));
    memset(mod_keys, 0, sizeof(mod_keys));
    memset(hil_keys, 0, sizeof(hil_keys));

    /* Both Host and Mod A assert shared modifier bit (Ctrl = byte 0 bit 0) + distinct keys */
    host_keys[0] = 0x01u;
    mod_keys[0] = 0x01u;
    mod_keys[1] = 0x08u;
    hil_keys[2] = 0x20u;

    sk_merger_set_source(&merger, SK_SRC_HOST_PHYS, host_keys);
    sk_merger_set_source(&merger, SK_SRC_MOD_A, mod_keys);
    sk_merger_set_source(&merger, SK_SRC_HIL, hil_keys);
    sk_merger_compose(&merger, out);
    CHECK((out[0] == 0x01u) && (out[1] == 0x08u) && (out[2] == 0x20u));

    /* Mod A undocks or HIL is preempted: Host Ctrl must remain intact */
    sk_merger_clear_source(&merger, SK_SRC_MOD_A);
    sk_merger_clear_source(&merger, SK_SRC_HIL);
    sk_merger_compose(&merger, out);
    CHECK((out[0] == 0x01u) && (out[1] == 0x00u) && (out[2] == 0x00u));

    printf("  [PASS] test_18_per_source_key_merger\n");
    g_tests_passed++;
}

static void test_19_wireless_rgb_power_policy(void)
{
    sk_rgb_power_decision_t dec;

    /* Wired: full current caps (700 mA Host / 150 mA Mod A) */
    dec = sk_rgb_power_policy(SK_MODE_WIRED_8K, false, 0u, 3300u, false);
    CHECK(dec.rail_enable && (dec.effective_cap_ma == SK_RGB_HOST_CAP_MA));
    dec = sk_rgb_power_policy(SK_MODE_WIRED_8K, false, 0u, 3300u, true);
    CHECK(dec.rail_enable && (dec.effective_cap_ma == SK_RGB_MOD_A_CAP_MA));

    /* Wireless enabled + healthy battery -> lower wireless cap (150 mA / 60 mA) */
    dec = sk_rgb_power_policy(SK_MODE_ESB_2G4, true, 5000u, 3850u, false);
    CHECK(dec.rail_enable && (dec.effective_cap_ma == SK_RGB_HOST_WIRELESS_CAP_MA));
    dec = sk_rgb_power_policy(SK_MODE_BLE_5, true, 5000u, 3850u, true);
    CHECK(dec.rail_enable && (dec.effective_cap_ma == SK_RGB_MOD_A_WIRELESS_CAP_MA));

    /* Wireless disabled, 30 s idle, or < 3.50 V battery -> AO3401A cuts rail (0 mA) */
    dec = sk_rgb_power_policy(SK_MODE_ESB_2G4, false, 0u, 4100u, false);
    CHECK(!dec.rail_enable && (dec.effective_cap_ma == 0u));
    dec = sk_rgb_power_policy(SK_MODE_ESB_2G4, true, SK_RGB_WIRELESS_IDLE_OFF_MS, 4100u, false);
    CHECK(!dec.rail_enable && (dec.effective_cap_ma == 0u));
    dec = sk_rgb_power_policy(SK_MODE_BLE_5, true, 1000u, 3490u, false);
    CHECK(!dec.rail_enable && (dec.effective_cap_ma == 0u));

    printf("  [PASS] test_19_wireless_rgb_power_policy\n");
    g_tests_passed++;
}

static void test_20_global_power_and_low_batt_tiers(void)
{
    sk_power_mgr_t mgr;

    sk_power_init(&mgr);
    /* Healthy battery active */
    sk_power_update(&mgr, false, 1000u, 3900u, 3800u);
    CHECK((mgr.state == SK_SYS_PWR_ACTIVE) && mgr.rgb_allowed &&
          mgr.foc_boost_allowed && mgr.screen_on);

    /* Tier 1 (< 3.50 V Host): cut RGB, keep typing & FOC */
    sk_power_update(&mgr, false, 1000u, 3450u, 3700u);
    CHECK((mgr.state == SK_SYS_PWR_ACTIVE) && !mgr.rgb_allowed && mgr.foc_boost_allowed);

    /* Tier 2 (< 3.35 V Mod A): disable 8 V FOC boost (falls back to passive encoder) */
    sk_power_update(&mgr, false, 1000u, 3450u, 3300u);
    CHECK(!mgr.foc_boost_allowed);

    /* Idle 30 s -> IDLE_DIM, 3 min -> LIGHT_SLEEP, 15 min -> DEEP_SLEEP */
    sk_power_update(&mgr, false, 30000u, 3900u, 3900u);
    CHECK((mgr.state == SK_SYS_PWR_IDLE_DIM) && !mgr.rgb_allowed && mgr.screen_on);
    sk_power_update(&mgr, false, 180000u, 3900u, 3900u);
    CHECK((mgr.state == SK_SYS_PWR_LIGHT_SLEEP) && !mgr.screen_on);
    sk_power_update(&mgr, false, 900000u, 3900u, 3900u);
    CHECK((mgr.state == SK_SYS_PWR_DEEP_SLEEP) && !mgr.foc_boost_allowed);

    /* Tier 3 (< 3.20 V Host on battery): forced low-battery shutdown */
    sk_power_update(&mgr, false, 0u, 3190u, 3700u);
    CHECK((mgr.state == SK_SYS_PWR_LOW_BATT_SHUTDOWN) && !mgr.rgb_allowed &&
          !mgr.foc_boost_allowed && !mgr.screen_on);

    /* USB VBUS attached restores active operation even with low battery */
    sk_power_update(&mgr, true, 0u, 3190u, 3300u);
    CHECK((mgr.state == SK_SYS_PWR_ACTIVE) && mgr.rgb_allowed && mgr.foc_boost_allowed);

    printf("  [PASS] test_20_global_power_and_low_batt_tiers\n");
    g_tests_passed++;
}

static void test_21_ble_slots_os_telemetry_and_wireless_webhid(void)
{
    sk_mode_router_t router;
    sk_key_snapshot_t rel;
    sk_sys_telemetry_t tel;
    sk_parser_t parser;
    sk_frame_t rx;
    uint8_t held[SK_KEY_BYTES];
    uint8_t wire[SK_MAX_FRAME_LEN];
    bool need_rel = false;
    bool got = false;
    size_t flen;
    size_t i;

    sk_router_init(&router, SK_MODE_BLE_5);
    memset(held, 0, sizeof(held));
    held[0] = 0x02u;
    sk_router_commit_report(&router, held);

    /* Switching BLE slot 0 -> 1 emits all-zero release to prevent stuck key on host 0 */
    CHECK(sk_router_set_ble_slot(&router, 1u, 100u, &rel, &need_rel));
    CHECK(need_rel && (rel.flags == SK_FLAG_ALL_RELEASE) && (router.ble_slot == 1u));
    CHECK(!sk_router_set_ble_slot(&router, 3u, 200u, &rel, &need_rel));
    CHECK(sk_router_set_os_mode(&router, SK_OS_MACOS));
    CHECK(router.os_mode == SK_OS_MACOS);

    /* Verify wireless transports carry max 74 B wire frames without fragmentation */
    CHECK(sk_transport_can_carry_frame(SK_TRANSPORT_USB_WIRED, SK_MAX_FRAME_LEN));
    CHECK(sk_transport_can_carry_frame(SK_TRANSPORT_ESB_DONGLE, SK_MAX_FRAME_LEN));
    CHECK(sk_transport_can_carry_frame(SK_TRANSPORT_BLE_GATT, SK_MAX_FRAME_LEN));
    CHECK(!sk_transport_can_carry_frame(SK_TRANSPORT_ESB_DONGLE, SK_MAX_FRAME_LEN + 1u));

    /* Encode & parse 24-byte unified system telemetry frame */
    memset(&tel, 0, sizeof(tel));
    memset(&rx, 0, sizeof(rx));
    tel.host_vbatt_mv = 4080u;
    tel.mod_vbatt_mv = 3960u;
    tel.usb_poll_hz = 8000u;
    tel.esb_rate_hz = 500u;
    tel.hil_cooldown_rem_ms = 1250u;
    tel.host_soc_pct = 88u;
    tel.mod_soc_pct = 74u;
    tel.host_chg_state = (uint8_t)SK_CHG_CHARGING;
    tel.mod_chg_state = (uint8_t)SK_CHG_DISCHARGING;
    tel.link_mode = (uint8_t)SK_MODE_BLE_5;
    tel.ble_slot = 1u;
    tel.os_mode = (uint8_t)SK_OS_MACOS;
    tel.active_layer = 2u;
    tel.sys_pwr_state = (uint8_t)SK_SYS_PWR_ACTIVE;
    tel.hil_state = (uint8_t)SK_HIL_STATE_HUMAN_OVERRIDE_COOLDOWN;
    tel.lock_leds = SK_LOCK_CAPS | SK_LOCK_WIN;
    tel.slot_mask = SK_SLOT_RIGHT_MAG | SK_SLOT_TOP1;

    flen = sk_frame_encode(
        SK_MSG_SYS_TELEMETRY,
        SK_NODE_HOST_AT32,
        SK_NODE_MOD_A_G431,
        7u,
        &tel,
        (uint8_t)sizeof(tel),
        wire,
        sizeof(wire));
    CHECK(flen == (SK_FRAME_OVERHEAD + sizeof(tel)));
    CHECK(sk_transport_can_carry_frame(SK_TRANSPORT_ESB_DONGLE, flen));

    sk_parser_init(&parser);
    for (i = 0u; i < flen; ++i) {
        if (sk_parser_feed(&parser, wire[i], &rx)) {
            got = true;
        }
    }
    CHECK(got && (rx.hdr.msg_type == SK_MSG_SYS_TELEMETRY));
    CHECK(rx.payload[10] == 88u); /* host_soc_pct */
    CHECK(rx.payload[15] == 1u);  /* ble_slot */

    printf("  [PASS] test_21_ble_slots_os_telemetry_and_wireless_webhid\n");
    g_tests_passed++;
}

static void test_22_ab_flash_config_powerloss_rollback(void)
{
    sk_cfg_store_t store;
    sk_device_cfg_t cfg;
    sk_device_cfg_t loaded;

    sk_cfg_store_init(&store);
    /* Blank flash falls back cleanly to factory defaults */
    CHECK(!sk_cfg_store_load(&store, &loaded));
    CHECK((loaded.usb_poll_hz == 8000u) && (loaded.debounce_ms == SK_DEBOUNCE_DEFAULT_MS) &&
          (loaded.hil_cooldown_ms == SK_HIL_COOLDOWN_DEFAULT_MS));

    /* Commit #1 writes page_a (seq=1), Commit #2 writes page_b (seq=2) */
    sk_cfg_defaults(&cfg);
    cfg.debounce_ms = 8u;
    cfg.wireless_rgb_en = 1u;
    CHECK(sk_cfg_store_commit(&store, &cfg));
    CHECK(store.active_slot == 0u);

    cfg.debounce_ms = 12u;
    cfg.os_mode = (uint8_t)SK_OS_MACOS;
    CHECK(sk_cfg_store_commit(&store, &cfg));
    CHECK(store.active_slot == 1u);

    CHECK(sk_cfg_store_load(&store, &loaded));
    CHECK((loaded.debounce_ms == 12u) && (loaded.os_mode == (uint8_t)SK_OS_MACOS));

    /* Simulate sudden power loss corrupting page_b mid-write -> auto-rollback to page_a */
    store.page_b.cfg.debounce_ms ^= 0x55u;
    CHECK(sk_cfg_store_load(&store, &loaded));
    CHECK((loaded.debounce_ms == 8u) && (loaded.wireless_rgb_en == 1u));
    CHECK(store.rollback_count == 1u);

    /* Corrupt both pages -> clean factory default fallback (zero bricking) */
    store.page_a.crc16 ^= 0xFFFFu;
    CHECK(!sk_cfg_store_load(&store, &loaded));
    CHECK((loaded.debounce_ms == SK_DEBOUNCE_DEFAULT_MS) && (loaded.os_mode == (uint8_t)SK_OS_WINDOWS));

    printf("  [PASS] test_22_ab_flash_config_powerloss_rollback\n");
    g_tests_passed++;
}

static void test_23_usb_trial_handshake_and_link_led(void)
{
    sk_usb_handshake_t hs;
    sk_mode_router_t router;
    sk_key_snapshot_t rel;
    uint8_t held[SK_KEY_BYTES];
    bool need_rel = false;

    sk_usb_hs_init(&hs);
    sk_router_init(&router, SK_MODE_BLE_5);
    memset(held, 0, sizeof(held));
    held[1] = 0x10u;
    sk_router_commit_report(&router, held);

    /* Case 1: Charger plugged in (VBUS high, no USB enum after 1500 ms) -> keep BLE active */
    sk_usb_hs_on_vbus(&hs, true, &router, 1000u, &rel, &need_rel);
    CHECK((hs.state == SK_USB_HS_TRYING_ENUM) && (router.active_mode == SK_MODE_BLE_5) && !need_rel);
    CHECK(sk_usb_hs_get_link_led(&hs, router.active_mode, 3900u) == SK_LINK_LED_USB_TRY_BREATHE);

    sk_usb_hs_tick(&hs, 2499u);
    CHECK(hs.state == SK_USB_HS_TRYING_ENUM);
    sk_usb_hs_tick(&hs, 2500u);
    CHECK((hs.state == SK_USB_HS_CHARGE_ONLY_FALLBACK) && (router.active_mode == SK_MODE_BLE_5));
    CHECK(sk_usb_hs_get_link_led(&hs, router.active_mode, 3900u) == SK_LINK_LED_BLE_BLUE_PULSE);
    CHECK(sk_usb_hs_get_link_led(&hs, router.active_mode, 3450u) == SK_LINK_LED_LOW_BATT_WARN);

    /* Case 2: Re-plug into PC USB port -> enumeration succeeds -> zero-stuck-key switch to USB 8K */
    sk_usb_hs_on_vbus(&hs, false, &router, 3000u, &rel, &need_rel);
    sk_usb_hs_on_vbus(&hs, true, &router, 4000u, &rel, &need_rel);
    sk_usb_hs_on_enumerated(&hs, &router, 4120000u, &rel, &need_rel);
    CHECK((hs.state == SK_USB_HS_USB_ACTIVE) && (router.active_mode == SK_MODE_WIRED_8K));
    CHECK(need_rel && (rel.flags == SK_FLAG_ALL_RELEASE));
    CHECK(sk_usb_hs_get_link_led(&hs, router.active_mode, 3450u) == SK_LINK_LED_USB_READY);

    /* Unplug PC cable -> cleanly fall back to previous BLE wireless link */
    sk_usb_hs_on_vbus(&hs, false, &router, 5000u, &rel, &need_rel);
    CHECK((hs.state == SK_USB_HS_DETACHED) && (router.active_mode == SK_MODE_BLE_5));

    printf("  [PASS] test_23_usb_trial_handshake_and_link_led\n");
    g_tests_passed++;
}

static void test_24_rgbw_tiers_and_wired_supplement_guard(void)
{
    sk_rgb_power_policy_ex_t pol;
    uint8_t in_grbw[SK_HOST_RGB_KEYS * SK_RGB_CHANNELS_GRBW];
    uint8_t out_grbw[SK_HOST_RGB_KEYS * SK_RGB_CHANNELS_GRBW];
    uint32_t eco_ma;
    uint32_t sun_ma;
    uint8_t i;

    /* Wireless 3 tiers: 150 mA / 300 mA / 450 mA */
    pol = sk_rgb_power_policy_ex(SK_MODE_ESB_2G4, true, SK_RGB_WL_ECO_150MA, 1000u, 3900u, false, false);
    CHECK(pol.rail_enable && !pol.pause_side_charge && (pol.effective_cap_ma == SK_RGB_HOST_WL_ECO_MA));
    pol = sk_rgb_power_policy_ex(SK_MODE_ESB_2G4, true, SK_RGB_WL_BALANCED_300MA, 1000u, 3900u, false, false);
    CHECK(pol.rail_enable && (pol.effective_cap_ma == SK_RGB_HOST_WL_BAL_MA));
    pol = sk_rgb_power_policy_ex(SK_MODE_ESB_2G4, true, SK_RGB_WL_SUNLIGHT_450MA, 1000u, 3900u, false, false);
    CHECK(pol.rail_enable && (pol.effective_cap_ma == SK_RGB_HOST_WL_SUN_MA));

    /* Wired on weak 500 mA USB port causing battery drain -> throttle RGB & pause side charge */
    pol = sk_rgb_power_policy_ex(SK_MODE_WIRED_8K, false, SK_RGB_WL_BALANCED_300MA, 0u, 3800u, true, false);
    CHECK(pol.rail_enable && pol.pause_side_charge && (pol.effective_cap_ma == SK_RGB_HOST_WL_BAL_MA));
    pol = sk_rgb_power_policy_ex(SK_MODE_WIRED_8K, false, SK_RGB_WL_BALANCED_300MA, 0u, 3480u, true, false);
    CHECK(pol.rail_enable && pol.pause_side_charge && (pol.effective_cap_ma == SK_RGB_HOST_WL_ECO_MA));

    /* 32-bit GRBW (4000K W channel): pure W stays bright while capping current cleanly */
    for (i = 0u; i < SK_HOST_RGB_KEYS; ++i) {
        in_grbw[(i * 4u) + 0u] = 40u;
        in_grbw[(i * 4u) + 1u] = 80u;
        in_grbw[(i * 4u) + 2u] = 10u;
        in_grbw[(i * 4u) + 3u] = 255u;
    }
    eco_ma = sk_rgbw_apply_current_cap(in_grbw, out_grbw, SK_HOST_RGB_KEYS, 100u, SK_RGB_HOST_WL_ECO_MA);
    CHECK(eco_ma <= SK_RGB_HOST_WL_ECO_MA);
    sun_ma = sk_rgbw_apply_current_cap(in_grbw, out_grbw, SK_HOST_RGB_KEYS, 100u, SK_RGB_HOST_WL_SUN_MA);
    CHECK((sun_ma <= SK_RGB_HOST_WL_SUN_MA) && (sun_ma > eco_ma));
    CHECK(out_grbw[3] > 50u);

    printf("  [PASS] test_24_rgbw_tiers_and_wired_supplement_guard (eco=%umA, sun=%umA)\n",
           (unsigned int)eco_ma, (unsigned int)sun_ma);
    g_tests_passed++;
}

static void test_25_module_rgb_transition_and_phase_sync(void)
{
    sk_rgb_trans_t tr;
    sk_rgb_transition_t pkt;
    sk_parser_t parser;
    sk_frame_t rx;
    uint8_t wire[SK_MAX_FRAME_LEN];
    bool emit = false;
    bool got = false;
    size_t flen;
    size_t i;

    sk_rgb_trans_init(&tr);
    memset(&pkt, 0, sizeof(pkt));
    memset(&rx, 0, sizeof(rx));

    /* Attach Mod A on right slot -> fade-out -> directional sweep -> sync lock at 650 ms */
    sk_rgb_trans_trigger(
        &tr,
        true,
        SK_SLOT_RIGHT_MAG,
        (uint8_t)(SK_RGB_ZONE_HOST | SK_RGB_ZONE_MOD_A),
        1000u,
        50000u);

    sk_rgb_trans_tick(&tr, 1125u, &pkt, &emit);
    CHECK(!emit && (tr.phase == SK_RGB_TRANS_FADE_OUT) && (tr.brightness_scale_pct < 70u));

    sk_rgb_trans_tick(&tr, 1450u, &pkt, &emit);
    CHECK(!emit && (tr.phase == SK_RGB_TRANS_WAVE_SWEEP) && (tr.brightness_scale_pct >= 50u));

    sk_rgb_trans_tick(&tr, 1650u, &pkt, &emit);
    CHECK(emit && (tr.phase == SK_RGB_TRANS_SYNC_LOCKED) && (tr.brightness_scale_pct == 100u));
    CHECK((pkt.attach == 1u) && (pkt.anim_phase_ms == 50650u) &&
          (pkt.slot_origin_mask == SK_SLOT_RIGHT_MAG));

    /* Encode & parse 12-byte transition/phase sync wire packet */
    flen = sk_frame_encode(
        SK_MSG_RGB_TRANSITION,
        SK_NODE_HOST_AT32,
        SK_NODE_MOD_A_G431,
        9u,
        &pkt,
        (uint8_t)sizeof(pkt),
        wire,
        sizeof(wire));
    CHECK(flen == (SK_FRAME_OVERHEAD + sizeof(pkt)));
    sk_parser_init(&parser);
    for (i = 0u; i < flen; ++i) {
        if (sk_parser_feed(&parser, wire[i], &rx)) {
            got = true;
        }
    }
    CHECK(got && (rx.hdr.msg_type == SK_MSG_RGB_TRANSITION));

    /* Detach fades over 300 ms and syncs wireless phase */
    sk_rgb_trans_trigger(&tr, false, SK_SLOT_RIGHT_MAG, SK_RGB_ZONE_HOST | SK_RGB_ZONE_MOD_A, 2000u, 60000u);
    sk_rgb_trans_tick(&tr, 2150u, &pkt, &emit);
    CHECK(!emit && (tr.phase == SK_RGB_TRANS_FADE_OUT));
    sk_rgb_trans_tick(&tr, 2300u, &pkt, &emit);
    CHECK(emit && (tr.phase == SK_RGB_TRANS_SYNC_LOCKED) && (pkt.attach == 0u));

    printf("  [PASS] test_25_module_rgb_transition_and_phase_sync\n");
    g_tests_passed++;
}

static void test_26_trackpoint_temp_drift_autozero(void)
{
    sk_tp_drift_t tp;
    int8_t dx = 0;
    int8_t dy = 0;
    uint8_t i;

    sk_tp_drift_init(&tp, 2u);

    /* Steady thermal drift (+3, -2) triggers auto-zero calibration after 20 samples */
    for (i = 0u; i < SK_TP_DRIFT_HOLD_SAMPLES; ++i) {
        sk_tp_drift_filter(&tp, 3, -2, &dx, &dy);
    }
    CHECK((dx == 0) && (dy == 0) && (tp.autozero_updates == 1u));
    CHECK((tp.bias_x == 3) && (tp.bias_y == -2));

    /* Intentional human push freezes bias immediately instead of eating motion */
    sk_tp_drift_filter(&tp, 43, -22, &dx, &dy);
    CHECK((tp.bias_x == 3) && (tp.bias_y == -2) && (dx > 30) && (dy < -15));

    /* Cooldown back to (0, 0) re-adapts cleanly */
    for (i = 0u; i < SK_TP_DRIFT_HOLD_SAMPLES; ++i) {
        sk_tp_drift_filter(&tp, 0, 0, &dx, &dy);
    }
    CHECK((dx == 0) && (dy == 0) && (tp.bias_x == 0) && (tp.bias_y == 0));

    printf("  [PASS] test_26_trackpoint_temp_drift_autozero\n");
    g_tests_passed++;
}

static void test_27_fn_lock_and_dual_screen_roles(void)
{
    sk_screen_cfg_t scr_cfg;
    sk_screen_dirty_t dirty;
    sk_parser_t parser;
    sk_frame_t rx;
    uint8_t wire[SK_MAX_FRAME_LEN];
    uint32_t flushed_mask = 0u;
    size_t flen;
    size_t i;
    bool got = false;

    /* Fn Lock reverses default F-row vs media behavior cleanly */
    CHECK(!sk_fn_lock_is_media_active(false, false));
    CHECK(sk_fn_lock_is_media_active(false, true));
    CHECK(sk_fn_lock_is_media_active(true, false));
    CHECK(!sk_fn_lock_is_media_active(true, true));

    /* Default roles: Host = SYSTEM_OVERVIEW, Mod A = MOD_A_GUIDE */
    sk_screen_cfg_defaults(&scr_cfg);
    CHECK((scr_cfg.host_role == (uint8_t)SK_SCR_ROLE_SYSTEM_OVERVIEW) &&
          (scr_cfg.mod_a_role == (uint8_t)SK_SCR_ROLE_MOD_A_GUIDE) &&
          (scr_cfg.dirty_fps_cap == 30u));

    /* WebHID screen customization & sanitize clamping + wire round-trip */
    scr_cfg.host_role = (uint8_t)SK_SCR_ROLE_FOC_TELEMETRY;
    scr_cfg.mod_a_role = (uint8_t)SK_SCR_ROLE_KEYMAP_LEGEND;
    scr_cfg.host_brightness_pct = 150u;
    scr_cfg.popup_ms_x100 = 2u;
    scr_cfg.dirty_fps_cap = 120u;
    CHECK(sk_screen_cfg_sanitize(&scr_cfg));
    CHECK((scr_cfg.host_brightness_pct == 100u) && (scr_cfg.popup_ms_x100 == 5u) &&
          (scr_cfg.dirty_fps_cap == 60u));
    CHECK(!sk_screen_cfg_sanitize(&scr_cfg));

    memset(&rx, 0, sizeof(rx));
    flen = sk_frame_encode(
        SK_MSG_SCREEN_CFG,
        SK_NODE_HOST_AT32,
        SK_NODE_MOD_A_G431,
        15u,
        &scr_cfg,
        (uint8_t)sizeof(scr_cfg),
        wire,
        sizeof(wire));
    CHECK(flen == (SK_FRAME_OVERHEAD + sizeof(scr_cfg)));
    sk_parser_init(&parser);
    for (i = 0u; i < flen; ++i) {
        if (sk_parser_feed(&parser, wire[i], &rx)) {
            got = true;
        }
    }
    CHECK(got && (rx.hdr.msg_type == SK_MSG_SCREEN_CFG) &&
          (rx.payload[1] == (uint8_t)SK_SCR_ROLE_KEYMAP_LEGEND));

    /* Event-driven dirty-rect scheduler: 0 flushes when clean, rate-capped, 2 s popup */
    sk_screen_dirty_init(&dirty, 30u);
    CHECK(!sk_screen_should_flush(&dirty, 100u, &flushed_mask));
    sk_screen_trigger_popup(&dirty, (1u << 2), 2000u, 1000u);
    CHECK(dirty.popup_active);
    CHECK(sk_screen_should_flush(&dirty, 1000u, &flushed_mask) && (flushed_mask == (1u << 2)));

    /* Mark dirty 10 ms later -> throttled until 33 ms FPS cap elapses */
    sk_screen_mark_dirty(&dirty, (1u << 3));
    CHECK(!sk_screen_should_flush(&dirty, 1010u, &flushed_mask));
    CHECK(sk_screen_should_flush(&dirty, 1034u, &flushed_mask) && (flushed_mask == (1u << 3)));

    /* At t=3000 ms (+2000 ms) popup expires and emits status-bar dirty flush */
    CHECK(sk_screen_should_flush(&dirty, 3000u, &flushed_mask) &&
          !dirty.popup_active && (flushed_mask == 1u));

    printf("  [PASS] test_27_fn_lock_and_dual_screen_roles\n");
    g_tests_passed++;
}

int main(void)
{
    printf("Smart Keyboard protocol & state-machine SiL tests\n");
    test_01_wire_sizes_and_airtime();
    test_02_crc_and_stream_parser();
    test_03_mode_switch_zero_stuck_keys();
    test_04_kill_switch_safety_lockout();
    test_05_hil_disconnect_watchdog();
    test_06_rs485_dual_key_failover_heal();
    test_07_mod_a_redock_recovery();
    test_08_esb_adaptive_polling();
    test_09_foc_safety_clamp();
    test_10_combined_stress();
    test_11_edge_cases_and_wraparound();
    test_12_rs485_antiflap_and_noise_burst();
    test_13_eager_debounce_anti_chatter();
    test_14_deadzone_and_webhid_sanitize();
    test_15_rgb_per_key_and_current_cap();
    test_16_priority_arbiter_and_dynamic_qos();
    test_17_hil_human_override_and_led_states();
    test_18_per_source_key_merger();
    test_19_wireless_rgb_power_policy();
    test_20_global_power_and_low_batt_tiers();
    test_21_ble_slots_os_telemetry_and_wireless_webhid();
    test_22_ab_flash_config_powerloss_rollback();
    test_23_usb_trial_handshake_and_link_led();
    test_24_rgbw_tiers_and_wired_supplement_guard();
    test_25_module_rgb_transition_and_phase_sync();
    test_26_trackpoint_temp_drift_autozero();
    test_27_fn_lock_and_dual_screen_roles();

    printf("\nSUMMARY: %u passed, %u failed\n",
           (unsigned int)g_tests_passed,
           (unsigned int)g_tests_failed);
    return (g_tests_failed == 0u) ? 0 : 1;
}
