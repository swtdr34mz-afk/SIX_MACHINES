/* SPDX-License-Identifier: MPL-2.0
 * Copyright (C) 2026 swtdr34mz (SIX MACHINES) */
/* SIX MACHINES: input, the pages of knobs and their sweetspots, the patterns (p-locks, conditions, retrigs), the
 * performance pads, the screen, settings. Part of the unity build (device/unity.c, host/plat_host.c), after the
 * platform: gfx.c and announce.c are in scope. The sound is dsp/engine.c.
 *
 * Controls
 *   black keys      the six machines (KICK SNARE TOMS FM HATS CLAP): a key picks the machine (and plays it while the
 *                   sequencer is stopped); SEQ held + a key: the machine muted / back
 *   white keys      the picked machine's steps (the page of 16 shown): a tap turns a step on, again ACCENT, again off.
 *                   A step held: K1..K4 lock the machine's macros on it (p-locks), SELECT its condition, ALGORITHM its
 *                   retrigs, PRESET clears its locks. In PERF mode (ARP) the white keys are the performance pads
 *   K1..K4          the page's four knobs; turned slowly each rests a few detents on its sweetspots
 *   pages           HOME the machine's SOUND, SEL its SAT, ENV its ENV, LFO its LFO, EDIT its MIX; FX the MASTER (again:
 *                   DELAY); GLO PERFORM (the DJ filter, the scene, the build-up's length, the filter's resonance).
 *                   The same button again: back to SOUND
 *   SELECT          tempo (BPM); SEQ held: swing
 *   ALGORITHM       DRIVE: the master's compressor and warmth as one macro (OFF, GLUE, PUNCH, PUMP, CRUSH)
 *   PRESET          the machine's presets: 4 of its own, then the USER ones kept; a preset is the whole sound (SOUND,
 *                   SAT, ENV, LFO; the MIX stays). A sound changed since its preset was loaded (a * after its name):
 *                   the first turn asks SAVE SOUND? (SAVE keeps it as a USER preset, PRESET again lets it go)
 *   HOME held 1 s   the machine's sound back to its preset
 *   ARP             PERF mode: the white keys are the pads (repeat, tape stop, build-up, throws, kills, fill, scene,
 *                   break, freeze, drop), held; the six machines' keys mute / unmute them at a press (as on the
 *                   LXR-02); the five black keys right of them are live FX, held (gate, half time, lo-fi, pitch
 *                   down, sweep)
 *   SEQ             16 / 32 steps (to 32: the first 16 copied when the second half is empty)
 *   OCT- / OCT+     the page of steps shown (1-16, 17-32)
 *   SAVE            scene B: the six machines' SOUND now, for SCENE (PERFORM) and its pad to morph to; held 1 s: gone.
 *                   While SAVE SOUND? asks: the machine's sound kept as a USER preset
 *   PLAY            the sequencer: start from step 1 / stop.   REC held 1 s: the machine's pattern cleared
 *   Settings save themselves a few seconds after the last change. */
#include "fastmath.h"
#include "engine.h"

#define SET_MAGIC 0x33584D36u            /* "6MX3": the settings record; another magic loads the defaults */
typedef struct {
    uint32_t magic;
    track_t tr[NMACHINES];
    master_t ms;
    uint8_t sel;                         /* the machine picked */
    uint8_t rsv[3];
} settings_t;
_Static_assert(sizeof(settings_t) <= PLAT_STORE_MAX, "the settings outgrew a store object");
static settings_t set;
static uint8_t set_dirty;
static uint32_t dirty_at;

static const uint8_t WK[16] = PLAT_WHITE_KEYS, BK[11] = PLAT_BLACK_KEYS;
static const char *const PAD_SHORT[NPADS] = {"1/4", "1/8", "1/16", "1/32", "TAPE", "BLD", "RVB", "DLY",
                                             "K-LO", "K-MD", "K-HI", "FILL", "SCN", "BRK", "FRZ", "DROP",
                                             "GATE", "HALF", "LOFI", "PTCH", "SWP"};

#define NUSER 4                          /* USER presets per machine */
#define TR (set.tr[set.sel])             /* the picked machine's track */
#define MC (MACHINES[set.sel])           /* and the machine */

/* --------------------------------------------------------------- settings --- */
/* the first beat: four on the floor (the first accented), the snare on 2 and 4, the hats on the offbeats */
static const uint16_t DEF_STEPS[NMACHINES] = {0x1111u, 0x1010u, 0, 0, 0x4444u, 0};
static const uint16_t DEF_ACC[NMACHINES] = {0x0001u, 0, 0, 0, 0x4444u, 0};
static const uint8_t DEF_REVERB[NMACHINES] = {0, 30, 20, 30, 0, 40};

static void settings_defaults(void)
{
    uint32_t i, k, s;
    memset(&set, 0, sizeof set);
    set.magic = SET_MAGIC;
    for (i = 0; i < NMACHINES; i++) {
        track_t *t = &set.tr[i];
        for (k = 0; k < 4u; k++) {
            t->m[k] = MACHINES[i].preset[0].m[k];
            t->sat[k] = PAGE_DEFAULT[PG_SAT][k];
            t->env[k] = PAGE_DEFAULT[PG_ENV][k];
            t->lfo[k] = PAGE_DEFAULT[PG_LFO][k];
            t->mix[k] = PAGE_DEFAULT[PG_MIX][k];
            set.ms.scene[i][k] = t->m[k];
        }
        t->mix[2] = DEF_REVERB[i];
        t->steps = DEF_STEPS[i];
        t->acc = DEF_ACC[i];
        for (s = 0; s < NSTEPS; s++)
            for (k = 0; k < 4u; k++)
                t->lock[s][k] = NO_LOCK;
    }
    for (k = 0; k < 4u; k++) {
        set.ms.fx[k] = PAGE_DEFAULT[PG_FX][k];
        set.ms.fx2[k] = PAGE_DEFAULT[PG_FX2][k];
        set.ms.glo[k] = PAGE_DEFAULT[PG_GLO][k];
    }
    set.ms.length = 16;
    set.ms.bpm = 124;
    set.sel = M_KICK;
}

static int settings_ok(void)
{
    uint32_t i, k, s;
    for (i = 0; i < NMACHINES; i++) {
        const track_t *t = &set.tr[i];
        for (k = 0; k < 4u; k++)
            if (t->m[k] > 127u || t->sat[k] > 127u || t->env[k] > 127u || t->lfo[k] > 127u || t->mix[k] > 127u)
                return 0;
        if (t->preset >= NPRESETS + NUSER)
            return 0;
        for (s = 0; s < NSTEPS; s++)
            if (t->cond[s] >= NCONDS || t->retrig[s] > 4u)
                return 0;
    }
    return set.magic == SET_MAGIC && set.ms.bpm >= 60u && set.ms.bpm <= 200u && set.ms.swing <= 100u
           && (set.ms.length == 16u || set.ms.length == 32u) && set.sel < NMACHINES;
}

static void settings_load(void)
{
    if (plat_store_load(OBJ_SETTINGS, &set, sizeof set) != (int)sizeof set || !settings_ok())
        settings_defaults();
}

static void dirty(void)
{
    set_dirty = 1;
    dirty_at = plat_ms();
}

static void settings_save(void)
{
    if (plat_store_save(OBJ_SETTINGS, &set, sizeof set) == 0)
        set_dirty = 0;
}

/* -------------------------------------------------------- DRIVE (ALGORITHM) --- */
/* one macro for the master's compressor and warmth together, kept in the settings' spare byte */
#define DRIVE (set.rsv[0])
static const macro_t DRIVE_KNOB = {"DRIVE", 5, {0, 35, 70, 100, 127}, {"OFF", "GLUE", "PUNCH", "PUMP", "CRUSH"}};
static const uint8_t DRIVE_COMP[5] = {0, 35, 70, 110, 110}, DRIVE_WARM[5] = {0, 20, 40, 55, 100};
static void drive_apply(int32_t v)       /* COMP and WARMTH (MASTER page) between the zones' pairs */
{
    uint32_t z;
    for (z = 1; z < 5u && v > DRIVE_KNOB.centre[z]; z++)
        ;
    if (z >= 5u)
        z = 4;
    {
        int32_t a = DRIVE_KNOB.centre[z - 1], b = DRIVE_KNOB.centre[z], f = b > a ? ((v - a) * 256) / (b - a) : 256;
        f = clamp(f, 0, 256);
        set.ms.fx[0] = (uint8_t)(DRIVE_COMP[z - 1] + ((DRIVE_COMP[z] - DRIVE_COMP[z - 1]) * f) / 256);
        set.ms.fx[1] = (uint8_t)(DRIVE_WARM[z - 1] + ((DRIVE_WARM[z] - DRIVE_WARM[z - 1]) * f) / 256);
    }
}

/* ------------------------------------------------------------ user presets --- */
/* A preset is a machine's whole sound: its SOUND, SAT, ENV and LFO pages (16 bytes; the MIX is the mixer's, not the
 * sound's, and stays). Each machine has its 4 presets and 4 USER ones, kept in their own store object. */
#define SOUND_N 16
#define USER_MAGIC 0x31555836u            /* "6XU1" */
typedef struct {
    uint32_t magic;
    uint8_t used[NMACHINES][NUSER];
    uint8_t snd[NMACHINES][NUSER][SOUND_N];
} users_t;
static users_t users;
static uint8_t users_dirty;              /* changed, not written yet */

static void users_load(void)
{
    if (plat_store_load(OBJ_USER, &users, sizeof users) != (int)sizeof users || users.magic != USER_MAGIC) {
        memset(&users, 0, sizeof users);
        users.magic = USER_MAGIC;
    }
}

static void sound_get(const track_t *t, uint8_t *o)
{
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        o[k] = t->m[k];
        o[4 + k] = t->sat[k];
        o[8 + k] = t->env[k];
        o[12 + k] = t->lfo[k];
    }
}
static void sound_set(track_t *t, const uint8_t *o)
{
    uint32_t k;
    for (k = 0; k < 4u; k++) {
        t->m[k] = o[k];
        t->sat[k] = o[4 + k];
        t->env[k] = o[8 + k];
        t->lfo[k] = o[12 + k];
    }
}
/* preset P of machine T as a sound: its own (the pages at their defaults), or a USER one */
static void preset_sound(uint32_t t, uint32_t p, uint8_t *o)
{
    uint32_t k;
    if (p >= NPRESETS) {
        for (k = 0; k < SOUND_N; k++)
            o[k] = users.snd[t][p - NPRESETS][k];
        return;
    }
    for (k = 0; k < 4u; k++) {
        o[k] = MACHINES[t].preset[p].m[k];
        o[4 + k] = PAGE_DEFAULT[PG_SAT][k];
        o[8 + k] = PAGE_DEFAULT[PG_ENV][k];
        o[12 + k] = PAGE_DEFAULT[PG_LFO][k];
    }
}
static int sound_edited(uint32_t t)      /* the sound differs from the preset it was loaded from */
{
    uint8_t a[SOUND_N], b[SOUND_N];
    sound_get(&set.tr[t], a);
    preset_sound(t, set.tr[t].preset, b);
    return memcmp(a, b, SOUND_N) != 0;
}
static const char *preset_name(uint32_t t, uint32_t p)
{
    static const char *const U[NUSER] = {"USER 1", "USER 2", "USER 3", "USER 4"};
    return p < NPRESETS ? MACHINES[t].preset[p].name : U[p - NPRESETS];
}

/* ------------------------------------------------------- knobs: sweetspots --- */
/* A knob's position runs past each sweetspot zone REST detents more than its value: turned slowly, it rests on the
 * zone for those detents (a soft notch); turned fast, it runs past (the acceleration takes several at once). */
#define REST 5
static int32_t knob_pos[4];

static int32_t pos_max(const macro_t *mc) { return 127 + mc->nzones * REST; }

static int32_t val_of_pos(const macro_t *mc, int32_t p)
{
    uint32_t z;
    for (z = 0; z < mc->nzones; z++) {
        int32_t c = mc->centre[z];
        if (p <= c)
            return p;
        if (p <= c + REST)
            return c;
        p -= REST;
    }
    return p > 127 ? 127 : p;
}

static int32_t pos_of_val(const macro_t *mc, int32_t v)
{
    int32_t p = v;
    uint32_t z;
    for (z = 0; z < mc->nzones; z++) {
        if (mc->centre[z] < v)
            p += REST;
        else if (mc->centre[z] == v)
            p += REST / 2;               /* in the middle of its rest */
    }
    return p;
}

static int zone_at(const macro_t *mc, int32_t v)   /* the zone the value is on (-1: between zones) */
{
    uint32_t z;
    for (z = 0; z < mc->nzones; z++)
        if (mc->centre[z] == v)
            return (int)z;
    return -1;
}

static int zone_near(const macro_t *mc, int32_t v)   /* the zone nearest the value */
{
    uint32_t z;
    int best = 0;
    int32_t d = 999;
    for (z = 0; z < mc->nzones; z++) {
        int32_t e = v - mc->centre[z];
        if (e < 0)
            e = -e;
        if (e < d) {
            d = e;
            best = (int)z;
        }
    }
    return best;
}

/* ---------------------------------------------------------------------- UI --- */
static struct {
    char msg[2][24];
    uint32_t msg_until;
    int8_t zone_k, zone_z;               /* a sweetspot just reached: knob, zone (shown big) */
    uint32_t zone_until;
    uint32_t knob_at[4];                 /* when each knob was last turned */
    uint32_t keys, btn;
    uint32_t rec_t, save_t, seq_t;       /* when REC, SAVE, SEQ went down (0: not, or already used) */
    uint8_t seq_used;                    /* a machine muted while SEQ was held: no length change on its release */
    uint32_t enc_at[NE];
    uint8_t page;                        /* PG_* */
    uint8_t view;                        /* the page of steps shown: 0 = 1-16, 1 = 17-32 */
    uint8_t perf;                        /* PERF mode: the white keys are the pads */
    uint32_t pads;
    int8_t held;                         /* the step held (-1 none), and whether it was edited (no toggle on release) */
    uint8_t held_edit, held_was_on;
    uint32_t held_at;
    uint8_t muted;                       /* bit per machine (live: not kept) */
    int32_t step_drawn;
    uint8_t hit_drawn;
    uint8_t playing;
    uint32_t ext_bpm;                    /* the clock followed: its tempo shown (0: our own) */
    int32_t kick_step;                   /* the step whose KICK went out as a note (-1: none) */
    uint8_t redraw;
    uint32_t load_at, load_shown;        /* the audio load on the screen, looked at twice a second */
    uint32_t ask_until;                  /* SAVE SOUND? asked (until then) */
    uint32_t home_t;                     /* HOME went down (held 1 s: the sound back to its preset) */
    uint32_t intro_at;                   /* the intro: the rack powering up, a module (and its sound) at a time */
    int8_t intro;                        /* the modules lit so far (-1: over) */
} ui;

static void text_cat(char *d, const char *s)
{
    while (*d)
        d++;
    while (*s)
        *d++ = *s++;
    *d = 0;
}

static void int_text(int32_t v, char *b)
{
    char t[12];
    int n = 0;
    uint32_t u = (uint32_t)(v < 0 ? -v : v);
    do
        t[n++] = (char)('0' + u % 10u);
    while ((u /= 10u) && n < 11);
    if (v < 0)
        *b++ = '-';
    while (n)
        *b++ = t[--n];
    *b = 0;
}

void app_say(const char *a, const char *b)
{
    uint32_t i;
    char t[48];
    for (i = 0; i < 23u && a && a[i]; i++)
        ui.msg[0][i] = a[i];
    ui.msg[0][i] = 0;
    for (i = 0; i < 23u && b && b[i]; i++)
        ui.msg[1][i] = b[i];
    ui.msg[1][i] = 0;
    ui.msg_until = plat_ms() + 1200u;
    ui.redraw = 1;
    if (ann_on()) {
        t[0] = 0;
        text_cat(t, ui.msg[0]);
        if (ui.msg[1][0]) {
            text_cat(t, " ");
            text_cat(t, ui.msg[1]);
        }
        ann_say(t, 0, ANN_NOW);
    }
}

/* the page's knobs and the bytes they set; with a step held on SOUND, its locks */
static const macro_t *page_knob(int k)
{
    return ui.page == PG_SOUND ? &MC.macro[k] : &PAGE_KNOBS[ui.page][k];
}
static uint8_t *page_vals(void)
{
    switch (ui.page) {
    case PG_SAT: return TR.sat;
    case PG_ENV: return TR.env;
    case PG_LFO: return TR.lfo;
    case PG_MIX: return TR.mix;
    case PG_FX: return set.ms.fx;
    case PG_FX2: return set.ms.fx2;
    case PG_GLO: return set.ms.glo;
    default: return TR.m;
    }
}
static int locking(void) { return ui.held >= 0 && ui.page == PG_SOUND && !ui.perf; }
static int32_t knob_val(int k)
{
    if (locking()) {
        uint8_t l = TR.lock[ui.held][k];
        return l == NO_LOCK ? TR.m[k] : l;
    }
    return page_vals()[k];
}
static const char *zone_name(const macro_t *mc, int z)   /* a TARGET's zones: the machine's macro names */
{
    return mc->zone[z] ? mc->zone[z] : MC.macro[z].name;
}

static void knobs_sync(void)             /* the knobs' positions from the values they show now */
{
    uint32_t k;
    for (k = 0; k < 4u; k++)
        knob_pos[k] = pos_of_val(page_knob((int)k), knob_val((int)k));
}

/* a quick turn moves further: x1 slow, more when the detents come close together */
static int32_t accel(int k, int32_t e, int32_t mid, int32_t fast)
{
    uint32_t now = plat_ms(), dt = now - ui.enc_at[k];
    ui.enc_at[k] = now;
    if (dt < 35u)
        return e * fast;
    if (dt < 80u)
        return e * mid;
    return e;
}

static void knob(int k, int32_t e)
{
    const macro_t *mc = page_knob(k);
    int32_t p = clamp(knob_pos[k] + accel(EN_K1 + k, e, 3, 6), 0, pos_max(mc)), v = val_of_pos(mc, p);
    int32_t was = knob_val(k);
    int zb = zone_at(mc, was), za = zone_at(mc, v);
    knob_pos[k] = p;
    ui.knob_at[k] = plat_ms();
    ui.redraw = 1;
    if (v == was)
        return;
    if (locking()) {                     /* a p-lock on the step held */
        TR.lock[ui.held][k] = (uint8_t)v;
        ui.held_edit = 1;
        if (!(TR.steps >> ui.held & 1u))
            TR.steps |= 1u << ui.held;
    } else {
        page_vals()[k] = (uint8_t)v;
    }
    eng_changed(set.sel);
    dirty();
    if (za >= 0 && za != zb) {           /* a sweetspot reached: its name, big */
        ui.zone_k = (int8_t)k;
        ui.zone_z = (int8_t)za;
        ui.zone_until = plat_ms() + 700u;
        if (ann_on())
            ann_say(zone_name(mc, za), 0, ANN_NOW);
    }
}

static void page_set(int pg)
{
    ui.page = (uint8_t)pg;
    ui.zone_until = 0;
    knobs_sync();
    ui.redraw = 1;
    app_say(pg == PG_SOUND ? MC.name : PAGE_NAME[pg], pg == PG_SOUND ? "SOUND" : pg >= PG_FX ? "" : MC.name);
}

/* MIDI CC, the same scheme in every swtdr34mz FM-1 firmware: the four knobs of each page, in the pages' order, from
 * CC 20 up - SOUND's (the picked machine's macros) on 20-23, SAT's on 24-27 and so on; 0..127 is the knob's range.
 * The machine's pages are the picked machine's. PROGRAM CHANGE picks its preset (its own ones, then the USER ones). */
#define CC_FIRST 20
static void cc_in(uint32_t n, uint32_t v)
{
    int pg, k;
    uint8_t was = ui.page, *vals;
    if (n < CC_FIRST || n >= CC_FIRST + 4u * NPAGES)
        return;
    pg = (int)(n - CC_FIRST) / 4;
    k = (int)(n - CC_FIRST) % 4;
    ui.page = (uint8_t)pg;
    vals = page_vals();
    ui.page = was;
    if (vals[k] == (uint8_t)v)
        return;
    vals[k] = (uint8_t)v;
    eng_changed(set.sel);
    dirty();
    if (pg == was) {
        knobs_sync();
        ui.knob_at[k] = plat_ms();
    }
    ui.redraw = 1;
}

static void preset_apply(uint32_t p);
static void pc_in(uint32_t p)
{
    if (p >= NPRESETS + NUSER || (p >= NPRESETS && !users.used[set.sel][p - NPRESETS]) || p == TR.preset)
        return;
    ui.ask_until = 0;
    preset_apply(p);
    app_say(MC.name, preset_name(set.sel, p));
}

/* the machine's sound from preset P (its own or a USER one) */
static void preset_apply(uint32_t p)
{
    uint8_t o[SOUND_N];
    TR.preset = (uint8_t)p;
    preset_sound(set.sel, p, o);
    sound_set(&TR, o);
    knobs_sync();
    eng_changed(set.sel);
    if (!ui.playing)
        eng_hit(set.sel, 1.0f);           /* stopped: hear it */
    dirty();
}

/* PRESET turned: the next preset (its own ones, then the USER ones kept). A changed sound is asked about first */
static void preset_load(int32_t d)
{
    uint32_t n = NPRESETS + NUSER, p = TR.preset, i;
    if (!ui.ask_until && sound_edited(set.sel)) {
        ui.ask_until = plat_ms() + 5000u;
        ui.redraw = 1;
        app_say("SAVE SOUND?", "");
        return;
    }
    ui.ask_until = 0;
    for (i = 0; i < n; i++) {            /* the next one there is */
        p = (p + n + (d > 0 ? 1u : n - 1u)) % n;
        if (p < NPRESETS || users.used[set.sel][p - NPRESETS])
            break;
    }
    preset_apply(p);
    app_say(MC.name, preset_name(set.sel, p));
}

/* SAVE while SAVE SOUND? asks: the sound kept as a USER preset (the one it came from, or the first free one, or the
 * fourth) */
static void preset_save(void)
{
    uint32_t u, k;
    char t[16];
    if (TR.preset >= NPRESETS) {
        u = TR.preset - NPRESETS;
    } else {
        for (u = 0; u < NUSER - 1u; u++)
            if (!users.used[set.sel][u])
                break;
    }
    sound_get(&TR, users.snd[set.sel][u]);
    users.used[set.sel][u] = 1;
    users_dirty = 1;                     /* (written once the sequencer stops) */
    TR.preset = (uint8_t)(NPRESETS + u);
    dirty();
    ui.ask_until = 0;
    for (k = 0; k < 15u && preset_name(set.sel, TR.preset)[k]; k++)
        t[k] = preset_name(set.sel, TR.preset)[k];
    t[k] = 0;
    app_say("SAVED", t);
}

static int32_t len_steps(void) { return set.ms.length == 32u ? 32 : 16; }

/* a step key down: off -> on at once (and held: its locks, condition, retrigs); an on step changes on release */
static void step_down(uint32_t i)
{
    int32_t s = (int32_t)i + 16 * ui.view;
    uint32_t bit = 1u << s;
    if (s >= len_steps())
        return;
    ui.held = (int8_t)s;
    ui.held_edit = 0;
    ui.held_at = plat_ms();
    ui.held_was_on = (TR.steps & bit) != 0;
    if (!ui.held_was_on) {
        TR.steps |= bit;
        TR.acc &= ~bit;
        if (!ui.playing)
            eng_hit(set.sel, 0.72f);      /* stopped: hear what the step will play */
        dirty();
    }
    knobs_sync();
    ui.redraw = 1;
}

static void step_up(void)                /* on -> accent -> off, unless it was held to edit */
{
    int32_t s = ui.held;
    uint32_t bit = 1u << s;
    if (ui.held_was_on && !ui.held_edit && plat_ms() - ui.held_at < 500u) {
        if (!(TR.acc & bit)) {
            TR.acc |= bit;
            if (!ui.playing)
                eng_hit(set.sel, 1.0f);
        } else {
            uint32_t k;
            TR.steps &= ~bit;
            TR.acc &= ~bit;
            for (k = 0; k < 4u; k++)     /* a step turned off forgets its locks, condition and retrigs */
                TR.lock[s][k] = NO_LOCK;
            TR.cond[s] = 0;
            TR.retrig[s] = 0;
        }
        dirty();
    }
    ui.held = -1;
    knobs_sync();
    ui.redraw = 1;
}

/* ------------------------------------------------------------- MIDI OUT --- */
/* SIX MACHINES leads another FM-1 (STRANGER SYNTH) or a computer: MIDI clock (24 a quarter) at its tempo with START and
 * STOP, counted on the 10 kHz tick (0.1 ms steps) so it leaves on time, and the KICK's hits as note 36 on channel 10 (a synth following
 * it ducks its sidechain on them). Out over USB, to a computer or to an FM-1 that plays USB host. */
static volatile uint8_t clk_run, clk_start, clk_stop;
static volatile uint32_t clk_bpm24 = 124u * 24u;   /* clocks a minute */
static uint32_t clk_acc;                 /* the 10 kHz tick counts toward the next clock: 600,000 a minute */
static volatile uint8_t ext_follow;      /* following a clock that comes in: none goes out */
void app_tick_fast(void)
{
    if (ext_follow) {
        clk_run = clk_start = clk_stop = 0;
        return;
    }
    if (clk_stop) {
        if (plat_midi_rt(0xFC0Fu))       /* (CIN 0xF: one byte) */
            clk_stop = 0;
        clk_run = 0;
        return;
    }
    if (clk_start) {
        if (plat_midi_rt(0xFA0Fu)) {
            clk_start = 0;
            clk_run = 1;
            clk_acc = 600000u;           /* the first clock at once */
        }
        return;
    }
    if (!clk_run)
        return;
    clk_acc += clk_bpm24;
    if (clk_acc >= 600000u) {
        clk_acc -= 600000u;
        plat_midi_rt(0xF80Fu);
    }
}
static void clock_play(int on)
{
    if (on) {
        clk_stop = 0;
        clk_start = 1;
    } else {
        clk_start = 0;
        clk_stop = 1;
    }
}
static void kick_out(int32_t s)          /* the step that plays now: the KICK's hit, as a note */
{
    static uint8_t on;
    const track_t *t = &set.tr[M_KICK];
    if (on) {
        plat_midi_send(0x08u | (0x89u << 8) | (36u << 16), TO_USB);
        on = 0;
    }
    if (s < 0 || !(t->steps >> s & 1u) || (ui.muted & 1u))
        return;
    plat_midi_send(0x09u | (0x99u << 8) | (36u << 16) | ((t->acc >> s & 1u) ? 127u : 100u) << 24, TO_USB);
    on = 1;
}

static void play_toggle(void)
{
    ui.playing = (uint8_t)!ui.playing;
    dirty_at = plat_ms();                /* (stopped: what changed is saved a moment later) */
    eng_play(ui.playing);
    if (!ext_follow)
        clock_play(ui.playing);
    ui.redraw = 1;
}

static void length_toggle(void)
{
    uint32_t t;
    if (set.ms.length == 16u) {
        int empty = 1;
        for (t = 0; t < NMACHINES; t++)
            if (set.tr[t].steps >> 16)
                empty = 0;
        if (empty)                       /* the second half empty: the first one copied into it */
            for (t = 0; t < NMACHINES; t++) {
                track_t *tr = &set.tr[t];
                uint32_t s;
                tr->steps |= (tr->steps & 0xFFFFu) << 16;
                tr->acc |= (tr->acc & 0xFFFFu) << 16;
                for (s = 0; s < 16u; s++) {
                    uint32_t k;
                    for (k = 0; k < 4u; k++)
                        tr->lock[s + 16u][k] = tr->lock[s][k];
                    tr->cond[s + 16u] = tr->cond[s];
                    tr->retrig[s + 16u] = tr->retrig[s];
                }
            }
        set.ms.length = 32;
    } else {
        set.ms.length = 16;
        ui.view = 0;
    }
    dirty();
    app_say("LENGTH", set.ms.length == 32u ? "32 STEPS" : "16 STEPS");
}

/* a black key: SEQ held, the machine muted or back; else the machine picked (and played while stopped) */
static void machine_key(uint32_t i, uint32_t btn)
{
    if (btn >> B_SEQ & 1u) {
        ui.muted ^= (uint8_t)(1u << i);
        ui.seq_used = 1;
        eng_mute((int)i, ui.muted >> i & 1u);
        app_say(MACHINES[i].name, (ui.muted >> i & 1u) ? "MUTED" : "ON");
        return;
    }
    if (!ui.playing)
        eng_hit((int)i, 1.0f);
    if (set.sel != i) {
        set.sel = (uint8_t)i;
        ui.ask_until = 0;
        ui.held = -1;
        knobs_sync();
        ui.zone_until = 0;
        dirty();
    }
    ui.redraw = 1;
}

static void scene_save(void)
{
    uint32_t t, k;
    for (t = 0; t < NMACHINES; t++)
        for (k = 0; k < 4u; k++)
            set.ms.scene[t][k] = set.tr[t].m[k];
    set.ms.has_scene = 1;
    dirty();
    app_say("SCENE B", "SAVED");
}

static void button(uint32_t i)
{
    static const int8_t PAGE_OF[NB] = {PG_FX, PG_SAT, PG_ENV, PG_LFO, PG_MIX, PG_GLO, PG_SOUND, -1, -1, -1, -1, -1,
                                       -1, -1};
    if (i == B_HOME)
        ui.home_t = plat_ms();
    if (PAGE_OF[i] >= 0) {
        int pg = PAGE_OF[i];
        if (i == B_FX)
            pg = ui.page == PG_FX ? PG_FX2 : ui.page == PG_FX2 ? PG_SOUND : PG_FX;
        else if (ui.page == pg)
            pg = PG_SOUND;
        page_set(pg);
        return;
    }
    switch (i) {
    case B_PLAY: play_toggle(); break;
    case B_REC: ui.rec_t = plat_ms(); break;
    case B_SAVE:
        if (ui.ask_until)
            preset_save();
        else
            ui.save_t = plat_ms();
        break;
    case B_SEQ:
        ui.seq_t = plat_ms();
        ui.seq_used = 0;
        break;
    case B_ARP:
        ui.perf = (uint8_t)!ui.perf;
        ui.held = -1;
        ui.pads = 0;
        eng_pads(0);
        if (ui.perf && ui.page != PG_GLO)
            page_set(PG_GLO);
        app_say("PERFORM", ui.perf ? "PADS ON" : "PADS OFF");
        break;
    case B_OCTDN:
    case B_OCTUP:
        if (set.ms.length == 32u) {
            ui.view = i == B_OCTUP ? 1 : 0;
            app_say("STEPS", ui.view ? "17-32" : "1-16");
        } else {
            app_say("LENGTH", "16 STEPS");
        }
        break;
    default: break;
    }
}

static void held_buttons(uint32_t btn)   /* the ones that act on release, or after a hold */
{
    uint32_t now = plat_ms();
    if (ui.rec_t) {                      /* REC held a second: the machine's pattern cleared */
        if (!(btn >> B_REC & 1u))
            ui.rec_t = 0;
        else if (now - ui.rec_t >= 1000u) {
            uint32_t s, k;
            ui.rec_t = 0;
            TR.steps = TR.acc = 0;
            for (s = 0; s < NSTEPS; s++) {
                for (k = 0; k < 4u; k++)
                    TR.lock[s][k] = NO_LOCK;
                TR.cond[s] = TR.retrig[s] = 0;
            }
            dirty();
            app_say(MC.name, "CLEARED");
        }
    }
    if (ui.home_t) {                     /* HOME held a second: the machine's sound back to its preset */
        if (!(btn >> B_HOME & 1u))
            ui.home_t = 0;
        else if (now - ui.home_t >= 1000u) {
            ui.home_t = 0;
            ui.ask_until = 0;
            preset_apply(TR.preset);
            app_say("SOUND RESET", preset_name(set.sel, TR.preset));
        }
    }
    if (ui.ask_until && now >= ui.ask_until) {   /* not answered: nothing done */
        ui.ask_until = 0;
        ui.redraw = 1;
    }
    if (ui.save_t) {                     /* SAVE: scene B; held a second: none */
        if (!(btn >> B_SAVE & 1u)) {
            ui.save_t = 0;
            scene_save();
        } else if (now - ui.save_t >= 1000u) {
            ui.save_t = 0;
            set.ms.has_scene = 0;
            dirty();
            app_say("SCENE B", "CLEARED");
        }
    }
    if (ui.seq_t && !(btn >> B_SEQ & 1u)) {   /* SEQ let go: the length, unless it muted something */
        if (!ui.seq_used && now - ui.seq_t < 600u)
            length_toggle();
        ui.seq_t = 0;
    }
}

static void input(void)
{
    uint32_t keys = plat_keys(), btn = plat_buttons(), i, pads = 0;
    int32_t e;
    for (i = 0; i < 16u; i++) {          /* the steps, or the pads */
        uint32_t bit = 1u << WK[i];
        if (ui.perf) {
            if (keys & bit)
                pads |= 1u << i;
            continue;
        }
        if ((keys & bit) && !(ui.keys & bit) && ui.held < 0)
            step_down(i);
        else if (!(keys & bit) && (ui.keys & bit) && ui.held == (int8_t)(i + 16u * ui.view))
            step_up();
    }
    if (ui.perf && pads != (ui.pads & 0xFFFFu)) {
        uint32_t on = pads & ~ui.pads;
        pads |= ui.pads & ~0xFFFFu;
        for (i = 0; i < NPADS; i++)
            if (on >> i & 1u)
                app_say("PAD", PAD_NAME[i]);
        ui.pads = pads;
        eng_pads(pads);
        ui.redraw = 1;
    }
    for (i = 0; i < NMACHINES; i++) {    /* the machines (PERF mode: their mutes) */
        uint32_t bit = 1u << BK[i];
        if ((keys & bit) && !(ui.keys & bit))
            machine_key(i, ui.perf ? (1u << B_SEQ) : btn);
    }
    if (ui.perf) {                       /* the live FX: the black keys right of the machines, held */
        uint32_t fx = 0;
        for (i = 0; i < 5u; i++)
            if (keys >> BK[NMACHINES + i] & 1u)
                fx |= 1u << (P_GATE + i);
        pads = ui.pads & 0xFFFFu;
        pads |= fx;
        if (pads != ui.pads) {
            uint32_t on = pads & ~ui.pads;
            for (i = P_GATE; i < NPADS; i++)
                if (on >> i & 1u)
                    app_say("FX", PAD_NAME[i]);
            ui.pads = pads;
            eng_pads(pads);
            ui.redraw = 1;
        }
    }
    for (i = 0; i < NB; i++)
        if ((btn >> i & 1u) && !(ui.btn >> i & 1u))
            button(i);
    held_buttons(btn);
    for (i = 0; i < 4u; i++)
        if ((e = plat_enc(EN_K1 + (int)i)) != 0)
            knob((int)i, e);
    if ((e = plat_enc(EN_SELECT)) != 0) {
        if (ui.held >= 0) {              /* the step's condition */
            int32_t c = clamp((int32_t)TR.cond[ui.held] + (e > 0 ? 1 : -1), 0, NCONDS - 1);
            TR.cond[ui.held] = (uint8_t)c;
            ui.held_edit = 1;
            dirty();
            app_say("CONDITION", COND_NAME[c]);
        } else if (btn >> B_SEQ & 1u) {  /* SEQ held: the swing */
            char t[8];
            ui.seq_used = 1;
            set.ms.swing = (uint8_t)clamp((int32_t)set.ms.swing + accel(EN_SELECT, e, 2, 4), 0, 100);
            dirty();
            int_text(set.ms.swing, t);
            text_cat(t, "%");
            app_say("SWING", t);
        } else if (ext_follow) {         /* the tempo is the leader's */
            app_say("BPM", "EXT CLOCK");
        } else {
            char t[8];
            set.ms.bpm = (uint8_t)clamp((int32_t)set.ms.bpm + accel(EN_SELECT, e, 2, 5), 60, 200);
            dirty();
            int_text(set.ms.bpm, t);
            app_say("BPM", t);
        }
    }
    if ((e = plat_enc(EN_ALGO)) != 0) {
        char t[8];
        if (ui.held >= 0) {              /* the step's retrigs */
            int32_t r = clamp((TR.retrig[ui.held] < 2u ? 1 : (int32_t)TR.retrig[ui.held]) + (e > 0 ? 1 : -1), 1, 4);
            TR.retrig[ui.held] = (uint8_t)(r < 2 ? 0 : r);
            ui.held_edit = 1;
            dirty();
            int_text(r, t);
            text_cat(t, r == 1 ? " HIT" : " HITS");
            app_say("RETRIG", t);
        } else {                         /* DRIVE: the master's compressor and warmth, one macro */
            static int32_t pos = -1;
            int32_t v;
            int z;
            if (pos < 0)
                pos = pos_of_val(&DRIVE_KNOB, DRIVE);
            pos = clamp(pos + accel(EN_ALGO, e, 3, 6), 0, pos_max(&DRIVE_KNOB));
            v = val_of_pos(&DRIVE_KNOB, pos);
            if (v != DRIVE) {
                DRIVE = (uint8_t)v;
                drive_apply(v);
                if (ui.page == PG_FX)
                    knobs_sync();
                dirty();
            }
            z = zone_at(&DRIVE_KNOB, v);
            if (z >= 0) {
                app_say("DRIVE", DRIVE_KNOB.zone[z]);
            } else {
                int_text(v, t);
                app_say("DRIVE", t);
            }
        }
    }
    if ((e = plat_enc(EN_PRESET)) != 0) {
        if (ui.held >= 0) {              /* the step's locks cleared */
            uint32_t k;
            for (k = 0; k < 4u; k++)
                TR.lock[ui.held][k] = NO_LOCK;
            ui.held_edit = 1;
            knobs_sync();
            dirty();
            app_say("LOCKS", "CLEARED");
        } else {
            preset_load(e > 0 ? 1 : -1);
        }
    }
    if (keys != ui.keys || btn != ui.btn)
        ui.redraw = 1;
    ui.keys = keys;
    ui.btn = btn;
}

static void lights(void)
{
    uint32_t lit = 0, mid = 0, dim = 0, i, btn = 0, dimb;
    int32_t s = eng_step();
    static const uint8_t PAGE_BTN[NPAGES] = {B_HOME, B_SEL, B_ENV, B_LFO, B_EDIT, B_FX, B_FX, B_GLO};
    if (ui.perf) {                       /* the pads: held lit, the others glow */
        for (i = 0; i < 16u; i++)
            if (ui.pads >> i & 1u)
                lit |= 1u << WK[i];
            else
                dim |= 1u << WK[i];
    } else {
        for (i = 0; i < 16u; i++) {      /* the steps shown: accents lit, steps half */
            uint32_t st = i + 16u * ui.view, bit = 1u << WK[i];
            if (TR.steps >> st & 1u) {
                if (TR.acc >> st & 1u)
                    lit |= bit;
                else
                    mid |= bit;
            }
        }
        if (s >= 0 && (s >> 4) == ui.view)   /* the step under way: lit, or out if it plays */
            lit ^= 1u << WK[s & 15];
    }
    for (i = 0; i < NMACHINES; i++) {    /* the machines: the picked one lit, a hit flashes, the others glow; PERF:
                                          * playing ones lit, muted ones out */
        uint32_t bit = 1u << BK[i];
        if (ui.muted >> i & 1u)
            continue;
        if (ui.perf || i == set.sel || eng_env((int)i) > 0.3f)
            lit |= bit;
        else
            dim |= bit;
    }
    if (ui.perf)                         /* the live FX keys: held lit, the others glow */
        for (i = 0; i < 5u; i++) {
            uint32_t bit = 1u << BK[NMACHINES + i];
            if (ui.pads >> (P_GATE + i) & 1u)
                lit |= bit;
            else
                dim |= bit;
        }
    if (ui.playing)
        btn |= LED_PLAY_GREEN;
    btn |= 1u << PAGE_BTN[ui.page];
    if (ui.perf)
        btn |= 1u << B_ARP;
    dimb = (1u << B_PLAY) | (1u << B_REC) | (1u << B_SEQ) | (1u << B_SAVE) | (1u << B_ARP) | (1u << B_FX)
           | (1u << B_SEL) | (1u << B_ENV) | (1u << B_LFO) | (1u << B_EDIT) | (1u << B_GLO) | (1u << B_HOME);
    if (set.ms.length == 32u)
        dimb |= (1u << B_OCTDN) | (1u << B_OCTUP);
    plat_lights(btn | (ui.btn & ~(1u << B_PLAY)), lit, dimb, dim, 1);
    plat_lights_mid(0, mid & ~lit);
}

void app_input_only(void)
{
    if (ui.intro < 0)
        input();
}

/* ------------------------------------------------------------------ drawing --- */
static uint16_t dim_of(uint16_t c)       /* a colour at about a third */
{
    uint32_t r = (c >> 11) & 31u, g = (c >> 5) & 63u, b = c & 31u;
    return (uint16_t)(((r * 3u / 8u) << 11) | ((g * 3u / 8u) << 5) | (b * 3u / 8u));
}

static void ctext(int32_t cx, int32_t y, const felucca_font_t *f, const char *s, uint16_t c)
{
    cv_text(cx - text_w(f, s) / 2, y, f, s, c);
}

/* the look: dark panels on black, rounded corners, the machines' colours for what is theirs, white for where we are */
#define C_PANEL RGB(20, 20, 26)          /* a module's, a cell's face */
#define C_EDGE RGB(44, 44, 54)           /* its edge */
#define C_MUTE RGB(60, 60, 68)

/* smooth drawing: the screen is 240 x 240, so edges are drawn with their coverage, each edge pixel a blend of the
 * colour into what is under it (anti-aliased): round corners, rings and lines without steps */
static void aa_px(int32_t x, int32_t y, uint16_t c, float a)
{
    uint32_t i, bg, r, g, b, k;
    y += cv_oy;
    if (a <= 0.004f || (uint32_t)x >= cv_w || y < cv_y0 || y >= cv_y1)
        return;
    i = (uint32_t)y * cv_w + (uint32_t)x;
    if (a >= 0.996f) {
        cv_px[i] = swap16(c);
        return;
    }
    bg = swap16(cv_px[i]);
    k = (uint32_t)(a * 256.0f);
    r = (((bg >> 11) & 31u) * (256u - k) + ((c >> 11) & 31u) * k) >> 8;
    g = (((bg >> 5) & 63u) * (256u - k) + ((c >> 5) & 63u) * k) >> 8;
    b = ((bg & 31u) * (256u - k) + (c & 31u) * k) >> 8;
    cv_px[i] = swap16((uint16_t)(r << 11 | g << 5 | b));
}
static inline float cov(float d) { return d >= 0.5f ? 1.0f : d <= -0.5f ? 0.0f : d + 0.5f; }   /* signed distance -> coverage */

/* a rounded rectangle, its corners of radius r smooth */
static void rrect_r(int32_t x, int32_t y, int32_t w, int32_t h, int32_t r, uint16_t c)
{
    int32_t i, j;
    cv_rect(x + r, y, w - 2 * r, h, c);
    cv_rect(x, y + r, r, h - 2 * r, c);
    cv_rect(x + w - r, y + r, r, h - 2 * r, c);
    for (j = 0; j < r; j++)
        for (i = 0; i < r; i++) {
            float dx = (float)r - ((float)i + 0.5f), dy = (float)r - ((float)j + 0.5f);
            float a = cov((float)r - fm_sqrtf(dx * dx + dy * dy));
            aa_px(x + i, y + j, c, a);
            aa_px(x + w - 1 - i, y + j, c, a);
            aa_px(x + i, y + h - 1 - j, c, a);
            aa_px(x + w - 1 - i, y + h - 1 - j, c, a);
        }
}
static void rrect(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t c) { rrect_r(x, y, w, h, 4, c); }
static void rframe(int32_t x, int32_t y, int32_t w, int32_t h, uint16_t edge, uint16_t face)
{
    rrect_r(x, y, w, h, 4, edge);
    rrect_r(x + 1, y + 1, w - 2, h - 2, 3, face);
}

/* a smooth disc */
static void disc(float cx, float cy, float r, uint16_t c)
{
    int32_t x, y;
    for (y = (int32_t)(cy - r - 1.0f); y <= (int32_t)(cy + r + 1.0f); y++)
        for (x = (int32_t)(cx - r - 1.0f); x <= (int32_t)(cx + r + 1.0f); x++) {
            float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy;
            aa_px(x, y, c, cov(r - fm_sqrtf(dx * dx + dy * dy)));
        }
}

static float atan2_deg(float y, float x)  /* degrees, -180..180 (a polynomial: a tenth of a degree) */
{
    float ax = fm_fabsf(x), ay = fm_fabsf(y), mn = ax < ay ? ax : ay, mx = ax < ay ? ay : ax, a, s, r;
    if (mx < 1e-9f)
        return 0.0f;
    a = mn / mx;
    s = a * a;
    r = ((-0.0464964749f * s + 0.15931422f) * s - 0.327622764f) * s * a + a;
    if (ay > ax)
        r = 1.5707963f - r;
    if (x < 0.0f)
        r = FM_PI - r;
    if (y < 0.0f)
        r = -r;
    return r * (180.0f / FM_PI);
}

/* the battery, on every page: three bars (one: amber, none: red, blinking), a bolt on USB power; none when not read */
static void draw_battery(int32_t x, int32_t y, uint32_t now)
{
#ifdef __EMSCRIPTEN__
    int b = 3;                           /* the browser has no battery: shown full (as the simulator), so it is seen */
#else
    int b = plat_battery();
#endif
    uint16_t c = b >= 2 ? C_WHITE : b == 1 ? RGB(255, 176, 40) : RGB(255, 60, 50);
    int32_t i;
    if (b < 0)
        return;
    cv_rect(x, y, 19, 10, C_GRAY);
    cv_rect(x + 1, y + 1, 17, 8, C_BLACK);
    cv_rect(x + 19, y + 3, 2, 4, C_GRAY);
    if (b == 4) {                        /* USB power: a bolt */
        static const uint8_t BOLT[6][2] = {{9, 2}, {8, 3}, {7, 4}, {8, 5}, {10, 5}, {9, 6}};
        cv_rect(x + 7, y + 4, 6, 1, RGB(90, 220, 255));
        for (i = 0; i < 6; i++)
            cv_rect(x + BOLT[i][0], y + BOLT[i][1], 2, 1, RGB(90, 220, 255));
        return;
    }
    if (b == 0 && (now / 500u) & 1u)     /* empty: it blinks */
        return;
    for (i = 0; i < (b ? b : 1); i++)
        cv_rect(x + 2 + i * 5, y + 2, 4, 6, c);
}

/* the rack: six modules; the picked one lit in its colour, each with a LED that flashes with its hits; muted ones dark
 * and struck through */
static void draw_rack(int32_t y)
{
    uint32_t i;
    for (i = 0; i < NMACHINES; i++) {
        const machine_t *m = &MACHINES[i];
        int32_t x = 2 + (int32_t)i * 39;
        float env = eng_env((int)i);
        int sel = i == set.sel, mute = ui.muted >> i & 1u;
        uint16_t led = mute ? C_MUTE : env > 0.25f ? (sel ? C_WHITE : m->rgb) : sel ? dim_of(C_WHITE) : dim_of(m->rgb);
        if (sel)
            rframe(x, y, 37, 22, m->rgb, m->rgb);
        else
            rframe(x, y, 37, 22, C_EDGE, C_PANEL);
        cv_rect(x + 3, y + 3, 4, 4, led);   /* its LED */
        ctext(x + 19, y + 8, &FONT_XS, m->name, mute ? C_MUTE : sel ? C_BLACK : C_GRAY);
        if (mute)
            cv_rect(x + 4, y + 15, 29, 1, C_MUTE);
    }
}

/* one knob: a ring of 270 degrees with its sweetspots as dots, the value as an arc in the page's colour (a bipolar one
 * from the top), a pointer, its name above and the zone it is on (lit) or near (dim) below; the modulation on a SOUND
 * macro as a white dot on the ring; a p-lock in white */
static void ring_pt(float cx, float cy, float r, float v, float *x, float *y)   /* v 0..127 on the ring */
{
    float a = (135.0f + v * (270.0f / 127.0f)) * (FM_PI / 180.0f);
    *x = cx + r * fm_cosf(a);
    *y = cy + r * fm_sinf(a);
}
static void draw_knob(int k, int32_t x, int32_t y, uint32_t now, uint16_t col)
{
    const macro_t *mc = page_knob(k);
    int32_t v = knob_val(k), w = 56, z = zone_at(mc, v), zn = zone_near(mc, v), px, py;
    float cx = (float)(x + w / 2), cy = (float)(y + 31), tx, ty, vx, vy, dlx, dly, len2;
    int hot = ui.knob_at[k] && now - ui.knob_at[k] < 600u, lock = locking() && TR.lock[ui.held][k] != NO_LOCK;
    int bip = mc->nzones == 5 && mc->centre[2] == 64 && mc->centre[0] == 4;
    float from = bip ? (float)(v < 64 ? v : 64) : 0.0f, to = bip ? (float)(v < 64 ? 64 : v) : (float)v;
    uint16_t arc = lock ? C_WHITE : z >= 0 ? col : dim_of(col) | 0x2104u, hand = lock || hot ? C_WHITE : C_GRAY;
    uint32_t i;
    char t[8];
    ctext((int32_t)cx, y, &FONT_XS, mc->name, lock || hot ? C_WHITE : C_GRAY);
    /* the ring (3 px), the value's arc on it, and the pointer from the middle: one pass over the knob's square */
    ring_pt(cx, cy, 8.5f, (float)v, &tx, &ty);
    dlx = tx - cx;
    dly = ty - cy;
    len2 = dlx * dlx + dly * dly;
    for (py = (int32_t)cy - 16; py <= (int32_t)cy + 16; py++)
        for (px = (int32_t)cx - 16; px <= (int32_t)cx + 16; px++) {
            float dx = (float)px + 0.5f - cx, dy = (float)py + 0.5f - cy, d = fm_sqrtf(dx * dx + dy * dy);
            float ring = cov(14.0f - d) * cov(d - 11.0f), h, u;
            if (ring > 0.0f) {
                u = atan2_deg(dy, dx) - 135.0f;
                while (u < 0.0f)
                    u += 360.0f;
                if (u <= 271.0f) {        /* (the gap at the bottom stays open) */
                    float vv = u * (127.0f / 270.0f);
                    aa_px(px, py, vv >= from - 0.5f && vv <= to + 0.5f ? arc : C_EDGE, ring * cov((271.0f - u) * 0.5f));
                }
            }
            h = (dx * dlx + dy * dly) / len2;     /* the pointer: a line 2 px wide, round at its tip */
            h = h < 0.0f ? 0.0f : h > 1.0f ? 1.0f : h;
            {
                float ex = dx - h * dlx, ey = dy - h * dly;
                aa_px(px, py, hand, cov(1.1f - fm_sqrtf(ex * ex + ey * ey)));
            }
        }
    for (i = 0; i < mc->nzones; i++) {   /* the sweetspots: dots outside the ring, the one it is on white */
        ring_pt(cx, cy, 17.5f, (float)mc->centre[i], &vx, &vy);
        disc(vx, vy, (int)i == z ? 1.6f : 1.1f, (int)i == z ? C_WHITE : C_GRAY);
    }
    disc(cx, cy, 2.2f, hand);
    if (ui.page == PG_SOUND) {           /* the modulation now: a white dot on the ring */
        int8_t md[4];
        eng_mod(set.sel, md);
        if (md[k]) {
            ring_pt(cx, cy, 12.5f, (float)clamp(v + md[k], 0, 127), &vx, &vy);
            disc(vx, vy, 2.0f, C_WHITE);
        }
    }
    if (hot && z < 0) {                  /* turning between zones: the value */
        int_text(bip ? v - 64 : v, t);
        ctext((int32_t)cx, y + 47, &FONT_XS, t, C_HI);
    } else {
        ctext((int32_t)cx, y + 47, &FONT_XS, zone_name(mc, z >= 0 ? z : zn), z >= 0 ? C_WHITE : C_DIM);
    }
}

/* where we are: the eight pages as small pills under the rack, the machine's five, the master's two (FX), PERFORM; the
 * page shown long and lit in its colour, its button's other page brighter than the rest */
static void draw_page_bar(int32_t y)
{
    static const uint8_t GROUP[NPAGES] = {0, 0, 0, 0, 0, 1, 1, 2};
    int32_t x = 6, w;
    uint32_t p;
    for (p = 0; p < NPAGES; p++) {
        int cur = p == ui.page, sib = !cur && p >= PG_FX && p <= PG_FX2 && ui.page >= PG_FX && ui.page <= PG_FX2;
        uint16_t c = cur ? (p < PG_FX ? MC.rgb : C_HI) : sib ? C_GRAY : C_EDGE;
        if (p && GROUP[p] != GROUP[p - 1])
            x += 10;
        w = cur ? 34 : 18;
        cv_rect(x + 1, y, w - 2, 3, c);
        cv_rect(x, y + 1, w, 1, c);
        x += w + 4;
    }
}

/* SAVE SOUND? : the sound changed since its preset, PRESET turned */
static void draw_ask(void)
{
    char t[32] = "AS ";
    uint32_t u;
    if (TR.preset >= NPRESETS) {
        text_cat(t, preset_name(set.sel, TR.preset));
    } else {
        for (u = 0; u < NUSER - 1u; u++)
            if (!users.used[set.sel][u])
                break;
        text_cat(t, preset_name(set.sel, NPRESETS + u));
    }
    rframe(14, 34, 212, 70, MC.rgb, C_PANEL);
    ctext(120, 40, &FONT_XS, MC.name, MC.rgb);
    ctext(120, 52, &FONT_B, "SAVE SOUND?", C_WHITE);
    cv_text(26, 74, &FONT_XS, "SAVE", C_HI);
    cv_text(70, 74, &FONT_XS, t, C_GRAY);
    cv_text(26, 87, &FONT_XS, "PRESET", C_HI);
    cv_text(70, 87, &FONT_XS, "AGAIN: DISCARD", C_GRAY);
}

static void draw_page(uint32_t now)      /* the page's knobs, and a line under them */
{
    uint32_t i;
    char t[32];
    uint16_t col = ui.page >= PG_FX ? C_HI : MC.rgb;
    for (i = 0; i < 4u; i++)
        draw_knob((int)i, 2 + (int32_t)i * 59, 33, now, col);
    cv_rect(4, 94, 232, 1, C_EDGE);
    if (ui.held >= 0) {                  /* a step held: its number, condition, retrigs */
        int32_t r = TR.retrig[ui.held] < 2u ? 1 : TR.retrig[ui.held];
        t[0] = 0;
        text_cat(t, "STEP ");
        int_text(ui.held + 1, t + 5);
        cv_text(4, 97, &FONT_XS, t, C_WHITE);
        cv_text(60, 97, &FONT_XS, COND_NAME[TR.cond[ui.held]], C_HI);
        t[0] = 'x';
        int_text(r, t + 1);
        cv_text(130, 97, &FONT_XS, t, C_HI);
        cv_text(236 - text_w(&FONT_XS, "LOCKS"), 97, &FONT_XS, "LOCKS", ui.page == PG_SOUND ? C_AMB : C_DIM);
        return;
    }
    if (ui.page == PG_SOUND) {
        int32_t x = cv_text(4, 97, &FONT_XS, preset_name(set.sel, TR.preset), C_AMB);
        if (sound_edited(set.sel))
            cv_text(x + 3, 97, &FONT_XS, "*", C_WHITE);
    } else {
        int32_t px = cv_text(4, 97, &FONT_XS, PAGE_NAME[ui.page], C_HI);
        if (ui.page == PG_FX || ui.page == PG_FX2)   /* FX: its two pages */
            cv_text(px + 6, 97, &FONT_XS, ui.page == PG_FX ? "1/2" : "2/2", C_GRAY);
        if (ui.page < PG_FX)
            cv_text(10 + text_w(&FONT_XS, PAGE_NAME[ui.page]), 97, &FONT_XS, MC.name, MC.rgb);
        if (ui.perf) {                   /* the live FX keys, lit while held */
            int32_t x = 64;
            for (i = P_GATE; i < NPADS; i++) {
                int on = ui.pads >> i & 1u;
                int32_t w = text_w(&FONT_XS, PAD_SHORT[i]) + 6;
                rframe(x, 95, w, 14, on ? C_HI : C_EDGE, on ? C_HI : C_PANEL);
                cv_text(x + 3, 97, &FONT_XS, PAD_SHORT[i], on ? C_BLACK : C_GRAY);
                x += w + 3;
            }
            return;
        }
        if (ui.page == PG_GLO && set.ms.has_scene)
            cv_text(100, 97, &FONT_XS, "SCENE B SET", C_AMB);
    }
    if (set.ms.swing) {
        t[0] = 0;
        text_cat(t, "SWING ");
        int_text(set.ms.swing, t + 6);
        text_cat(t, "%");
        cv_text(236 - text_w(&FONT_XS, t), 97, &FONT_XS, t, C_DIM);
    }
}

/* the page of steps shown: dark cells, the machine's colour where it plays (bright: accent), the beats a little apart;
 * the step under way framed white; a lock, a condition, retrigs as marks; the other machines' hits as dots */
static void draw_steps(int32_t s)
{
    uint32_t i, j;
    for (i = 0; i < 16u; i++) {
        int32_t st = (int32_t)i + 16 * ui.view, x = 4 + (int32_t)(i % 8u) * 28 + (int32_t)(i % 8u / 4u) * 6;
        int32_t y = 6 + (int32_t)(i / 8u) * 37, mx = x + 4;
        int on = TR.steps >> st & 1u, acc = on && (TR.acc >> st & 1u);
        uint16_t face = acc ? MC.rgb : on ? dim_of(MC.rgb) | 0x0841u : C_PANEL;
        if (st >= len_steps())
            continue;
        rframe(x, y, 26, 30, st == s || st == ui.held ? C_WHITE : on ? face : C_EDGE, face);
        if (st == s || st == ui.held)
            rrect(x + 1, y + 1, 24, 28, face);
        if (on) {                        /* a lock, a condition, retrigs */
            uint32_t k;
            int lk = 0;
            for (k = 0; k < 4u; k++)
                if (TR.lock[st][k] != NO_LOCK)
                    lk = 1;
            if (lk)
                cv_rect(x + 19, y + 4, 4, 4, C_WHITE);
            if (TR.cond[st])
                cv_rect(x + 4, y + 4, 4, 4, C_BLACK);
            for (k = 1; k < TR.retrig[st]; k++)
                cv_rect(x + 3 + (int32_t)k * 4, y + 13, 2, 4, acc ? C_BLACK : C_WHITE);
        }
        for (j = 0; j < NMACHINES; j++)  /* the others */
            if (j != set.sel && (set.tr[j].steps >> st & 1u)) {
                cv_rect(mx, y + 24, 2, 2, (ui.muted >> j & 1u) ? C_MUTE : MACHINES[j].rgb);
                mx += 3;
            }
    }
}

static void draw_pads(void)              /* PERF mode: the sixteen pads, held ones lit */
{
    uint32_t i;
    float b = eng_build();
    for (i = 0; i < 16u; i++) {
        int32_t x = 4 + (int32_t)(i % 8u) * 28 + (int32_t)(i % 8u / 4u) * 6, y = 6 + (int32_t)(i / 8u) * 37;
        int on = ui.pads >> i & 1u;
        rframe(x, y, 26, 30, on ? C_HI : C_EDGE, on ? C_HI : C_PANEL);
        ctext(x + 13, y + 10, &FONT_XS, PAD_SHORT[i], on ? C_BLACK : C_GRAY);
        if (i == P_BUILD && b > 0.0f)
            cv_rect(x + 3, y + 25, (int32_t)(20.0f * b), 2, on ? C_BLACK : C_HI);
    }
}

static void draw(void)
{
    uint32_t now = plat_ms();
    int32_t s = eng_step(), i;
    char t[24];
    /* header: the name, or a message; the tempo, the transport, the battery (always) */
    cv_begin(240, 30, C_BLACK);
    if (now < ui.msg_until) {
        int32_t x = cv_text(6, 7, &FONT_B, ui.msg[0], C_WHITE);
        if (x < 150)
            cv_text(x + 6, 7, &FONT_B, ui.msg[1], C_HI);
    } else {
        int32_t x = cv_text(6, 7, &FONT_B, "SIX", MACHINES[M_KICK].rgb);
        cv_text(x + 5, 7, &FONT_B, "MACHINES", C_WHITE);
    }
    cv_rect(150, 4, 90, 22, C_BLACK);    /* (the status side stays clear) */
    int_text(ext_follow && ui.ext_bpm ? (int32_t)ui.ext_bpm : (int32_t)set.ms.bpm, t);
    {                                    /* following a clock: EXT, lit */
        const char *u = ext_follow ? "EXT" : "BPM";
        i = cv_text(196 - text_w(&FONT_B, t) - text_w(&FONT_XS, u) - 3, 7, &FONT_B, t, C_WHITE);
        cv_text(i + 3, 11, &FONT_XS, u, ext_follow ? MACHINES[M_HATS].rgb : C_DIM);
    }
    if (ui.playing)                      /* a triangle: playing; a square: stopped */
        for (i = 0; i < 5; i++)
            cv_rect(203 + i, 10 + i, 1, 11 - 2 * i, MACHINES[M_HATS].rgb);
    else
        cv_rect(203, 11, 8, 8, C_DIM);
    draw_battery(216, 10, now);
    cv_rect(0, 29, 240, 1, C_EDGE);
    cv_blit(0, 0);
    /* the rack, the page bar, and the page's knobs (or a sweetspot just reached, big) */
    cv_begin(240, 110, C_BLACK);
    draw_rack(3);
    draw_page_bar(28);
    if (ui.ask_until) {
        draw_ask();
    } else if (now < ui.zone_until && ui.zone_k >= 0) {
        const macro_t *mc = page_knob(ui.zone_k);
        uint16_t col = ui.page >= PG_FX ? C_HI : MC.rgb;
        ctext(120, 40, &FONT_XS, mc->name, C_GRAY);
        ctext(120, 54, &APP_BIG_FONT, zone_name(mc, ui.zone_z), col);
        cv_rect(70, 93, 100, 2, col);
    } else {
        draw_page(now);
    }
    cv_blit(0, 30);
    /* the steps, or the pads; a status line */
    cv_begin(240, 100, C_BLACK);
    if (ui.perf)
        draw_pads();
    else
        draw_steps(s);
    t[0] = 0;
    text_cat(t, "CPU ");
    int_text((int32_t)plat_cpu_pct(), t + 4);
    text_cat(t, "%");
    {
        int32_t x = cv_text(6, 85, &FONT_XS, t, plat_cpu_pct() > 80u ? C_WHITE : C_DIM);
        if (plat_xruns()) {
            char d[16] = "DROPS ";
            int_text((int32_t)plat_xruns(), d + 6);
            x = cv_text(x + 8, 85, &FONT_XS, d, C_WHITE);
        }
        if (set.ms.length == 32u && !ui.perf)
            cv_text(x + 10, 85, &FONT_XS, ui.view ? "17-32" : "1-16", C_AMB);
    }
    cv_text(234 - text_w(&FONT_XS, ui.perf ? "PADS" : MC.name), 85, &FONT_XS, ui.perf ? "PADS" : MC.name,
            ui.perf ? C_HI : MC.rgb);
    cv_blit(0, 140);
}

/* ------------------------------------------------------------- the contract --- */
void app_init(void)
{
    plat_cpu2_set(1);                    /* the second core renders half the machines (if it cannot: all on one) */
    eng_init();
    settings_load();
    users_load();
    eng_bind(set.tr, &set.ms);
    ui.held = -1;
    knobs_sync();
}

/* MIDI in: an external clock to follow (24 a quarter), START, CONTINUE, STOP and the song position, from USB or the TRS
 * jack. Each lands in the block where it came in, by its stamp (fm1.toml midi_stamp), one block late: the
 * ticks keep their spacing to the sample, whenever the poll took them */
/* CC and PROGRAM CHANGE come in with the sound (app_render): kept here, done in app_frame */
#define CQ 32
static volatile uint32_t cq[CQ], cq_w, cq_r;

static void midi_in(uint32_t n)
{
    uint32_t pkt, now = plat_ticks24(), last = 0;
    int port;
    while (plat_midi_in(&pkt, &port)) {
        uint32_t st = (pkt >> 8) & 0xFFu, age = (now - plat_midi_in_t24()) * 441u / 240000u, at, k;
        switch (st) {
        case 0xF8u: k = ENG_X_CLOCK; break;
        case 0xFAu: k = ENG_X_START; break;
        case 0xFBu: k = ENG_X_CONT; break;
        case 0xFCu: k = ENG_X_STOP; break;
        case 0xF2u: k = ENG_X_SPP; break;
        default:
            if (((st & 0xF0u) == 0xB0u || (st & 0xF0u) == 0xC0u) && cq_w - cq_r < CQ)
                cq[cq_w++ % CQ] = pkt;   /* the knobs (CC 20 up), PROGRAM CHANGE: for app_frame */
            continue;
        }
        if ((now - plat_midi_in_t24()) > 24000000u)
            age = n;                     /* (a stale stamp: at the start) */
        at = age >= n ? 0u : n - age;
        if (at >= n)
            at = n - 1u;
        if (at < last)
            at = last;
        last = at;
        eng_ext((int)k, at, ((pkt >> 16) & 0x7Fu) | ((pkt >> 24) & 0x7Fu) << 7);
    }
}

void app_render(int32_t *lr, uint32_t n, uint32_t master_q12)
{
    midi_in(n);
    eng_render(lr, n, (float)master_q12 * (1.0f / 4096.0f) * 8300000.0f);
}

void app_panic(void)
{
    if (ui.playing)
        clock_play(0);
    ui.playing = 0;
    eng_panic();
}

void app_splash(void)                    /* the rack, powered: the name over six modules */
{
    uint32_t i;
    lcd_fill(0, 0, 240, 240, C_BLACK);
    cv_begin(240, 120, C_BLACK);
    ctext(120, 52, &APP_BIG_FONT, "SIX", MACHINES[M_KICK].rgb);
    ctext(120, 84, &APP_BIG_FONT, "MACHINES", C_WHITE);
    cv_blit(0, 20);
    cv_begin(240, 80, C_BLACK);
    for (i = 0; i < NMACHINES; i++) {
        int32_t x = 3 + (int32_t)i * 39;
        cv_rect(x, 6, 37, 26, MACHINES[i].rgb);
        cv_rect(x + 2, 8, 33, 22, C_BLACK);
        ctext(x + 18, 13, &FONT_XS, MACHINES[i].name, C_WHITE);
    }
    ctext(120, 52, &FONT_XS, "by swtdr34mz", RGB(150, 150, 158));
    cv_blit(0, 140);
}

/* the intro: the name, and the six modules switching on one after another, each with its own sound; any key or
 * button ends it */
#define INTRO_STEP 170u
static void draw_intro(int lit)
{
    uint32_t i;
    cv_begin(240, 120, C_BLACK);
    ctext(120, 52, &APP_BIG_FONT, "SIX", MACHINES[M_KICK].rgb);
    ctext(120, 84, &APP_BIG_FONT, "MACHINES", C_WHITE);
    cv_blit(0, 20);
    cv_begin(240, 80, C_BLACK);
    for (i = 0; i < NMACHINES; i++) {
        int32_t x = 3 + (int32_t)i * 39;
        int on = (int)i < lit;
        cv_rect(x, 6, 37, 26, on ? MACHINES[i].rgb : RGB(40, 40, 46));
        cv_rect(x + 2, 8, 33, 22, (int)i == lit - 1 ? dim_of(MACHINES[i].rgb) : C_BLACK);
        ctext(x + 18, 13, &FONT_XS, MACHINES[i].name, on ? C_WHITE : RGB(70, 70, 78));
    }
    ctext(120, 52, &FONT_XS, "by swtdr34mz", RGB(150, 150, 158));
    cv_blit(0, 140);
}

static int intro_frame(uint32_t now)     /* 1 while the intro runs */
{
    int k;
    if (ui.intro < 0)
        return 0;
    if (plat_keys() || plat_buttons()) { /* skipped */
        ui.intro = -1;
        ui.keys = plat_keys();
        ui.btn = plat_buttons();
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = 1;
        return 0;
    }
    k = (int)((now - ui.intro_at) / INTRO_STEP);
    if (k > NMACHINES + 3) {
        ui.intro = -1;
        lcd_fill(0, 0, 240, 240, C_BLACK);
        ui.redraw = 1;
        return 0;
    }
    if (k > ui.intro && k <= NMACHINES) {
        ui.intro = (int8_t)k;
        eng_hit(k - 1, 0.55f);
        draw_intro(k);
    }
    return 1;
}

void app_ui_init(void)
{
    lcd_fill(0, 0, 240, 240, C_BLACK);
    ui.zone_k = -1;
    ui.held = -1;
    ui.step_drawn = -2;
    ui.redraw = 1;
    ui.intro = 0;
    ui.intro_at = plat_ms();
    draw_intro(0);
}

void app_frame(void)
{
    uint32_t now = plat_ms(), i;
    int32_t s;
    uint8_t hit = 0;
    while (cq_r != cq_w) {               /* MIDI CC / PROGRAM CHANGE from the sound's side */
        uint32_t q = cq[cq_r % CQ];
        cq_r++;
        if ((q >> 8 & 0xF0u) == 0xB0u)
            cc_in(q >> 16 & 0x7Fu, q >> 24 & 0x7Fu);
        else
            pc_in(q >> 16 & 0x7Fu);
    }
    if (intro_frame(now)) {
        plat_lights(0, 0, 0, 0, 0);
        return;
    }
    input();
    lights();
    if (ann_on() && ann_where()) {       /* a screen reader that just started listening hears the page */
        char t[64] = "SIX MACHINES. ";
        text_cat(t, MC.name);
        text_cat(t, ". ");
        text_cat(t, ui.page == PG_SOUND ? preset_name(set.sel, TR.preset) : PAGE_NAME[ui.page]);
        ann_say(t, 0, ANN_NOW);
    }
    ann_tick(now);
    s = eng_step();
    clk_bpm24 = (uint32_t)(set.ms.bpm ? set.ms.bpm : 124u) * 24u;   /* the clock follows the tempo */
    {                                    /* following a clock: its transport is ours, its tempo shown */
        uint8_t ext = (uint8_t)eng_ext_on(), pl = (uint8_t)eng_running();
        uint32_t b = (uint32_t)(eng_ext_bpm() + 0.5f);
        if (ext != ext_follow) {
            if (ext && ui.playing)
                clock_play(0);           /* (ours stops: the leader's runs) */
            ext_follow = ext;
            app_say(ext ? "EXT CLOCK" : "INT CLOCK", ext ? "FOLLOWING" : "");
            ui.redraw = 1;
        }
        if (pl != ui.playing) {
            ui.playing = pl;
            dirty_at = now;
            ui.redraw = 1;
        }
        if (b != ui.ext_bpm) {
            ui.ext_bpm = b;
            ui.redraw = 1;
        }
    }
    if (ui.playing && s != ui.kick_step) {   /* a new step: the KICK's hit out as a note */
        ui.kick_step = s;
        kick_out(s);
    } else if (!ui.playing && ui.kick_step != -1) {
        ui.kick_step = -1;
        kick_out(-1);
    }
    for (i = 0; i < NMACHINES; i++)
        if (eng_env((int)i) > 0.25f)
            hit |= (uint8_t)(1u << i);
    if (s != ui.step_drawn || hit != ui.hit_drawn) {
        ui.step_drawn = s;
        ui.hit_drawn = hit;
        ui.redraw = 1;
    }
    if (ui.page == PG_SOUND && (TR.env[0] != 64u || TR.lfo[1] != 64u))
        ui.redraw = 1;                   /* the modulation marks move */
    if (eng_build() > 0.0f)
        ui.redraw = 1;
    if ((ui.msg_until && now >= ui.msg_until) || (ui.zone_until && now >= ui.zone_until)) {
        if (now >= ui.msg_until)
            ui.msg_until = 0;
        if (now >= ui.zone_until)
            ui.zone_until = 0;
        ui.redraw = 1;
    }
    if (now - ui.load_at >= 500u) {
        uint32_t l = plat_cpu_pct() | plat_xruns() << 8 | (uint32_t)(plat_battery() + 1) << 28
                     | (plat_battery() == 0 ? (now / 500u & 1u) << 27 : 0u);   /* (the battery, its blink) */
        ui.load_at = now;
        if (l != ui.load_shown) {
            ui.load_shown = l;
            ui.redraw = 1;
        }
    }
    /* saved only while the sequencer is stopped (a second and a half after the last change): writing the flash stops
     * its reads, and the render, which runs from it, would miss its blocks (dropouts) */
    if (!ui.playing && now - dirty_at > 1500u) {
        if (set_dirty)
            settings_save();
        if (users_dirty) {
            users_dirty = 0;
            plat_store_save(OBJ_USER, &users, sizeof users);
        }
    }
    if (ui.redraw) {
        ui.redraw = 0;
        draw();
    }
}

/* ------------------------------------------------------------- backup ------ */
int app_backup_playing(void) { return ui.playing; }
void app_backup_flush(void)
{
    if (set_dirty)
        settings_save();
    if (users_dirty) {
        users_dirty = 0;
        plat_store_save(OBJ_USER, &users, sizeof users);
    }
}
void app_backup_hold(int on) { (void)on; }
void app_backup_restored(void)
{
    settings_load();
    users_load();
    eng_bind(set.tr, &set.ms);
    knobs_sync();
    ui.redraw = 1;
}

#ifdef PLAT_HOST
int app_expect(const char *what, int *got)
{
    if (!strcmp(what, "steps"))          /* the picked machine's */
        *got = (int)TR.steps;
    else if (!strcmp(what, "acc"))
        *got = (int)TR.acc;
    else if (!strcmp(what, "sel"))
        *got = set.sel;
    else if (!strcmp(what, "page"))
        *got = ui.page;
    else if (!strcmp(what, "perf"))
        *got = ui.perf;
    else if (!strcmp(what, "pads"))
        *got = (int)ui.pads;
    else if (!strcmp(what, "muted"))
        *got = ui.muted;
    else if (!strcmp(what, "bpm"))
        *got = set.ms.bpm;
    else if (!strcmp(what, "ext"))       /* following a clock */
        *got = ext_follow;
    else if (!strcmp(what, "extbpm"))
        *got = (int)ui.ext_bpm;
    else if (!strcmp(what, "step"))      /* the step playing (-1 stopped) */
        *got = (int)eng_step();
    else if (!strcmp(what, "swing"))
        *got = set.ms.swing;
    else if (!strcmp(what, "length"))
        *got = set.ms.length;
    else if (!strcmp(what, "view"))
        *got = ui.view;
    else if (!strcmp(what, "scene"))
        *got = set.ms.has_scene;
    else if (!strcmp(what, "comp"))
        *got = set.ms.fx[0];
    else if (!strcmp(what, "warm"))
        *got = set.ms.fx[1];
    else if (!strcmp(what, "asking"))
        *got = ui.ask_until != 0;
    else if (!strncmp(what, "sat", 3) && what[3] >= '1' && what[3] <= '4')
        *got = TR.sat[what[3] - '1'];
    else if (!strcmp(what, "preset"))
        *got = TR.preset;
    else if (!strcmp(what, "playing"))
        *got = ui.playing;

    else if (!strcmp(what, "step"))
        *got = eng_step();
    else if (!strcmp(what, "hits"))
        *got = (int)eng_hits();
    else if (!strcmp(what, "dirty"))
        *got = set_dirty;
    else if (!strncmp(what, "steps", 5) && what[5] >= '0' && what[5] <= '5')   /* steps0..5: a machine's */
        *got = (int)set.tr[what[5] - '0'].steps;
    else if (what[0] == 'm' && what[1] >= '1' && what[1] <= '4' && !what[2])   /* m1..m4: the picked machine's macros */
        *got = TR.m[what[1] - '1'];
    else if (what[0] == 'k' && what[1] >= '1' && what[1] <= '4' && !what[2])   /* k1..k4: the knobs' values now */
        *got = knob_val(what[1] - '1');
    else if (!strncmp(what, "lock", 4) && what[4] >= '1' && what[4] <= '4')   /* lockK.S: step S's lock on macro K */
        *got = TR.lock[atoi(what + 6) - 1][what[4] - '1'];
    else if (!strncmp(what, "cond", 4))  /* condS, retrigS */
        *got = TR.cond[atoi(what + 4) - 1];
    else if (!strncmp(what, "retrig", 6))
        *got = TR.retrig[atoi(what + 6) - 1];
    else if (!strncmp(what, "zone", 4) && what[4] >= '1' && what[4] <= '4')   /* zone1..4: on a sweetspot (-1 not) */
        *got = zone_at(page_knob(what[4] - '1'), knob_val(what[4] - '1'));
    else
        return 0;
    return 1;
}
#endif
