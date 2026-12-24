/* The link supervisor's policy in shadow (0.9.0, #23 stage 2, #25;
 * modem/sup.c), on scripted measurements: what the pump's receiver would
 * report each 10 ms (sup_tick), and what the policy would have done (its
 * note, sup_t.note, which the API makes a shadow record of). Nothing but
 * the last runs a modem.
 *   - a clean line, at the call's highest rate: nothing, two minutes on;
 *   - the noise: a rate drop first; again within the 30 s judge, a rung up
 *     (a retrain); again, that retrain's hold-off doubled (2 min) and the
 *     retrain held off (the rate drop under it), until the hold-off runs out;
 *     past the judge the same rung; past 5 min the first rung again, the
 *     hold-off back at 1 min; the noise back every 20 s: each retrain fails,
 *     so they come 2, 4, 8, 16 min apart, and the one failing at 16 min gives up;
 *   - unknown causes never start at a rate drop: a collapse with no other
 *     evidence coasts where the pump can, else the same rates again; a step
 *     the same rates; the frames out of step the same rates (no repair rung
 *     yet), a hole coasts;
 *   - trouble shorter than 200 ms: nothing, unless the pump stops data
 *     first (judged at once, as it stood); the host's slip alone with the
 *     rate holding: nothing;
 *   - nothing received: a retrain, and again within 30 s the end (and then
 *     nothing more that episode);
 *   - trouble left alone in data mode: a rung up each 5 s;
 *   - room for a higher rate after a drop: a raise after 10 s; trouble
 *     within 30 s of it doubles its hold-off (2 min); one that held puts it
 *     back at 1 min;
 *   - long under the call's best (30 s, b0118df): a retrain;
 *   - a pump with no rungs (K56flex): nothing; x2 (retrain, give up only):
 *     a step retrains;
 *   - through the API, a V.32bis call whose noise rises 30 dB, and a V.34
 *     and a V.90 call whose noise rises 20 dB: no shadow record, their
 *     rules the supervisor's own (stages 3 to 5), the modem's records and
 *     events as before; and the rules' names, once.
 * Linked with the development archive (modem/sup.h, test/callpair.h). */
#include <stdio.h>
#include <string.h>
#include "v90modem.h"
#include "test.h"
#include "../../modem/sup.h"
#include "callpair.h"

#define RUNGS_V34 (SUP_RUNG_RENEG_SAME | SUP_RUNG_RATE_DOWN | SUP_RUNG_RETRAIN | SUP_RUNG_RATE_UP | SUP_RUNG_GIVE_UP)

typedef struct { long ms; int rule, action, cause, to; } dec_t;

static sup_t s;
static long t;                  /* samples */
static uint8_t seen;
#define MAXD 128
static dec_t d[MAXD];
static int nd;
static int quiet;              /* print no rate drops */

/* the line as the pump would report it */
static struct { int phase, rungs, margin, avg, fit100, rx; unsigned evid; } L;

static const char *const rule_names[] = { "dead", "lost", "slip", "hole", "step", "long", "unknown", "noise", "room" };

static void begin(const char *name, int rungs, int rx)
{
    printf("%s\n", name);
    sup_init(&s);
    t = 0; seen = s.note.seq; nd = 0;
    L.phase = SUP_PH_DATA; L.rungs = rungs; L.margin = 50; L.avg = 300; L.fit100 = rx / 100; L.rx = rx; L.evid = 0;
}

static void tick(void)
{
    sup_meas_t r;
    sup_raw_clear(&r);
    r.phase = (uint8_t)L.phase; r.rungs = (uint8_t)L.rungs; r.evid = (uint16_t)L.evid;
    r.snr_db10 = (int16_t)L.avg; r.avg_db10 = (int16_t)L.avg; r.margin_db10 = (int16_t)L.margin;
    r.fit_bps100 = (int16_t)L.fit100; r.rx_bps = r.tx_bps = L.rx;
    sup_tick(&s, &r, 80, 0, 0, 1);
    t += 80;
    if (s.note.seq != seen) {
        dec_t *x = &d[nd < MAXD ? nd : MAXD - 1];
        seen = s.note.seq;
        x->ms = t / 8; x->rule = s.note.rule; x->action = s.note.action; x->cause = s.note.cause; x->to = s.note.to100 * 100;
        if (!quiet || x->action != SUPA_RATE_DOWN) printf("  %7.2f s: sup_%s, %s (%s), rx %d -> %d\n", x->ms / 1000.0,
               x->rule >= SUPR_SUP_DEAD && x->rule <= SUPR_SUP_ROOM ? rule_names[x->rule - SUPR_SUP_DEAD] : "?",
               v90m_action_name((v90m_action)x->action), v90m_cause_name((v90m_cause)x->cause), L.rx, x->to);
        if (nd < MAXD) nd++;
    }
}
static void run(long ms) { long k = t + ms * 8; while (t < k) tick(); }
/* the line in data mode with the rate failing (margin -1 dB) and evidence e, ms */
static void trouble(long ms, unsigned e) { int m = L.margin; L.margin = -10; L.evid = e; run(ms); L.margin = m; L.evid = 0; }
/* the pump's own action: out of data mode ms (a renegotiation or retrain) */
static void away(int phase, long ms) { L.phase = phase; run(ms); L.phase = SUP_PH_DATA; }

/* decision i was rule, action (and taken at about ms, +-10 ms; -1 any time) */
static void want(int i, int rule, int action, long ms)
{
    CHECK(i < nd);
    if (i >= nd) return;
    CHECK_EQ_I(d[i].rule, rule); CHECK_EQ_I(d[i].action, action);
    if (ms >= 0) CHECK(d[i].ms >= ms - 10 && d[i].ms <= ms + 10);
}
static long hold_s(int c) { return (long)(SUP_HOLD_MIN_S << s.pol.c[c - 1].dbl); }
static long up_hold_s(void) { return (long)(SUP_UP_HOLD_S << s.pol.up_dbl); }

static void clean(void)
{
    begin("a clean line at its highest rate", RUNGS_V34, 28800);
    L.fit100 = 336;
    run(120000);
    CHECK_EQ_I(nd, 0);
}

/* Separate episodes at the edge of the 30 s judgement window. Time
 * spent retraining counts towards the interval, even when the rate
 * comes back unchanged. These are recommendations in shadow mode. */
static void judge_boundary(void)
{
    int seconds;
    for (seconds = 29; seconds <= 31; seconds++) {
        begin("noise: judge boundary", RUNGS_V34, 33600);
        L.fit100 = 312;
        run(5000);
        trouble(1000, 0);
        away(SUP_PH_RETRAIN, 8710);
        run(seconds * 1000L - 9710);
        trouble(1000, 0);
        CHECK_EQ_I(nd, 2);
        want(0, SUPR_SUP_NOISE, SUPA_RATE_DOWN, 5200);
        want(1, SUPR_SUP_NOISE, seconds < 30 ? SUPA_RETRAIN : SUPA_RATE_DOWN,
             5200 + seconds * 1000L);
    }
}

/* the noise: the ladder, the judge, the repeat, the retrain's hold-off */
static void noise(void)
{
    long t0;
    begin("noise: ladder, judge, hold-off, repeat", RUNGS_V34, 26400);
    L.fit100 = 240;
    run(5000);
    t0 = t / 8;
    trouble(1000, 0); away(SUP_PH_RENEG, 1000); run(10000);         /* 1: rate down */
    want(0, SUPR_SUP_NOISE, SUPA_RATE_DOWN, t0 + 200);              /* (200 ms on) */
    CHECK_EQ_I(d[0].cause, V90M_CAUSE_RX_ERRORS); CHECK_EQ_I(d[0].to, 24000);
    trouble(1000, 0); away(SUP_PH_RETRAIN, 8000); run(5000);        /* 2: within 30 s, retrain */
    want(1, SUPR_SUP_NOISE, SUPA_RETRAIN, -1);
    CHECK_EQ_I(hold_s(SUPC_NOISE), 60);
    trouble(1000, 0); away(SUP_PH_RENEG, 1000); run(10000);         /* 3: the retrain did not hold */
    want(2, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);                    /* ... held off: the rung under */
    CHECK_EQ_I(hold_s(SUPC_NOISE), 120);
    printf("  the retrain did not hold: its hold-off %ld s, the rung under it instead\n", hold_s(SUPC_NOISE));
    trouble(1000, 0); away(SUP_PH_RENEG, 1000); run(40000);         /* 4: still held off */
    want(3, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    trouble(1000, 0); away(SUP_PH_RENEG, 1000); run(20000);         /* 5: past the judge: the same rung */
    want(4, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    trouble(1000, 0); away(SUP_PH_RENEG, 1000); run(15000);         /* 6: within, still held off */
    want(5, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    trouble(1000, 0); away(SUP_PH_RENEG, 1000);                     /* 7: ... */
    want(6, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    CHECK(d[6].ms - d[1].ms < 120000 && d[6].ms - d[5].ms < 30000);
    run((d[1].ms + 120000) - t / 8 - 150);                          /* to the hold-off's end */
    trouble(1000, 0); away(SUP_PH_RETRAIN, 8000); run(5000);        /* 8: past it: the retrain */
    want(7, SUPR_SUP_NOISE, SUPA_RETRAIN, -1);
    CHECK(d[7].ms - d[1].ms >= 120000 && d[7].ms - d[6].ms < 30000);
    printf("  the retrain again %.1f s after the last (hold-off 120 s)\n", (d[7].ms - d[1].ms) / 1000.0);
    run(310000);                                                    /* 9: past 5 min: afresh */
    trouble(1000, 0); away(SUP_PH_RENEG, 1000); run(1000);
    want(8, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    CHECK_EQ_I(hold_s(SUPC_NOISE), 60);
    CHECK_EQ_I(nd, 9);
}

/* the noise back every 20 s: each retrain that does not hold doubles the
 * hold-off (from 1 min: 2, 4, 8, 16), and one failing at 16 min gives up */
static void spent(void)
{
    long last = -1, gap[8];
    int i, nrt = 0, up = -1;
    begin("noise every 20 s: the hold-off doubling to 16 min, then give up", RUNGS_V34, 26400);
    quiet = 1;   /* (the rate drops between the retrains: 88 lines) */
    L.fit100 = 240;
    run(5000);
    while (t < 8000L * 2400 && up < 0) {
        trouble(500, 0); away(SUP_PH_RENEG, 500); run(19000);
        for (i = 0; i < nd; i++) if (d[i].action == SUPA_GIVE_UP) up = i;
    }
    for (i = 0; i < nd; i++) {
        if (d[i].action != SUPA_RETRAIN) continue;
        if (last >= 0 && nrt <= 8) gap[nrt - 1] = (d[i].ms - last) / 1000;
        last = d[i].ms; nrt++;
    }
    printf("  %d decisions, %d retrains; between them", nd, nrt);
    for (i = 0; i + 1 < nrt && i < 8; i++) printf(" %ld s", gap[i]);
    printf("; the end at %.1f s\n", up >= 0 ? d[up].ms / 1000.0 : -1.0);
    CHECK_EQ_I(nrt, 5);
    if (nrt == 5) {
        CHECK(gap[0] >= 120 && gap[0] < 140); CHECK(gap[1] >= 240 && gap[1] < 260);
        CHECK(gap[2] >= 480 && gap[2] < 500); CHECK(gap[3] >= 960 && gap[3] < 980);
    }
    CHECK(up == nd - 1 && up >= 0 && d[up].ms - last < 30000);
    CHECK_EQ_I(hold_s(SUPC_NOISE), 960);
    quiet = 0;
}

/* the unknown causes, the frames, a hole; the persistence; the host's slip */
static void unknown(void)
{
    begin("unknown causes: never a rate drop first", RUNGS_V34, 26400);
    run(5000);
    trouble(1000, SUP_EV_COLLAPSE); away(SUP_PH_RENEG, 1000); run(40000);
    want(0, SUPR_SUP_UNKNOWN, SUPA_RENEG_SAME, -1);                 /* (no coast rung: the next) */
    trouble(1000, SUP_EV_STEP); away(SUP_PH_RENEG, 1000); run(40000);
    want(1, SUPR_SUP_STEP, SUPA_RENEG_SAME, -1);
    CHECK_EQ_I(d[1].cause, V90M_CAUSE_RX_ERRORS); CHECK_EQ_I(d[1].to, 0);
    trouble(1000, SUP_EV_FRAMES); away(SUP_PH_RENEG, 1000); run(40000);
    want(2, SUPR_SUP_SLIP, SUPA_RENEG_SAME, -1);
    CHECK_EQ_I(d[2].cause, V90M_CAUSE_RX_FRAMES);
    L.evid = SUP_EV_HOST_SLIP; run(3000); L.evid = 0;               /* the host's slip, the rate holding */
    CHECK_EQ_I(nd, 3);
    trouble(150, 0); run(2000);                                     /* 150 ms: nothing */
    CHECK_EQ_I(nd, 3);
    trouble(50, 0); away(SUP_PH_RENEG, 1000); run(2000);            /* 50 ms, then the pump's own: at once */
    want(3, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    CHECK_EQ_I(nd, 4);

    begin("unknown causes, with a coast rung", RUNGS_V34 | SUP_RUNG_COAST, 26400);
    run(5000);
    trouble(1000, SUP_EV_COLLAPSE); away(SUP_PH_RENEG, 1000); run(10000);
    trouble(1000, SUP_EV_COLLAPSE); away(SUP_PH_RENEG, 1000); run(40000);
    want(0, SUPR_SUP_UNKNOWN, SUPA_COAST, -1);
    want(1, SUPR_SUP_UNKNOWN, SUPA_RENEG_SAME, -1);                 /* (a rung up: no repair rung) */
    trouble(1000, SUP_EV_HOLE); away(SUP_PH_RENEG, 1000); run(40000);
    want(2, SUPR_SUP_HOLE, SUPA_COAST, -1);
    CHECK_EQ_I(nd, 3);
}

/* nothing received: retrain, then the end; trouble left alone */
static void dead(void)
{
    begin("nothing received: retrain, then give up", RUNGS_V34, 26400);
    run(5000);
    trouble(1000, SUP_EV_DEAD); away(SUP_PH_RETRAIN, 8000); run(5000);
    trouble(20000, SUP_EV_DEAD);
    want(0, SUPR_SUP_DEAD, SUPA_RETRAIN, -1);
    want(1, SUPR_SUP_DEAD, SUPA_GIVE_UP, -1);
    CHECK_EQ_I(d[0].cause, V90M_CAUSE_RX_LOST);
    CHECK_EQ_I(nd, 2);                                              /* (nothing more that episode) */

    begin("trouble left alone in data mode: a rung up each 5 s", RUNGS_V34, 26400);
    run(5000);
    trouble(12000, 0);
    want(0, SUPR_SUP_NOISE, SUPA_RATE_DOWN, 5200);
    want(1, SUPR_SUP_NOISE, SUPA_RETRAIN, 10200);
    want(2, SUPR_SUP_NOISE, SUPA_RATE_DOWN, 15200);                 /* (the retrain held off) */
    CHECK_EQ_I(nd, 3);
}

/* a raise: after 10 s of room; its hold-off doubled by trouble after it */
static void room(void)
{
    long up0;
    begin("room for a higher rate: raise, hold-off", RUNGS_V34, 31200);
    run(5000);
    L.rx = 16800; L.fit100 = 288;
    run(11000);
    want(0, SUPR_SUP_ROOM, SUPA_RATE_UP, 15000);                    /* (10 s on) */
    CHECK_EQ_I(d[0].cause, V90M_CAUSE_RATE_UP); CHECK_EQ_I(d[0].to, 28800);
    up0 = d[0].ms;
    run(10000);
    trouble(1000, 0); away(SUP_PH_RENEG, 1000);                     /* within 30 s of it */
    want(1, SUPR_SUP_NOISE, SUPA_RATE_DOWN, -1);
    CHECK_EQ_I(up_hold_s(), 120);
    run(150000);
    want(2, SUPR_SUP_ROOM, SUPA_RATE_UP, up0 + 120000);             /* the hold-off doubled */
    printf("  the next raise %.1f s after the first (hold-off %ld s)\n", (d[2].ms - up0) / 1000.0, up_hold_s());
    run(120000);                                                    /* it held: back to 1 min */
    want(3, SUPR_SUP_ROOM, SUPA_RATE_UP, d[2].ms + 120000);
    CHECK_EQ_I(up_hold_s(), 60);
    run(60000);
    want(4, SUPR_SUP_ROOM, SUPA_RATE_UP, d[3].ms + 60000);
    L.rx = 31200; run(120000);                                      /* at the call's highest: none */
    CHECK_EQ_I(nd, 5);
}

/* the long-run watch: a slow fall to 7 dB under the best, the rate failing */
static void long_run(void)
{
    int i;
    begin("long under the call's best: retrain", RUNGS_V34, 26400);
    L.avg = 380;
    run(25000);                                                     /* (the best from 20 s) */
    for (i = 0; i < 70; i++) { L.avg -= 1; run(100); }              /* 1 dB/s: no step */
    L.margin = -5;
    run(45000);
    CHECK(s.m.best_db10 == 380);
    for (i = 0; i < nd && d[i].rule != SUPR_SUP_LONG; i++) {}
    CHECK(i < nd);
    if (i < nd) {
        CHECK_EQ_I(d[i].action, SUPA_RETRAIN);
        printf("  the long-run retrain %.1f s after the rate began failing\n", (d[i].ms - 32000) / 1000.0);
        CHECK(d[i].ms >= 32000 + 30000 && d[i].ms <= 32000 + 31000);
    }
    CHECK(d[0].rule == SUPR_SUP_NOISE && d[0].action == SUPA_RATE_DOWN);
}

/* through the API, a call between two of ours (test/callpair.h): the
 * noise the answerer hears raised `db` dB in data mode (20, or 30 at
 * V.32bis: 20, as test_decision's, decides nothing there). No pump a call
 * between two of ours reaches is in shadow any more: V.34's, V.90's and
 * V.32bis's rules are the supervisor's own (stage 3, #26; stage 4, #27;
 * stage 5, #28). So: the modem's records, one V90M_EV_DECISION each, none
 * on the clean line before the noise, and no shadow record. (The shadow's
 * records were checked here through a V.32bis call until stage 5; x2's
 * shadow, the one left, is checked above with scripted measurements.) */
static long events;
static void on_ev(void *u, v90m_event ev) { (void)u; if (ev == V90M_EV_DECISION) events++; }
static void api_call(unsigned mods, v90m_conn conn, const char *name, int db, uint32_t opts)
{
    static cpair_t p;
    bearer_cfg bc;
    v90m_cfg c;
    v90m_decision r;
    long k;
    int nsh = 0, npump = 0, nv92 = 0, narm = 0, i;
    printf("through the API: a %s call%s%s, the noise raised %d dB\n", name, opts & V90M_OPT_ECHO_SEARCH ? ", V90M_OPT_ECHO_SEARCH" : "",
           opts & V90M_OPT_NO_ECHO_SEARCH ? ", the echo search off" : "", db);
    bearer_cfg_clear(&bc);
    bc.noise_a = bc.noise_b = 20;
    if (cp_init(&p, mods, mods, conn, &bc)) { CHECK(0); return; }
    v90m_cfg_default(&c);
    c.role = V90M_ROLE_ANSWER; c.modulations = mods;
    c.getbit = cp_get; c.putbit = cp_put; c.user = &p.a; c.on_event = on_ev; c.options = V90M_OPT_DECISION_EVENTS | opts;
    CHECK_EQ_I(v90m_reset(p.a.m, &c), V90M_OK);
    events = 0;
    while (p.t_data < 0 && p.k < 8000L * 40) if (!cp_step(&p)) break;
    CHECK(p.t_data >= 0);
    for (i = 0; i < 2; i++) {
        k = p.k + 8000L * (i ? 15 : 25);
        if (i) p.line.c.noise_a *= db >= 30 ? 30 : 10;         /* (V.32bis: +30 dB, its own noise is low, as test_decision) */
        while (p.k < k && cp_step(&p)) {
            while (v90m_get_decision(p.a.m, &r, sizeof r) > 0) {
                /* (#69) the echo search armed: V.34's one record at its data mode, by
                 * default, the line clean or not (it says the search runs) */
                if (!r.shadow && r.rule == V90M_RULE_ECHO_ARMED) {
                    printf("  record %u at %.2f s: %s, %s\n", (unsigned)r.seq, r.ms / 1000.0, v90m_rule_name(r.rule), v90m_action_name(r.action));
                    CHECK_EQ_I(r.action, V90M_ACT_NONE); narm++; continue;
                }
                if (!r.shadow) {
                    /* (the V.92 stage) the V.92 answerer's: its rules, a margin */
                    if (conn == V90M_CONN_V92) {
                        printf("  record %u: %s, %s, rx %d -> %d, margin %.1f dB\n", (unsigned)r.seq, v90m_rule_name(r.rule),
                               v90m_action_name(r.action), r.rx_bps, r.rx_bps_to, r.margin_db10 == V90M_NA ? 0.0 : r.margin_db10 / 10.0);
                        if (r.rule >= V90M_RULE_V92_OFF && r.rule <= V90M_RULE_V92_FRAMES && r.margin_db10 != V90M_NA) nv92++;
                    }
                    npump++; continue;
                }
                printf("  shadow %u at %.2f s: %s, %s (%s)\n", (unsigned)r.seq, r.ms / 1000.0,
                       v90m_rule_name(r.rule), v90m_action_name(r.action), v90m_cause_name(r.cause));
                nsh++;
            }
        }
        if (!i) { CHECK_EQ_I(nsh + npump, 0); }                     /* the clean line: none */
    }
    printf("  %d shadow records, %d of the modem's, %d echo_armed, %ld events\n", nsh, npump, narm, events);
    CHECK(npump >= 1); CHECK_EQ_I(events, (long)(nsh + npump + narm));
    CHECK_EQ_I(narm, conn == V90M_CONN_V34 && !(opts & V90M_OPT_NO_ECHO_SEARCH) ? 1 : 0);   /* (V.90's upstream: no search) */
    CHECK_EQ_I(nsh, 0);
    if (conn == V90M_CONN_V92) CHECK(nv92 >= 1);
    cp_free(&p);
}

/* the rules' names through the API, once: the supervisor's last, then
 * (stage 3, #26) the echo search's, then (#58) V.32's slip watch's, then
 * (#61) V.90's; (#51) HST's forward ceiling's and level's, the last of them; their
 * cause's name */
static void api_rule_names(void)
{
    printf("rule names through the API\n");
    CHECK(strcmp(v90m_rule_name(V90M_RULE_SUP_STEP), "sup_step") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_SUP_ROOM), "sup_room") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_ECHO_WAIT), "echo_wait") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_ECHO_RENEG), "echo_reneg") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V32_SLIP), "v32_slip") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_NOISY_TRAINING), "noisy_training") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V92_OFF), "v92_off") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V92_MILD), "v92_mild") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V92_FRAMES), "v92_frames") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V90A_SLIP), "v90a_slip") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_HST_CAP), "hst_cap") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_HST_QUIETER), "hst_quieter") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_HST_LOUDER), "hst_louder") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_VFC_LOST), "vfc_lost") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V90D_SLIP), "v90d_slip") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V92D_SLIP), "v92d_slip") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V34_SLIP), "v34_slip") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_ECHO_ARMED), "echo_armed") == 0);
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V92_NO_RATE), "v92_no_rate") == 0);         /* (0.8.12, #88) */
    CHECK(strcmp(v90m_rule_name(V90M_RULE_V92_GARBLED), "v92_garbled") == 0);         /* (#150) */
    CHECK(strcmp(v90m_rule_name(V90M_RULE_PRECODE_CAP), "precode_cap") == 0);         /* (#133) */
    CHECK(strcmp(v90m_rule_name((v90m_rule)(V90M_RULE_PRECODE_CAP + 1)), "?") == 0);
    CHECK(strcmp(v90m_cause_name(V90M_CAUSE_TX_AGAIN), "tx_again") == 0);
}

static void pumps(void)
{
    begin("K56flex: no rungs, nothing", 0, 28000);
    run(5000);
    trouble(10000, SUP_EV_STEP); trouble(10000, SUP_EV_DEAD);
    CHECK_EQ_I(nd, 0);
    begin("x2: retrain and give up only", SUP_RUNG_RETRAIN | SUP_RUNG_GIVE_UP, 28800);
    run(5000);
    trouble(1000, SUP_EV_STEP); away(SUP_PH_RETRAIN, 8000);
    want(0, SUPR_SUP_STEP, SUPA_RETRAIN, -1);
    CHECK_EQ_I(nd, 1);
}

int main(void)
{
    clean();
    noise();
    judge_boundary();
    spent();
    unknown();
    dead();
    room();
    long_run();
    pumps();
    api_call(V90M_MOD_V32BIS, V90M_CONN_V32BIS, "V.32bis", 30, 0);
    api_call(V90M_MOD_V34, V90M_CONN_V34, "V.34", 20, 0);
    api_call(V90M_MOD_V34, V90M_CONN_V34, "V.34", 20, V90M_OPT_NO_ECHO_SEARCH);
    /* (#69) the option that turned it on before: on as by default; with the
     * off switch as well, off (NO wins) */
    api_call(V90M_MOD_V34, V90M_CONN_V34, "V.34", 20, V90M_OPT_ECHO_SEARCH);
    api_call(V90M_MOD_V34, V90M_CONN_V34, "V.34", 20, V90M_OPT_ECHO_SEARCH | V90M_OPT_NO_ECHO_SEARCH);
    api_call(V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V90, "V.90", 20, 0);
    api_call(V90M_MOD_V92 | V90M_MOD_V90 | V90M_MOD_V34, V90M_CONN_V92, "V.92", 20, 0);
    api_rule_names();
    T_REPORT("sup_shadow");
}
