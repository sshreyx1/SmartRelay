/*
 * test_sensing.c - the capture trigger and the weather label on the laptop
 * (FR1, FR9).
 *
 * Compiles the real firmware/sensing/sensing.c and Maryam's
 * third_party/sensors/weather_tree.h unchanged. The Pico SDK clock and ADC
 * (tests/fake_sensing/) and the sensor drivers it calls (PIR, sound pin, DHT22,
 * audio capture, sound classifier) are replaced by the stand-ins below, whose
 * values each test sets.
 *
 * Checked:
 *   - a capture needs PIR and the sound pin high in the same poll
 *   - no capture for 5 s after one, also when the millisecond counter wraps
 *   - DHT22 and light read every 2.1 s (NFR8), each leaf of the weather tree,
 *     and its labels
 *   - a capture carries the weather label, temperature, humidity and light
 *   - a failed or stale DHT22 gives "unknown" weather and missing readings
 *   - a failed recording leaves the sound fields unknown and still starts the
 *     cooldown
 */
#include "float_types.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "audio_capture.h"
#include "capture_meta.h"
#include "dht22.h"
#include "hardware/adc.h"
#include "hardware/timer.h"
#include "mic.h"
#include "pico/stdlib.h"
#include "pir.h"
#include "sensing.h"
#include "sound.h"
#include "sound_classes.h"
#include "sound_classify.h"
#include "sound_features.h"
#include "testlib.h"
#include "weather_tree.h"

/* ---- stand-ins, set by the tests ---------------------------------------- */

static uint32_t  s_now_ms;
static uint16_t  s_light;
static bool      b_s_pir;
static bool      b_s_sound;
static bool      b_s_dht_ok;
static float32_t s_dht_temp;
static float32_t s_dht_hum;
static bool      b_s_audio_ok;

/* Pico SDK (names fixed by the SDK, deviation D7) */
absolute_time_t get_absolute_time (void)
{
    return (absolute_time_t)s_now_ms * 1000u;
}

uint32_t to_ms_since_boot (absolute_time_t when)
{
    return (uint32_t)(when / 1000u);
}

uint32_t time_us_32 (void)
{
    return s_now_ms * 1000u;
}

void adc_init (void)
{
}

void adc_gpio_init (uint32_t gpio)
{
    (void)gpio;
}

void adc_select_input (uint32_t input)
{
    (void)input;
}

uint16_t adc_read (void)
{
    return s_light;
}

/* third_party/sensors (Maryam's and Rhaylene's drivers) */
void pir_init (void)
{
}

bool pir_is_motion_detected (void)
{
    return b_s_pir;
}

void sound_init (void)
{
}

bool sound_is_triggered (void)
{
    return b_s_sound;
}

void mic_init (void)
{
}

void dht_init (void)
{
}

bool dht_read (float32_t* p_temperature, float32_t* p_humidity)
{
    *p_temperature = s_dht_temp;
    *p_humidity    = s_dht_hum;
    return b_s_dht_ok;
}

/* firmware/sensing audio and classifier: a recording that "worked" gives a
 * fixed result, so the test checks that sensing.c copies it into the
 * capture */
bool audio_capture_sf (uint32_t seconds, void (*p_wait_ms)(uint32_t msec),
                       audio_result_t* p_out, uint32_t* p_lost, sf_t* p_feat,
                       audio_timing_t* p_timing)
{
    (void)seconds;
    (void)p_wait_ms;
    (void)p_feat;
    if (!b_s_audio_ok)
    {
        return false;
    }
    memset(p_out, 0, sizeof(*p_out));
    p_out->samples = AUDIO_SECONDS * SF_SAMPLE_RATE;
    *p_lost        = 0u;
    if (NULL != p_timing)
    {
        memset(p_timing, 0, sizeof(*p_timing));
    }
    return true;
}

void sf_finish (const sf_t* p_feat, float32_t out[SF_N_FEATURES])
{
    (void)p_feat;
    for (int idx = 0; idx < SF_N_FEATURES; idx++)
    {
        out[idx] = 0.0f;
    }
}

float32_t sf_rms_dc_corrected (const sf_t* p_feat)
{
    (void)p_feat;
    return 123.0f;
}

float32_t sf_zcr_per_s (const sf_t* p_feat)
{
    (void)p_feat;
    return 456.0f;
}

void sound_classify (const float32_t features[SF_N_FEATURES],
                     uint8_t* p_label_id, uint8_t* p_conf)
{
    (void)features;
    *p_label_id = SC_AMBIENT;
    *p_conf     = 90u;
}

/* ---- helpers ------------------------------------------------------------- */

static void wait_ms (uint32_t msec)
{
    s_now_ms += msec;
}

/* One DHT22 + light poll at time now_ms (the poll period is 2.1 s). */
static void poll_env_at (uint32_t now_ms)
{
    s_now_ms = now_ms;
    (void)sensing_env_poll(now_ms);
}

/* A capture that ends at time now_ms (sensing.c stamps it with the clock
 * after the recording). */
static void capture_at (uint32_t now_ms, capture_meta_t* p_meta)
{
    audio_result_t audio;
    s_now_ms = now_ms;
    sensing_capture(now_ms, CM_TRIG_PIR | CM_TRIG_SOUND, p_meta, &audio);
}

static bool trigger_at (uint32_t now_ms, bool b_pir, bool b_sound)
{
    b_s_pir   = b_pir;
    b_s_sound = b_sound;
    return sensing_dual_trigger(now_ms);
}

/* ---- FR1: dual trigger and cooldown -------------------------------------- */

static void test_dual_trigger_needs_both (void)
{
    /* no capture yet, so no cooldown is running */
    CHECK(!trigger_at(1000u, false, false));
    CHECK(!trigger_at(1000u, true, false));
    CHECK(!trigger_at(1000u, false, true));
    CHECK(trigger_at(1000u, true, true));
}

static void test_cooldown_after_capture (void)
{
    capture_meta_t meta;
    capture_at(20000u, &meta);

    CHECK(!trigger_at(20000u, true, true));
    CHECK(!trigger_at(20000u + SENSING_COOLDOWN_MS - 1u, true, true));
    CHECK(trigger_at(20000u + SENSING_COOLDOWN_MS, true, true));
    /* after the cooldown both pins are still needed */
    CHECK(!trigger_at(20000u + SENSING_COOLDOWN_MS, true, false));
    CHECK(!trigger_at(20000u + SENSING_COOLDOWN_MS, false, true));
}

static void test_cooldown_across_counter_wrap (void)
{
    /* the 32-bit millisecond counter wraps after about 49.7 days: a capture
     * 1 s before the wrap must still block the next 5 s, not 49 days */
    const uint32_t stamp = UINT32_MAX - 999u;
    const uint32_t until = stamp + SENSING_COOLDOWN_MS; /* wraps to 4000 */
    capture_meta_t meta;
    b_s_audio_ok = true;
    capture_at(stamp, &meta);

    CHECK(4000u == until);
    CHECK(!trigger_at(UINT32_MAX, true, true));
    CHECK(!trigger_at(0u, true, true));
    CHECK(!trigger_at(until - 1u, true, true));
    CHECK(trigger_at(until, true, true));
}

/* ---- FR9: weather tree and the capture record ---------------------------- */

static int predict (float32_t temp_c, float32_t hum_pct, float32_t light)
{
    const float32_t features[3] = {temp_c, hum_pct, light};
    return weather_predict(features);
}

static void test_weather_tree_leaves (void)
{
    /* dark (light <= 850.96): humidity decides */
    CHECK(0 == predict(30.0f, 60.0f, 500.0f));
    CHECK(2 == predict(30.0f, 80.0f, 500.0f));
    /* mid light (850.96 .. 2307.40): temperature 28.3 C decides */
    CHECK(0 == predict(27.0f, 60.0f, 1500.0f));
    CHECK(1 == predict(30.0f, 60.0f, 1500.0f));
    /* bright (> 2307.40): temperature 27.55 C decides */
    CHECK(0 == predict(27.0f, 60.0f, 3000.0f));
    CHECK(1 == predict(28.0f, 60.0f, 3000.0f));
    /* thresholds belong to the lower branch */
    CHECK(0 == predict(28.3f, 60.0f, 1500.0f));
    CHECK(0 == predict(30.0f, 69.0876f, 850.9608f));
}

static void test_weather_labels (void)
{
    CHECK(0 == strcmp("Cloudy", weather_label(0)));
    CHECK(0 == strcmp("Hot_Dry", weather_label(1)));
    CHECK(0 == strcmp("Humid_Rainy", weather_label(2)));
    CHECK(0 == strcmp("Unknown", weather_label(3)));
    CHECK(0 == strcmp("Hot_Dry", sensing_weather_name(1)));
    CHECK(0 == strcmp("unknown (no DHT22 reading)", sensing_weather_name(-1)));
}

static void test_capture_carries_weather (void)
{
    capture_meta_t meta;
    b_s_dht_ok = true;
    s_dht_temp = 30.0f;
    s_dht_hum  = 50.0f;
    s_light    = 1500u;
    poll_env_at(100000u);

    const sensing_env_t* p_env = sensing_env();
    CHECK(p_env->b_dht_ok);
    CHECK(1 == p_env->weather); /* Hot_Dry */

    capture_at(101000u, &meta);
    CHECK(1u == meta.weather_label);
    CHECK(300 == meta.temp_c_x10);
    CHECK(500u == meta.humidity_x10);
    CHECK(1500u == meta.light_raw);
    CHECK((CM_TRIG_PIR | CM_TRIG_SOUND) == meta.trigger_flags);
    CHECK(SC_AMBIENT == meta.sound_class);
    CHECK(90u == meta.sound_conf);
    CHECK(123u == meta.sound_rms);
    CHECK(456u == meta.sound_zcr);
}

static void test_dht_failure_gives_unknown_weather (void)
{
    capture_meta_t meta;
    const uint32_t fails_before = sensing_env()->dht_fail;

    /* the last good reading (test above, 100 s) is used for up to 10 s */
    b_s_dht_ok = false;
    poll_env_at(105000u);
    CHECK(sensing_env()->b_dht_ok);
    CHECK(1 == sensing_env()->weather);

    /* then the weather is unknown and the capture has no readings */
    poll_env_at(111000u);
    CHECK(!sensing_env()->b_dht_ok);
    CHECK(-1 == sensing_env()->weather);
    CHECK(fails_before + 2u == sensing_env()->dht_fail);

    capture_at(112000u, &meta);
    CHECK(CM_UNKNOWN_U8 == meta.weather_label);
    CHECK(CM_MISSING_I16 == meta.temp_c_x10);
    CHECK(CM_MISSING_U16 == meta.humidity_x10);
    CHECK(1500u == meta.light_raw); /* light does not need the DHT22 */
}

static void test_dht_out_of_range_rejected (void)
{
    const uint32_t fails_before = sensing_env()->dht_fail;
    const uint32_t good_before  = sensing_env()->dht_good;

    /* the checksum passed but the value is impossible */
    b_s_dht_ok = true;
    s_dht_temp = 85.0f;
    s_dht_hum  = 50.0f;
    poll_env_at(120000u);
    CHECK(fails_before + 1u == sensing_env()->dht_fail);
    CHECK(good_before == sensing_env()->dht_good);
    CHECK(-1 == sensing_env()->weather);
}

static void test_env_poll_period (void)
{
    const uint32_t good_before = sensing_env()->dht_good;
    b_s_dht_ok                 = true;
    s_dht_temp                 = 25.0f;
    s_dht_hum                  = 60.0f;

    s_now_ms = 130000u;
    CHECK(sensing_env_poll(130000u));
    CHECK(!sensing_env_poll(130000u + SENSING_DHT_PERIOD_MS - 1u));
    CHECK(sensing_env_poll(130000u + SENSING_DHT_PERIOD_MS));
    CHECK(good_before + 2u == sensing_env()->dht_good);
    CHECK(2100u == SENSING_DHT_PERIOD_MS);
}

static void test_failed_recording (void)
{
    capture_meta_t meta;
    b_s_audio_ok = false;
    capture_at(200000u, &meta);

    CHECK(CM_UNKNOWN_U8 == meta.sound_class);
    CHECK(CM_UNKNOWN_U8 == meta.sound_conf);
    CHECK(CM_MISSING_U16 == meta.sound_rms);
    CHECK(CM_MISSING_U16 == meta.sound_zcr);
    CHECK(!sensing_last_sound()->b_is_ok);
    /* the cooldown still starts */
    CHECK(!trigger_at(200000u + SENSING_COOLDOWN_MS - 1u, true, true));
    CHECK(trigger_at(200000u + SENSING_COOLDOWN_MS, true, true));
}

int main (void)
{
    const sensing_hooks_t hooks = {wait_ms, NULL, NULL};
    s_light                     = 2000u;
    b_s_audio_ok                = true;
    sensing_init(&hooks);

    /* the tests share sensing.c's state and run in time order */
    RUN(test_dual_trigger_needs_both);
    RUN(test_cooldown_after_capture);
    RUN(test_weather_tree_leaves);
    RUN(test_weather_labels);
    RUN(test_capture_carries_weather);
    RUN(test_dht_failure_gives_unknown_weather);
    RUN(test_dht_out_of_range_rejected);
    RUN(test_env_poll_period);
    RUN(test_failed_recording);
    RUN(test_cooldown_across_counter_wrap);
    return SUMMARY();
}

/*** end of file ***/

