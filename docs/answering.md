# Answering

`V90M_ROLE_ANSWER`, the default role: the called modem, and for V.90 and
V.92 the digital (server) side. This is the side that has answered real
modems: a Conexant CX93001, a U.S. Robotics 5686 and a U.S. Robotics 56K of
1998, in calls to the library inside v90d on a Grandstream HT802 (the
table in the top-level README, "Tried on real modems"). Seven of those
calls are kept as test fixtures.

How it is built is in `DESIGN.md`, sections 4.1, 4.2 and 4.2a.

## What it offers

`v90m_cfg.modulations`; the default (`v90m_cfg_default`) is everything but
V.92 and Bell:

| flag | what | default |
|---|---|---|
| `V90M_MOD_V90` | V.90, the digital side: PCM downstream, V.34 upstream | on |
| `V90M_MOD_V92` | V.92 PCM upstream on offer, and from 0.7.4 Quick Connect for a caller that asks for it (below, "V.92 Quick Connect"); only with `V90M_MOD_V90` (alone: `V90M_ENOTSUP`) | off |
| `V90M_MOD_V34` | V.34 | on |
| `V90M_MOD_V32BIS` | V.32bis and V.32 | on |
| `V90M_MOD_V32TERBO` | V.32terbo: V.32bis with 16800 and 19200 bit/s, experimental (tested in simulation, not yet against a real modem); only with `V90M_MOD_V32BIS` (alone: `V90M_ENOTSUP`). Reported as V.32bis, the rate in `tx_bps` / `rx_bps`; a caller without it, or a ceiling of 14400, gives V.32bis as before | off |
| `V90M_MOD_VFC` | V.FC (Rockwell's V.Fast Class) at 14400 to 28800 bit/s, experimental. See [V.FC](#vfc). | off |
| `V90M_MOD_V22` | V.22bis and V.22 | on |
| `V90M_MOD_V21` | V.21 | on |
| `V90M_MOD_V23` | V.23: by default we send the 1200 bit/s forward channel and receive the 75 bit/s backward one (a videotex service); options turn it round or make it half duplex (below, "V.23") | off |
| `V90M_MOD_BELL103` | Bell 103, for a caller without V.8 | off |
| `V90M_MOD_BELL212A` | Bell 212A, with `V90M_MOD_V22`, for a caller without V.8 | off |
| `V90M_MOD_X2` | x2, U.S. Robotics' 56k of 1997, as its server; only with `V90M_MOD_V34` (without: `V90M_ENOTSUP`) | off |
| `V90M_MOD_K56` | K56flex, Rockwell's and Lucent's 56k of 1997, as its server, experimental; only with `V90M_MOD_V34` (without: `V90M_ENOTSUP`) | off |
| `V90M_MOD_HST` | U.S. Robotics HST, answering, with an HST error-control endpoint linked (`v90m_ec_cfg.hst`); experimental | off |

At least one is required (0 gives `V90M_EINVAL`). Bits 16 and up are
options, not modulations: `V90M_OPT_V34_TX_CAP` (off by default) caps our
V.34 transmit at the caller's own INFO1 projection (below, "The V.34
transmit cap"); `V90M_OPT_K56_V2_ONLY` and `V90M_OPT_K56_V1` (off by
default; the second experimental) change what K56flex's V.8bis offers and
accepts (below, "K56flex versions"); `V90M_OPT_NO_QC` (off by default)
answers a V.92 caller's Quick Connect request (QC1a) as 0.7.3 did, with
V.8 (without it Quick Connect is part of `V90M_MOD_V92`). Added in 0.8.0,
all off by default:
- `V90M_OPT_HST_XID`, with `V90M_MOD_HST` and a linked endpoint: HST
  started through the V.42 XID (below, "HST").
- `V90M_OPT_NEG_EVENTS`: report `V90M_EV_NEGOTIATION`
  (`v90m_get_negotiation`); both roles.
- `V90M_OPT_X2_SERVER_RETRAIN`, with `V90M_MOD_X2`: our upstream lost in x2
  data mode starts a retrain of ours instead of ending the call
  `V90M_END_LOST`.
- `V90M_OPT_X2_UP31200`, with `V90M_MOD_X2`: our record lets the client send
  31200 bit/s upstream instead of 28800.
- `V90M_OPT_X2_ALAW`, with `V90M_MOD_X2`, experimental: x2 offered on an
  A-law line too (simulation only; no A-law x2 client is known).
- `V90M_OPT_K56_REAL`, with `V90M_MOD_K56`, experimental: K56flex's
  training with a real server's lengths (measured from Gough Lui's server)
  in place of SM56's.
- `V90M_OPT_K56_V1_NO_TRN1B`, with `V90M_OPT_K56_V1`, experimental: a
  version 1 client gets the training without TRN1B; for a live WebTV test
  only.
- `V90M_OPT_K56_ALAW`, with `V90M_MOD_K56`, experimental: K56flex offered
  on an A-law line too, at 0 dB only.

- `V90M_OPT_V23_HALF` and `V90M_OPT_V23_CALLER_FWD`, with `V90M_MOD_V23`:
  V.23's half-duplex and turned-round ways (below, "V.23"); both roles.

`v90m_cfg.k56_shift` (0..23, default 0; experimental) puts our first K56flex
data symbol that many symbols past the grid of 24 the client counts, for a
live A/B; outside 0..23 is `V90M_EINVAL`.

## The start of a call

200 ms of silence, then ANSam with phase reversals and V.8: the caller's
CM, our JM, its CJ. (With `V90M_MOD_K56` on a mu-law line, V.8bis comes
first: below, "K56flex".) The menu decides:

- **V.90**, when the caller offers PCM (an analogue V.90 modem): Phase 2,
  then Phases 3 and 4, then data. Downstream PCM at 8000 symbols a second;
  upstream V.34 at 3000 or 3200 symbols a second.
- **V.92**, with `V90M_MOD_V92` on: the same Phase 2 says so, and a caller
  that is V.92 too and selects PCM upstream gets V.92 Phases 3 and 4 and
  data, PCM upstream at 24000 to 48000 bit/s. Every other caller goes the
  V.90 or V.34 way. Two V.92 modems that both named LAPM in V.8 skip V.42's
  detection phase (V.92 9.3.1): `v90m_state.odp_bypass` is 1, and the V.42
  endpoint should then start without detection
  ([error-control.md](error-control.md)).
- **V.34**, **V.32bis**, **V.22bis / V.22**, **V.21** or **V.23**, as V.8
  selects.
  For V.34 see also "The V.34 transmit cap" below.
- **HST** (`V90M_MOD_HST` with an HST endpoint linked): a caller that sends
  no V.8 is first listened to for HST's back channel for 650 ms, and for up
  to 2 s while its band holds energy. Other pre-V.8 callers therefore meet
  this wait first; without an HST signal the legacy offers below follow.
- **V.8 with nothing in common** (from 0.9.0), HST offered and an endpoint
  linked, a data call: the call goes on to listen for the caller's back channel
  (an HST-only answerer, whose caller sends CM as a USR Courier does even in
  HST mode). No back channel heard: `V90M_END_NO_COMMON`, as before. Nothing
  else falls back: V.22, V.21 and V.23 have code points in V.8, so a CM
  without them says the caller lacks them.
- **No V.8 at all**: the V.22bis answer sequence after ANSam, V.32bis AA,
  V.21 after 8 s. With V.23 on offer: V.23 at once when it is the only one
  of V.22, V.21 and V.23 offered; otherwise only where the call would end,
  so that V.23 never shortens what the others get: after V.21's 20 s (some
  28 s after the answer tone) when V.21 is offered, after V.22's 30 s when
  it is not. A V.23 terminal is silent until it hears our forward channel,
  and it has to wait that long; a videotex port is best V.23 alone.
- **Bell 103** (`V90M_MOD_BELL103`): a caller without V.8 that sends 1270 Hz
  (the Bell 103 mark) gets 300 bit/s FSK on 2225 / 2025 Hz, start-stop and
  no error control, as V.21.
- **Bell 212A** (`V90M_MOD_BELL212A` with `V90M_MOD_V22`): when the V.22bis
  answer sequence has gone unanswered for 4 s by a caller without V.8, the
  2225 Hz Bell answer tone replaces the unscrambled ones for 4 s; a caller
  that then starts as V.22 does is a Bell 212A call at 1200 bit/s.
- **x2** (`V90M_MOD_X2` with `V90M_MOD_V34`, mu-law only): when the
  caller's CM offers V.34 and no PCM, our JM and INFO0a are an x2
  server's. A U.S. Robotics x2 client then sends its marker after our L1
  and the call goes x2 (below), or V.34 at once, without probing, when its
  marker names a V.34 symbol rate; any other caller still gets V.34, but
  sees an x2 server's JM (carrier inverted after each JM) and INFO0a, not
  the ones it would get without x2. That INFO0a offers 3429 as it does
  without x2 (from 0.8.2), so such a caller may train at 3429 (likewise
  2743 and 2800 when the program has turned them on); the
  Courier's x2 server test reads its bits 23 and 24, and the I-modem's
  own INFO0a has the 3429 bits set too. Not yet tried on a live non-x2
  V.34 call.
- **K56flex** (`V90M_MOD_K56` with `V90M_MOD_V34`, mu-law only): a caller
  that agreed K56flex in V.8bis, gets V.34 selected in V.8 and asks for
  K56flex in its INFO1c goes K56flex (below); every other caller goes as
  without K56flex, only later.

`v90m_state.used_v8` says whether the caller spoke V.8.

### No V.8: `V90M_OPT_NO_V8` (0.9.0)

An option in `v90m_cfg.options` (not in `modulations`), off by default,
for a port that is to answer without V.8: our answer tone is plain ANS
(2100 Hz with the phase reversals, no 15 Hz modulation), the caller's CI,
CM and QC1a are not listened for, no JM is sent, and after the same 5 s of
tone the call goes on as for a caller without V.8 (the entries above: HST's
back channel, V.32bis AA, V.22bis, V.21, Bell 103, V.23, by what the caller
starts). What needs V.8 is not offered: V.34, V.90, V.92 and Quick Connect,
x2 and K56flex (V.8bis). V.FC's 800 Hz is listened for under the plain tone too.
Answering with none of V.21, V.22, V.32bis, Bell 103, V.23, HST or V.FC offered
is `V90M_EINVAL`. A caller that sends CM gets no JM and, with HST
on offer, is listened to for its back channel. Calling: ignored. Tried in
simulation (V.32bis, V.22bis and HST callers, `test_answer_hst` `no_v8`);
not yet against a real modem.

## What the program sees

- `V90M_EV_CONNECTED`: data mode reached; `v90m_state` has the modulation
  (`V90M_CONN_*`) and `tx_bps` / `rx_bps` (our transmit / receive rate;
  for V.90 and V.92 that is downstream / upstream).
- `V90M_EV_DATA_STOPPED` and `V90M_EV_DATA_MOVING` around every retrain and
  rate renegotiation; `v90m_state.retraining` during a retrain (not
  during a rate renegotiation, in any modulation).
- `V90M_EV_RATES` when the rates or the modulation changed.
- `V90M_EV_ENDED` once, with `v90m_state.end`: `V90M_END_FAILED` (no
  connection was made), `V90M_END_LOST` (the connection was lost: any
  loss once connected, a renegotiation included),
  `V90M_END_CLEARDOWN_FAR`, `V90M_END_CLEARDOWN_OURS`,
  `V90M_END_NO_COMMON` (V.8 found no modulation in common with the
  caller), `V90M_END_RETRAIN_FAILED` (V.90, V.92, V.34, x2: a retrain
  failed, or one more was due past the limit, below),
  `V90M_END_X2_FAILED` (x2, below), `V90M_END_K56_FAILED` (K56flex,
  below), `V90M_END_FAX` (the caller sends a fax, V.8 is done and the line
  stays up: only after `v90m_set_fax_answer`, see
  [api.md](api.md#a-caller-that-sends-a-fax)). The code is the same as the
  calling role's for the same event.
  `V90M_END_NO_ANSWER_TONE` and `V90M_END_NO_JM` are the calling role's
  only. A caller whose V.8 sends CM but never CJ after our JM is served
  anyway: JM stops after 5 s (V.8 8.2.3 leaves its length open) and the
  modulation JM selected starts, as when CJ comes; a missed CJ does not
  lose the call.

`v90m_get_diag` (0.6.1) says, also after the end, why the call ended in
the engines' own words (`error`, named by `v90m_err_name`: a start-up that
failed in V.90's Phase 2 because no INFO1a came is `P2D_ERR_INFO1A`; 0
after an orderly cleardown), the furthest phase it reached (`phase`), the
modulation V.8 or the legacy detection chose (`selected`, set as soon as
it is chosen: a call that never finished its training still says V.90)
and whether data mode was reached (`data_reached`). The start-up failed
when the call ended with `data_reached` 0. docs/api.md has the names.

`v90m_get_stats` adds the receiver's signal to error (`snr_db10`, 0.1 dB),
the round-trip delay measured in the handshake (`rtd`, samples: V.34, V.90,
V.92, x2, K56flex; both the engine's figure while connected, and after the
end the last measured while data moved), the echo delay in use (V.90, V.92, x2, K56flex: that of the engine
running now; during a retrain or after the end, that of the modulation of
the call), and the counts of retrains and of rate renegotiations that
stopped the data (V.34, V.90, V.92, x2, K56flex), each counted when data
moves again, when it becomes a retrain, or when the call ends in it; the
stop of a cleardown, ours or the far end's, does not count.

## x2

x2 has no published specification; it is built from the facts in
`docs/history/x2-facts.md`. It is offered only with `V90M_MOD_X2` and
`V90M_MOD_V34`, answering, to a caller whose CM offers V.34 and no PCM, on
a mu-law line. On an A-law line (`alaw` set) it is offered only with
`V90M_OPT_X2_ALAW` (0.8.0, experimental; below). Robbed-bit lines are not
handled.

- **Start-up.** After the client's marker: its training, our sync frames
  and records, then data at the rate the client asks for, at first
  32000 bit/s (rate index 1). `V90M_EV_CONNECTED` with `V90M_CONN_X2`;
  `tx_bps` is the downstream payload (32000 to 56000), `rx_bps` the
  client's V.34 upstream (up to 28800: our record's word 0 `F33C`; up to
  31200 with `V90M_OPT_X2_UP31200`, `F37C`, 0.8.0).
  On an A-law line x2 is offered only with `V90M_OPT_X2_ALAW` (0.8.0,
  spec X4: INFO0a bit 21; Phase 2 in A-law, then every octet the
  mu-law-domain one XOR 0x2A; no real client known).
  `max_down_bps` is advisory for x2: a client that asks for more is served
  (its levels are the only ones it takes) and counted in
  `v90m_x2.cap_ignored`; our record's word 1 names every index, since the
  U.S. Robotics client does not take it as a cap and retrains when served
  one outside it. U.S. Robotics prints a rate one
  step of 1333 above the payload (33333 for 32000); the emulated
  Courier's CONNECT figure did not follow our rate at all (48000 or
  50666; `docs/history/x2-facts.md`, "Harness").
- **Rate changes.** The client asks for a new rate in data mode (a
  Courier about 12 s in, and again later); we answer at the rate and for
  the pad (none, 3 dB, 6 dB) its request names: `V90M_EV_DATA_STOPPED`,
  then `V90M_EV_RATES` and `V90M_EV_DATA_MOVING`, about 0.75 s later;
  `retraining` stays 0 and `v90m_stats.renegotiations` counts it. Its S
  is watched for from our start segment on (its B1, its E a record before
  it): one before our start segment is out is followed the same way, data
  moving only once our answer's start segment is out, none of the host's
  bits going down before (data had not moved: no `V90M_EV_DATA_STOPPED`,
  and it is not counted).
- **No way back to V.34.** Once the marker has come, a start-up or rate
  change that does not complete, or a request we cannot serve, ends the
  call with `V90M_END_X2_FAILED`. `v90m_retrain` gives `V90M_ESTATE`;
  `v90m_cleardown` ends the call at once (`V90M_END_CLEARDOWN_OURS`), also
  in a retrain.
- **Retrains (0.8.0, spec X1).** The client's Tone A (with its 1800 Hz
  guard tone, more than 50 ms) in data mode, in its rate change or
  (from 0.9.8) in a retrain's training is
  answered: 70 ms of silence, Tone B at our Phase 2 level, our reversal 40
  ms after the client's (as heard), 10 ms more, silence, our L1 14 ms after
  its second reversal, and its marker on 2400 Hz (body 0x69; anything else,
  0x4d included, ends the call) within 800 ms of L1's end; then Phases 3
  and 4 as at the start-up (index 1, the start-up's records and levels, a
  new receiver, the pad from its new MP), data again some 8.3 s after its
  Tone A (simulation). A B1 of its rate change more than 1 in 8 wrong
  (from 0.8.16 one cut short on a clean line passes: docs/api.md
  `V90M_STOP_B1`) starts our retrain the same way (Tone B after 70 ms;
  the client answers with Tone A), as V.34's since 0.7.5; with
  `V90M_OPT_X2_SERVER_RETRAIN`
  so does our upstream lost in data mode. Two retrains a call, either
  side's; one more ends it with `V90M_END_RETRAIN_FAILED` (`v90m_data_end`
  "retrains", in the stage it was due), as does an exchange or a Phase 3
  or 4 of it that fails. Each is counted in `v90m_stats.retrains` and
  `v90m_get_restarts` (the client's: far; ours: rx_errors or rx_lost) and
  in `v90m_get_x2`. The client's data bits and ours stop at its Tone A or
  our Tone B and go on after the retrain's start segment; V.42 bridges the
  gap.
- **What has been shown.** The owner's U.S. Robotics 56K FAX EXT (flash
  5.1.4) called the box (v90d with this library, 2026-11-21): x2 at 56000 /
  28800 with PPP, held 3 min 50 s until we hung up, two rate changes up, no
  retrain, the modem's SNR 59.7 dB; its counters 293 blocks sent, 4 resent,
  2 link NAKs, block error rate 0; pings across PPP 90 of 90 (average 148
  ms, worst 590 ms). Not shown on a live call: a client's retrain
  (answered since 0.8.0, above), pads, robbed bits, another x2 modem ([limits.md](limits.md)).
- **CPU.** x2 data mode costs about 1.6 times V.90's (51.13 M ARM
  instructions a second against 31.31 M in 0.9.8; the upstream the client
  dictates): one x2 call per ARM926 box, with V.42bis too; two do not fit
  ([limits.md](limits.md)).

## K56flex

K56flex has no published specification; it is built from the facts in
`docs/history/k56-facts.md`, and it is experimental. K56flex (answering,
experimental, off by default) connects to Motorola's SM56 soft modem run
under emulation, V.42 data both ways at 32000 to 52000 bit/s down and
31200 up, with no pad and with robbed bits; its decoder takes our data at
every rate, pad and robbed-bit pattern; not yet tried on a Rockwell or
Lucent modem. It is offered only with `V90M_MOD_K56` and `V90M_MOD_V34`,
answering, on a mu-law line. On an A-law line (`alaw` set) it is offered
only with `V90M_OPT_K56_ALAW` (0.8.0, experimental), at 0 dB only: a client
whose J24 asks for a 3 or 6 dB pad ends the call
(`V90M_END_K56_FAILED`, `K56D_ERR_LAW`; [limits.md](limits.md)).

- **V.8bis, before V.8.** After answering, at least 400 ms of silence, then
  CRe (1375 + 2002 Hz, then 400 Hz). A caller that answers with CRd within
  1 s gets our CL, whose NS field carries the K56flex block (offering
  versions 1 and 2: below, "K56flex versions"); a caller whose MS carries
  the block and selects version 2 gets ACK(1), and K56flex is agreed (x2,
  if offered too, is then not offered in that call); one that selects
  version 1 gets NAK(3) and is answered as without K56flex. A caller whose
  MS has no K56flex block but asks for V.8 and for ACK(1) gets ACK(1)
  too, from 0.7.4 (below, "V.92 Quick Connect"). V.8 follows in every
  case, from its 200 ms of silence, and decides as without K56flex: a
  caller whose CM offers PCM while V.90 is offered gets V.90, and one that
  gets V.34 goes on to Phase 2.
- **Every caller's answer tone comes later.** ANSam comes 1.790 s later
  than without K56flex for a caller without V.8bis, 3.807 s later for a
  V.8bis caller without K56flex (CRd, no MS), and 3.413 s later for a
  K56flex client (measured in the simulator with 0.7.1's CL; 0.7.2's,
  one bit longer, adds 3 to 4 ms to the last two). From 0.7.4, a V.8bis
  caller whose MS leaves the modulation to V.8 and asks for ACK(1) hears
  it about 3.46 s later (3.464 and 3.470 s in the simulator): our ACK(1)
  follows its MS after 180 ms, where 0.7.3 sent nothing and went on at the
  MS's end. A client declined for
  version 1 (below, "K56flex versions") is on the agreed client's timing,
  3.420 s later with 0.7.2's CL: NAK(3) ends V.8bis where an ACK(1) would (with 0.7.1's CL
  such a client sent no MS and was on the 3.807 s one). A caller that gives up in
  that time is not known; the live calls before v90d offers K56flex check
  it.
- **The point of no return.** In the V.34 Phase 2 of an agreed call, a
  client whose INFO1c asks for K56flex (frequency offset `0x001`), with
  3200 symbols a second chosen for the upstream, gets our INFO1a flagged
  for K56flex. After that there is no way back to V.34: the K56flex
  training follows, then data. Any other agreed call is V.34.
- **Start-up.** Our training down, the client's on the V.34 upstream with
  its J, which reports the pad (none, 3 dB, 6 dB) and the robbed-bit
  symbols; its MP names the rate it wants, ours answers with the rate:
  r = the lowest of the client's, `max_down_bps`'s and 13, 30000 + 2000 r
  bit/s. `V90M_EV_CONNECTED` with `V90M_CONN_K56FLEX`, about 8.3 s after
  our flagged INFO1a in the simulator; `tx_bps` is the downstream payload
  (32000 to 56000, as a Rockwell modem prints it), `rx_bps` the client's
  V.34 upstream (the highest rate its MP allows, capped by `max_up_bps`).
- **A client that ignores our MP.** Our MP asks the client's transmitter
  for 16 states, linear, minimum shaping, and nothing it sends says what
  it will use. A client that sends x2's upstream regardless (64 states,
  non-linear, expanded shaping) fails B1 under what we asked; its points
  since its E are kept (192 symbols), decoded again under x2's
  configuration, 3 every 2 symbol periods until the receiver has caught up
  (about 110 ms; B1 is decided about 36 ms after the retry), the
  equaliser back as it was at its E, and if B1 passes there the call goes
  on under it (a renegotiation starts from the configuration that passed,
  and tries the other if its B1 fails). Otherwise, as before,
  `V90M_END_K56_FAILED`. Its S while catching up: the stored points go on
  into the decoder at the same pace up to where S begins, and the data
  before S goes on but for one mapping frame, as without the catch-up.
  Only the simulated client has done it.
- **Renegotiation.** The client's (its S in data mode) is followed: our
  data stops at a frame's end, our short training, its MP, our MP, then
  data at the new rate: `V90M_EV_DATA_STOPPED`, `V90M_EV_RATES`,
  `V90M_EV_DATA_MOVING` (`retraining` 0; `v90m_stats.renegotiations`
  counts it). An MP with rate 0 ends the call as
  `V90M_END_CLEARDOWN_FAR`. We never start one. Its S is watched for from
  its B1 on: one before our data has begun is followed the same way, our
  R2 after our first data frame (data had not moved: no
  `V90M_EV_DATA_STOPPED`, and it is not counted). Not while its E has come
  before our MP is out (an early E: our MP, MP' and E still to go); an S
  there is decoded as data until our MP has begun.
- **Retrain.** The client's (its tone B in data mode) is followed: V.34's
  retrain Phase 2 with INFO1a flagged again, then the whole training:
  `V90M_EV_DATA_STOPPED` with `retraining` set, then
  `V90M_EV_DATA_MOVING` at the rates it agrees (some 10.5 s later in the
  simulator), and `v90m_stats.retrains` counts it. A tone B in data mode
  or in the client's renegotiation (one it gives up) is a retrain; a
  client that gives up during a training (the first, or a retrain's) and
  retrains again is not followed, and the call ends at that training's
  time limit (`V90M_END_K56_FAILED`). A retrain from its renegotiation
  is counted twice, in `renegotiations` (its S stopped the data) and in
  `retrains`. The third retrain in a row from data mode ends the call
  too; retrains are forgotten after 2 s of data mode. We never start
  one: `v90m_retrain` gives `V90M_ESTATE`.
- **Cleardown and failures.** `v90m_cleardown` ends the call at once
  (`V90M_END_CLEARDOWN_OURS`), with nothing sent: no K56flex cleardown is
  known. A start-up, renegotiation or retrain that does not complete in
  its time ends the call with `V90M_END_K56_FAILED`; an upstream lost in
  data mode, with `V90M_END_LOST`.
- **CPU.** K56flex data mode costs about the same as V.90's (it asks the
  client for V.90's upstream options); with a client that ignores our MP,
  about x2's (52.90 M ARM instructions a second against 31.81 M in 0.9.8; 84 M and
  39 M before 0.6.0's CPU work), and, as measured before that work, up
  to 128 M a second
  for the 110 ms of catching up after its B1, about the box's whole CPU:
  v90d's answers come at most 11.7 ms late, inside its
  20 ms of prefill ([limits.md](limits.md), `docs/history/audit-0.6.md`).

### K56flex versions

From 0.7.2. The version octet of our CL's K56flex block is a mask of the
K56flex protocol versions we offer under the "digital modem" bit: 0x43,
versions 1 and 2 (most likely K56flex 1.0 and 1.1). A client keeps the
highest version both sides share and names it in its MS; one that shares
none drops our CL without a word (no MS, no NAK) and later picks V.34.
Before 0.7.2 the octet was 0x42, version 2 alone, as the one real server
recorded; an early WebTV Plus (Rockwell, K.Flex flash, a pump that reports
version 1 alone) dropped it so, and connected in V.34 at 28800 at best
(`docs/history/k56-facts.md`, "Versions").

- **A client that selects version 2** (or SM56, which echoes our octet
  without choosing, 0x03): ACK(1), exactly the call of 0.7.1.
- **A client that selects version 1** (its MS's version octet, less its
  0x20 flag, is 0x01): NAK(3), V.8bis's "mode not supported" (V.8bis
  9.5), and the call goes on as without K56flex: V.8, then V.90 or V.34 as
  its CM and our offer decide. Our start-up and data mode are version 2's,
  and what version 1 differs in on the line is not known: not one public
  source describes it, and such a client failing in training would end
  past the point where V.34 could still be had. It is expected to be no
  worse off than before 0.7.2, when it got V.34 too: the WebTV Plus
  controller's disassembly (V1.101; the box reports V1.001) takes NAK(3)
  as it takes NAK(1), clears its K56flex state and goes on to V.8, at once
  or after its own timer. No such call has been made yet (simulation
  only).
- **`V90M_OPT_K56_V1` (experimental, off by default):** a version-1
  selection gets ACK(1) and our version-2 start-up runs as it is. Meant for
  a test number, to see where a real version-1 pump stops (INFO1c's
  offset, the client's J, its MP, data: the plan is in the analysis behind
  this section); expect `V90M_END_K56_FAILED` as one outcome. The
  simulated client trains with it, but its pump is version 2's whatever it
  selects.
- **`V90M_OPT_K56_V1_NO_TRN1B` (0.8.0, experimental, with
  `V90M_OPT_K56_V1`):** a version-1 selection gets our training without
  TRN1B: R1, TRN1A, TRN1C, Js. A Lucent server left TRN1B out for a
  client that asked for K56flex by INFO1c alone, and sent it after a
  version-2 MS (`docs/history/k56-facts.md`, spec K6); nothing says what
  a version-1 MS gets. The grid of 24 is then counted from TRN1C's first
  symbol, our choice. For the live WebTV test only; alone it changes
  nothing. `v90m_k56.trn1b` says whether TRN1B went out.
- **`V90M_OPT_K56_V2_ONLY`:** our CL offers version 2 alone (0x42) and
  every selection is acknowledged: 0.7.1's exchange, for a port whose
  clients turn out to mind 0x43 (none is known; Lucent-chip clients are
  the open question), and for replaying calls 0.7.1 answered
  (`tools/v90m-replay -K`).
- **The report:** `v90m_get_k56` ([api.md](api.md), "K56flex's version
  exchange") says per call what we offered, whether the client's MS
  selected K56flex, the version it chose, and whether we declined or
  acknowledged it. A host's log line from it, after V.8bis, is what tells
  how many version-1 clients call.

## V.92 Quick Connect

From 0.7.4. Tried in simulation and live against BinModem on a local
server (30 of 30 QC requests accepted); other V.92 clients (U.S. Robotics
5686, Conexant) are not yet tested live ([limits.md](limits.md)). Quick
Connect is part of `V90M_MOD_V92`: it is offered whenever `V90M_MOD_V90` and `V90M_MOD_V92`
are both on, unless K56flex was agreed in the call or `V90M_OPT_NO_QC` is
set. The one other setting is the ANSpcm level
(`v90m_cfg.qc_level_db10`, 0.9.0, below). A caller that sends no QC1a is answered
exactly as in 0.7.3.

- **What we listen for.** The V.8 receiver we already run during ANSam
  also looks for a QC1a (V.92 8.2.1, Table 2): two equal copies, each at
  least 8 marks, the character 0x55, one information character (WXYZ and
  P, no QC1d bit) and at least 8 marks again. A V.92 modem sends it one
  second after our ANSam begins by the spec (about 1.25 s for BinModem),
  before its CM. The first QC1a heard is the one acted on. A QC1a with WXYZ 1111 (a call
  coming off modem-on-hold) or an octet that is not an analogue modem's
  is ignored, and the CM behind it decides as always. QC1d is not
  answered.
- **What a Quick Connect caller hears from us.** V.8 ends at once, and
  then, in this order:
  1. QCA1d, on V.21 (high channel). It names the level of our ANSpcm
     (LM) and carries our P bit, which mirrors the caller's.
  2. 75 ms of silence.
  3. QTS (768 codewords, then 48 of QTS-bar), in the Ucode its QC1a asked
     for (UQTS). The 6-symbol data frame grid starts at QTS's first
     symbol (V.92 8.3.6), and every Phase 3 of the call, retrains
     included, keeps it.
  4. ANSpcm, while we listen for the caller's TONEq. ANSpcm's level (LM)
     is -15 dBm0 (from 0.9.0), or the nearest of -9.5, -12, -15 and -18
     dBm0 to our nominal Phase 2 transmit power when that is lower (a tie
     goes to the lower), moved down while it is above the maximum our
     INFO0d will advertise, never below -18 dBm0. Before 0.9.0 it was
     the nearest to that power: -12 dBm0. It goes on until TONEq comes
     or the 2 s run out. `v90m_cfg.qc_level_db10` (0.9.0, experimental)
     asks for one of the four instead, under the same maximum; QCA1d
     names it; -120 gives the old level. Why the default moved: one U.S.
     Robotics Courier V.Everything (supervisor 2.2.09, DSP 2.0.34, A-law,
     one line) asked for a two-segment DIL of Ucode 86 in redials
     answered at -12 dBm0, and hung up on it, and never asked for it in
     redials answered at -15 or -18. Why it does either is not known
     ([limits.md](limits.md)).
  5. On TONEq, 75 ms of silence and Phase 2, with INFO0d bit 26 set: the
     short Phase 2 below.
- **TONEq** is 980 Hz held for at least 100 ms (6 blocks of the tone
  detector, then 40 ms more). 980 Hz is also V.21(L)'s mark, which is why
  a shorter run does not count: a caller that missed QCA1d goes on with
  its CM, whose marks run at most about 63 ms.
- **The 2 s fallback** (V.92 9.2.4.3). With no TONEq within 2 s of the end
  of QCA1d, ANSam begins again exactly 16000 samples after it, and V.8
  goes on as for any caller: the caller's CM, our JM. The QC1a is not
  taken a second time. `v90m_get_qc` says `fallback`, and
  `v90m_state.used_v8` reads 0 until the caller's CM: one that sends none
  gets what any caller without V.8 gets (V.22bis, the Bell tone, V.21),
  but never the HST wait, which the QC1a ruled out (from 0.8.0). A TONEq run that
  began before the 2 s are over is followed to its end: it can be taken
  up to about 2.1 s after QCA1d; one that begins in the last 10 to 20 ms
  before the deadline has not yet shown a full detector block and is
  dropped ([limits.md](limits.md)).
- **P bits and V.42.** Our P bit mirrors the caller's, as our JM mirrors
  its CM's LAPM. When both are set V.42's ODP / ADP detection is bypassed
  (V.92 9.2.5): `v90m_state.odp_bypass` is 1 and the V.42 endpoint should
  start without detection ([error-control.md](error-control.md)). After a
  fallback, the V.8 rule of 9.3.1 (V.92 at both ends, LAPM in CM and JM)
  decides, as for any V.92 call.
- **Short Phase 2** (V.92 9.4.1), only in a call that went through
  TONEq; every other call has the full Phase 2. Our INFO0d has bit 26
  set; when the caller's INFO0a has both its bits 26 and 27 set, we
  reverse Tone B (at least 50 ms after it began), the caller's reversal
  gives the round-trip delay, and its INFO1a ends Phase 2: no probing, no
  INFO1d. INFO1a of Table 18 (PCM upstream) goes to V.92 Phases 3 and 4;
  of Table 19 (V.34 upstream, with its carrier in bit 33) to V.90's, at
  3000 or 3200 symbols a second. In the simulator, Phase 2 took 0.33 s
  against 1.96 s for the full one on a short line, and 0.78 s against 3.46
  s with a 2400-sample delay.
- **Recovery.** 2500 ms after our reversal, with no reversal from the
  caller or no INFO1a we can serve (Table 19 naming 3429 symbols a
  second, which we do not receive, or Table 18 when PCM upstream is not on
  offer), the full Phase 2 follows (9.4.1.2.2, 9.4.1.2.3), its INFO0d
  without bit 26. `v90m_get_qc` says `short_p2` 2.
- **One kept PCM-upstream offer.** A caller that starts from parameters
  it stored in an earlier call (a memo) fails the first start-up if the
  line has changed, and the line is then not the likely cause. So the
  call's first start-up after a TONEq that does not reach data mode
  (the caller's PCM upstream sends nothing) keeps PCM upstream on offer
  once: our retrain's INFO1d still says bit 70 = 1. The second failure
  clears it, as 0.7.3's rule does, and the call goes on as V.90. It does
  not apply after a fallback to V.8, nor to a failure in data mode.
- **V.8bis and K56flex.** With `V90M_MOD_K56` on a mu-law line V.8bis
  comes before ANSam, and Quick Connect after it. A caller that ignores
  our CRe hears ANSam exactly when a caller without a QC1a does, then Quick
  Connect. A caller that agreed K56flex is never offered Quick Connect,
  and a QC1a it sends is heard and ignored. A caller whose MS has no
  K56flex block and leaves the modulation to V.8 (data, V.8 follows) is
  answered with ACK(1) when it asks for it (V.8bis 9.7, 9.9.1: transmit
  ACK(1), 180 ms after its MS), then V.8 and Quick Connect as usual; with
  0.7.3 it got silence. An MS that asks for no ACK(1) gets none. Any
  other MS (a different modulation, another NS block, a voice or T.120
  request) is answered as before. Our CL is unchanged.
  `v90m_qc.v8bis_ack` records it.
- **The report.** `v90m_get_qc` ([api.md](api.md), "Quick Connect"): what
  was heard, the level we named, the TONEq time, the fallback, the short
  Phase 2. `v90m-replay` prints a `qc:` line when a QC1a was heard and the
  run could take it (`-9`, no `-Q`).
- **Tools.** `make qc-scan RECS=<dir>` lists the QC1a in recordings,
  `make v8bis-scan RECS=<dir>` the V.8bis messages ([testing.md](testing.md)).
  A recording of a real V.92 caller that sends a QC1a replays otherwise
  from 0.7.4: with `-9` the replay now enters Quick Connect and the
  recording, which was answered with V.8, does not follow it (about 2.2 s
  later it falls back). `v90m-replay -Q` takes the call as 0.7.3 answered
  it.
- **QC2a after our CRe** (V.92 9.2.4.2, 0.8.0). When K56flex is offered our
  V.8bis comes first, and a caller may answer our CRe with QC2a (a V.8bis
  frame on V.21(H), Table 3) instead of CRd. We listen for it from CRe's
  first sample to a CRd, stop CRe at once, and send QCA2d (Table 14, on
  V.21(L)), then the short Phase 1 as after QCA1d; with no TONEq in 2 s,
  ANSam and on by 9.2.4.1, where a QC1a and CM still get Quick Connect
  (9.2.4.3). `v90m_get_qc` tells it as a QC1a of the same
  UQTS and P. With Quick Connect off the QC2a is heard and V.8 follows.
  Tested against the simulated caller only: no recorded call holds a V.8bis
  frame, and no known client sends QC2a.
- **Not done.** QC1d, modem-on-hold (UQTS 1111 is ignored and the CM decides), the
  calling side (we never send a QC1a; `v90m_get_qc` is 0 when calling),
  Quick Connect in our V.8bis CL.

## Retrains, rate renegotiation, cleardown

- **Retrains** in V.92, V.90, V.34 and V.32bis, begun by either end.
  `v90m_retrain` asks for one in data mode of those (`V90M_ESTATE`
  otherwise, or while one is under way). In V.90 the far end's Tone A is
  listened for through Phase 4 and data mode, with its 1800 Hz guard tone
  as V.34 10.1.2.1 sends it (1 dB above Tone A; from 0.7.5), and in Phase 3
  during the DIL (from 0.8.1) and from its start on, the caller's MD left
  out (from 0.9.8). Phase 3's own limits (no S, no Ja, no S after Jd, a DIL
  never ended) are retrains of ours from 0.9.8 (9.3.1, 9.3.1.5), where they
  ended the call before, also when the caller chose V.34 after V.90's Phase
  2; a caller that has hung up unnoticed there holds the line some 10 s
  longer, until the retrain's Phase 2 fails (`P2D_ERR_`). Our own retrain
  is 70 ms of silence and Phase 2 again from Tone B. Ours also comes when
  V.90 has not reached B1 15 s plus five round trips after INFO1a
  (9.4.1; from 0.7.5, and from 0.8.0 before Ri too, where 0.7.4 counted 15 s in each state and then
  failed), when the start-up's B1 cannot be decoded (from 0.9.0; 0.8.2 ended
  the call), and when a renegotiation's B1 cannot be decoded (0.7.4 ended the
  call there, as lost). `v90m_get_data_end` says which check ended a V.34 or
  V.90 call after data mode, and where (`docs/api.md`). Too many retrains
  in a row let a call go with `V90M_END_RETRAIN_FAILED` (`DESIGN.md`,
  4.2): in V.90, V.92, and V.34 after a V.90 Phase 2, the fourth due when
  three began without a minute of data mode between them (one is
  forgotten per minute of data mode; V.34's data leaves one at most), as on
  the calling side; in a call that began in V.34 the
  fifth in a row without data mode between. `v90m_retrain` is refused
  (`V90M_ESTATE`) where its retrain would be that one, and the call is
  kept, as on the calling side (from 0.8.0; 0.7.5 took it and ended the
  call). A retrain that does not get back to data mode ends the call the
  same way.
- **Rate renegotiation** in V.32bis, V.34, V.90 and V.92 (the standards
  table of the top-level README); `v90m_stats.renegotiations` counts those
  of V.34, V.90 and V.92 (V.32bis's are not seen apart from its retrains),
  and those of x2 and K56flex. In V.90 and V.92 the caller's (its S) is followed;
  the upstream rate is ours to set, and when the receiver's error stays
  above what the rate needs for a second the modem renegotiates with a
  lower ceiling; when nothing lower is left, or nothing is received, it
  retrains.
- **V.92 after a retrain.** A retrain runs V.92's Phase 2 again and the
  caller selects again: PCM upstream stays on offer after any retrain of a
  call that reached V.92 data mode, whoever began it. It is withdrawn (the
  call goes on as V.90 to its end) at once when a call without V.92 data so
  far fails its V.92 start-up (but see B1u below), when a start-up's design
  finds no rate, or when the upstream did not hold even the lowest PCM rate.
  A call that has had V.92 data gets one more try first: a start-up that
  fails before data, the caller's own retrain in it included, or a rate
  renegotiation that fails, keeps PCM upstream on offer in the next retrain;
  a second such failure withdraws it. A minute of V.92 data in one stretch
  gives the try back. It is not given when it would take the last of the 3
  retrains in a row that V.90 then needs, nor for a renegotiation the modem
  began itself because the upstream had gone bad (a slip in the caller's
  path): that one failing too withdraws PCM upstream at once. A start-up that
  fails because its B1u, on the design's points, has some wrong bits (more
  than 8, at most one in eight) also keeps PCM upstream on offer, once in a
  call, V.92 data so far or not: the retrain's upstream takes a rate at least
  one step (1333 bit/s) lower. V.92 allows this: 9.6.1.2 lets the digital
  modem "initiate a retrain at any time during Phase 4", 9.7.1.1 takes that
  retrain through "the full Phase 2 start-up procedure", and after 9.3 "any
  subsequent retrains shall use Phase 2 of ITU-T V.92", whose INFO1d says
  anew whether PCM upstream is supported (Table 17, bit 70: "Set to 0
  indicates that the channel does not support PCM upstream").
- **B1u gate.** A start-up's B1u whose symbols sit on none of the
  constellation's scales (under 100 of its first 144 within a quarter
  spacing of their point: `V92D_B1U_MIN`, v92/v92_p34d.h) fails the V.92
  engine 18 ms into B1u, before data mode, with `V92D_ERR_B1_FIT`. Such a
  PCM upstream is off the network's sampling instants (an unlocked clock,
  a rate converter on the way) and would carry nothing, and recovering
  from it in data mode has lost the call (ticket 196). The retrain offers
  no PCM upstream, and the call goes on as V.90. The recorded callers
  that connect in V.92 measure 113 to 144. With linear receive the engine
  first takes a constant offset and a time error of up to 0.01 of a sample
  out of B1u, keeps both corrected in data mode, and counts the symbols read
  as the one sent.
  A build with
  `-DV92D_B1U_REJECT=1` (the bench's switch, never a release) fails every
  start-up's B1u there.
- **Cleardown** in V.90 (9.7), V.92 (9.11) and V.34 (11.7), either way:
  `v90m_cleardown` returns `V90M_OK` when it has begun, and
  `V90M_EV_ENDED` follows within a fraction of a second. In V.92 the
  cleardown is a rate sequence (CPd) with data rate 0 (drn = 0); a caller
  that does not acknowledge it is given up to 3.5 s.
  `V90M_ESTATE` means there is nothing to send (V.21, V.22, V.22bis,
  V.32bis, Bell, or not in data mode): just stop calling
  `v90m_process_*`.
- **Carrier.** V.92 has no carrier detector of its own in data mode; a
  carrier watch ends the call when the caller is gone.
- **When the caller hangs up** in V.90 or V.92 data mode, the line brings
  silence, or noise or a tone (a reorder tone, a trunk's noise). Silence:
  our receiver's signal watch (V.92: the carrier watch) ends the call in
  2.5 s (`V90M_END_LOST`; half a second until 0.9.9). Noise or a tone as loud as the caller
  was:
  - V.90: the receiver's error starts a renegotiation of ours within
    about a second; no S answers its Rd, and when V.90 9.6.1's time for it
    runs out (6 s) we retrain, once (cause `rx_lost`). Nobody answers its
    Phase 2 either, and the call ends `V90M_END_LOST` (`v90m_data_end`:
    `signal` in `reneg_mp`, where the Rd went unanswered; `v90m_diag`
    names the Phase 2 failure), about 17.2 s after the caller went
    (simulation: noise of RMS 1000, a reorder tone). The bound is 0.7.7's
    7.1 s plus the retrain's 70 ms of silence and Phase 2's whole limit
    (20 s): 28 s. If the line falls silent first, the signal watch ends
    the call at once, with no retrain (noise for 5 s, then silence: 5.5 s).
  - V.92: what the decoder decides no longer sits on the constellation's
    points (the decisions' watch, [limits.md](limits.md)); that starts a
    rate drop, a renegotiation of ours; no Ru answers its Rd, and when its
    time runs out (8 s) we retrain once, as V.90; its Phase 2 fails and
    the call ends `V90M_END_LOST`, about 18.4 s after the caller went
    (18.7 s with a reorder tone; simulation).

  9.6.1 (V.92 9.8) asks for a retrain there, and 0.8.0 does it once a
  call: noise may have hidden our Rd from a caller that is still there
  (`test_v34align`'s 3 s of noise: the caller comes back through that
  retrain), and that retrain's Phase 2 tells it from a caller that has
  gone. Between the 0.7.7 merge and 0.8.0's line E such a call was ended
  at the time limit. A second Rd unanswered in the same call, or silence
  when the time runs out, ends it at once (`V90M_END_LOST`). The retrain is
  never followed by a failed-retrain end (`V90M_END_RETRAIN_FAILED`) when
  its Phase 2 hears nobody: the call was lost. A caller that answers and
  then stalls is retrained, as the text says. An upstream with no lower rate to drop to (V.90 at 4800
  bit/s, V.92 under 28000) retrains at once, and that retrain's Phase 2
  ends the call (`V90M_END_RETRAIN_FAILED`). Before 0.8.0 such a call
  stayed up.

## Configuration that matters here

- `codec_linear_rx` and `max_tx_code` are answering only
  ([line-interface.md](line-interface.md)).
- `max_up_bps` caps what we receive: the V.34 upstream, or V.92's PCM
  upstream (up to 48000; 33600 holds it at 33333). `max_down_bps` caps the
  PCM downstream.
- `echo_delay` -1 measures the driver's delay in every start-up.

## HST

With `V90M_MOD_HST` and an HST error-control endpoint linked, the answerer
can hold either channel: 7200 to 16800 bit/s forward, and the 450 or
300 bit/s back channel. Channel reversals, rate changes by marks or
training, retrains and the bounded loss watchdogs are implemented. MNP
carries the data, including USR's link-request parameters and attention
frames; see [error-control.md](error-control.md), [api.md](api.md)'s HST
configuration and [limits.md](limits.md), "HST (answering)" for the
watchdogs, evidence and remaining limits. It is experimental: tested in
simulation, against the library's own HST peer and in bench calls from a
USR Courier V.Everything, which found several of the faults `CHANGELOG.md`
lists under HST.

**HST through the V.42 XID** (`V90M_OPT_HST_XID`, from 0.8.0, off by
default) is the start-up a real Courier uses calling a Courier: V.8 with
a CM offering V.22/V.22bis only, V.22bis at 2400, V.42's detection, then
an LAPM XID exchange whose user data subfield carries a USR "HST"
parameter set. With the option (and `V90M_MOD_HST`, an endpoint linked)
our XID response carries our set when the caller's has HST in its flags
and 9600 among the rates both offer; the caller's DM then switches the
call to HST: our V.22bis carrier off, 935 ms of silence, our forward
channel blind with the Courier's short training at 9600, the caller's
back channel on the agreed lane, MNP-HST with no LR. It sits beside the
no-V.8 path above: a caller with neither CM nor AA still meets the HST
wait, and if V.22bis follows it, the XID path is open to it too.

The events of such a call: `V90M_EV_CONNECTED` (V.22bis, 2400 / 2400)
and its `DATA_MOVING`; at the switch `DATA_STOPPED` (`connected` stays
1, the modulation still V.22bis, `retraining` 1); once our training is
out and the back channel locked, `RATES` (HST, 9600 / 450 or 300) and
`DATA_MOVING`. There is no second `CONNECTED`, and the switch counts no
retrain. A caller whose XID has no set, or that answers ours with SABME
(LAPM then, with no compression), or a DM later than 3 s, stays a
V.22bis call. No back channel 3 s after our first AB ends the call with
`V90M_END_HST_FAILED` (there is no V.22bis to go back to).
`v90m_ec_get_hst_info` tells how the call was agreed.

## V.23

**In practice.** V.23 for a caller without V.8 (a Minitel, a Prestel
terminal) is practical only on a port where V.23 is the only legacy
modulation offered (`V90M_MOD_V22` and `V90M_MOD_V21` off): with them on,
V.23 comes only after their waits, 28 to 30 s after the answer tone, and a
terminal will rarely wait that long. On Netstalgia's lines (SIP and ATAs,
round trips of 60 ms and more), V.23 half duplex should have `echo_delay`
set to the line's round trip in samples: the clamp and the answering end's
deferral then cover it, where without it two ends that ask at once
collide from a one-way delay of about 50 ms.

With `V90M_MOD_V23` (off by default) the answerer is a V.23 service. By
default it sends the 1200 bit/s forward channel (1300 / 2100 Hz) and
receives the 75 bit/s backward channel (390 / 450 Hz), as videotex did:
`tx_bps` 1200, `rx_bps` 75. Our forward carrier comes up at mark as soon as
V.23 is chosen: after V.8's JM and the caller's CJ when its CM offers V.23
(and nothing V.8 ranks above it), or after the answer tone for a caller
without V.8 as "The start of a call" says. The caller's backward carrier
at mark for 200 ms starts data mode; none within 30 s ends the call with
`V90M_END_FAILED`, and in data mode its loss for 400 ms with
`V90M_END_LOST`. The answer tone is ANSam (V.8's), not plain ANS: a
terminal that waits for the forward carrier, as a Minitel does, is not
troubled by it, but no real terminal has tried it.

`V90M_OPT_V23_CALLER_FWD` turns the call round (we send 75 bit/s, receive
1200); `V90M_OPT_V23_HALF` makes it half duplex: the forward channel both
ways, one end at a time, offered in V.8 as V.23 half duplex. The
answering end defers at a turn (by the round trip, if `echo_delay` gives
it, and 50 ms). Without V.8 half duplex is not CONNECTED until the caller
has been heard (two characters in one carrier), and as a fallback after V.21's or
V.22's wait it starts no turn before that.
Mode 1 (600 bit/s, 1300 / 1700 Hz) is chosen by `max_down_bps` (or
`max_up_bps` when the forward channel is received) at 1..1199. V.23 has no
way to agree any of these with the caller: they must match its own. The
details and `v90m_v23_rts` / `v90m_v23_turn`: [api.md](api.md), "V.23".

## V.FC

With `V90M_MOD_VFC` (off by default, experimental, issue #43) the answer
tone carries V.FC's ID (a PN with "ROCK" frames, 800 baud on 2000 Hz,
11 dB under the tone) from its first sample: what makes
a V.FC caller send its 800 Hz. Every caller hears it, V.FC or not. The
answerer listens during V.8's answer tone for that 800 Hz (10 ms blocks,
four in a row, more than half of each block's power at 800 Hz), before any
CM. Heard, the call is V.FC's (`V90M_CONN_VFC` in `v90m_diag.selected`,
phase "tone"): the answer tone goes on while the 800 Hz lasts and 116 ms
after, then the start-up of the spec (`vfc/README.md`): the 800-baud part
(marker, probe, our 2400 Hz channel with its fixed frames A0-A6, the
bits a Courier connected to; A0 298 ms after the caller's
1025 Hz begins), our training 1 (3429 baud), the caller's, sequence 2 with the rate
sequences, then data mode at the fastest common rate (`CONNECTED`,
`tx_bps` and `rx_bps` equal, 14400 to 28800 bit/s). Every V.FC signal sits under `tx_level`
(the answer tone's level) as a Courier's sit under its answer tone: the
ID 11 dB, the 2400 Hz channel 1.5 dB, the training and the data 7.1 dB
(`vfc/README.md`, "Level"). Any other caller is answered exactly as
without the flag (tested: V.8 and V.32bis, AA and V.32bis, V.22bis
without V.8).

**Bench coverage.** A USR Courier connected in both roles at each of the
seven rates. See [the test results](../vfc/README.md#what-is-verified-and-how).
The caller's frames and ours are in `v90m_get_vfc` (`v90m_status.vfc`;
`v90m-replay -C` prints them), for the call log; what the receiver made
of the caller's training and sequence 2 (its switch, its R, ours, the
line, the last bits decoded) is in `v90m_get_vfc_start` (0.8.11), kept
after a failed start-up. A caller whose frames carry a WebTV box's mark
gets our training 1's switch where a WebTV's own is (its receiver's
symbol 7936, a Courier's 8191) unless `V90M_OPT_NO_VFC_WEBTV_T1`;
and (0.8.12, the same bit) a wait for its training 1 after ours, its S
heard over our echo's residue rather than over our echo, and a wait of
8.75 s for its E: two field calls on 0.8.11 showed a WebTV train after
us, quieter than a Courier, and send its E late.

If a WebTV repeats its startup C0 three times during a retrain, the
answerer can restart the 800-baud exchange within the same retrain.
The WebTV mark, a matching startup C0 and the expected frame spacing
are required. See [WebTV restart detection](../vfc/README.md#webtv-restarting-during-a-retrain).
The answerer does not initiate retraining.
A retrain request of the caller's in data mode (its carrier
alone, as a Courier's after its escape and `ATO1`) is answered with the
exchange a Courier answered our cleardown with on the bench (`vfc/README.md`,
"A retrain of the Courier's"): `v90m_state.retraining` and data stopped
until both ways move again at the rate its E names, counted in
`v90m_stats.retrains`; one not done in 30 s, or a fourth in a row (one
forgotten a minute of data), ends `V90M_END_RETRAIN_FAILED`. Tried against
our simulated caller; not yet confirmed live; the loss of the caller's carrier for 1 s ends the
call (`V90M_END_LOST`); our near echo (within 12 ms) is cancelled, learned
on our training 1, but a far echo is not; with `V90M_OPT_NO_V8` the 800 Hz
is listened for under the plain answer tone in the same way.

## Limits

- No modem-on-hold, and of Quick Connect only what the section above says
  (no QC1d; QC2a only against our simulated caller; not tried on a real
  V.92 caller).
- x2 and K56flex: above, and their limits in [limits.md](limits.md) (x2:
  A-law, robbed bits, no way back to V.34, the free sign; K56flex: A-law,
  no renegotiation or retrain of ours, the tables of Lucent clients, the
  later answer tone).
- No fax here: that is libv90mfax ([fax.md](fax.md)). No half-duplex V.34. V.23 (above) has
  met no real terminal, and its limits are in [limits.md](limits.md).
- Bell 212A answering was tried only on a test build with the 2225 Hz tone
  from the start, by a modem that would also have taken V.22.
- The V.92 upstream design's noise model is about 2 dB short at the top
  upstream rates, on the simulator's lines ([limits.md](limits.md)).
- Only the three modems above have called it; the U.S. Robotics of 1998
  also in x2 (one call, above); none in K56flex.

## The V.34 transmit cap

Some callers ask in their V.34 MP for more than their own INFO1c projected
for the symbol rate in use (seen: WebTV boxes, INFO1c 28800 at 3200, MP
31200). V.34 takes the lower of the two MPs, so without a cap the call runs
at the caller's ask; a WebTV box could not decode our 31200, missed our
ADP and fell back to async. A triage of one box found error control
failing in 7 calls of 7 when its MP asked above its projection, and
coming up in 12 of 12 (6 of them at 31200) at or below it.

`V90M_OPT_V34_TX_CAP` in `v90m_cfg.modulations` (off by default) makes our
MP offer no more than the caller's projection (INFO1c, or INFO1a bits
30:33 when a V.90 caller selects V.34), at start-up and at every retrain.
Without it the modem behaves as 0.6.1. It is not the default because a
caller that projects below what it can do loses a step under it (this
library's own answerer projects 28800 on a clean line while its MP offers
33600 and the call runs at 31200).

The intended host policy: answer with the cap off; after each V.34 call,
read `v90m_get_v34_cap`'s `proj_bps` and `ask_bps` (the caller's projection
and its MP's ask for our transmit direction, bit/s, 0 = none). When the
ask was above the projection and error control failed (no V.42 link came
up, or it fell back to start-stop), count it against the member (or the
calling number). After repeated such calls (the server uses 3), set
`V90M_OPT_V34_TX_CAP` on that member's calls (`v90m_reset` with it, at
the start of the call). The host keeps the count; the library keeps
nothing between calls. Its `capped` says whether the cap lowered our
MP's offer on a call ([api.md](api.md), "The V.34 transmit cap").

