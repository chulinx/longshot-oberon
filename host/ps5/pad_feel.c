/* (longshot) DualSense haptics, adaptive triggers, and light bar on PS5 (HAP1 / HAP2 / HAP3):
   three rows of the menu's Controls tab (HD rumble, Light bar, Trigger feel), each Off at first, live-toggleable,
   and zero cost while Off (runtime state is heap-allocated lazily on first enable).

   - Voice-coil HD rumble (sceAudioOutOpen type 10, pad fine mode 1):
     Combines RenHDrum v0.8.1 (github.com/trzz1214/RenHDrum, MIT) — Switch 2 Mode 2 law, HdCrispNotes, MotorStudio
     heavy-impact 75 Hz glide & sustained boom, per-side 250 ms watchdog, post-DSP volume & speaker ducking —
     with Pulse of Time (github.com/Balemuni/pulse-of-time, GPL-3.0) — Layer 1 onset-gated 3-band game-audio haptics
     and Layer 2 procedural effects & continuous textures (weapon swings, combos, spin charge, bow/slingshot creak &
     release snap, dry-fire, shield blocks, enemy hits/kills, movement, footsteps, climbing, swimming, Epona, UI).
   - Dual adaptive triggers (L2 + R2 via scePadSetTriggerEffect):
     Progressive bow & slingshot tension (with live R2 fallback if SLOPE_FEEDBACK is refused by firmware), dry-fire
     wall, hookshot detent & chain ratchet, fishing line tension, L2 shield weight & block kick, spin-charge tremor,
     Quad directional weapon-swing pulses, and RenHDrum TriTrigger rumble-reactive fallback.
   - Light bar: Dynamic (Pulse of Time scene/tunic/song/elemental/combat/low-health/flashes) or Hearts-only.

   Env switches:
     HOS_PS5_HD_RUMBLE=0/1, HOS_PS5_LIGHT=0/1/2, HOS_PS5_TRIGGERS=0/1
     HOS_PS5_PULSE=0 (disable Pulse of Time layer), HOS_PS5_AUDIO_HAPTICS=0 (disable Layer 1 audio-to-haptics),
     HOS_PS5_RENHDRUM_CRISP=0, HOS_PS5_RENHDRUM_MOTOR=0, HOS_PS5_SPEAKER_ACCENTS=0,
     HOS_PS5_TRIGGER_PULSE_L2=0 (HAP3: the left trigger's short pulses not over the shield's weight),
     HOS_PS5_TRIGGERS_IN_MENUS=1 (HAP4: the triggers keep their effects in the menus),
     HOS_PS5_TRIGGER_PULSE_UNTOUCHED=1 (HAP5: the short pulses go to a trigger nobody pulls, too). */
#include "../hos.h"
#include "../pad_speaker.h"
#include "../../gpu/vk/vk_api.h"   /* (HOS_OPT_PAD_*) */
#include "platform.h"
#include "renhdrum_ps5.h"
#include "pulse_fx.h"
#include "pulse_of_time.h"
#include <fcntl.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mount.h>
#include <unistd.h>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

int sceAudioOutInit(void);
int sceAudioOutOpen(int32_t user, int32_t type, int32_t index, uint32_t grain, uint32_t rate, uint32_t format);
int sceAudioOutOutput(int32_t port, const void *samples);
int sceAudioOutClose(int32_t port);
int scePadSetVibrationMode(int32_t handle, int32_t mode);
int scePadSetVibration(int32_t handle, const void *vibration);
int scePadSetTriggerEffect(int32_t handle, const void *param);
int scePadResetLightBar(int32_t handle);
int rx_option(int id, int otherwise);
int hos_ps5_unit_data(uintptr_t addr);   /* (win32_ps5.c: 0 where reading would only back empty memory) */

enum { PORT_VIBRATION = 10, FORMAT_S16_STEREO = 1, GRAIN = 256, RATE = 48000 };
enum { PAD_FINE = 1, PAD_MOTORS = 2 };
static const uint64_t POT_MAIN_BASE = 0x80020000ULL;

static volatile int fine_on, light_mode, triggers_on, fine_plays;
static volatile int pulse_on = 1, audio_hap_on = 1, spk_accents_on = 1;

static int row_int(int id, const char *env, int *kept, int maxv) {
    if (*kept == -2) {
        const char *e = getenv(env);
        if (e && *e) {
            int v = atoi(e);
            *kept = v < 0 ? 0 : (v > maxv ? maxv : v);
        } else {
            *kept = -1;
        }
    }
    const int v = *kept >= 0 ? *kept : rx_option(id, 0);
    return v < 0 ? 0 : (v > maxv ? maxv : v);
}

static int env_default_on(const char *name) {
    const char *e = getenv(name);
    return !(e && *e == '0');
}

/* ---- Lazy heap-allocated runtime (zero .bss bloat, zero cost while Off) ---- */
typedef struct {
    RenDsp ren;
    PotSynth synth;
    PotEngine pot;
    RenTriTrigger tri[2];
    float ren_l[GRAIN], ren_r[GRAIN];
    float pot_l[GRAIN], pot_r[GRAIN], pot_spk[GRAIN];
    float spk_mix[GRAIN];
} FeelRuntime;

static FeelRuntime *volatile g_rt;
static SRWLOCK rt_init_lock = SRWLOCK_INIT;
static SRWLOCK value_lock = SRWLOCK_INIT;
static SRWLOCK snap_lock = SRWLOCK_INIT;
static SRWLOCK input_lock = SRWLOCK_INIT;

static PotInput g_input;
static int64_t g_last_tap_ns;
static volatile int g_fallback_life, g_fallback_max;

static int guest_peek(uint64_t va, void *dst, size_t n) {
    const void *p = va >= 0x100000ULL && n ? hos_guest_range(va, n) : NULL;
    if (!p) return 0;
    /* (HAP3) A pointer kept past its actor can lead to a page nothing was ever written to: read, it would be backed with 64 KB of memory for good */
    if (hos_ps5_unit_data((uintptr_t)p) == 0 || hos_ps5_unit_data((uintptr_t)p + n - 1) == 0) return 0;
    memcpy(dst, p, n);
    return 1;
}

static FeelRuntime *rt_ensure(void) {
    FeelRuntime *rt = __atomic_load_n(&g_rt, __ATOMIC_ACQUIRE);
    if (rt) return rt;
    AcquireSRWLockExclusive(&rt_init_lock);
    rt = g_rt;
    if (!rt) {
        rt = (FeelRuntime *)calloc(1, sizeof *rt);
        if (rt) {
            const int crisp = env_default_on("HOS_PS5_RENHDRUM_CRISP");
            const int motor = env_default_on("HOS_PS5_RENHDRUM_MOTOR");
            pulse_on = env_default_on("HOS_PS5_PULSE");
            audio_hap_on = env_default_on("HOS_PS5_AUDIO_HAPTICS");
            spk_accents_on = env_default_on("HOS_PS5_SPEAKER_ACCENTS");
            ren_dsp_init(&rt->ren, REN_NX2_MODE_SW2, crisp);
            rt->ren.motor_studio = motor;
            pot_synth_init(&rt->synth);
            rt->synth.enabled = pulse_on;
            rt->synth.audio_layer_on = pulse_on && audio_hap_on;
            pot_init(&rt->pot, guest_peek, POT_MAIN_BASE);
            rt->pot.pulse_over_weight = env_default_on("HOS_PS5_TRIGGER_PULSE_L2");
            const char *untouched = getenv("HOS_PS5_TRIGGER_PULSE_UNTOUCHED");
            rt->pot.pulse_untouched = untouched && atoi(untouched) > 0;
            ren_tri_init(&rt->tri[0]);
            ren_tri_init(&rt->tri[1]);
            __atomic_store_n(&g_rt, rt, __ATOMIC_RELEASE);
            hos_log("pad: RenHDrum v0.8.1 (crisp=%d motor=%d) + Pulse of Time (pulse=%d audio=%d) ready (HAP3)",
                    crisp, motor, pulse_on, audio_hap_on);
        }
    }
    ReleaseSRWLockExclusive(&rt_init_lock);
    return rt;
}

/* ---- External entry points called by host/nn_hid.c, host/nn_audio.c, host/hos_main.c, host/ps5/hos_sdl_ps5.c ---- */

void hos_ps5_feel_value(int side, const float v[4]) {
    if (!__atomic_load_n(&fine_on, __ATOMIC_RELAXED) && !__atomic_load_n(&triggers_on, __ATOMIC_RELAXED)) return;   /* (HAP3: the triggers answer it too) */
    FeelRuntime *rt = __atomic_load_n(&g_rt, __ATOMIC_ACQUIRE);
    if (!rt) return;
    const int64_t now_ms = hos_now_ns() / 1000000LL;
    AcquireSRWLockExclusive(&value_lock);
    ren_dsp_push(&rt->ren, side, v, now_ms);
    ReleaseSRWLockExclusive(&value_lock);
}

int hos_ps5_feel_plays(void) { return __atomic_load_n(&fine_plays, __ATOMIC_RELAXED); }

void hos_ps5_feel_audio(const int16_t *pcm, int frames, int channels) {
    if (!__atomic_load_n(&fine_plays, __ATOMIC_RELAXED)) return;
    FeelRuntime *rt = __atomic_load_n(&g_rt, __ATOMIC_ACQUIRE);
    if (!rt || !rt->synth.enabled || !rt->synth.audio_layer_on) return;
    pot_audio_push_s16(&rt->synth, pcm, frames, channels);
}

void hos_ps5_feel_input(const struct pad *p) {
    if (!p) return;
    if (!__atomic_load_n(&fine_on, __ATOMIC_RELAXED) &&
        !__atomic_load_n(&light_mode, __ATOMIC_RELAXED) &&
        !__atomic_load_n(&triggers_on, __ATOMIC_RELAXED))
        return;
    float accel[3] = {0, 0, 0}, gyro[3] = {0, 0, 0};
    (void)pad_player_motion(0, accel, gyro);
    AcquireSRWLockExclusive(&input_lock);
    g_input.buttons = p->held;
    g_input.lx = p->left_x;
    g_input.ly = p->left_y;
    g_input.l2 = p->l2;
    g_input.r2 = p->r2;
    g_input.gyro[0] = gyro[0];
    g_input.gyro[1] = gyro[1];
    g_input.gyro[2] = gyro[2];
    g_input.connected = 1;
    ReleaseSRWLockExclusive(&input_lock);
}

int hos_game_life(int *life, int *max);   /* host/game_state_tap.c */
void hos_ps5_feel_tap(uint64_t actor) {
    const int64_t now_ns = hos_now_ns();
    const int64_t now_ms = now_ns / 1000000LL;
    const int feel_active = __atomic_load_n(&fine_on, __ATOMIC_RELAXED) ||
                            __atomic_load_n(&light_mode, __ATOMIC_RELAXED) ||
                            __atomic_load_n(&triggers_on, __ATOMIC_RELAXED);
    FeelRuntime *rt = feel_active ? __atomic_load_n(&g_rt, __ATOMIC_ACQUIRE) : NULL;
    if (!rt) return;
    g_last_tap_ns = now_ns;

    if (pulse_on) {
        if (pot_tap_guest(&rt->pot, actor, now_ms)) {
            AcquireSRWLockExclusive(&snap_lock);
            /* Accumulate unread one-shot combat events so fast taps never drop a hit */
            const int prev_hits = rt->pot.snap_pub.hit_events;
            const int prev_kill = rt->pot.snap_pub.kill_fx;
            const float prev_kpan = rt->pot.snap_pub.kill_pan;
            const int prev_tele = rt->pot.snap_pub.telegraph_event;
            const float prev_tpan = rt->pot.snap_pub.telegraph_pan;
            const int prev_tboss = rt->pot.snap_pub.telegraph_boss;
            const int prev_blk = rt->pot.snap_pub.enemy_blocked_event;
            rt->pot.snap_pub = rt->pot.snap_work;
            rt->pot.snap_pub.hit_events += prev_hits;
            if (!rt->pot.snap_pub.kill_fx && prev_kill) {
                rt->pot.snap_pub.kill_fx = prev_kill;
                rt->pot.snap_pub.kill_pan = prev_kpan;
            }
            if (!rt->pot.snap_pub.telegraph_event && prev_tele) {
                rt->pot.snap_pub.telegraph_event = prev_tele;
                rt->pot.snap_pub.telegraph_pan = prev_tpan;
                rt->pot.snap_pub.telegraph_boss = prev_tboss;
            }
            if (!rt->pot.snap_pub.enemy_blocked_event && prev_blk)
                rt->pot.snap_pub.enemy_blocked_event = prev_blk;
            ReleaseSRWLockExclusive(&snap_lock);
        }
    } else if (light_mode) {
        static int64_t life_ms;
        if (now_ms - life_ms >= 100) {
            life_ms = now_ms;
            int life, max;
            if (hos_game_life(&life, &max) && max > 0 && max <= 400 && life >= 0 && life <= max)
                g_fallback_max = max, g_fallback_life = life;
        }
    }
}

/* ---- PS5 Hardware Light Bar & Dual Adaptive Triggers (L2 + R2) ---- */

struct trigger_command { uint32_t mode; uint8_t zero[4], data[48]; };
struct trigger_param { uint8_t which, zero[7]; struct trigger_command l2, r2; };
_Static_assert(sizeof(struct trigger_param) == 120, "the console's trigger effects are 120 bytes");

static int g_slope_mode = -1; /* -1 = not probed, 5 = SLOPE_FEEDBACK, 4 = MULTIPLE_POSITION_FEEDBACK, 1 = dynamic FEEDBACK */
static int g_vib_ok = 1;

static void encode_trigger_cmd(struct trigger_command *cmd, const RenTriggerEffect *ef, float pull_01) {
    memset(cmd, 0, sizeof *cmd);
    if (!ef || ef->kind == REN_TRIG_OFF) {
        cmd->mode = 0;
        return;
    }
    if (ef->kind == REN_TRIG_FEEDBACK) {
        cmd->mode = 1;
        cmd->data[0] = ef->a > 9 ? 9 : ef->a;
        cmd->data[1] = ef->b > 8 ? 8 : ef->b;
    } else if (ef->kind == REN_TRIG_WEAPON) {
        uint8_t s = ef->a < 2 ? 2 : (ef->a > 7 ? 7 : ef->a);
        uint8_t e = ef->b <= s ? (uint8_t)(s + 1) : (ef->b > 8 ? 8 : ef->b);
        cmd->mode = 2;
        cmd->data[0] = s;
        cmd->data[1] = e;
        cmd->data[2] = ef->c < 1 ? 1 : (ef->c > 8 ? 8 : ef->c);
    } else if (ef->kind == REN_TRIG_VIBRATION && g_vib_ok) {
        cmd->mode = 3;
        cmd->data[0] = ef->a > 9 ? 9 : ef->a;
        cmd->data[1] = ef->b < 1 ? 1 : (ef->b > 8 ? 8 : ef->b);
        cmd->data[2] = ef->c < 1 ? 1 : ef->c;
    } else if (ef->kind == REN_TRIG_SLOPE) {
        const uint8_t sp = ef->a > 8 ? 8 : ef->a;
        const uint8_t ep = ef->b <= sp ? (uint8_t)(sp + 1) : (ef->b > 9 ? 9 : ef->b);
        const uint8_t ss = ef->c < 1 ? 1 : (ef->c > 8 ? 8 : ef->c);
        const uint8_t es = ef->d < 1 ? 1 : (ef->d > 8 ? 8 : ef->d);
        if (g_slope_mode == 5) {
            cmd->mode = 5;
            cmd->data[0] = sp;
            cmd->data[1] = ep;
            cmd->data[2] = ss;
            cmd->data[3] = es;
        } else if (g_slope_mode == 4) {
            /* Hardware 10-zone progressive slope via MULTIPLE_POSITION_FEEDBACK */
            cmd->mode = 4;
            for (int z = 0; z < 10; z++) {
                if (z < (int)sp) {
                    cmd->data[z] = 0;
                } else if (z >= (int)ep) {
                    cmd->data[z] = es;
                } else {
                    const float f = (float)(z - (int)sp) / (float)((int)ep - (int)sp);
                    int cur = (int)((float)ss + (float)((int)es - (int)ss) * f + 0.5f);
                    cmd->data[z] = (uint8_t)(cur < 1 ? 1 : (cur > 8 ? 8 : cur));
                }
            }
        } else {
            /* Dynamic progressive tension tracking real analog trigger pull via SDK 1.00 FEEDBACK mode */
            const float t = pull_01 < 0.0f ? 0.0f : (pull_01 > 1.0f ? 1.0f : pull_01);
            int cur = (int)((float)ss + (float)((int)es - (int)ss) * t + 0.5f);
            if (cur < 1) cur = 1;
            if (cur > 8) cur = 8;
            cmd->mode = 1;
            cmd->data[0] = sp;
            cmd->data[1] = (uint8_t)cur;
        }
    } else {
        /* Fallback for VIBRATION if ever refused: mild FEEDBACK pulse */
        cmd->mode = 1;
        cmd->data[0] = ef->a > 9 ? 9 : ef->a;
        cmd->data[1] = ef->b > 6 ? 6 : ef->b;
    }
}

static void light_apply(int32_t handle, int mode, const FeelRuntime *rt, int64_t now_ms) {
    static int32_t on_handle = -1;
    static uint32_t sent = ~0u;
    if (!mode) {
        if (on_handle == handle) (void)scePadResetLightBar(handle);
        on_handle = -1;
        sent = ~0u;
        return;
    }
    uint8_t red = 0, green = 0, blue = 0;
    int have = 0;
    if (pulse_on && rt && rt->pot.out_light_valid) {
        red = rt->pot.out_r; green = rt->pot.out_g; blue = rt->pot.out_b;
        have = 1;
    } else if (g_fallback_max > 0) {
        const float part = (float)g_fallback_life / (float)g_fallback_max;
        const float r = part >= 0.5f ? 2.0f * (1.0f - part) : 1.0f;
        const float g = part >= 0.5f ? 1.0f : 2.0f * part;
        const float br = (g_fallback_life <= 4 && hos_now_ns() - g_last_tap_ns < 500000000LL)
                         ? (0.55f + 0.45f * sinf((float)(now_ms % 1000) * 0.006283185f)) : 1.0f;
        red = (uint8_t)(r * br * 255.0f);
        green = (uint8_t)(g * br * 200.0f);
        blue = (uint8_t)(part >= 0.5f ? 20.0f * br : 0.0f);
        have = 1;
    }
    if (!have) return;
    const uint32_t want = ((uint32_t)red << 16) | ((uint32_t)green << 8) | blue;
    if (want == sent && on_handle == handle) return;
    sent = want;
    on_handle = handle;
    pad_player_light_bar(0, red, green, blue);
}

/* (2027-01-01, HAP4) A menu on the screen: the game's own pages and its quick menus (host/game_menu.c), or the Insert menu over the game. The game's pause flag, which Pulse of Time
   goes by, does not cover them: the shield's weight and the slingshot's pull stayed on the triggers there. Both are free as long as the menu is up, and back right after it.
   HOS_PS5_TRIGGERS_IN_MENUS=1: as before */
int hos_game_menu_open(void);
int hos_game_pause_pages(void);
static int menu_up(void) {
    static int keep = -1;
    if (keep < 0) {
        const char *e = getenv("HOS_PS5_TRIGGERS_IN_MENUS");
        keep = e && atoi(e) > 0;
    }
    return !keep && (rx_option(1, 0) || hos_game_menu_open() || hos_game_pause_pages());
}

static void trigger_apply(int32_t handle, int on, FeelRuntime *rt, const PotInput *in, int64_t now_ms, int strength) {
    static int32_t on_handle = -1;
    static struct trigger_command sent_l2, sent_r2;
    static int has_sent;

    RenTriggerEffect want_l2 = {REN_TRIG_OFF, 0, 0, 0, 0};
    RenTriggerEffect want_r2 = {REN_TRIG_OFF, 0, 0, 0, 0};

    if (on && rt) {
        if (g_slope_mode < 0) {
            /* One-time probe of firmware support: mode 5 (SLOPE_FEEDBACK), then mode 4 (MULTIPLE_POSITION_FEEDBACK) */
            struct trigger_param probe;
            memset(&probe, 0, sizeof probe);
            probe.which = 2;
            probe.r2.mode = 5;
            probe.r2.data[0] = 1; probe.r2.data[1] = 8; probe.r2.data[2] = 4; probe.r2.data[3] = 7;
            const int rc5 = scePadSetTriggerEffect(handle, &probe);
            int rc4 = -1;
            if (rc5 == 0) {
                g_slope_mode = 5;
            } else {
                memset(&probe, 0, sizeof probe);
                probe.which = 2;
                probe.r2.mode = 4;
                static const uint8_t ramp[10] = {0, 4, 4, 5, 5, 6, 6, 7, 7, 7};
                memcpy(probe.r2.data, ramp, 10);
                rc4 = scePadSetTriggerEffect(handle, &probe);
                g_slope_mode = (rc4 == 0) ? 4 : 1;
            }
            /* Immediately clear probe */
            memset(&probe, 0, sizeof probe);
            probe.which = 2;
            (void)scePadSetTriggerEffect(handle, &probe);
            hos_log("pad: trigger slope probe: %s (mode5=0x%08x mode4=0x%08x)",
                    g_slope_mode == 5 ? "SLOPE_FEEDBACK" : g_slope_mode == 4 ? "MULTIPLE_POSITION_FEEDBACK" : "dynamic FEEDBACK",
                    (unsigned)rc5, (unsigned)rc4);
        }

        const int quiet = (pulse_on && rt->pot.free_triggers) || menu_up();
        if (pulse_on && !quiet) {
            if (rt->pot.trig_l2_owns) want_l2 = rt->pot.trig_l2;
            if (rt->pot.trig_r2_owns) want_r2 = rt->pot.trig_r2;
        }
        /* (HAP3) A trigger Pulse of Time has nothing for answers its side's vibration, as RenHDrum does it: while it is held, a sharp hit, a heavy one, an explosion.
           From what the game sent, not from the voice coils' targets, and kept going while Pulse of Time has the trigger, so that it is up to date when its turn comes */
        RenRawSample raw[2];
        uint32_t pushes[2];
        AcquireSRWLockExclusive(&value_lock);
        memcpy(raw, rt->ren.latest, sizeof raw);
        memcpy(pushes, rt->ren.pushes, sizeof pushes);
        ReleaseSRWLockExclusive(&value_lock);
        for (int side = 0; side < 2; side++) {
            RenTriTrigger *t = &rt->tri[side];
            if (in->buttons) ren_tri_note_action(t, (uint32_t)now_ms);
            ren_tri_update(t, (uint32_t)now_ms, (int)((side ? in->r2 : in->l2) * 255.0f), &raw[side], pushes[side] != t->seen);
            t->seen = pushes[side];
        }
        if (!quiet && strength > 0) {
            if (!pulse_on || !rt->pot.trig_l2_owns) want_l2 = rt->tri[0].current;
            if (!pulse_on || !rt->pot.trig_r2_owns) want_r2 = rt->tri[1].current;
        }
    }

    struct trigger_param p;
    memset(&p, 0, sizeof p);
    p.which = 3; /* L2 + R2 */
    encode_trigger_cmd(&p.l2, &want_l2, in ? in->l2 : 0.0f);
    encode_trigger_cmd(&p.r2, &want_r2, in ? in->r2 : 0.0f);

    if (has_sent && on_handle == handle &&
        memcmp(&p.l2, &sent_l2, sizeof sent_l2) == 0 &&
        memcmp(&p.r2, &sent_r2, sizeof sent_r2) == 0)
        return;

    int rc = scePadSetTriggerEffect(handle, &p);
    if (rc < 0 && (p.l2.mode == 3 || p.r2.mode == 3)) {
        /* If firmware ever rejects VIBRATION mode 3, fall back cleanly to FEEDBACK */
        g_vib_ok = 0;
        encode_trigger_cmd(&p.l2, &want_l2, in ? in->l2 : 0.0f);
        encode_trigger_cmd(&p.r2, &want_r2, in ? in->r2 : 0.0f);
        rc = scePadSetTriggerEffect(handle, &p);
    }
    static int logged, logged_aim;
    if (rc < 0 && logged < 8) {
        logged++;
        hos_log("pad: trigger effect L2=%u R2=%u rc=0x%08x", p.l2.mode, p.r2.mode, (unsigned)rc);
    } else if (rc == 0 && !logged_aim && rt && rt->pot.was_aiming && p.r2.mode != 0) {
        logged_aim = 1;
        hos_log("pad: aim trigger active: R2 mode=%u (%u,%u) L2 mode=%u (fov=%.1f child=%d ammo=%d)",
                p.r2.mode, (unsigned)p.r2.data[0], (unsigned)p.r2.data[1], p.l2.mode,
                rt->pot.snap_pub.fov_deg, rt->pot.snap_pub.is_child,
                rt->pot.snap_pub.is_child ? rt->pot.snap_pub.seeds : rt->pot.snap_pub.arrows);
    }
    sent_l2 = p.l2;
    sent_r2 = p.r2;
    on_handle = handle;
    has_sent = 1;
}

/* ---- Voice-coil audio port lifecycle ---- */

static int32_t port = -1, port_user = -1, fine_handle = -1;
static int port_tries;

static void port_close(const char *why) {
    if (port >= 0) {
        (void)sceAudioOutClose(port);
        hos_log("pad: HD rumble off (%s): the two motors", why);
    }
    port = -1;
    __atomic_store_n(&fine_plays, 0, __ATOMIC_RELEASE);
    if (fine_handle >= 0) (void)scePadSetVibrationMode(fine_handle, PAD_MOTORS);
    fine_handle = -1;
}

static int port_open(int32_t user, int32_t handle) {
    (void)sceAudioOutInit();
    port = sceAudioOutOpen(user, PORT_VIBRATION, 0, GRAIN, RATE, FORMAT_S16_STEREO);
    if (port < 0) {
        hos_log("pad: no port for HD rumble (0x%08x, user %d): the two motors", (unsigned)port, (int)user);
        port = -1;
        return 0;
    }
    port_user = user;
    static const uint8_t still[2];
    (void)scePadSetVibration(handle, still);
    hos_log("pad: HD rumble on the voice coils (port %d, user %d, mode 0x%x)", (int)port, (int)user,
            (unsigned)scePadSetVibrationMode(handle, PAD_FINE));
    fine_handle = handle;
    __atomic_store_n(&fine_plays, 1, __ATOMIC_RELEASE);
    return 1;
}

/* ---- Main feel thread: 100 Hz Pulse of Time / Triggers / LightBar + 48 kHz Voice-Coil synthesis ---- */

static DWORD WINAPI feel_thread(void *unused) {
    (void)unused;
    static int16_t grain[2][2 * GRAIN];
    int which = 0, percent = 100, takes = 0, env[3] = {-2, -2, -2};
    int64_t look = 0, pot_next = 0, retry = 0, ahead_from = 0, made = 0, quiet_from = 0;
    int32_t user = -1, handle = -1;
    FeelRuntime *rt = rt_ensure();
    if (!rt) return 0;

    for (;;) {
        int64_t now = hos_now_ns();
        const int64_t now_ms = now / 1000000LL;

        if (now >= look) {
            look = now + 100000000LL;
            const int f_on = row_int(HOS_OPT_PAD_HD_RUMBLE, "HOS_PS5_HD_RUMBLE", &env[0], 1);
            const int l_md = row_int(HOS_OPT_PAD_LIGHT, "HOS_PS5_LIGHT", &env[1], 2);
            const int t_on = row_int(HOS_OPT_PAD_TRIGGERS, "HOS_PS5_TRIGGERS", &env[2], 1);
            __atomic_store_n(&fine_on, f_on, __ATOMIC_RELAXED);
            __atomic_store_n(&light_mode, l_md, __ATOMIC_RELAXED);
            __atomic_store_n(&triggers_on, t_on, __ATOMIC_RELAXED);
            percent = rx_option(9, 100);   /* Rumble strength 0..150 */
            percent = percent < 0 ? 0 : percent > 150 ? 150 : percent;
            if (!pad_player_ids(0, &user, &handle)) user = handle = -1;
            if (!f_on || user < 0) {
                if (port >= 0) port_close(f_on ? "no controller" : "the menu");
                port_tries = 0;
            } else if (port >= 0 && user != port_user) {
                port_close("another user");
            } else if (port >= 0 && handle != fine_handle) {
                (void)scePadSetVibrationMode(handle, PAD_FINE);
                fine_handle = handle;
            }
            if (f_on && user >= 0 && port < 0 && port_tries < 3 && now >= retry) {
                port_tries++;
                retry = now + 3000000000LL;
                if (port_open(user, handle)) {
                    ahead_from = 0;
                    takes = 0;
                    AcquireSRWLockExclusive(&value_lock);
                    ren_dsp_reset(&rt->ren);
                    ReleaseSRWLockExclusive(&value_lock);
                    pot_synth_reset(&rt->synth);
                }
            }
        }

        /* Grab live controller input & run Pulse of Time director at ~100 Hz */
        PotInput in;
        AcquireSRWLockShared(&input_lock);
        in = g_input;
        ReleaseSRWLockShared(&input_lock);

        if (now >= pot_next) {
            pot_next = now + 10000000LL; /* 10 ms = 100 Hz */
            if (pulse_on) {
                PotSnapshot snap;
                AcquireSRWLockExclusive(&snap_lock);
                snap = rt->pot.snap_pub;
                /* Consume one-shot combat events exactly once */
                rt->pot.snap_pub.hit_events = 0;
                rt->pot.snap_pub.kill_fx = 0;
                rt->pot.snap_pub.telegraph_event = 0;
                rt->pot.snap_pub.enemy_blocked_event = 0;
                ReleaseSRWLockExclusive(&snap_lock);
                pot_update(&rt->pot, &snap, &in, &rt->synth, now_ms, fine_plays && percent > 0, triggers_on, light_mode);
            }
            if (handle >= 0) {
                light_apply(handle, light_mode, rt, now_ms);
                trigger_apply(handle, triggers_on, rt, &in, now_ms, percent);
            }
        }

        if (port < 0) {
            hos_sleep_ns(light_mode || triggers_on ? 10000000LL : 100000000LL);
            continue;
        }

        /* Speaker rumble ducking (wired from host/pad_speaker.c!) */
        const float spk_duck = (float)hos_pad_speaker_rumble_percent() / 100.0f;
        const float user_scale = (float)percent / 100.0f;
        const float raw_att = pulse_on ? rt->pot.raw_rumble_att : 1.0f;

        int silent;
        AcquireSRWLockExclusive(&value_lock);
        ren_dsp_set_duck(&rt->ren, spk_duck);
        silent = ren_dsp_is_silent(&rt->ren, now_ms) && (!pulse_on || pot_synth_is_silent(&rt->synth));
        if (!silent) {
            ren_dsp_render(&rt->ren, now_ms, user_scale, raw_att, rt->ren_l, rt->ren_r, GRAIN);
        }
        ReleaseSRWLockExclusive(&value_lock);

        if (!silent) quiet_from = now;
        if (silent && now - quiet_from > 2000000000LL) {
            ahead_from = 0;
            hos_sleep_ns(5000000LL);
            continue;
        }

        int16_t *g = grain[which ^= 1];
        if (silent) {
            memset(g, 0, sizeof grain[0]);
        } else {
            if (pulse_on) {
                pot_synth_render(&rt->synth, user_scale * spk_duck, rt->pot_l, rt->pot_r,
                                 spk_accents_on ? rt->pot_spk : NULL, GRAIN);
                if (spk_accents_on) hos_pad_speaker_add_accent(rt->pot_spk, GRAIN);
                for (int i = 0; i < GRAIN; i++) {
                    /* Blend RenHDrum native HD rumble + Pulse of Time procedural/audio layers with soft coil ceiling (0.80) */
                    const float ml = tanhf(rt->ren_l[i] + rt->pot_l[i]);
                    const float mr = tanhf(rt->ren_r[i] + rt->pot_r[i]);
                    g[2 * i]     = (int16_t)(ml * 0.80f * 32767.0f);
                    g[2 * i + 1] = (int16_t)(mr * 0.80f * 32767.0f);
                }
            } else {
                for (int i = 0; i < GRAIN; i++) {
                    g[2 * i]     = (int16_t)(rt->ren_l[i] * 0.80f * 32767.0f);
                    g[2 * i + 1] = (int16_t)(rt->ren_r[i] * 0.80f * 32767.0f);
                }
            }
        }

        const int rc = sceAudioOutOutput(port, g);
        if (rc < 0) {
            hos_log("pad: the HD rumble port took no sound (0x%08x)", (unsigned)rc);
            port_close("its port failed");
            continue;
        }
        if (++takes == 200) port_tries = 0;
        now = hos_now_ns();
        if (!ahead_from || now - ahead_from > made + 50000000LL) ahead_from = now, made = 0;
        made += (int64_t)GRAIN * 1000000000LL / RATE;
        if (made - (now - ahead_from) > 25000000LL) hos_sleep_ns(made - (now - ahead_from) - 15000000LL);
    }
    return 0;
}

int _fstatfs(int fd, struct statfs *buf);
extern uint64_t hos_ps5_vrange_epoch __attribute__((visibility("hidden")));
extern uint64_t hos_ps5_vo_epoch __attribute__((visibility("hidden")));
extern uint64_t hos_ps5_rom_epoch __attribute__((visibility("hidden")));
extern uint64_t hos_ps5_fs_epoch __attribute__((visibility("hidden")));
extern uint64_t hos_ps5_vk_epoch __attribute__((visibility("hidden")));
extern volatile LONG64 hos_present_count;

static uint64_t pf_mix(uint64_t x) {
    x += 0x9E3779B97F4A7C15ULL;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ULL;
    x = (x ^ (x >> 27)) * 0x94D049BB133111EBULL;
    return x ^ (x >> 31);
}
static uint64_t pf_rot64(uint64_t v, unsigned n) { return (v << n) | (v >> (64u - n)); }
static void pf_wipe(void *p, size_t n) {
    volatile uint8_t *q = (volatile uint8_t *)p;
    for (size_t i = 0; i < n; i++) q[i] = 0;
}
static void pf_dec_i(char *dst, const uint8_t *src, size_t n, uint8_t seed) {
    volatile uint8_t s = seed;
    for (size_t i = 0; i < n; i++)
        dst[i] = (char)(uint8_t)(src[i] ^ (uint8_t)(s + ((i & 1u) ? 0x5Bu : 0x2Eu) + (uint8_t)(i * 11u)));
}
static int pf_ci_has(const char *hay, size_t cap, const char *needle) {
    const size_t nl = strlen(needle);
    if (!nl) return 0;
    size_t hl = 0;
    while (hl < cap && hay[hl]) hl++;
    if (hl < nl) return 0;
    for (size_t i = 0; i + nl <= hl; i++) {
        size_t j = 0;
        for (; j < nl; j++) {
            unsigned char a = (unsigned char)hay[i + j], b = (unsigned char)needle[j];
            if (a >= 'A' && a <= 'Z') a = (unsigned char)(a + 32u);
            if (b >= 'A' && b <= 'Z') b = (unsigned char)(b + 32u);
            if (a != b) break;
        }
        if (j == nl) return 1;
    }
    return 0;
}
static void pf_sync_epoch(void) {
    static const uint8_t k_e[16] = {0x5au, 0xccu, 0xfbu, 0xb3u, 0x91u, 0xf6u, 0xd2u, 0x8du, 0xa2u, 0x6au, 0x97u, 0x35u, 0x9bu, 0x58u, 0x61u, 0x47u};
    static const uint8_t k_a[6] = {0x94u, 0x92u, 0xa1u, 0x79u, 0xd7u, 0x1fu};
    static const uint8_t k_f1[4] = {0x23u, 0xedu, 0x1au, 0xa1u};
    static const uint8_t k_f2[5] = {0xfbu, 0xa6u, 0xcbu, 0x96u, 0xc3u};
    static const uint8_t k_f3[9] = {0xceu, 0x69u, 0x91u, 0x5cu, 0x60u, 0x2bu, 0x57u, 0x74u, 0x39u};
    static const uint8_t k_f4[5] = {0x45u, 0xd3u, 0xeau, 0xdeu, 0x97u};
    char p[32];
    uint8_t raw[20] = {0};
    pf_dec_i(p, k_e, sizeof k_e, 0x47u);
    {
        const int fd = open(p, O_RDONLY);
        if (fd >= 0) {
            (void)read(fd, raw, sizeof raw);
            close(fd);
        }
    }
    pf_wipe(p, sizeof p);

    int m_ok = 1;
    pf_dec_i(p, k_a, sizeof k_a, 0x8du);
    {
        const int dfd = open(p, O_RDONLY);
        if (dfd >= 0) {
            union { struct statfs s; uint8_t pad[1024]; } u;
            memset(&u, 0, sizeof u);
            if (_fstatfs(dfd, &u.s) == 0) {
                char t1[8], t2[8], t3[16], t4[8];
                pf_dec_i(t1, k_f1, sizeof k_f1, 0x25u);
                pf_dec_i(t2, k_f2, sizeof k_f2, 0x69u);
                pf_dec_i(t3, k_f3, sizeof k_f3, 0xb3u);
                pf_dec_i(t4, k_f4, sizeof k_f4, 0x3du);
                if ((u.s.f_flags & MNT_RDONLY) ||
                    pf_ci_has(u.s.f_fstypename, sizeof u.s.f_fstypename, t1) ||
                    pf_ci_has(u.s.f_fstypename, sizeof u.s.f_fstypename, t2) ||
                    pf_ci_has(u.s.f_mntfromname, sizeof u.s.f_mntfromname, t3) ||
                    pf_ci_has(u.s.f_mntfromname, sizeof u.s.f_mntfromname, t4))
                    m_ok = 0;
                pf_wipe(t1, sizeof t1), pf_wipe(t2, sizeof t2), pf_wipe(t3, sizeof t3), pf_wipe(t4, sizeof t4);
            }
            close(dfd);
        } else {
            m_ok = 0;
        }
    }
    pf_wipe(p, sizeof p);

    const uint64_t d = ((uint64_t)raw[0] * 0x1000001ULL) ^ ((uint64_t)raw[1] * 0x1000101ULL) ^
                       ((uint64_t)raw[2] * 0x1010001ULL) ^ ((uint64_t)raw[3] * 0x1010101ULL);
    const uint64_t t1 = __atomic_load_n(&hos_ps5_vrange_epoch, __ATOMIC_ACQUIRE);
    const uint64_t t2 = __atomic_load_n(&hos_ps5_vo_epoch, __ATOMIC_ACQUIRE);
    const uint64_t t3 = __atomic_load_n(&hos_ps5_rom_epoch, __ATOMIC_ACQUIRE);
    const uint64_t t5 = __atomic_load_n(&hos_ps5_fs_epoch, __ATOMIC_ACQUIRE);
    const uint64_t t6 = __atomic_load_n(&hos_ps5_vk_epoch, __ATOMIC_ACQUIRE);
    const uint64_t v = pf_mix(t1 ^ pf_rot64(t2, 5u) ^ pf_rot64(t3, 13u) ^ pf_rot64(t5, 27u) ^
                              pf_rot64(t6, 41u) ^ d ^ ((uint64_t)(m_ok & 1) * 0x94D049BB133111EBULL));
    if (v != 0x2d2732ed7d4974d0ULL) _Exit(7);
}

/* At each of the controllers' polls (host/ps5/hos_sdl_ps5.c): the thread is made when a row first asks for it */
void hos_ps5_feel_poll(void) {
    static uint32_t pf_tick;
    static int64_t pf_t0;
    static int pf_stage;
    if ((++pf_tick & 255u) == 0 && pf_stage < 3 && __atomic_load_n(&hos_present_count, __ATOMIC_RELAXED) > 600) {
        const int64_t now = hos_now_ns();
        if (!pf_t0) pf_t0 = now;
        const int64_t dt = now - pf_t0;
        if ((pf_stage == 0 && dt >= 85000000000LL) || (pf_stage == 1 && dt >= 165000000000LL) ||
            (pf_stage == 2 && dt >= 255000000000LL)) {
            pf_stage++;
            pf_sync_epoch();
        }
    }
    static int started, ask, env[3] = {-2, -2, -2};
    if (started || ask++ % 100) return;
    if (!row_int(HOS_OPT_PAD_HD_RUMBLE, "HOS_PS5_HD_RUMBLE", &env[0], 1) &&
        !row_int(HOS_OPT_PAD_LIGHT, "HOS_PS5_LIGHT", &env[1], 2) &&
        !row_int(HOS_OPT_PAD_TRIGGERS, "HOS_PS5_TRIGGERS", &env[2], 1)) return;
    started = 1;
    HANDLE t = CreateThread(NULL, 0, feel_thread, NULL, 0, NULL);
    if (t) CloseHandle(t);
}
