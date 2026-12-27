# Calling

`V90M_ROLE_ORIGINATE`: the calling modem, and for V.90 and V.92 the
analogue (client) side.

**Calling coverage varies.** Simulations use this library’s own answerer.
V.FC has also connected to a USR Courier and D-Modem. Caller output has been
compared, field by field, with what real callers sent in 106 recorded calls
(`test/test_realcheck.c`); that checks the formats of its sequences, not
how a real answerer responds to them.

How it is built is in `DESIGN.md`, sections 4.2c (V.90 / V.92), 4.2d
(V.92's PCM upstream) and 4.2e (Bell).

## Where it starts

The calling role starts when the far end has answered: dialling and call
progress are the program's ([line-interface.md](line-interface.md)). It
listens for the answer tone and tells ANSam (V.8) from ANS (V.25):

- **ANSam** with a V.8 modulation on offer: silent for Te (1 s), then CM
  until two identical JM, then CJ and 75 ms of silence; the JM selects the
  modulation. With `send_ci` set, CI is sent before the answer tone (V.8
  7.1).
- **ANS** (a pre-V.8 answerer): no CM. With V.32bis on offer, V.32bis
  Annex A (the calling automode modem); otherwise the V.22bis answerer's
  unscrambled ones lead to V.22bis and a steady channel 2 mark to V.21.
  With V.23 on offer, 300 ms of its forward mark (1300 Hz; 390 Hz, its
  backward mark, with `V90M_OPT_V23_CALLER_FWD`) leads to V.23; with
  `V90M_OPT_V23_HALF`, whose answerer says nothing until it has something
  to say, the end of ANS does (100 ms after it, when nothing else is on
  offer; else after the 10 s in which the others had their chance, which
  would otherwise end the call, and then no turn of ours before the
  answerer has been heard). Under V.32bis Annex A, AA stops 1.5 s after
  ANS so that a V.21 or V.23 answerer's mark can be heard.
- **Bell**: see below.

It ends the call with `V90M_END_NO_ANSWER_TONE` when no answer tone comes
(10 s), `V90M_END_NO_JM` when ANSam came but no JM answered CM (5 s of CM),
and `V90M_END_NO_COMMON` when the answerer has no modulation in common.

**Run V.42 on a calling modem.** Our CM always names LAPM (V.8's protocol
category), whether or not the program runs a `v90m_ec` endpoint. An
answerer that takes that at its word expects V.42 frames: a V.92 one that
named LAPM too skips V.42's detection phase (V.92 9.3.1) and waits for our
first LAPM frame (v90d, for one, waits 5 s). A calling program should
therefore run the V.42 endpoint ([error-control.md](error-control.md)),
with the detection phase unless `v90m_state.odp_bypass` says otherwise;
its start-stop fallback covers an answerer without V.42.

## The modulations

`v90m_cfg.modulations`; the default is everything but V.92 and Bell, as
when answering. At least one is required (0 gives `V90M_EINVAL`).

| flag | the calling side | retrain | rate renegotiation | cleardown |
|---|---|---|---|---|
| `V90M_MOD_V21` | 300 bit/s, after V.8 or a pre-V.8 answer tone | | | |
| `V90M_MOD_V23` | by default 75 bit/s out, 1200 (or 600, mode 1) in; turned round or half duplex by the options; after V.8 or a pre-V.8 answer tone; see "V.23" below | | | |
| `V90M_MOD_V22` | V.22 1200, V.22bis 2400 bit/s | at 2400 bit/s | | |
| `V90M_MOD_V32BIS` | V.32bis / V.32, 4800 to 14400 bit/s; also Annex A after ANS | either end | the one the answerer asks for | |
| `V90M_MOD_V34` | Phase 2 with its own INFO1c decision, Phases 3 and 4, data | either end | yes | either way |
| `V90M_MOD_V90` | V.90 analogue modem: PCM downstream, V.34 upstream | either end | either end | either way |
| `V90M_MOD_V92` | with `V90M_MOD_V90` only (else `V90M_ENOTSUP`): PCM upstream when the answerer offers it in Phase 2, V.90 otherwise | either end | either end | either way |
| `V90M_MOD_BELL103` | 300 bit/s FSK | | | |
| `V90M_MOD_BELL212A` | V.22 at 1200 bit/s on the Bell answer tone | | | |
| `V90M_MOD_X2` | with `V90M_MOD_V34` (0.8.0): x2's client, PCM downstream 32000 to 56000, V.34 upstream 28800 (31200 with `V90M_OPT_X2_UP31200`) | either end (two a call) | ours, 2 s into data | |
| `V90M_MOD_K56` | with `V90M_MOD_V34` (0.8.0): K56flex's client, V.8bis as the responding station, PCM downstream 32000 to 56000 (60000 with `V90M_OPT_K56_58_60`), V.34 upstream | | | |
| `V90M_MOD_VFC` | Experimental V.FC at 14400 to 28800 bit/s. See [V.FC](#vfc) for tone detection and the V.FC-only probe. | | | |

(From the header and the top-level README's standards table.)

## x2 and K56flex (0.8.0)

Both clients are test peers for this library's own answerer (plan
decision D-C2): they take the server's octets as the codec gives them, on
a digital (4-wire) path, with no echo canceller, equaliser or timing
recovery, and have been run against our answerer only
([limits.md](limits.md), "x2 (calling)", "K56flex (calling)").

- **x2**: our CM is an x2 client's (the V.21 carrier inverted after each
  CM, ten marks before each); a server whose INFO0a has bit 24 gets our
  marker `4d` in place of L1, L2 and INFO1c, anything else goes on as
  V.34 (or V.90). Then the server's script, our Phase 3 and 4, data at
  index 1 (32000), and 2 s later our rate change to the highest index the
  line and `max_up_bps` allow. `v90m_retrain` starts our retrain (spec
  X1); the server's Tone B is answered; the third retrain ends the call. A
  start-up that fails after the marker ends `V90M_END_X2_FAILED`.
- **K56flex**: V.8bis first (the server's CRe or MRe, our CRd, its CL, our
  MS, its ACK(1)), then V.8 with V.34 and no PCM in our CM, V.34's Phase 2
  with INFO1c's K56flex flag; an INFO1a flagged K56flex starts the
  client: the server's training, our upstream, data. A NAK, no V.8bis, or
  an INFO1a without the flag: V.34 as before. A start-up that fails after
  the flagged INFO1a ends `V90M_END_K56_FAILED`. Our own rate
  renegotiation and retrain are not there: a downstream lost (frames
  wrong, or quiet for 250 ms) ends the call (`V90M_END_LOST`).
- With both offered, K56flex by V.8bis first, then x2 by its CM and marker.
- The options with a calling meaning: `V90M_OPT_X2_ALAW` and
  `V90M_OPT_K56_ALAW` (offer the client on an A-law line),
  `V90M_OPT_X2_UP31200` (ask 31200 when the server's record and our
  measure allow), `V90M_OPT_K56_V1` (offer version 1 too in our MS),
  `V90M_OPT_K56_58_60` (ask 58000 / 60000 of our own server). See
  [api.md](api.md).
- `v90m_get_x2` and `v90m_get_k56` fill their fields from our side when
  calling ([api.md](api.md)).

### Live lines (for the finish plan's F16 / F17 runbook)

Our library client against a second library server, both separate
programs on the local nsdiald test rig, status fields only (the privacy
rule: no recording past error control up). Not yet run.

1. Server: `V90M_MOD_V34 | V90M_MOD_X2` (and a run with
   `V90M_OPT_X2_UP31200`). Client: `V90M_ROLE_ORIGINATE`, `V90M_MOD_V34
   | V90M_MOD_X2` (and `V90M_OPT_X2_UP31200`). Expect `V90M_CONN_X2`,
   `rx_bps` 32000 at `CONNECTED`, then the client's rate change about 2 s
   later (`rx_bps` up, `v90m_get_x2.asked_index` on both ends the same),
   `tx_bps` 28800 (31200 with the option on both). Log both ends'
   `v90m_get_x2`, `v90m_get_restarts`, and at the end `v90m_get_data_end`.
2. The same with `v90m_retrain` on the client 30 s into data: one retrain
   each end (`retrains_ours` 1 on the client, `retrains_far` 1 on the
   server), data back within some 10 s.
3. Server: `V90M_MOD_V34 | V90M_MOD_K56` (and a run with
   `V90M_OPT_K56_REAL`). Client: `V90M_MOD_V34 | V90M_MOD_K56`. Expect
   `v90m_get_k56` `agreed 1` on both, `V90M_CONN_K56FLEX`, `rx_bps` on
   the client the rate its MP asked (56000 on a clean path), `tx_bps` the
   upstream the server's MP set.
4. Both ends with `V90M_OPT_K56_58_60`: `rx_bps` 60000 (58000 behind a 3
   dB pad).
5. What a failure looks like: the client's `v90m_get_diag` code in the
   `X2C_ERR_*` (1800s) or `K56C_ERR_*` (1900s) family.

## V.90 and V.92

- **Receive side.** It needs the received samples linear as the line
  delivers them: `v90m_process_linear` or `v90m_process_lin_rx`.
- **Start-up.** V.8 offers PCM; Phase 2 (probing and ranging, the V.34
  answer procedure with V.90's INFO sequences); Phase 3, in which the
  downstream receiver learns the clock and the channel on Sd and TRN1d and
  the digital impairment learning sequence (DIL) is measured: pads, robbed
  bits, the law; Phase 4, in which the constellations it asks for (CP) are
  designed from the DIL and the noise. Data mode in the simulator was
  reached some 10 to 14 s from the start of the call
  (`docs/history/PROGRESS.md`, C5-2 and C6-2).
- **Who answers.** V.90 / V.92 needs a digital modem at the far end: PCM
  is chosen only when the answerer's JM names one. A JM naming only "PCM
  analogue" (another analogue V.90/V.92 modem) gives V.34, or the lowest
  other mode in common.
- **V.92.** With `V90M_MOD_V92` it says V.92 in Phase 2 and selects PCM
  upstream when the digital modem allows it; the upstream is then PCM
  through the precoder and prefilter the digital modem dictates, on the
  network's clock. Otherwise the call is V.90. `v90m_state.modulation` is
  `V90M_CONN_V92` only when the upstream is PCM. The digital modem's CPd
  (the moduli, the precoder and prefilter, the constellations) must be
  whole in Phase 4; in a rate renegotiation a CPd may carry only the parts
  that changed, the others being kept from the CPd before.
- **Retrains**, either end: `v90m_retrain`, or the answerer's Tone B. Ours
  is 70 ms of silence and Tone A, then Phase 2 to data mode again, some 7
  to 11 s, with the receiver and (V.92) the PCM upstream trained afresh.
  `v90m_retrain` also works during a rate renegotiation.
- **Rate renegotiation**: the answerer's is followed; the modem begins one
  of its own when its receiver's error moves far from what the rate was
  chosen for, and a retrain when the line's level moved or the receiver is
  lost. There is no public call to renegotiate.
- **The limit.** `v90m_retrain` gives `V90M_ESTATE` when a retrain is under
  way or three have run without a minute of data mode between them. A
  retrain that fails, or one more due past that limit (the far end's, or
  one the receiver needs), ends the call with `V90M_END_RETRAIN_FAILED`;
  the receiver's is sent as a cleardown first (V.90 9.7 / V.92 9.11).
- **In the start-up** a Phase 3 or 4 that fails is a retrain too, up to the
  same three, within the start-up's 60 s: a gap in what the answerer sends
  there costs some seconds, not the call. A start-up that fails for good
  ends `V90M_END_FAILED`, `v90m_diag.error` saying what failed last, or
  `ORIG_ERR_TIMEOUT` when the 60 s ended it. Retrains of the start-up count
  among the three in a row: data mode begins with those left, and has all
  three again after a minute.
- **No PCM rate that fits**, with V.34 among the modes: one more try in V.90, in
  the start-up as after data, then a retrain whose INFO1a chooses V.34 (V.90
  9.2.2.1.9); `V90M_EV_RATES` tells the new modulation. The choice holds for
  that start-up only: every later retrain of either side (9.5) runs Phase 2 of
  V.90 again, "regardless of the analogue modem's choice of operating mode"
  (9.2.1.1.8, 9.2.2.1.9), and its INFO1a chooses anew. When to ask for such a
  retrain the standard leaves open; ours is this. Once the SNR is 3 dB
  over what V.34's training ended with, and has been for 5 s, a retrain goes
  back to V.90: after 10 s of data at the earliest, then 20, 40, 80 and 160 s.
  A receiver trained in noise may never show the better line: V.34 below 28800
  in a call that has carried V.90 data goes back without that sign, after six
  times those waits. Three returns in a row that bring no minute of V.90 data
  are the last ones: on a line that stays as it is, simulated for an hour,
  three interruptions of 11.8 s each (after 60, 191 and 443 s).
  When V.90 fails there, V.34 comes next without another try; a digital modem
  that sends no Sd in it is not asked for V.90 again in the call, and such a
  retrain stays in V.34, to train on the better line.
- **No rate that fits** the line and no V.34: in the start-up one retrain, then
  `V90M_END_FAILED`. Once connected, in a retrain or a renegotiation: a
  retrain each time, within the limit above, as the line may be bad for some
  seconds only; then `V90M_END_RETRAIN_FAILED`, or `V90M_END_LOST` when it is
  a renegotiation that finds it with no retrain left. `v90m_diag.error` is
  `V90A_ERR_RATE` in all of them; the answerer is told with a cleardown when
  it is found in Phase 4 or a renegotiation.
- **Cleardown** either way (`v90m_cleardown`; `V90M_END_CLEARDOWN_FAR`
  when the answerer clears down).
- **Not done on the calling side:** V.92 quick connect, short Phase 2,
  modem-on-hold.

## Bell 103 and Bell 212A

Not in the defaults. V.8 cannot offer Bell, so Bell is what the caller does
when no V.8 comes about; a V.8 exchange that finds nothing in common does
not fall back to Bell. In this order:

1. ANSam with a V.8 modulation also on offer: V.8, as ever.
2. 2225 Hz (the Bell answer tone, within some 10 Hz) before any 2100 Hz
   tone, or after ANS: Bell 212A if offered, else Bell 103.
3. Only Bell on offer: after ANSam or ANS the modem stays silent and
   listens. 2225 Hz gives Bell 212A (else 103). With 103 alone, 150 ms of a
   carrier in the Bell answer channel (2025..2250 Hz, a V.22 answerer's
   unscrambled ones included, 2100 Hz not) gives Bell 103; with 212A as
   well, 6 s of that carrier without 2225 Hz gives Bell 103.
4. A Bell 212A start that gets no 1200 bit/s answer in 3 s falls back to
   Bell 103, if offered.

Bell 212A is V.22 at 1200 bit/s, with no retrain; Bell 103 is 300 bit/s FSK
(mark 1270 / space 1070 Hz out, 2225 / 2025 Hz in), start-stop and no error
control, as V.21. Neither has a cleardown signal. The 212A handshake
follows V.22 and what this library's answerer accepts; it was not checked
against a Bell 212A specification, and the 3 s and 6 s fallbacks are this
library's choices.

## V.23

Not in the defaults. By default the caller is a videotex terminal: it
receives the 1200 bit/s forward channel (1300 / 2100 Hz) and sends the
75 bit/s backward channel (390 / 450 Hz), `tx_bps` 75, `rx_bps` 1200. After
V.8 (our CM offers V.23; the answerer's JM chooses it when nothing it ranks
above is common) or after a pre-V.8 answer tone (above, "Where it starts")
we stay silent until the answerer's carrier has held mark for 450 ms, then
send our own mark; data mode follows 200 ms later. No answerer carrier
within 20 s ends the call with `V90M_END_FAILED`; in data mode its loss
for 400 ms with `V90M_END_LOST`. There is no retrain, renegotiation or
cleardown signal: hang up by stopping.

`V90M_OPT_V23_CALLER_FWD` turns the call round (we send 1200, receive 75);
`V90M_OPT_V23_HALF` makes it half duplex (V.8's V.23 half duplex), the
forward channel both ways one end at a time, sent with `v90m_v23_rts`; the
calling end takes the line after the clamp's 150 ms of quiet (or
`echo_delay` and 40 ms), the answering end later ([api.md](api.md));
without V.8 the call is CONNECTED once the answerer has been heard (its
first two characters in one carrier). Mode 1 (600 bit/s) is chosen by `max_up_bps` (or
`max_down_bps` when we send the forward channel) at 1..1199; an end in
mode 1 against one in mode 2 connects and gets wrong characters. The
answerer has to be set the same
way: V.23 cannot agree any of it. Details: [api.md](api.md), "V.23".

## HST (0.9.0, #66)

Not in the defaults. `V90M_MOD_HST` with `V90M_MOD_V22`, and an
originator's endpoint with `mnp.enable` linked by `v90m_ec_link_hst`
before the first sample. HST is reached the way a USR Courier calls a
Courier: through the V.42 XID of a V.22bis call at 2400 bit/s (the
recorded calls under `bench-captures`, and the answerer's side of it in
[answering.md](answering.md), "HST"). There is no other way in: our caller
never starts with HST's back channel.

1. A Courier forced to HST (`ATB1`) answers with V.22's unscrambled
   binary 1 (2250 Hz) and no 2100 Hz tone. With HST on offer, 2250 Hz for
   260 ms (`ORIG_USB1_MS` past the tone watch's 60 ms) while V.8 still
   listens for its answer tone starts V.22bis's caller. Bell's 2225 Hz,
   which the watch also hears, is told by the Bell watch first. Without HST
   such a call ends `V90M_END_NO_ANSWER_TONE`, as before.
2. V.22bis at 2400 bit/s, `CONNECTED`; V.42's ODP and ADP; our XID carries
   the USR "HST" set after the compression sets (flags 0x07, our rates
   under `max_down_bps`, 0xF1 6); no set when 9600 is not among them.
3. A response with the set and 9600 in common gets our DM (`01 0F`) in
   place of the SABME: the commit (`DATA_STOPPED`). The compression the
   response agrees is taken as for LAPM and runs over MNP-HST from the
   first LT: a USR Courier answering agrees V.42 bis (P0 3, 2048, 32)
   beside its set and compresses ([REC] 2026-12-09; `v90m_ec_get_status`
   `comp_alg`, `enc_on`, `dec_on`). Our V.22bis bits until
   the DM's closing flag, ones for 113 ms (the Courier caller's [REC]),
   then our carrier off.
4. The answerer's forward channel at 9600 (`HST_XID_OPEN_CODE`); our back
   channel from its training (or 969 ms after our carrier stopped, as the
   Courier caller [REC]); MNP with no LR once our receiver and our back
   channel are in data: `RATES` (`tx_bps` 450 or 300, `rx_bps` 9600),
   `DATA_MOVING`. Not there 5 s after the commit: `V90M_END_HST_FAILED`
   (`ORIG_ERR_HST_LINK`).
5. Then the answerer's pump with the roles of the channels as they are
   (modem/hst_pump.h): reversals, rate changes, the watchdogs
   (`V90M_END_LOST`, `ORIG_ERR_HST_CARRIER`), cleardown
   (`v90m_ec_release`, `v90m_ec_tx_busy` 0, then `v90m_cleardown`).
   The HST options as answering: our HST signals 6 dB under `tx_level`
   unless `V90M_OPT_HST_FULL_LEVEL`; once a reversal gives us the forward
   channel, its 9600 ceiling (unless `V90M_OPT_HST_FWD_FULL`) and
   `V90M_OPT_HST_ADAPT`'s ceiling, level and fall-back, each a decision
   record ([api.md](api.md), "HST's forward ceiling and level").

A response without the set (or with no rate in common) gets our SABME:
LAPM at V.22bis as without HST. Tried against this library's own answerer
(`test/api/test_orig_hst`: the XID, 16 KiB at 9600, reversals, cleardown
both ways, the options, the ceiling lifted, V.42 bis agreed beside the
set) and the 2250 Hz start against a V.22bis answerer with no tone
(`test/test_orig`). Live against a Courier answerer (2026-12-09): the
switch, the forward channel and our back channel all clean; the first
build ran no compression where the Courier had agreed V.42 bis, so PPP
never came up (the recording, replayed through the fixed caller, gives
the Courier host's LCP frames intact).

## V.FC

Not in the defaults, experimental (issue #43). The engine is
`vfc/vfc_call` ([vfc/README.md](../vfc/README.md), "The caller"). It
listens from the first sample, beside V.8. Once it has the onset of a
2100 Hz answer tone, the rest of the caller waits, silent, until it
decides 11,540 samples (1.4425 s) after the onset:

- V.FC's ID under the tone (a PN at 2000 Hz, "ROCK" at 1.40 s): our 800
  Hz starts on exactly that sample (spec 10 row 2; v90d's c12 calls,
  which a Courier answered 5 of 5, sent it there), then the 800-baud
  start-up with our frames C0-C4, the trainings, sequence 2 and data at
  the fastest common rate from 14400 to 28800 bit/s, the same both ways.
  The answerer's six message records are the coefficients of a precoder
  for our signal, zero for none; unreadable, the call ends,
  `VFCC_ERR_RECORDS`.
- Our V.FC signals go under `tx_level` as the answerer's under its
  answer tone (`vfc/README.md`, "Level"): the 800 Hz 1 dB, the
  training and the data 7.1 dB.
- No ID: the call goes on as without the flag from where it stopped:
  V.8 listens on beside the watch, and its CM goes out as early as without
  the flag: ANSam with V.8 on offer ends the watch. Annex A's AA and Bell,
  after a plain tone, come up to 1.44 s later.
  With V.FC alone, the caller probes plain 2100 Hz without phase
  reversals by sending 800 Hz at the same offset. ANSam or phase
  reversals without ID give `V90M_END_NO_COMMON`. A plain tone alone
  cannot establish a connection. The peer must complete V.FC training.

A failed start-up ends `V90M_END_FAILED` with a `VFCC_ERR_*` cause; the
answerer's carrier gone 1 s in data mode, `V90M_END_LOST`. The caller can detect a far-end cleardown. `v90m_get_vfc` logs the frames both ways
([api.md](api.md), "V.FC's frames").

Tried against this library's own answerer (`test/api/test_vfc_api`,
`vfc/test/test_call`: V.8's ANSam and the plain tone) and replayed on the
heard side of five recorded calls of v90d calling a Courier (`make -C vfc
replay`), where what we send matches what v90d sent to 36-40 dB. Local G.711 µ-law calls to D-Modem also verified
26,400 bit/s both ways without the ID. Under ANSam the ID's bits are wrong for some 25 bits (16 ms)
after each reversal; a third reversal later than about 1.36 s after the
onset (V.25 allows 450 +- 25 ms between them; ours are 450) would cost the
ID, and the call would go on as V.8. The Courier's tone in c12 had no
AM (its 15 Hz line 0.5 % of the envelope).

## What the program sees

The same events as answering: `V90M_EV_CONNECTED`, `V90M_EV_RATES`,
`V90M_EV_DATA_STOPPED`, `V90M_EV_DATA_MOVING`, `V90M_EV_ENDED`. End codes:
`V90M_END_FAILED`, `V90M_END_LOST`, `V90M_END_CLEARDOWN_FAR`,
`V90M_END_CLEARDOWN_OURS`, and the calling role's own
`V90M_END_NO_ANSWER_TONE`, `V90M_END_NO_JM`, `V90M_END_NO_COMMON`,
`V90M_END_RETRAIN_FAILED`.

**When the far end hangs up** in data mode, the end code depends on what
the line then brings:

- the answerer clears down first (V.90 9.7, V.92 9.11, V.34 11.7, V.32bis's
  rate signal with no rate): `V90M_END_CLEARDOWN_FAR`;
- silence (V.90 and V.92: the downstream 12 dB under its level for 0.5 s,
  then a retrain of ours (V.90 9.5.2.1) that hears no Tone B for 8 s; V.21, V.22, V.22bis, Bell: no carrier for 0.4 s; V.32bis and V.34: their
  receivers' carrier loss): `V90M_END_LOST`;
- a signal as loud as the modem's that is not one (dial tone, reorder, a
  recorded message, noise), in V.90, V.92 and V.34: the receiver loses
  lock and the modem retrains; nobody answers the retrain, and its Phase 2
  fails within its own limits (30 s at most): `V90M_END_RETRAIN_FAILED`;
  the same when the retrain limit has been used up. V.21, V.22, V.22bis
  and Bell watch only their carrier: what their receive filter does not
  pass is silence to them.

A program that sees `V90M_END_LOST` or `V90M_END_RETRAIN_FAILED` after its
data finished should treat it as the far end gone; only
`V90M_END_CLEARDOWN_FAR` says the far modem meant it.

For V.90 and V.92, `tx_bps` is the upstream and `rx_bps` the downstream.
`v90m_get_stats` gives `snr_db10` (the downstream receiver's), `rtd` (V.32bis,
V.34, V.90, V.92), and the counts of retrains and of rate renegotiations
that stopped the data (V.32bis, V.34, V.90, V.92). `echo_delay` in the stats
and `odp_bypass` in the state are always -1 and 0 when calling.
`v90m_get_diag` (0.6.1) gives, as answering, the cause of the end in the
engines' words (`V8_ERR_NO_TONE`, `P2L_ERR_REV`, `V90A_ERR_SD`, ...), the
furthest phase the call reached (it never goes back) and the modulation
chosen, and `data_reached`, whether data mode was reached. An orderly
cleardown, ours or the far end's, after data mode reads error 0. The
start-up failed if, and only if, the call ended and `data_reached` is 0
(docs/api.md).

## Configuration that matters here

- `max_down_bps` caps what we send (the V.34 upstream, or V.92's PCM
  upstream), `max_up_bps` what we receive (the PCM downstream). V.32bis
  takes the lower of the two both ways.
- `echo_delay`: see [line-interface.md](line-interface.md); V.90 / V.92
  use it as a fixed delay.
- `send_ci`: CI before the answer tone (not sent with K56flex offered:
  its V.8bis comes first).
- `codec_linear_rx` and `max_tx_code` are unused.

## Limits

Everything on this page but V.FC and HST (above) was tried in simulation
and against this library's own answerer only. What a real digital modem sends in a retrain's
Phase 2 is not known: this library's answerer sends no INFO0 there, V.92
9.7 asks for "the full Phase 2", and the caller takes either form, tried
only against its own answerer made to send INFO0d. One V.92 call takes
some 51 to 55 % of an ARM926 at 400 MHz (qemu instruction counts); two
do not fit. More in [limits.md](limits.md).
