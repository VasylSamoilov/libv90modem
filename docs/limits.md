# Known limits

Coverage varies by modulation and role. The [V.FC bench results](../vfc/README.md)
include calls in both directions with a USR Courier.

## Interpreting retrain timing

In the V.34 shadow supervisor test, two noise episodes 29 seconds apart
produce a rate reduction recommendation followed by a retrain recommendation.
At 30 or 31 seconds the second recommendation is another rate reduction.
The interval includes 8.71 seconds away from data at an unchanged rate.
Shadow recommendations do not trigger modem actions. A periodic outage
alone cannot identify its cause.

In a retrain, the side that sends Tone A (V.34 answering, V.90 and V.92
calling) reverses it 50 ms later than in the first Phase 2: once Tone B has
been steady for 70 ms, not 20 ms. V.90 9.2.2.1.3 lets the reversal go when
Tone A "has been transmitted for at least 50 ms" and gives no upper limit; a
retrain follows the same clause (9.5.2.1: Tone A "for at least 50 ms";
9.5.2.2: "proceed in accordance with 9.2.2.1.3"), as V.92 9.7.2 and V.34
11.5.2 do. A far end may count the round trip measured in the first start-up
before it listens for the reversal. One that came earlier was lost and cost
2 s, until the reversal was sent again (9.2.2.2.2). At a round trip well over
130 ms it can still be early for such a far end.

## Coverage limits

- **Calling coverage varies.** Simulations exercise the calling role against
  this library’s answerer. In a separate recording check, caller output
  has been compared field by field with what real callers sent in 106
  recorded calls, which checks the formats of its sequences, not how a real
  answerer responds to them. (Header, README, CHANGELOG.)
- **What real servers send in a retrain is unknown.** V.92 9.7 has a
  retrain "proceed in accordance with the full Phase 2 start-up procedure";
  this library's answerer sends no INFO0 in a retrain's Phase 2, and the
  real callers recorded with it answered that the same way. What a real
  digital modem sends there cannot be seen in those recordings (all are of
  this library's answerer). The caller takes either form, tried only
  against its own answerer made to send INFO0d.
  (`docs/history/PROGRESS.md`, answer-fix 3.)
- **Answering, real modems:** only a Conexant CX93001, a U.S. Robotics 5686
  and a U.S. Robotics 56K of 1998 have called it (README, "Tried on real
  modems"). Bell 212A answering was tried only on a test build with the
  2225 Hz tone from the start, by a modem that would also have taken V.22.
  V.23, either role, has not been tried against a real modem (below,
  "V.23").
- **The V.92 answering side's own cleardown has met no real modem.** It
  sends what V.92 9.11 / 9.8.1.1.2 / 9.6.1.1.2 give (TRN2d, SUVd, on the
  caller's SUVu one CPd with drn = 0, SUVd) and is over when the caller
  acknowledges; only the simulator and this library's own caller have
  answered it. (`v92/README.md`, reading 38; `docs/history/audit-0.6.md`,
  T21.11, T21.12.)
- **x2 (answering): one real modem, one line.** The owner's U.S. Robotics
  56K FAX EXT (flash 5.1.4) called the box (v90d with this library,
  2026-11-21): x2 at 56000 / 28800 with PPP, held 3 min 50 s until we hung
  up, two rate changes up, no retrain, the modem's SNR 59.7 dB; its counters
  293 blocks sent, 4 resent, 2 link NAKs, block error rate 0; pings across
  PPP 90 of 90 (average 148 ms, worst 590 ms). Not shown on a live call: a
  client's retrain (answered since 0.8.0, two a call: below, "Retrains";
  until then it ended the call, as the replay of an earlier live call
  showed; no live call since has asked for one), a pad or robbed bits, the rates between the
  start-up and 56000 held for long, any other x2 modem.
  (`docs/history/PROGRESS.md`, "k56 13, fix round 1";
  `docs/history/x2-facts.md`; the emulated Courier and the oracle before it:
  `tools/x2-peer/README.md`.)
- **K56flex (answering): no real modem yet.** K56flex (answering,
  experimental, off by default) connects to Motorola's SM56 soft modem run
  under emulation, V.42 data both ways at 32000 to 52000 bit/s down and
  31200 up, with no pad and with robbed bits; its decoder takes our data
  at every rate, pad and robbed-bit pattern; not yet tried on a Rockwell
  or Lucent modem. (Below, "K56flex (answering)"; `docs/history/k56-facts.md`,
  "Harness"; `tools/k56-peer/README.md`; what the owner's line tests are to
  record: `docs/history/k56-handover.md`.)

## Measured in simulation only

- **V.32bis rate renegotiation (0.9.0, 8.1 and 8.2, either role): our own
  pair only.** Either end begins one and either answers; both at once
  works as 8.1's parenthesis has it (each reads the other's R4 as R5). It
  has run only between this library's calling and answering modems
  (`v32/test/test_caller`, `test_restarts`) and, unanswered, against
  `sim/v32call`, which has no section 8. A real modem's preamble, R4 or R5
  timing has not been seen. The policy's figures are ours, not the
  Recommendation's, and are set on the simulator only: down after 2 s
  over the rate's limit, to the rate the error allows among those both
  ends have (answering, those of the caller's R2: a caller that has more
  is not asked for them; with none lower, a retrain); up after 10 s with
  3 dB of room, never within a hold-off of 1 min (doubled to 16 min by a
  refused raise, one that ends in a retrain, or one a drop or retrain
  follows within 30 s); a request of ours that ends in a retrain (no far
  preamble in 1 s and the round trip, no end in 3 s and the round trip, or
  the far end's retrain) counts as a retrain of the policy's, and the far
  end is asked for none again until it renegotiates itself (8 Note 3: a
  V.32 modem may use B4 for something else). Before 0.9.0 a poor line
  retrained at once; now it first costs one renegotiation (some 200 ms)
  and, with a far end that never answers, 1 s more of R4 before the
  retrain (`test_call`: the retrain 3.2 s after the line turned bad, 2.15 s
  before). These are the link supervisor's rules from 0.9.0's stage 5
  (#28, `modem/sup32.c`); a host's policy still replaces them
  (`v32_set_policy`).
- **V.32bis, the far preamble in data mode: a false start not seen in 30
  min.** The detectors that find the far preamble's reversal (the
  answerer's 1800 Hz, the caller's AC) run on the data all the time; one
  that fires falsely stalls the data for up to 3 s and the round trip and
  then retrains. In `v32/test/test_soak` (30 min of 4800 on a clean line,
  one seed) neither fired; a model of the AC detector in the 0.9.0 review
  predicts about one false reversal in 25 to 45 min at 4800, so one run
  of 30 min neither confirms nor rules that out. Their runs do start often
  on data (14943 times at the caller, 5981 at the answerer in those 30
  min), each holding the received bits back for a few ms (below); no bit
  was lost or wrong.
- **V.34 at 3429 symbols a second (0.8.0 F19, on by default): few real
  callers so far.** The answerer has reached data at 3429 with Motorola's
  SM56 soft modem over a local bridge (33600 down, 28800 up, 3 of 3;
  `docs/history/live-0.8.md` A7) and live with a Trust Communicator 28K8
  (CHANGELOG 0.9.3, 0.9.4), which needs `V90M_V34_PRECODING_28800`: our MP
  then stops at 28800 once a caller's asks for precoding there. With a
  Conexant CX93001, which asks for precoding too, 33600 both ways. The calling side at 3429 has met our
  own answerer only.
  `V90M_OPT_V34_NO_3429` returns a call to 2400 / 3000 / 3200 sample for
  sample. Through G.711 at the default level the rate rule (TRN's 6.7 dB and
  3 dB a bit per symbol) takes 33600 at 3429 on a clean line and 31200 at
  3200. 33600 needs 35.6 dB, at the start and to
  come back to it after a drop, and is given up at 33.2 dB. The decoder alone loses 1 block of
  1000 bits in 5000 at 35.05 dB and 1 in 30 at 33.2 (errors of four digital captures, scaled;
  A-law, the worse of the two). In a renegotiation 33600 that is in force, or
  that data mode's mean supports, is given up only when the mean of its TRN is
  three standard deviations under 34.95 dB (34.3 over 448 symbols); otherwise
  TRN has to be as far over 35.15. No TRN heard yet: no change. A call at 31200
  goes up when data mode's mean has been 35.6 dB or more for 5 s. V.90's V.34
  upstream has the same limits for 33600, with the codec's noise from the echo of
  the PCM downstream counted in; its other rates, and x2's and K56flex's upstream
  (3200 symbols/s), keep 9 dB, for that echo. V.90 gives 33600 up at 33.7 dB. Under 35.6 dB
  the other rates' rule decides, which wants 36.3 dB for 31200: such a start gets 28800, two
  steps less, as the loss at 31200 is not measured. V.90 comes back to 33600 only after a
  drop of ours: a start at 31200 stays. The probing's
  choice of 3429 rests on the L2 tones within half a symbol rate and 75 Hz
  of its carrier, 170 to 3748 Hz (p2ans `band_snr`, p2common `band`): the
  top witness is the 3600 Hz tone, while the signal reaches 3845 Hz (Table
  2: 1959 Hz, 10 % excess band), so what lies between 3600 and 3845 Hz is
  not measured; a line whose top falls off gives 3200 or less
  (`test_orig_v34`'s long loop). The frame watch's window is 64 half data
  frames, 1.12 s at 3429 (1.28 s at 3200; v34/v34_rx.c FA_WIN), and it needs two:
  after a slip the error watch at 3429 can fire before it, so the
  renegotiation's cause and the wrong bits in the seconds after a slip
  differ from 3200's case by case, not by a constant (`test_v34align`:
  the caller hearing 60 ms of noise late, 20.4 % wrong in the 12 s after
  against 8.6 %, and a 5 ms jerk+, 30.1 % against 8.3 %; both recover,
  as every case does). Answering with x2 offered, 3429 as without it
  (0.8.2; 0.8.0 left it out): our INFO0a goes before the caller can be
  told from an x2 client, so it says 3429, and a caller that goes on as
  V.34 gets 3429 by the probing (`test_v34_3429` cases 13 and 14: 33600
  both ways with the MPs past the rule). The Courier's x2 server test
  reads bits 23 and 24 of that INFO0a, and the I-modem's own has 14 and
  19 set (`docs/history/x2-facts.md` "Phase 2 marker"); our x2 call against our
  client is as before but for our INFO0a's samples (`test_orig_x2`
  `info0a_3429`). Not yet tried against a live x2 client or the emulated
  Courier with that INFO0a. Not 3429: x2's and K56flex's upstream (3200
  baud, as their clients are built).
- **V.34 at 2743 and 2800 symbols a second (off by default): one call with a
  real modem, at 2800; 2743 in simulation only.** A program turns them on
  with `v90m_set_v34_symbol_rates`. Answering a Conexant CX93001 with 2800 as
  the only symbol rate allowed: 24000 bit/s to it and 26400 from it, then
  26400 both ways, 34 s of data without a retrain. With 2743 as the only one
  that modem projected no rate for it in its INFO1c, and Phase 2 ended without
  a symbol rate. No real modem has been called or answered with all six on
  offer; that choice, and calling, are tried in simulation only: both roles,
  every rate of V.34 Table 8 for them, 4800 to 26400 bit/s, through G.711
  mu-law and A-law (`test_v34_27xx`). They are taken only where the two
  directions together are projected higher than at 2400, 3000, 3200 and 3429.
  On simulated lines that end between 2900 and 3200 Hz that gave up to
  9600 bit/s more, both directions added up, and never less. On a line good
  enough for 3000 or more nothing changes but the bits of INFO0 and INFO1c
  that say them. When they are on, an x2 client's and an x2 server's INFO0
  have those bits as well, as they have 3429's; not yet tried against a live
  one.
- **A rate raised by a renegotiation of ours soon after it was lowered may
  come back lower than the line allows** at 3000, 3200 and 3429 on a line
  with a short round trip: our receiver's error is read some 100 symbols
  into the far end's TRN, before what the S left in it is gone. In a clean
  simulated call from 9600 bit/s back up: 24000 at 3000 in the place of
  28800, 21600 at 3200 in the place of 31200, 24000 at 3429 in the place of
  33600. Not at 2743 and 2800, where that reading waits for 256 symbols.
- **V.90's and V.92's V.34 upstream at 3429 (0.9.0, on by default):
  simulation, our own pair, recorded callers and one live software
  caller; the tilt gate is not calibrated.** Live, BinModem 6.2.5 (over
  SIP to our answerer) takes 3429 and, with INFO0d's bit 25 (1664 points,
  on from 0.9.0), runs 31200 up where it ran 28800 without the bit. A USR
  56K on firmware 5.4.62 never took 3429 on the bench: 3200 on a 3200 /
  3429 tie, and 3200 again with `-DP2D_3429_FORCE=1` projecting 3429
  strictly highest and INFO0d's bits 14, 19 and 25 set; in Gough Lui's
  recordings a USR V.92 caller took 3200 likewise from a server that
  projected 3429 a step over it, and so did Acer, Conexant HSFi, ESS,
  Motorola SM56 and Smartlink callers, while Agere SV92 and PCtel took
  3429. The gate's threshold (`P2D_3429_TILT_DB10`, -30, kept) still
  wants calibrating on a real line with a caller that takes 3429 (an
  Agere SV92 or a PCtel), the gate off and on. Between our
  own ends every rate 4800 to 33600 is carried at 3429 through mu-law and
  A-law (`test_v90_3429`). TRN2d's rule takes 33600 from 35.6 dB on; between our
  own ends it reads 37.1 to 38.0 dB through G.711 alone. Our upstream receiver is a linear
  equaliser and the caller's signal is not precoded, so a line whose top
  falls off does worse at 3429 than at 3200; INFO1d projects 3429 under
  3000 / 3200 unless the probing's 3750 Hz tone is within 3 dB of the band
  (`P2D_3429_TILT_DB10`, set from simulated loop and codec responses only:
  9 to 13 dB down cost 3429 one or two steps, 3.7 to 8 dB the same rate
  with 2 to 3 dB less margin). As set it keeps 3429 off every recorded
  real line (their 3750 Hz tone 4.9 to 41.7 dB down, per the 0.9.0
  review): dormant there until calibrated on live calls. A real caller
  chooses by its own rule from INFO1d (V.90 Table 10 bits 34:36 ask only
  that the choice be "consistent with" it); `v90m_get_phase2` shows what
  each end said and chose. INFO1d projects each symbol rate with p2common's band
  model (the tones' SNRs, each held to the floor of the noise that
  follows the signal, 36 dB under the whole; 3429 with the 3750 Hz tone
  as its top edge's witness), from 4800 up; above 28800 only for a caller
  with 1664 points, and even then the 36 dB floor holds 3200 to 28800 and
  3429 to 31200 (13): no line projects 33600. A flat line projects 3429 a
  step over 3200 (13 against 12), a line 6 or
  10.8 dB down at 3750 Hz a tie at 12 before the gate (`test_v90_3429`
  case 7). For an A/B measurement on a bench, `-DP2D_3429_FORCE=1` makes
  INFO1d project 3429 strictly over every other rate (never a release
  build). Calling, ours takes 3429 when INFO1d projects it the most, on a
  tie the higher symbol rate. Gough Lui's PCtel and Agere SV92 calls,
  whose INFO1a chose 3429 from the server they were recorded with, now
  pass Phase 3 at 3429 and decode the caller's CP (`tools/replay-proof.sh
  gough`); open loop, B1 then comes at the rate of the recorded server's
  MP, not ours, so neither reaches data, as no V.90 call of that set does
  in replay. On our own lines the caller's echo of a 3429 upstream costs
  its downstream receiver 0.3 dB of SNR on average (-0.9 to +0.7 dB over
  `test_orig_v90`'s lines), within
  the spread of the seeds' downstream rates.
- **V.44 with a history over 4096 (0.8.0) is checked against our own codec
  only.** A caller's offer is taken up to 8192, and a P3 left out with
  P1 2048 is taken as 6144 (Table 10's default, 3 x P1). Our encoder and
  decoder agree with each other at 8192 (1 MiB of text and of random data,
  `v42/test/test_v44` history_8192), and LAPM's negotiation is tested
  against XID frames written here; no other implementation has encoded or
  decoded a stream at 6144 or 8192 with ours, and no recorded call offered
  one (the replay proof did not move with F11).
  A live V.44 call at P3 6144 or more with a hardware modem is an F17 item.
- **The V.92 answering side's noise model is about 2 dB optimistic at the
  top upstream rates.** The design of the caller's upstream constellations
  assumes less error than the residual interference of the channel
  estimate makes on the simulator's lines (error RMS 9.7 at the small
  points, 7.6 assumed). The trellis carries it, and a margin would lower
  every V.92 call's rate, so none was added. Measured on the simulator
  only. (`docs/history/PROGRESS.md`, answer-fix 1 and 3.)
- **The calling V.90 / V.92 receiver's watch** (3 dB over the design noise
  for 1 s, 12 dB for 250 ms, 6 dB under for 5 s) has thresholds that come
  from the simulator's lines only. (`docs/history/PROGRESS.md`, robust 2c.)
- **A single impulse can start error propagation in the V.90 / V.92
  calling receiver's decision-feedback equaliser** on lines whose
  low-frequency tail sits in the feedback; recovery is by retrain, about
  7 s (V.90) to 11 s (V.92). On the simulator's 2 km line the feedback
  taps sum to about 4 in magnitude (the first 0.73): the few wrong
  decisions a click makes feed back errors larger than half a level step,
  which make more, and the error never decays. Measured: 50 units added to
  one A/D sample (42 dB under the signal) loses the receiver; 20 does not.
  One of our own A/D samples reaching full scale (our V.92 PCM upstream's
  peak in a -10 dB hybrid echo) did the same. The receiver's watch then
  retrains (12 dB over for 250 ms). A clipped sample cannot be repaired at
  the sample: replacing it by 0 or keeping it leaves an error of thousands
  of units against the 20 to 50 the decisions survive. (`docs/history/audit-0.6.md`, T21.9.)
  With `V90M_OPT_CLICK_RENEG` (0.9.0, #29; off by default) the collapse
  renegotiates at the same rates instead and the receiver refills its
  feedback from the digital modem's Rd: data again some 1.2 s after the
  click on V.90 and 2.7 to 5.5 s on V.92, at the rate it had (docs/api.md,
  "The click renegotiation"). The runaway itself is unchanged: a feedback
  design that cannot run away, or spectral shaping (V.90 Appendix I), is
  still open, and a second click within 5 s, or one in the renegotiation,
  still retrains. Simulation and own answerer only: Rd as a real server
  sends it is untried.

- **The V.92 answering side's own rate drop in data mode** (T21.10, done
  in 0.8.0; simulation only). Three watches ask for it. The modulus
  decoder's flagged frames (4 or more in each of two seconds) seldom do:
  it flags few of the frames noise spoils (11 to 33 in 10 s with a third
  of the bits wrong, on the simulator). The decisions' watch does: fewer
  than 9/16 of the decisions within a quarter of the spacing of their
  point in 5 of 16 windows of 64 ms (a caller on the simulator: 98 %;
  noise alone: half), and, from 0.8.0's finish, fewer than 13/16 in 8 of
  16 windows (the simulator's lines at the rates they train to: 14 or 15
  of 16; noise 5 dB up: 11 to 13, a bit in 700 to 11000 wrong; 10 dB up:
  7 to 13, 2 to 41 % wrong), a drop of 4000 bit/s; not at the lowest
  rate, where a drop would be a retrain. None of the 848 replays of the
  recorded calls asks for one. The drop's design takes the noise the
  decisions showed over the last half second when that is more than the
  start-up's, so the lower rate holds: noise up 10 dB from RMS 50 had a
  drop 6.2 s late, then B1u failed and the call retrained to V.90 at
  28800; now the drop comes 0.5 s after the rise and data moves again 3.0
  s later at 26666 with PCM upstream, the upstream clean. A line that
  stays just over 13/16 with a few errors still gets no drop, and our side
  never asks for the rate back up once the line is good again (a
  renegotiation the caller starts designs afresh, with no ceiling of ours).
  A rate renegotiation the caller starts is otherwise not affected.
  (`docs/history/audit-0.6.md`, T21.10; `test_answer_v92` case 12.)

- **The V.92 answering side may not lower the rate of a line that loses
  packets all the time.** What is lost with no fill is not counted against
  the line, as a lower rate does not mend it. On a line that has also got 5
  to 12 dB worse, 20 ms lost every 40 to 80 ms mostly hide that: the step
  down comes when the losses stop, within 3 s. Losses 120 ms or more apart
  delay it little: in the median it comes within 1.5 s of when it comes
  without them (after 0.5 to 5 s), at worst after 12.4 s. Simulation, 16 or
  32 starts each.
- **A loss of 10 or 15 ms can still cost the V.92 upstream a step.** It is
  too short to be seen as a silence, and over the end of a supervisor's
  second its bad frames count twice: a step of 4000 bit/s, or under 28000
  bit/s V.90 for the rest of the call. 3 of 1536 such losses in simulation,
  two in three of them placed next to that end. 10 ms lost every 60 to 200
  ms mostly costs it, in the median after 2 to 14 s.
- **The V.92 answering side's one more try costs a start-up on a line that
  carries PCM upstream no more.** A call that has had V.92 data keeps PCM
  upstream on offer after its first failed start-up or renegotiation
  (docs/answering.md, "V.92 after a retrain"). In simulation, the caller's
  PCM upstream gone for good: V.90 data 21.3 s after our retrain, 13.3 s
  without the try. And a loss in a start-up after a retrain can still cost
  V.92 for the call: where it spoils the channel's estimate so far that the
  design finds no rate, that is taken for the line (2 of 35 positions of a
  40 ms loss, 200 ms apart; 4 without the try). A caller that has the
  start-up fail on its side and hangs up is not helped.

- **A lost packet can leave the V.92 upstream garbled at 24000 bit/s.** With
  hardly any echo on the caller's line, 20 ms lost with no fill (or a slip
  of 4 samples) puts the upstream's frames out of step, and on a link of
  flags and few frames no watch of the modem sees it: the points still fit,
  and what looks like flags passes for life. With V.42 and
  `v90m_ec_tick_modem` the error control's watch (`V90M_CAUSE_EC_SILENT`)
  retrains 4 to 5 s after we have something to send; when only the caller
  sends, after an idle time, its modem gives the link up after some 11 s.
  `lapm.t403_ms` at 3000 (5000 at most) polls an idle link and closes that:
  one simulated run, no real caller. A stricter bits watch was tried and
  left out: it also retrained a noisy line that it should leave alone.
- **The V.92 answering side's bits watch can retrain good data on a link
  that leaves HDLC.** The watch (rule `v92_garbled`) is armed by the first
  second with HDLC's flag fill and stays armed until the next data mode. A
  link that sent that fill and then carries something else at full load,
  with every bit right, can pass for garbled: runs of 7 to 14 ones, no fill
  and no marking idle. In simulation, 10 s of flags and then random octets
  in 8N1, characters of 0x7F or random synchronous bits: a retrain within
  4 s, PCM upstream offered again; with `V90M_OPT_UP_SLIP_REPAIR` the first
  three of those seconds each also move the decoder 4 symbols on, on good
  data. One retrain, then: the next data mode arms only on new fill. HDLC
  frames at full load, flags, marking, text, zeros and 8N1 that no fill
  came before bring nothing. V.42's LAPM is HDLC from its start to its end,
  so this takes a link that ends LAPM and goes on with raw data.

- **Clicks on the line in data mode** (the upstream QAM receiver: V.34,
  V.90 answering, x2, K56flex). The receiver's AGC gain is set once, when
  the far end's S is detected, and is not changed in data mode. A data-mode
  sample is blanked when it exceeds the lower of 8 times (18 dB) the input
  RMS and 28672, so a click costs the bits around it and nothing more; on
  a line whose data-mode level is above about -7.8 dBm0 (RMS 6411; about
  -9.2 dBm0 at S on a typical line, whose data runs 1.3 to 1.4 dB over S),
  whose own data peaks reach full scale, nothing is blanked (as before
  0.8.0 F4). The RMS starts at what S measured
  and follows data mode's own level (0.8.0 F4: an average over about a second of the samples not
  blanked), so a full-scale click is blanked on a line at -9.7 dBm0 at S too
  (`test_answer_v34`, `click_hot_line`), and a level 8 dB above S's has
  no real peak blanked once 2 s have passed (`test_qamrx`, `level_rise`).
  Tested with a 0.75 ms full-scale click in simulation, and on a recorded
  x2 call with the click added. Not covered: a click under that threshold;
  a click on a line whose data-mode level is above -7.8 dBm0; a line under that whose data
  peaks pass 28672 has those peaks blanked; a level that rises by 18 dB
  or more at once has many of its samples blanked until the average, which its
  quieter samples still raise, has followed (untested). The echo
  canceller still adapts on the click.
  Also not covered: an impulse during training (training is not blanked, since some of its own
  peaks are that loud); and bursts of clicks. Measured by mse alone, a
  line deafened by a click looks the same as a clean low-SNR line (Task 20,
  `docs/history/audit-0.6.md`), so the deaf watches ask for 5 s of it in a
  row: x2 then retrains (below), K56flex ends the call (`K56D_ERR_DEAF`).
- **x2 on a noisy line retrains, then ends** (0.8.0, owner's decision
  D-F2; before, by the 0.6.0 ruling, there was no watchdog). In the noise
  test (RMS 92, some 23 dB) the call stayed up for 60 s with about 46 % of
  the upstream bits wrong and no end code. Now the upstream receiver's
  error over the rate's limit for 5 s in a row of data mode is our retrain
  (cause `rx_errors`), and past the two retrains a call the end
  (`V90M_END_RETRAIN_FAILED`): 15 s of deaf data mode in that test.
  X2D_RT_MAX counts all of a call's x2 retrains, the far's, the frame's and
  the deaf's alike, so a call that already had two slip retrains ends on the
  next 5 s deaf period. The retrain asks for the same upstream rate (the client's MP chooses it), so
  it helps only a line whose noise has gone. A line between that and
  x2's cleanest point (27 dB, whose error is over the limit three quarters
  of the time but never for more than 0.26 s in a row) is not measured.

- **V.34 transmit cap: opt-in, answering only.** `V90M_OPT_V34_TX_CAP`
  (0.6.2, off by default) caps our V.34 transmit at the caller's own
  INFO1c / INFO1a projection; the host sets it per caller from its own
  count of calls that asked above their projection and failed error
  control (`docs/answering.md`). The evidence is small: of the 106
  recorded calls only 6 reach a V.34 MP, plus one V.90 caller that
  selected V.34 (x2b), and none of those asked above its projection; with
  the cap our MP would offer them 31200 where it offers 33600, and the
  recordings, which hold the echo of the MP really sent, no longer replay
  with it. The target case is confirmed: a second WebTV box's error
  control failed in 7 calls of 7 when its MP asked above its projection,
  and came up in 12 of 12 (6 of them at 31200) at or below it. **Risk
  with the cap on:** a caller that projects below what it can do loses a
  step, as a caller like this library's own answerer would (it projects
  28800 on a clean line while its MP offers 33600 and the call runs at
  31200). The calling side has no cap at all, for that reason: against
  this library's own answerer (`test/test_orig_v34.c`, good line) it would
  have cost those calls a step. The V.90 analogue caller's upstream
  follows the digital modem's CP and is not capped at its INFO1d either;
  PCM has no such projection. Real answerers' INFO1a against their MP:
  not measured (no recordings of the calling side).

- **Tone A with its guard tone (0.7.5): three real retrain requests, in
  replay.** V.34 10.1.2.1 sends the guard at the nominal power and Tone A
  1 dB below it, 44 % of the power, which 0.7.4's watch (over 50 %) never
  took. The watch now also takes a block with Tone A over 30 % and Tone A
  and the guard over 80 %; the two figures are ours. In the replays of the
  three calls of an Agere modem behind a FRITZ!Box (2026-11-28) it answers
  with Tone B about 60 ms after the caller's Tone A begins, where 0.7.4 sent
  MP until the caller hung up; open-loop, the replays cannot show what the
  caller does with our Tone B, nor whether its second start-up reaches
  V.90 on A-law. It changed no replay of the 106 private recordings. Tone
  B, which has no guard tone, keeps the over-50 % rule. In the call role a
  Tone A with its guard also looks like S to the renegotiation watch for
  a few blocks; the retrain is taken all the same (70 ms in simulation).
  (`test/test_ecdly.c`, `test/test_p34.c` 30-32, `test/test_v34dx.c`.)
- **A rate renegotiation's receive ceiling (0.7.5): simulation only.** In
  a renegotiation the far end began, our MP offers our receive no more
  than its own 4-point TRN and MP give by Phase 4's rule (V.90: the
  upstream ceiling in our MP, from the caller's signal after its S-bar),
  and a B1 that cannot be decoded in a renegotiation is a retrain of ours
  rather than the end of the call. The ceiling is only lowered. Measured
  on our own simulated pair, with a 261 ms round trip, far echo at 26.5 dB
  ERL, A-law and a caller's TRN of up to 2.2 s; the live call it stands for
  (a caller asking us down to 26400 and then lost 2.4 s later) is
  reproduced there, not confirmed on a line. A renegotiation we begin with a
  long round trip is not re-measured (our TRN ends before the far signal
  comes), as before. (`test/test_v34dx.c`, `test/test_p34.c` 36.)
- **The V.34 receiver's frame watch (0.7.7): simulation only.** A packet
  bearer that plays a late packet after the fill it played in its place,
  or a clock jerk (Grandstream HT802v2's hourly SNTP sync), moves the
  stream by whole symbols; the V.34 receivers (V.34 both ends, V.90's
  upstream) then went on decoding out of step with their data frames, 5 to
  40 % of the bits wrong for the rest of the call, and nothing noticed. The
  decoder now watches the parity its bit inversions give (V.34 9.6.3,
  v34/README.md "Resynchronisation") and V.34 and V.90 retrain (cause
  `rx_frames`), within about 2.6 s (two windows of 1.3 s at 3200 baud).
  Measured on our own simulated pair (`test/api/test_v34align.c`: 10 to 60
  ms of zero or comfort noise played late, a 40-sample jerk either way,
  either end hearing it: every case back to error-free data, 19 of them by
  this retrain, the rest by the error watch's renegotiation as before) and
  on the decoder alone (`v34/test/test_framewatch.c`: all six symbol
  rates, 16/32/64 states, with and without precoding; quiet on clean
  lines, at the rate's 1e-3 point, on bursts with the timing kept).
  **False alarms: the evidence is simulation.** In white noise, some 1.2
  million windows across 11 configurations: never two windows in a row out
  of step (which it takes); a single window out of step at most about 2e-3
  of windows, 0.5 to 2 dB below the rate's 1e-3 point. The private
  recordings prove little: they stop when error control comes up, so only
  10 of 106 reach a whole 1.3 s window, 69 windows in all (all well inside
  the thresholds; replays unchanged). Bursty noise on a real line is not
  tested. A host should log `v90m_get_restarts` and look for `rx_frames`
  (not V.42's `v90m_ec_status.rx_frames`) at the end of its calls,
  especially where no bearer fault is known. The jerk's real size on an HT802v2 is not known
  (40 samples is a guess). The data of the 2.6 s and of the retrain (some
  3 to 7 s) is lost; V.42 sends it again. **x2 and K56flex** share the
  decoder and its watch: from 0.8.0 x2 retrains on it, K56flex ends the
  call, `V90M_END_LOST` (no line has shown either yet). The decoder never finds the
  frames again by itself (no alignment search), and a lost packet with
  its timing kept is held as before (no retrain).

## Not checked against a specification

- **The Bell 212A calling handshake** follows V.22 and what this library's
  answerer (and the U.S. Robotics 5686 that called it) accepts: no Bell
  212A specification document was to hand. The 3 s and 6 s fallbacks to
  Bell 103 are this library's choices. (README, `DESIGN.md` 4.2e.)

- **The calling V.90 / V.92 modem waits 2000 ms for Sd-bar from the start
  of Ja**, where V.90 9.3.2.4 and V.92 9.5.2.2.1 say 1500 ms. A stated
  deviation: the clause adds no round trip, and a digital modem that
  follows the text (up to 500 ms after a whole Ja, 9.3.1.3) cannot meet
  1500 ms on a round trip of about 0.9 s or more; a live server on a VoIP
  path answered about 2 s after Ja (reported by an independent softmodem).
  The wait stays bounded. The calling modem does not send S before Jd has
  arrived, as that softmodem does for servers that wait for S without a
  round trip: V.90 9.3.2.7 has S follow the reception of Jd.

- **MNP's start-stop FCS** (framing mode 2, V.42 Annex A) has not met
  a real caller yet. The text gives neither its initial value nor its octet
  order. The code takes CRC-16/ARC (initial 0, low octet first); the framing
  code of a U.S. Robotics modem does the same. HST calls use HDLC framing
  ([error-control.md](error-control.md), MNP).

## A packet bearer's faults

Measured in simulation only (0.8.0), between two of this library's modems
through the public API, data both ways checked bit by bit: a packet
bearer's faults (`sim/impair`) in `test/api/test_rideout.c` (one fault, 2 s
into data mode), `test/api/test_bearer.c` (a profile through 60 s) and
`make bearer-soak` (900 s). Only the late packet's V.34 case below is fixed
(0.7.7's frame watch, merged into 0.8.0). Each failing case is listed in
its test as expected (`XFAIL`, `XLOST`); a case that starts to pass fails the
test, so that a fix updates the list. A continuous clock offset is not one
of these faults: `make ber-long` (2 km, -65 dBm0 noise, -16 dB echo, the
caller's clock +-25 ppm, mu-law and A-law) gives every modulation 10^6 bits
each way with no error, no lock lost, no retrain.

- **A lost packet, its timing kept** (10 to 60 ms of zero or comfort noise
  at -50 dBm0, either end hearing it): V.32bis, V.22bis and V.34 hold the
  carrier, never retrain, and lose only the gap's bits; so does V.90's
  upstream. The report that started this (another softmodem's V.32bis
  dropped its carrier on one 20 ms frame) does not apply here. V.90's
  downstream (the calling modem) retrained on comfort noise before 0.8.0's
  line E2 (10 ms of noise at -50 dBm0 brought a retrain, some 7.3 s without
  data; a lost packet every 15 s ended the call at the retrain limit after
  some 50 s). It now holds comfort noise as zero fill: every lost packet
  of `test_rideout` held, `test_bearer` V.90 `loss` up (99.8 %). The fill
  watch (modem/v90arx.h, `v90arx_fill`) takes a 16-sample window 18 dB
  under the data's level for fill; no window of a live downstream came
  closer than 7 dB to that (28000 to 56000, pads of 0, 3 and 6 dB, a
  robbed bit). **Limit**: on a band-limited line (sim/dschan, a 0.5 to 4
  km loop, pads, clock offsets; 144 cases of 10 to 60 ms) the receiver
  still retrains after 36 of them (22 of 72 with comfort noise, 14 of 72
  with zeros; before E2: 72 and 18): the decision feedback runs away from
  the first symbols after the fill (finish F3's runaway), and 7 zero-fill
  cases the earlier code held now retrain. Duplicated and late packets
  shift the PCM stream: still a retrain each unreported; reported, the
  receiver moves back in step (0.9.0, line E11; below).
- **Short bursts of noise in V.34 data mode** (a hit: 20 ms, 14 to 29 dB
  under the signal; V.34 in either role and V.90's upstream). The decisions
  of a burst are wrong, and up to 0.10.1 they took the carrier loop with
  them: at 33600, after some 1 to 4 in 100 bursts the data stopped for a
  second or two, until the error watch renegotiated (simulation, and on a
  real line with a U.S. Robotics 56K modem). The receiver now holds through
  a hit, the carrier at its mean frequency, for at most 100 symbols (29 ms
  at 3429 baud; modem/v34up.c, `hit_held`). In simulation none of 1755 such
  bursts at each of 14, 20, 26 and 29 dB under the signal ended in a
  renegotiation. On the bench, with that modem at 33600 and 87 bursts a
  call, 26 dB under the signal: 31 stops of the receiver in six calls
  without the hold, none in six with it (four of each six answering, two
  calling). **Limit**: bursts of 100 ms and more still do as before, most
  of them. Three of the six calls with the hold, and one without, had one
  stop of 2.2 s with few bad frames and no renegotiation, at the same burst
  each time: not the receiver's but V.42's (next entry). x2 and K56flex
  share the receiver, not the hold (it needs the error watch, which they
  keep off).
- **A V.42 frame lost twice** (the frame, and the same frame sent again
  after our REJ) left the data standing until the far end's T401 up to
  0.10.2, about 2.2 s with a U.S. Robotics 56K modem. A second REJ now goes
  ([error-control.md](error-control.md)). On the bench, that modem at 33600
  with bursts placed to hit the frame sent again: 58 stops of more than 1 s
  in 8 calls without the second REJ, 13 in 16 calls with it, no wrong
  octets. **Limit**: there is one second REJ, so a frame lost a third time
  still waits.
- **A resent frame that comes back wrong.** In 3 of the 8 calls without the
  second REJ and none of the 16 with it, the frame asked for came back with
  a good FCS holding one octet, 00, in place of its data; V.42bis failed on
  the frame after it and we released the link (`V90M_EC_R_COMPRESSION`).
  Simulated bursts through our receiver gave no such frame in 5.6 million,
  so the far end very likely sends it; the line's bits were not recorded. Two earlier calls with the second REJ were lost
  too, one with the same outward signs, one with the modem gone silent. The
  second REJ is not shown to prevent or to cause it (2 calls lost of 26 with
  it, 3 of 16 without, over three rounds).
- **A late packet played late** (the fill inserted and the stream that much
  later: a jitter buffer that ran dry and then plays the late packet; the
  case of the report): V.32bis holds (at 60 ms a few re-locks of the data);
  V.22bis holds, or at 60 ms retrains and recovers. **V.34, and V.90's V.34
  upstream, went on decoding out of step with their data frames** before
  0.7.7: in 14 of the 32 V.34 and V.90 cases the call stayed up and data
  moved, but 5 to 40 % of the bits were wrong for as long as the call
  lasted, and nothing noticed (GARBLED in `test_rideout`). A shift of 10 ms
  is 32 symbols at 3200 baud: the equaliser and the trellis see nothing
  wrong, only the count of mapping and data frames is off. Since 0.7.7's
  frame watch (above; [v34/README.md](../v34/README.md),
  "Resynchronisation") all 14 recover (cause `rx_frames`: a retrain in
  0.7.7, a renegotiation at the same rates from 0.8.0), and
  `test_rideout` lists none as expected to fail. x2 and K56flex share the
  receiver and its watch: from 0.8.0 x2 retrains on it (E6); K56flex ends
  the call, `V90M_END_LOST` (E7). A shift of less than a symbol (one
  sample) the frame watch cannot see: V.34 renegotiates on its error
  watch, x2 retrains on its deaf watch, and K56flex ends the call 5 s
  after it on a deaf watch of its own (`K56D_ERR_DEAF`, 0.8.0 follow-up;
  before, its upstream stayed garbled to the end).
  V.90's PCM downstream, unreported, retrains instead, and recovers: at
  8000 symbols a second a slip of any size, one sample included, moves it
  by whole symbols, its error goes 12 dB over the design (collapsed) and
  its watch retrains 250 ms later (some 12000 bits lost, then about 7.5 s
  without data, V.90 and V.92 alike). A same-rate renegotiation does not
  bring it back (tried: the renegotiation never completes, the receiver a
  symbol off). Every such retrain counts toward `V90A_MAX_RETRAINS` (3
  without a minute of data mode between them), so unreported slips 15 s
  apart end the call with our cleardown at the fourth
  (`V90A_ERR_RETRAINS`, orderly, so `v90m_diag.error` 0:
  `test_line_events`' -40 row, after +1, -1 and +40; unchanged in 0.9.0,
  which guesses nothing). **Reported** (`v90m_line_slip`, 0.9.0, line
  E11; [line-interface.md](line-interface.md)), the receiver moves back
  in step with no retrain: an insertion reported before its samples are
  given is left out sample for sample, no bit wrong; a drop costs its own
  symbols' bits, or reported 60 ms late some 2600 to 3100 bits (V.90 at
  46666, V.92 at 53333 and 56000); slips of +1, -1, +40, -40, +160 15 s
  apart, 9 of them, leave the call up with no restart, through mu-law and
  A-law, and V.92's PCM upstream without a bit wrong (`test_line_events`
  section 5; behind a 2 km loop with the hybrid's echo the insertions too,
  the echo canceller's reference moved with the stream). Limits of the hook,
  measured there and in its sweeps:
  - behind a band-limited analogue path (sim/dschan, 0 to 2 km, a 3 dB
    pad or a robbed bit) a **drop**, reported on time or late, still runs
    the decision feedback away (finish F3's runaway, as after a fill):
    one retrain each, as unreported, but the call no longer ends at the
    fourth; insertions there are left out with no bit wrong. Not the
    hook's check: its window finds 161 to 164 of 192 decisions far off
    under the right shift, and with its undo disabled the receiver
    retrains all the same (304 ms after a -1 or -40 on time, 358 with the
    undo);
  - a large drop at some places of a call runs it away on the clean
    bearer too: six drops of a size, each at another place, held 6 and 5
    of 6 (V.90, V.92) at 160 samples with as many zeros, 5 and 4 with the
    mod 6 zeros alone; at 240 and 480, 6 and 6 with the mod 6 zeros and 6
    and 4 with a hole of 136. So a drop of up to 160 gets as many zeros, a
    longer one only its mod 6;
  - a report long after the slip finds the receiver adapted out of step
    for too long: V.92 at 53333 retrained on four reports in
    `test_line_events`: a +1 60 ms late and a +1 100 ms late (each its
    call's first slip, 5 s into data mode), a -1 100 ms late (the first
    slip after that retrain) and a -1 60 ms late 500 samples after another's
    report (10 s into data mode); every other late report held
    (drops 60 ms late on every line tested), V.90 none up to 100 ms. A
    host should report at once;
  - a late-reported insertion whose samples were already taken leaves the
    receiver a hole of that many samples; 70 or more at some places of a
    call run the feedback away, as a fill's can (V.90, 93 s into the
    test's call);
  - a shift of a multiple of 6 cannot be checked, so a false one stands:
    a false -480 puts in no zeros (its frames' interval is the same) but
    moves the echo canceller's reference by 480, for good (behind the 2 km
    loop with its echo it cost nothing there: the canceller's delay was 0,
    and a move below 0 is clamped); a false +6 loses 6 symbols' bits.
    Others are undone (some 2000 to 3000 bits; behind the loop one retrain,
    as a drop there), the canceller back where it was exactly (the delay
    moved unclamped, then clamped: from 0 a false -1, from 20 a false -40,
    back at 0 and 20). A budget of 4 reports (one back every 5 s and for
    each confirmed shift) bounds a host whose reports are wrong (a report
    every 100 ms for a minute: 1 % of the bits, no restart);
  - the receiver does not act on a report, and says so nowhere (`V90M_OK`
    is a report taken, docs/api.md): with its budget spent, with another
    report ahead still waiting, out of decision directed operation, or
    when the shift not yet confirmed would pass 960 samples (two of the
    host's largest within one hold). A drop larger than the echo
    canceller's delay leaves its reference that much off (the delay
    cannot go below 0).
- **Grandstream HT802v2's SNTP jerk** (40 samples dropped at once; the real
  size is not known): before 0.7.7 V.34 the same, out of step for the 600 s
  that follow (`make bearer-soak`: 80 % of the data right); the frame watch
  now retrains it (`test_v34align`'s 40-sample jerk). Its packet lost at each
  RTP sequence wrap is a lost packet above: held, but by V.90's caller with
  comfort noise.
- **One sample dropped or repeated**: V.32bis loses about 0.23 s of data and
  holds; V.22bis about 2.9 s before its receiver is back in step, no
  retrain; V.34 and V.90's upstream are not back within a second, and the
  error watch renegotiates down by the error then (28800 to 14400 or 16800
  after one slip). Before 0.8.0 V.34 never went back up (a duplicated
  packet every 15 s left a 900 s call at 4800 bit/s); from 0.8.0's line E4
  V.34 and V.90's upstream renegotiate back up once the line is good again
  (Phase 4's rule for 5 s, a grace of 10 s doubling on a flap).
- **V.34 data heard worse than its training**: the receive rate comes from
  the 4-point TRN, the data's error can be several dB above it. After a
  retrain the rate is held to what data mode has shown (`v34dx.h`, `data_n1`;
  `test_v34dx`, "retrain, ..."). A call's first start-up has nothing to go by:
  it may still start a rate too high, and the drop that follows goes well
  under what the line carries (21600 to 12000 where 19200 holds). Where the
  line gets better during a retrain, the rate comes back by the up-steps, some
  12 s later, and may stay a step short.
- **A whole-packet shift** (a late or repeated packet; V.34 and V.90's
  upstream): 0.7.7's frame watch retrained; from 0.8.0 a renegotiation at
  the same rates. The error watch, quicker than the frame watch, is first
  answered by one too (a slip, not a drop; review C1), so slips leave the
  rate alone (`test_slips`, late packets 6 to 15 s apart, 120 s: never
  below the start's rate; `test_bearer`, 60 s, bits checked: dup 1.73 M ->
  2.72 M, late 1.81 M -> 3.14 M; `make bearer-soak`, 900 s: dup 25.8 M ->
  45.5 M, late 25.7 M -> 46.3 M). The cost: a line that really got worse
  drops some 2 s later than before, after one renegotiation; a sample
  slip every 1.25 s (100 ppm as slips) now holds 503 s (0.7.7: 78 s).
  Each shift still costs about half a second of data in both
  directions; the decoder is not yet realigned in place (line E's E10, for
  0.8.0). x2 retrains on it (spec X1), K56flex ends the call (it never
  retrains). V.90's PCM downstream retrains on a shift unreported, and
  moves back in step on the host's report (0.9.0, E11, above).
- **A slip during x2 or K56flex's Phase 4.** One in the client's MP (its
  first 2 s) is held (`V34UP_GATE_LOCK`: the carrier and timing loops
  decide on the quadrant out of lock). One in the client's MP' or E, which
  follow within tens of ms, ends x2's start-up `X2D_ERR_NO_E` (15 and
  40 samples, `test_answer_x2`; K56flex's is not tested); the caller
  dials again.
- **+-100 ppm as slips** (a sample every 1.25 s): V.32bis 64 to 74 % of
  the data right, some retrains, and with +100 ppm from the start of the
  call lost after 31 s; from 0.9.0 its renegotiation takes it down to
  9600 instead (two renegotiations, no retrain) and both ways hold 60 s
  with 83.8 % right (`test_bearer`; not yet through the 900 s
  `make bearer-soak`); V.22bis retrains every 4 s or so (about 35 % right);
  V.34 retrains and renegotiates all the time (some 10 %), with +100 ppm
  from the start no start-up; V.90 no start-up either way. With
  `V90M_OPT_UP_SLIP_REPAIR` at both ends (0.9.0, #68) each V.34 receiver
  moves back in step at each slip it sees, data mode and Phases 3 and 4
  alike: +-20, +-60 and +-100 ppm, each way and both, hold 60 s of data at
  976 to 997 per mille with no renegotiation or retrain
  (`test_v34_upslip`).
- **V.90 / V.92 on a drifting bearer** (sim/impair `drift+100`, `drift-100`,
  `drift+60`, `drift-60`, `drift+20`: a drop/repeat buffer, both
  directions, from the start of the call; 10 seeds, `tools/ab-run.sh -m
  V.90`): without `V90M_OPT_V90_SLIP_REPAIR`, at +-60 ppm and +-100 ppm
  no start-up at all, and at +20 ppm, near the one live path measured,
  data mode comes, then two retrains and the call is lost (25.4 % of 60 s
  of data right). The cause (#61): the PCM downstream's symbol is the
  network's sample, so each slip moves every later symbol into another
  data frame interval, and the caller's equaliser, slicing on the wrong
  interval's constellation, runs away in some 20 ms. With the option the
  caller renumbers its symbols at each slip (docs/api.md, "The slip
  watch"): with the downstream alone slipping, every drift holds 60 s of
  data at 996 to 999 per mille, no retrain. Both ways, `drift+60` gives
  992 per mille, `drift+20` 86.5 % (20 renegotiations), `drift-60` 57.2 %
  and +-100 ppm still no data mode: what is left is the upstream, whose
  V.34 receiver (the answerer's) renegotiates or retrains at the slips it
  sees itself and, at 100 ppm, stalls Phase 4. With
  `V90M_OPT_UP_SLIP_REPAIR` at the answerer as well (#68) that receiver
  moves back in step at each slip, data mode and Phases 3 and 4 alike:
  both ways, `drift+20`, `drift+60`, `drift-60` and `drift-100` hold 60 s
  of data at 987 to 997 per mille with no renegotiation or retrain.
  `drift+100` both ways reaches data mode and is then lost (83.9 %): the
  downstream's watch loses its step once at 54666 bit/s, and the
  retrain's DIL finds no downstream rate. V.92's PCM upstream (#68, the
  same option): its decoder moves back in step at each slip of data
  mode, and both ways `drift+60` and `drift-60` hold 60 s at 981 and 989
  per mille with no renegotiation or retrain, the upstream alone every
  drift but +100 ppm at 989 to 997. Still lost: `drift+20` and `drift-100`
  both ways go on at 834 and 873 per mille after a retrain the downstream
  brings (its watch at the V.92 caller loses its step), and `drift+100`
  reaches no data mode, with the downstream alone slipping as well as
  with the upstream alone (where we traced it, a slip fell inside B1u,
  which fails: the watch is data mode's).
- **A slip in V.92's PCM upstream before data mode** (#68's watch is data
  mode's alone). B1u is 48 data frames of 12 symbols, 576 symbols (72 ms)
  at the end of Phase 4; a slip inside it fails the start-up
  (`V92D_ERR_B1`). Traced once, `drift+100` on the upstream alone with
  `V90M_OPT_UP_SLIP_REPAIR`: the call's only V.92 start-up entered B1u's
  state (ED) at sample 68645, a slip came some 600 samples later, and B1u
  ended with 194 bits wrong; the call then reached no data mode in 60 s
  (what its later start-ups did was not looked into). Repairing it would
  mean watching B1u from the decoder's restart 144 symbols in, B1's
  verdict judging only the frames after a repair (loosening the check that
  stops a start-up whose decoder is wrong), and still losing the slips of
  B1u's last 200 or so symbols, which no test can confirm before it ends.
  Not done. V.92's Phase 3 and 4 upstream sequences are not watched
  either: a slip there is the start-up's to bear, as before 0.9.0.
  Open. Of 60 simulated calls with different slip instants (20 to 100
  ppm), 14 connect without V.92, each with a slip in the start-up. The
  answerer was in: B1u (4 calls, `V92D_ERR_B1`); the second TRN1u, no
  usable CPt in 8 s (4, `V92D_ERR_CPT`); Phase 4, no upstream rate in the
  design (1, `V92D_ERR_DESIGN`); and in 5 the caller began a retrain, two
  in the first TRN1u and one each in Jd, Jp and the second TRN1u.
- **An AudioCodes-style gateway** (lateness spikes re-timed over 35 ms, the
  echo moving with them): V.32bis and V.22bis hold (V.22bis retrains); V.34
  58.7 % right over 900 s; V.90 lost after 208 s.

For a host: these say what the usual advice says, now with figures: a
fixed jitter buffer, no packet loss concealment or comfort noise, no
voice activity detection, no adaptive playout. Since 0.8.0 the V.90
calling receiver holds through comfort noise as through silence (E2); what
is left is the sample slip (line E9 and E10, not done; E11, the V.90 /
V.92 calling downstream, realigns in place on the host's report since
0.9.0, and with `V90M_OPT_V90_SLIP_REPAIR` on no report at all, #61) and
the shift realigned in place elsewhere.

## Data across a rate renegotiation or cleardown (no error control)

With V.42 the frames below are sent again; without it they are lost. The
downstream loses nothing (V.90 and V.92: the frames before Rd are all
delivered).

- **V.90 upstream: one mapping frame at each S** (about 2.5 ms; 72 bits at
  28800 bit/s). The answering modem delivers what its decoder held when it
  heard S, but where S begins is found from S's points, which a real
  channel turns for the first few symbols (up to 37 degrees in a
  recording): the frame before the start found is held back, so that no
  frame S cut or that holds S is delivered. The calling modem sends the
  mapping frame under way whole before its S.
- **V.34 (both ways), and the V.34 upstream of x2 and K56flex: the same
  one mapping frame at each S** (78 bits at 31200 bit/s). Our transmitter
  sends its mapping frame under way whole before its S; a far modem that
  cuts its frame with S loses that frame too (two in all).
  x2 and K56flex: an S before the client's B1 has been decided (some
  55 ms after its E) loses what it sent before S (nothing of it is yet
  known to be data); no client measuring our data can renegotiate that
  early (our own data is not out until some 67 ms after its E for
  K56flex), so only the simulated client has done it. A K56flex client
  that ignores our MP and sends S that early may see errors in the first
  few frames after the renegotiation (in the simulator: 11 words at 45 ms,
  the equaliser pulled by B1 under the wrong configuration). A K56flex
  client whose E comes before our MP is out (an early E) has its S
  watched for only once our MP has begun: an S before that is decoded as
  data until then (our R2 cannot be begun while our training waits for
  its MP).
- **V.92 upstream: what the caller's prefilter held when Ru began.** V.92
  begins Ru on a data frame boundary (9.8.2.1.1). The symbols reach the
  digital modem through the prefilter `dsn.dly` samples later (some 116
  on the simulator's lines, 61 with linear receive), and Ru, sent in their place, cuts that tail
  off: about `dly` / 12 data frames (10 at 32000 bit/s, 480 bits) never
  reach the line. Inherent to Ru on a frame boundary; neither end can
  recover them. The answering modem then delivers the frames its decoder
  held, but for one data frame of margin before where Ru was found to
  begin (as V.90's). Measured on the simulator: 11 or 12 data frames
  (`dly` 114 to 116) in 40 renegotiations, either end's, and nothing
  wrong delivered in those or in 46 more over eight kinds of line (noise
  40, pads, a strong echo, a bump); at most `dly` / 12 + 3.
- **V.32bis (0.9.0), both ways: the bits at the far preamble; flat lines
  only.** A receiver holds its data bits back from the first sign of a
  far preamble (its detector's run) and, once the reversal is heard,
  delivers those decided before the preamble began (by the reversal's
  time, less 56 T and the decision delay `V32_RX_DLY` 43 /
  `V32_RX_DLY_VIT` 120 samples) and drops the rest. The delay is
  derivable: the filter bank's centre (16 samples) and the equaliser's
  centre tap (16 T/2 taps: 26.67 samples) make 42.67; the trellis rates
  add the Viterbi decoder's 23 symbols (76.67), 119.33. The constants were
  measured on flat lines (a window of 3 samples at 4800, 2 at the trellis
  rates), and agree. A line that is not flat moves the equaliser's main
  tap off its centre, and the cut with it.
  - Flat lines (`test_caller`: 23 renegotiations on six lines, 5 ms to
    300 ms each way, 100 ppm, the checkers never set back): nothing lost
    or added; the last data symbols, decided with the preamble behind them,
    gave 2 wrong bits once.
  - Not flat (`test_caller`, reported, not checked): the loop filter
    0.3 1 -0.5 0.3, and the band edge's group delay of 0.25 ms (one way;
    both ways with that filter), in step after every renegotiation; a
    group delay of 0.5 ms (the start-up takes 4800 there) left 9 of 30
    directions out of step, each some 12 bits added (about 6 preamble
    symbols at 4800 let through: the hold begun late or the cut late; not
    told apart); so did 1 ms toward one end, in the 3 toward the caller
    (data after it clean): 12 of 36.
  - At 4800 the hold starts with under 2 symbols of margin: there is no
    Viterbi delay to hide the detector's own, and holding from 2 symbols
    into its run already lets preamble symbols through on flat lines.
  - A false sign costs only delay: what was held goes out in order 2 ms
    after the detector's run ends (a run of 96 symbols delivers the oldest
    one by one).
  Not fixed in 0.9.0; with error control the frame is sent again.
- **V.32bis calling, a line with group delay at the band's edges (0.8 to
  3 ms at 600 Hz more than at 1800): CC outside 6.1's 64 +- 2 T.** The
  answerer's two lines, 600 and 3000 Hz, turn over 2 symbols or more apart
  there, and the caller counts the reversal up to 20 samples (6 T) later
  than on a flat line, by how far apart they turn, which it does not know:
  its CC leaves 66 to 70 T after the reversal (`test_caller`). NT and MT
  come out longer by as much; the far echo stays well inside its 12 ms
  window (at 3 ms the last 0.75 ms of the window holds some 25 dB less than
  the whole). Data at 4800 on most of these lines. An answerer that insists
  on 64 +- 2 T could refuse; none is known to. Before 0.9.8
  about half of such lines had no start-up.
- **V.92 upstream: a caller off the designed level.** The answering modem
  measures the caller's gain on B1u and scales what it decodes (within 1 %
  from 0.4 to 3.0 of the design on the simulator), but the constellation
  stays the one designed for the level asked. A weaker caller has that
  much less margin against the line's noise (0.6 on a long line: some 100
  bits wrong in 230000); a louder one sends its largest points past the
  codec's full scale (from about 1.6 on the long lines of the simulator,
  some 0.1 % of bits wrong at 2.4; on a short line clean to 3.0). Neither
  is flagged by the modulus decoder, so the quality watch does not lower
  the rate. A design for the measured level (a rate renegotiation after
  B1u) is not done.

## x2 (answering)

- **Offered only** with `V90M_MOD_X2` and `V90M_MOD_V34`, answering, to a
  caller whose V.8 CM offers V.34 and no PCM, on a mu-law line. Not in the
  defaults.
- **A-law: opt-in, simulation only.** x2 is offered on an A-law line only
  with `V90M_OPT_X2_ALAW` (0.8.0, spec X4: INFO0a bit 21, Phase 2 in
  A-law, the script's octets XOR 0x2A). No A-law x2 client is known and
  none has been tried. A path that transcodes A to mu to A was simulated
  with a conversion through linear, which leaves every octet x2 uses as it
  is (0 of 293277 changed), so the failure the spec warns of for a real
  gateway's tables was not reproduced; such a call would end
  `V90M_END_X2_FAILED` (no records) or carry errors into V.42.
- **Robbed bits: not handled.** No field of the client's MP for them is
  known; on a line with robbed-bit signalling the downstream would carry
  errors. The pad (none, 3 dB, 6 dB) the client reports is handled.
- **A non-x2 V.34 caller sees an x2 server's JM and INFO0a.** With x2
  offered, a caller whose CM offers V.34 and no PCM gets a JM whose carrier
  is inverted after each JM for the first 2 s (`V8A_X2_FLIP_MS`), then
  plain, and an INFO0a with max_sr_diff 4 and cme 1, as from a U.S.
  Robotics server. Live, a strict V.8 receiver (two WebTV boxes) never
  took the inverted JM and failed V.8 (0.6.1: 14 of 21 calls); since 0.6.2
  it gets the plain JM after 2 s and loses those 2 s only (simulation).
- **No way back to V.34.** Once the client's marker has come, a start-up
  or rate change that does not complete, or a request we cannot serve
  (rate index 0, a pad other than none / 3 / 6 dB, MD other than 5),
  ends the call with `V90M_END_X2_FAILED`.
- **Retrains (0.8.0): simulation and the emulated Courier's exchange
  only.** The client's retrain (its Tone A, in data mode, in its rate
  change or, from 0.9.8, in a retrain's training) is answered with x2's own exchange and Phases 3 and 4 afresh
  (spec X1), and a rate change whose B1 cannot be decoded gets our
  retrain; two a call, either side's, then `V90M_END_RETRAIN_FAILED`. Our
  retrain on a lost upstream is an option, off
  (`V90M_OPT_X2_SERVER_RETRAIN`). The emulated Courier (403) retrains on
  1 s of our silence and goes through the whole exchange with us (Tone B,
  reversals, L1, its marker 0x69, its Phases 3 and 4, its MP). Whether its
  B1 then passes depends on the emulator's scheduling step, which corrupts
  its upstream in short bursts: at the harness's tick 5 it fails (131 of
  960), at ticks 3 and 4 the retrain comes back to data 9.0 s after its
  Tone A (`COURIER_TICK_MS=3 make test-x2-courier MODS=x2 RETRAIN=1`).
  Not tried on a real Courier. A live U.S. Robotics client sent Tone A some 150 s into a call
  (2026-11-21, then unanswered: "Unable to Retrain";
  `docs/history/x2-facts.md` "Retrain").
- **Symmetric x2: not built.** Our INFO0a advertises it (bit 23, in x2's
  reading of INFO0 bits 21-24; kept, since the U.S. Robotics client needs
  only bit 23 or 24 and changing it would change INFO0a for every V.34
  caller of an x2 port); no behaviour spec of its data mode exists. A
  digital caller choosing it sends a marker that is not taken for x2, and
  the call goes on as V.34.
- **A V.34 choice in the x2 marker with two symbol rates is not served**: our
  V.34 has one for both directions. Such a caller hears our probing go on and
  the call ends.
- **No downstream cap for x2.** `max_down_bps` does not lower what an x2
  client asks for: our record's word 1 is no cap for the emulated Courier,
  with our retrain answering or not (x2-facts "Our record's word 1"), so a
  request above it is served and counted (`v90m_x2.cap_ignored`).
- **31200 upstream: opt-in, simulation only.** Our record lets the client
  send 28800 (`F33C`), as 0.7.x; with `V90M_OPT_X2_UP31200` it lets it send
  N 13, 31200 (`F37C`, spec X2; a hardware Courier did on 10 of 10 calls for
  the spec's writer). In simulation 31200 needs some 34 dB of upstream SNR
  for no error event; on the emulated Courier its rate change to 31200
  fails at every scheduling step tried (its B1 a quarter wrong).
- **The free sign differs from the I-modem's.** In data mode the sign of
  the one position left free is chosen from a running sum, as D-Modem's
  server does; the I-modem's choice differs in about 25 % of frames (219
  of the 863 frames of a rate change on the emulated line, x2 8b; D-Modem
  gives some 87 % agreement for the data levels). The client is believed
  not to check it (RE, D-Modem), which is unproven above index 1. A known
  difference, not a known fault. (`docs/history/x2-facts.md`, "Free sign";
  `docs/history/PROGRESS.md`, x2 8b.)
- **Behind 3 dB** we send the Quad's octets `dc` for the level `e2` and
  `ed` for `f1`, as the Quad and the I-modem do; under the pad model they
  arrive one code off (below).

## x2 (calling)

- **Our own answerer only.** No x2 server can be called today; the client
  (`modem/x2c`, 0.8.0) is tested against the library's own answerer in
  simulation (test_orig_x2) and open loop on one real server recording
  (Gough's `x2-42667`, information only: our client follows its Phase 2,
  sends its marker and finds its script's preamble, but the recorded
  octets are an analogue capture, so its J words do not decode and it
  ends `X2C_ERR_NO_SCRIPT`). The emulated I-modem (courier-emu) has not
  been called.
- **A digital (4-wire) path only.** The client takes the server's octets
  as the codec gives them, re-coded from the linear samples and sliced to
  the frame's levels: no echo canceller, no equaliser, no timing recovery.
  On a 2-wire analogue line its own echo and the loop would spoil the
  downstream. It is the test peer of the plan's D-C2, not a modem for a
  telephone line.
- **Rates.** The start-up asks index 1 (32000), as the Courier's; 2 s into
  data mode one rate change to the highest index under `max_up_bps` and
  the server's record whose levels sit 4 sigma of the decision noise
  apart. Upstream 28800, or 31200 with `V90M_OPT_X2_UP31200` when the
  server's record (F37C) allows N 13 and our measure of the line (the
  downstream TRN's spread) gives it.
- **Retrains**: ours (`v90m_retrain`; a downstream that loses more than 1
  frame in 8 over 250 ms, or goes quiet, under RMS 64, for 250 ms: at
  indices 8 and 14 a silent line decodes as valid frames; or a rate
  change's start more than 1 in 8 wrong) and the server's Tone B,
  answered; two a call, the third ends it, as the answering side counts
  them. Every wait is bounded also after the first data mode (a retrain's
  exchange 15 s in all, our MP to our E 12 s).
- **One reading on both sides of the test.** Parts of the client's
  reading of the script were copied from our test peer `sim/x2call.c`:
  the one-bit-per-octet descrambling (`dbit`), the record parser
  (`rec_bit`), the rate change's marker test (`marker_frame`), the
  script's offsets (`K_*`), and a comment word for word. So the client
  and its test peer share any misreading of the facts there, and the
  answerer-against-client tests cannot see it.
- **A-law: opt-in (`V90M_OPT_X2_ALAW`), our own answerer only** (D-C1). An
  A to mu to A transcoder simulated through linear leaves the call at
  48000 with no frame lost, as on the answering side (above).

## K56flex (calling)

- **Our own answerer only.** No K56flex server can be called today; the
  client (`modem/k56c`, 0.8.0) is tested against the library's own
  answerer in simulation (test_orig_k56) and open loop on one real server
  recording (Gough's `k56flex-48000`, information only: our V.8bis takes
  its CRe, CL and ACK(1) and its INFO1a flags K56flex, A-law; on the
  A-law file our receiver then finds its R1, its Js (`0x8990`) and its R2
  where the recording's facts put them, but not TRN2A's end, and ends
  `K56C_ERR_MARK`).
- **A digital (4-wire) path only**, as x2's client (above): the octets
  as the codec gives them, no echo canceller, equaliser or timing
  recovery.
- **Rates.** Our MP asks the highest rate code under `max_up_bps` whose
  levels sit 8 sigma of TRN1C's spread apart, and an upstream no faster
  than that measure of the line; the server's MP settles both.
- **Not implemented**: our rate renegotiation (the facts' client side:
  S 128, S-bar 16, TRN, MP until the server's MP) and our retrain (Tone B
  after silence); a server's renegotiation or retrain is not answered, and
  a downstream that loses more than 1 frame in 8 over 250 ms, or goes
  quiet (under RMS 64) for 250 ms, ends the call (`V90M_END_LOST`). The
  level test is needed: a silent line decodes as valid frames at 34000
  at every pad, 36000 at 0 and 6 dB, 42000 at 3 dB, 52000 and 56000 at 0
  dB, 58000 at every pad and 60000 at 0 and 6 dB. It covers every rate:
  the quietest valid 10 ms block of data has an RMS of about 2466 (the
  0.8.0 re-review's measure),
  against the threshold of 64. The plan's `reneg_down` and
  `client_retrain` are parked with them.
- **Paths not run against a server**: a Type 1 MP is taken by the
  client's MP receiver in a unit test only (`mp_type1`: built by
  `v34_mp_build`, its MP, MP' and E); our 4-point Phase 4 upstream (after
  a Js of `0x8990`) is **untested** (our answerer always sends `0x89b0`);
  the watch of MARK on both sign parities (for an R2 found a symbol off)
  is **unproven**: no test puts R2 a symbol off.
- **A-law: opt-in (`V90M_OPT_K56_ALAW`), our own answerer only** (D-C1):
  MICA's data sign (1 negative), as the answering side; a decoder with
  the sign the other way fails B1 and never reports data
  (`alaw_sign_wrong`).

## K56flex (answering)

K56flex (answering, experimental, off by default) connects to Motorola's
SM56 soft modem run under emulation, V.42 data both ways at 32000 to 52000
bit/s down and 31200 up, with no pad and with robbed bits; its decoder
takes our data at every rate, pad and robbed-bit pattern; not yet tried on
a Rockwell or Lucent modem.

- **Offered only** with `V90M_MOD_K56` and `V90M_MOD_V34`, answering, on a
  mu-law line. Not in the defaults; v90d does not offer it until the
  owner's line tests (`docs/history/k56-handover.md`).
- **A-law: not offered by default; with `V90M_OPT_K56_ALAW`
  (experimental, 0.8.0) at 0 dB only.** Without the option an A-law line
  sends no CRe and the call starts as without K56flex. With it: V.8bis
  (our CL's law octet A-law), Phase 2 (INFO1c 0x009, INFO1a 0x005), the
  whole training on A-law codes (the indices a real A-law server sent,
  measured from Gough Lui's k56flex-48000 recording: our mu-law tables'
  at 0 dB; R its own), and data on the A-law tables ("Included tables
  (K56flex)"): our mu-law indices as A-law codes, with a data sign bit of
  1 sent as a **negative** level (MICA's sense; our mu-law keeps SM56's,
  1 positive) and the shaping signs on the running sum of A-law values.
  - **Validated at 48000 / 0 dB only**, on Gough's recording: our decoder
    (k56enc, A-law, that sign sense) on its server channel gives B1 265
    of 265 ones after the descrambler's 23-bit warm-up and 16 V.42 frames
    with good FCS, 0 bad (our run, outside the repository: no recording
    goes into it). The other rates rest on MICA's tables alone.
  - **3 and 6 dB: refused.** MICA has no A-law training levels for them: a
    client's J24 asking one ends the call there (`V90M_END_K56_FAILED`,
    `K56D_ERR_LAW`).
  - **Not replayed into data.** In replay of that recording
    (`v90m-replay -a -k -L -s 4000`, the paired channels) our engine
    reaches the client's S and J24 (octet 00) and ends `K56D_ERR_NO_MP` at
    24.86 s, on the recording's open-loop effects (its server's echo, its
    4-point Js), as before the data tables.
  - **Our scrambler starts data at 0** (Ruling C4); Gough's server does
    not reset it at data start. Harmless: the client's descrambler is
    self-synchronising (23 bits).
  - **50000 / 3 dB ring order** differs between SM56 (ours, `5 4 3 6 2 1 0
    7 8 9 10`) and MICA (`5 4 3 2 6 1 0 7 8 9 10`), in both of MICA's laws.
    Ours is kept for both laws: no vector or recording settles it, and
    MICA's mu-law record differs from SM56 the same way, so it is not a
    law difference. Moot on A-law (3 dB refused).
- **The client's MP of type 1 (with precoding coefficients) is taken since
  0.7.6; the coefficients are not used.** They ask for precoding of a V.34
  downstream that K56flex has none of. Before 0.7.6 a type-1 MP was never
  taken and the call ended in Phase 4 (`K56D_ERR_NO_MP`). The one real
  Rockwell client heard (Gough Lui's k56flex-48000 recording, RCV56DPF)
  sends type 1 whatever our MP asks. In replay of that call our code still
  never reaches Phase 4, because the call is A-law (above); with the
  recording's open-loop effects taken out offline, the fix takes its MP
  and the call reaches data at 48000/28800 (simulation and replay only).
- **The false Tone B reversal check (0.8.0, spec K5) needs a window of
  one 40-sample block** between 12 ms after the caller's reversal and our
  own reversal: 191 - io_delay samples. With an `echo_delay` (our
  io_delay) above about 151 samples (19 ms) it is off, and a reversal is
  taken at once, as before 0.8.0. That holds for every V.34-family Phase
  2, a K56flex retrain's included.
- **Training lengths: SM56's by default; a real server's, experimental
  (0.8.0, `V90M_OPT_K56_REAL`).** Real servers (MICA, a Lucent ISI56128,
  Gough Lui's) send TRN1C about 16400, Js until the client speaks, TRN2A
  about 8300; ours are SM56's unused transmitter's (8448, 4 J words,
  16336). The option sends Gough's server's measured lengths (16416, Js
  until the client's S and 0.3 s more, 8320, TRN2B at least 4080). Both
  pass SM56 (`make test-k56-sm56`, RBS 0, 08, 24); no hardware client has
  been tried with either. The default stays SM56's until a live A/B (a
  Zoom 2948) says otherwise. Not implemented (spec K3.5): silence 2 as a
  constant non-zero level; Gough's server sent the zero code, as we do.
- **The included tables** (below, "Included tables (K56flex)") are SM56's
  as D-Modem published them. **Lucent clients are assumed to use the same
  tables;** that is unverified.
- **No renegotiation or retrain of ours.** `v90m_retrain` gives
  `V90M_ESTATE`, and the modem never starts a renegotiation: after a
  server's renegotiation SM56's data error rises tenfold and it retrains,
  and SM56 does not take a server's tone A as a retrain. So an upstream
  that degrades cannot be stepped down from our side: the watchdog ends
  the call (`V90M_END_LOST`).
- **The client's renegotiation: MP, MP' and E on 4 points** (V.34 11.6),
  as in V.34's and x2's rate changes: an assumption, confirmed by no real
  client. SM56 did not renegotiate in two calls of 120 s, so only the
  simulated client has renegotiated with it.
- **The client's retrains:** only its tone B in data mode, or in its
  renegotiation, is taken as a retrain. A client that gives up during a
  training (the first, or a retrain's) and retrains again is not
  followed: the call ends at that training's time limit
  (`V90M_END_K56_FAILED`). SM56 does that after about half of its own
  retrains. So "the third in a row ends the call"
  counts retrains each begun from data mode; they are forgotten once data
  mode has held 2 s (our own value: no source gives one). A retrain's
  Phase 2 must end within 9 s of the retrain's start (our own value), or
  the call ends. Only the simulated client has retrained with it.
- **A client that ignores our MP: x2's upstream only.** One that sends 64
  states, non-linear, expanded shaping whatever our MP asks is decoded
  (B1 retried under that configuration; only the simulated client has
  done it), and its data mode then costs about what x2's does: one such
  call per ARM926 box. Catching up after its B1 (3 stored points every 2
  symbol periods, about 110 ms, once per call) costs up to 1.28 M ARM
  instructions per 10 ms block, 10.5 ms of the box's CPU (122 M a
  second): with nothing else running, v90d's answers come at most 11.7 ms
  after their block, inside its 20 ms of prefill (the pump's deadline
  holds, with 8 ms to spare; V.42 or PPP work in those 110 ms eats into
  it; `pump_underruns` on the first live heavy call is the check). Other
  mixes (32 states, or some options only) are
  not tried and end as a wrong B1 (`V90M_END_K56_FAILED`).
- **K56flex version 1 is declined.** Our start-up is version 2's (from
  0.7.2 our CL offers both, 0x43); a client that selects version 1 (an
  early WebTV Plus) gets NAK(3) and V.34 or V.90, as without K56flex.
  `V90M_OPT_K56_V1` accepts it, experimentally: what version 1 differs in
  on the line is not known ([answering.md](answering.md), "K56flex
  versions").
- **Every caller hears our answer tone later.** V.8bis comes first (at
  least 400 ms of silence, CRe, the wait for CRd), so ANSam comes, against
  a call without K56flex: 1.790 s later for a caller without V.8bis,
  3.807 s later for a V.8bis caller without K56flex (CRd, no MS), 3.413 s
  later for an agreed K56flex client (measured in the simulator with
  0.7.1's CL; 0.7.2's 0x43 CL is one bit longer and adds 3 to 4 ms to the
  last two); a client declined for version 1 is on the agreed timing, 3.420 s
  with 0.7.2's CL (NAK(3) ends V.8bis where ACK(1) would; with 0.7.1's CL it sent
  no MS and was on the 3.807 s one); from 0.7.4 a V.8bis caller whose MS
  carries no K56flex block, leaves the modulation to V.8 and asks for
  ACK(1) gets it, and hears ANSam about 3.46 s later (3.464 and 3.470 s in
  the simulator; 0.7.3 sent nothing and went on at the MS's end). A caller
  that gives up in that time is not known; the live calls with K56flex
  offered, before v90d offers it, are to show it.
- **A line that answers with no ringing may meet SM56's blind-dial wait.**
  SM56 answers V.8bis only some 2 s after it dials; on the telephone
  network the ringing covers that. Our CRe comes 400 ms after we answer,
  so a client that is still waiting ignores it and connects V.34 or V.90
  instead. The SM56 harness answers 3 s after dialling.
- **A client in automode gets V.90.** SM56 with `AT+MS=K56FLEX,1` offers
  V.90 in its CM too, and V.8 gives it V.90 (V.90 wins there), as for any
  caller offering PCM while V.90 is offered.
- **The 31200 upstream has little margin behind a strong echo.** In the
  simulator, with the line's echo 6 dB too loud (the echo of our octets
  before a 6 dB pad), the 31200 bit/s upstream took bursts of errors at
  about 35 dB SNR: the V.34 receiver's margin with a strong hybrid echo,
  not a K56flex fault. V.42 recovers such bursts; a real line's echo
  decides. 0.8.0 F13 swept the shared receiver (`tools/burst-sweep.sh`: V.90's
  upstream and V.34 answering, 33-39 dB, echo -20 to -32 dB, 6 alignments,
  16 noise sequences): at the rate V.34's rule gives, no wrong bit in any
  of the 4032 cells; a step over it, bursts in 8 of 2016 V.90 cells. The
  rule's cap (K56flex's since line B) explains the burst; x2 still takes
  its client's ceiling (line E's E5), and a louder echo than -20 dB was
  not swept.
- **SM56's acceptance of our TRN2A depends on the harness's line model.**
  With some models of the analogue loop toward it, SM56 sends no MP after
  our TRN2A, and D-Modem's own server fails the same way under the same
  conditions (`tools/k56-peer/README.md`, "Known"). Whether a real client
  is as sensitive is not known.
- **The training is SM56's.** The real server of the recorded call sent
  other segment lengths (`docs/history/k56-facts.md`, "Recording"); whether
  a hardware client takes SM56's training, a 3-bit TRN1B and the
  16-level Js is not known.
- **Untested: K56flex begun in a V.34 retrain.** An agreed call that went
  V.34 (an unflagged INFO1c, or 3000 baud up) whose client flags its
  INFO1c in a later V.34 retrain gets our INFO1a flagged there and goes
  K56flex mid-call (`V90M_EV_RATES`). Designed, not driven by any test.
- **No calling (client) side.**

## V.92 Quick Connect (answering)

From 0.7.4.

- **Tested in simulation and live against BinModem and one Conexant modem
  (below) only.** The simulated
  caller (`sim/qca`) is written from the V.92 text. Live, on a local test
  server (docs/history/qc-live.md): BinModem's QC requests were accepted
  30 of 30, and short Phase 2 ran on all 19 calls with a PCM-upstream memo
  (mu-law and A-law). Recordings of real V.92 callers show that a U.S.
  Robotics 5686 sends a QC1a during our answer tone (two fixtures, and about
  half of the private recordings), but how the 5686 answers our QCA1d, QTS
  and ANSpcm has not been seen. No live run has shown our short-Phase-2
  recovery or a retrain after it to work; those are proven in simulation
  only.
- **A Conexant CX93001 did not connect with it up to 0.10.2.** It takes our
  QCA1d and QTS, answers ANSpcm (-15 dBm0; the other levels are not tried)
  with TONEq after 1.29 s, does the short Phase 2, asks for no DIL and sends its
  CPt before our Ri; we then sent no Ri, and 6 of 6 calls ended with
  `P2D_ERR_REV` (HT802, mu-law, December 2026; `test/fixtures/cxqc.raw.xz`
  is one). We now send Ri, and 6 of 6 calls with the same modem and box
  connected. No other modem's Quick Connect has been tried with it.
- **One Courier hangs up after a short DIL (0.9.0: -15 dBm0 by default).**
  A U.S. Robotics Courier V.Everything (supervisor 2.2.09, DSP 2.0.34,
  A-law, one line, December 2026) redialling with Quick Connect often asks
  for a DIL of two 66-symbol segments of Ucode 86. It stops sending 36 to
  40 ms after that DIL reaches it and then hangs up. It did so only when
  our ANSpcm was at -12 dBm0 (the default before 0.9.0); at -15 or -18
  it asked for the full DIL or took PCM upstream instead. In 90 redials
  at each level (two runs, one build each): 50 hung up at -12, none at
  -15. Its reason is not known and no other modem was tried live. V.92
  8.3.1 notes that some network equipment alters the channel in response
  to ANSpcm; whether the Courier or the VoIP path (a Cisco VG204 FXS port
  and Asterisk) reacts to the level here has not been separated.
  `v90m_cfg.qc_level_db10` -120 gives the old level.
- **A false QC1a is possible in one pattern.** A caller that sends no QC1a
  could still be taken for one if its signal holds, twice, at least 8
  marks, the character 0x55, one character with bits 0, 1 and 4 clear and
  at least 8 marks, the two characters equal. Tested not to happen: every
  CM our tests use at -9 to -43 dBm0, our own ANSam echoed at -6 dB under a
  CM, noise at -30 and -46 dBm0 over 20 seeds, start-stop text with one
  stop bit, QC1d, one copy only, two different copies, a character after
  the information one. The one pattern that is a QC1a by Table 2 (the
  characters U and D, ten marks, U and D again) is taken as one on
  purpose. The cost of a false one is a delay, not a lost call: QCA1d,
  QTS and ANSpcm go out, nothing answers, and V.8 starts again about 2.2 s
  after the QC1a was taken.
- **TONEq needs at least 100 ms of 980 Hz**, counted as 6 detector blocks
  of 10 ms and 40 ms more. A caller whose TONEq is shorter (BinModem's
  `BINMODEM_V92_TONEQ_MS` can cut it) is not heard, and the call falls
  back to V.8. V.92 9.2.1.3 has the caller hold TONEq (minimum 50 ms) until
  it no longer detects ANSpcm, and our ANSpcm continues until we take
  TONEq, so for a conforming caller the 100 ms floor is not a gap; only a
  caller that cuts TONEq on purpose is missed.
- **The 2 s of V.92 9.2.4.3 are counted at our port**, from the last
  sample of our QCA1d, so the line's round trip is part of them. By
  Figure 3 of V.92 a caller that did not hear ANSam for a second waits a
  second of ANSpcm before TONEq; ANSpcm begins 177 ms after QCA1d, so such
  a TONEq arrives at about 1.18 s plus the round trip, and a round trip of
  a little under 0.8 s fits (the Figure 3 worst case). In the simulator a
  TONEq beginning 1.90 s after QCA1d is taken and one beginning 2.10 s after is not
  (fallback).
- **A run of 980 Hz that began before the 2 s are over may finish after
  them.** It is followed to its end and taken, up to about 2.1 s after
  QCA1d (a run that began at 1.897 s was taken at 2.07 s). A TONEq that
  begins in the last 10 to 20 ms before the deadline has not yet shown
  a complete detector block when the 2 s end and is dropped: that is
  within 9.2.4.3, which asks for TONEq during the 2 s and leaves the
  rest to ANSam and V.8.
- **TONEq under a strong echo of our ANSpcm.** The echo is at 2100 Hz and
  can only hide the caller's 980 Hz, never imitate it. Since 0.8.0 the
  TONEq watch hears through a notch at 2100 Hz, and the block in which
  the echo's sign turns (every 451.5 ms at the line's delay) neither
  counts nor breaks TONEq's run (`modem/tonedet.h`, `tonedet_tick_less`).
  In the simulator (`test_qcsig` toneq_under_echo) TONEq at -9 to -30
  dBm0 under the echo at -6, -12 and -20 dB of ANSpcm (LM 0 and 3),
  delays 5, 60 and 300 ms, begun at six places against the turns, is
  taken within 114 ms of its start (432 runs; before, 144 of them were
  missed); in the whole call (`test_answer_qc`) the hybrid's echo at a
  linear gain of 0.7 and 1.0, which hid TONEq before, no longer does.
  The bound left: a TONEq under an echo louder than 0 dB of our ANSpcm,
  or one that begins before the echo of ANSpcm's first sample reaches us
  (no caller answering ANSpcm can), is not tested. Nothing but 980 Hz
  makes a block count: no false TONEq on the echo alone, nor on a V.8 CM
  at -9 to -43 dBm0 under it (-3 to -20 dB, every LM; 240 runs). How
  loud a real line's echo of our ANSpcm is has not been measured.
- **Short Phase 2's recovery takes 2500 ms** from our Tone B reversal,
  with no Tone A reversal or no INFO1a we can serve, before the full
  Phase 2 begins (9.4.1.2.2, 9.4.1.2.3). Our reversal comes 50 ms after we
  enter the state, not 50 ms after Tone B began, so at most about 50 ms
  later than the minimum. The simulated caller, on a reversal that never
  comes, goes to the full Phase 2 instead of 9.4.2.2.2's retrain.
  INFO1a naming 3429 symbols a second (we do not receive it) is treated as
  none; the simulated caller's own 3429 path is not known to work.
- **One kept PCM-upstream offer.** A first start-up after TONEq that does
  not reach data mode keeps PCM upstream on offer for one retrain, on the
  ground that a caller's stored parameters, not the line, are the likely
  cause. The cost, when the line is the cause, is one more failed
  start-up before 0.7.3's rule (bit 70 cleared, V.90) applies. A fallback to
  V.8 does not use it up, and a failure in data mode does not use it.
- **Only mu-law and A-law lines through the simulator.** QTS and ANSpcm are
  law-specific codewords, checked codeword by codeword against the
  simulator's own generator for both laws; the ANSpcm table is generated
  from the formula of V.92 8.3.1 and compared with the printed tables
  (2408 of 2408 entries).
- **Not implemented:** QC2a in V.8bis, QC1d, modem-on-hold, the calling
  side. A QC1a with WXYZ 1111 is ignored, and V.8 decides.

## HST (answering)

The answering branch, channel reversals, rate changes and the watchdogs
shipped in 0.7.0. The figures below were measured against `sim/hstcall`
only. A USR Courier V.Everything has since called it on the bench and
reached data mode (`CHANGELOG.md`); no other real HST modem has.

- **W, the wait after ANSam, is 650 ms, and up to 2000 ms while the back
  channel's band holds energy** (`HST_W_MS`, `HST_W_MAX_MS` in
  `modem/hst.h`; decision 25 and the Task 13 ruling, the cap raised from
  that ruling's 1500 ms to the controller's ceiling of 2000 in Task 18's
  fix round). `make hst-wsize` (`rig/hst_wsize.c`) runs `sim/hstcall`
  against the answerer and times the detector of ANS_HST_WAIT from the
  wait's start. hstcall starts its back channel 30-45 ms after our answer
  tone stops; the firmware's caller starts "once the tone has stopped" (BF
  §1, [FW]) with no figure. What reaches us later than that is the
  caller's turn-around plus the round trip of our tone and its back
  channel: a VoIP path's jitter buffers, and the host's block latency (a
  host that processes 4000-sample blocks adds 500 ms, as
  `test_answer_hst` `block_size` does). So each line runs again with the
  caller 50 to 500 ms later [OURS: the bound]. The lines: 450 and 300 bit/s
  at -9 / -26 / -43 dBm0, +-7 Hz, +-100 ppm (24 a speed); one 20 or 40 ms
  dropout 100-300 ms into the preamble at +-7 Hz (84 a speed); a 300 Hz
  4th-order high-pass, a line's lower edge (4 a speed); and (0.7.3) a
  Courier's back channel as recorded (hst-facts.md `Back channel`, [REC]):
  450 with a 17-symbol preamble at -6 / -9 / -12 dBm0, the four offsets,
  two seeds (24): 1736 lines. The latest detections, ms from the wait's
  start (0.7.3, with the back receivers' baseband rescaled when the carrier
  comes; 0.7.2's figures where they differ in brackets):

  | caller later by | 450 levels | 300 levels | 450 dropout | 300 dropout | 450 edge | 300 edge | 450 Courier |
  |---|---|---|---|---|---|---|---|
  | 0 ms | 430 | 690 | 690 | 1440 | 860 | 580 | 410 |
  | 50 ms | 940 | 1400 | 740 | 1060 | 900 | 630 | 740 |
  | 100 ms | 650 | 1400 | 790 | 1110 | 940 | 700 | 940 |
  | 200 ms | 690 | 970 | 890 | 1220 | 1060 | 800 | 680 |
  | 300 ms | 1230 | 1510 (1040) | 990 | 1740 | 1140 | 880 | 940 |
  | 400 ms | 940 (950) | 1400 | 1090 | 1410 | 1240 (1260) | 980 | 950 |
  | 500 ms | 940 (950) | 1850 | 1190 | 1510 | 1360 | 1080 | 950 |

  (A lock lost and won again in the acquisition makes the latest jump: it
  is not monotonic in the delay.) The slack of a line is the time from its
  detection to the end of the wait that would have applied to it: the
  first ms from W on without the energy stage, or the cap. Lines with less
  than 100 ms of slack (missed included), of 1736 (0.7.3; 0.7.2's 1568
  lines without the Courier's gave 466 450 249 233 36 20 at a cap of 1500,
  464 448 240 224 16 0 at 2000, the same least slack):

  | cap | W 400 | W 450 | W 500 | W 550 | W 600 | W 650 ... 1000 | least slack at W 650 |
  |---|---|---|---|---|---|---|---|
  | 1500 | 516 | 500 | 276 | 260 | 39 | 23 | -350 (missed) |
  | 1600 | 514 | 498 | 266 | 250 | 29 | 13 | -250 (missed) |
  | 1700 | 513 | 497 | 265 | 249 | 19 | 3 | -150 (missed) |
  | 1800 | 513 | 497 | 265 | 249 | 19 | 3 | -50 (missed) |
  | 1900 | 512 | 496 | 264 | 248 | 18 | 2 | 50 |
  | 2000 | 512 | 496 | 264 | 248 | 16 | 0 | 150 |

  W 650 with a cap of 2000 ms is the least pair that leaves every line
  100 ms or more (0.7.3: the Courier's lines too, so W stays); the least is 150 ms (the 300 bit/s caller at -26 dBm0 500
  ms late, found at 1850 ms). The cap is at the ceiling the controller set
  (2000 ms): a caller slower than 500 ms, or a dropout later in a slow
  start, can still meet it. W 400 leaves lines short at any cap, since
  their energy stage is not yet there when the wait ends. With the first
  choice, W 700 and a cap of 1500 ms, the slack was 10 ms on the clean
  300 bit/s lines and 60 ms under the cap with the caller on time, and a
  later caller fell to V.22bis. Every line here is found through the
  extension once past W: the energy stage holds while the back channel is
  there, and a dropout of up to 40 ms never broke it.
- **W's cost to callers without V.8:** a V.22bis, V.21 or Bell 103 caller
  is answered up to W later than without HST, only where the host offers
  HST and has linked an endpoint (`test_answer_hst` `legacy_unchanged`:
  the same modulation, rates and data, connected 650, 620 and 650 ms
  later; with W at 700 ms it was 700, 670 and 700, at 450 ms 450, 420 and
  450, at 400 ms 400, 370 and 400). None of them puts energy in 250-500
  Hz, so none waits past W; a caller with dial tone or hum on its line
  might, up to 2000 ms. Callers that send CM or AA are answered sample for
  sample as without HST.
- **HST through the V.42 XID** (`V90M_OPT_HST_XID`, 0.8.0), each value
  tagged as in docs/history/hst-facts.md: our V.22bis transmitter on at
  most `HST_XID_CUT_MS` (100 ms, [REC]: the real answerer's ~90) after
  the commit, until the endpoint is between frames; `HST_XID_GAP_MS`
  (935 ms, [REC]) of silence from its stop to our first AB symbol; the
  Courier's training `HST_CR_AB` 72 and `HST_CR_TRN` 200 symbols (3096 at 12000
  and 14400, [IM]) at `HST_XID_OPEN_CODE` 4 (9600) ([REC]);
  no back-channel lock `HST_XID_BACK_MS` (3000 ms, [OURS]) after our
  first AB: `V90M_END_HST_FAILED`; the caller's V.22bis carrier off
  `HST_XID_CD_MS` (60 ms, [OURS]) while our set is offered: the commit
  (its DM lost); `V42EC_XID_COMMIT_MS` (3000 ms, [OURS]) from our
  set-bearing response to the DM or that carrier loss, past it declined.
  The carrier trigger comes some 280 ms after a lost DM on the test line
  (the caller's 113 ms, the line, our V.22bis carrier detect's ~85 ms,
  then 60); the gap is then counted from where the DM would have ended
  (shorter by `cd_run`, `HST_XID_CD_REL_MS` 85 ms [OURS, measured] and
  `HST_XID_DM_OFF_MS` 113 ms [REC]): our AB 848 ms after the caller's
  carrier off, as after a DM (849). Our back lane locked 280 to 450 ms after the caller's back
  channel began in simulation (0.7's receiver; the recording's 450 lane
  locked 295 ms after its start in replay). Measured against
  `sim/hstxid` and the public recording only.
- **The forward channel sends 48 symbols of scrambled ones after each of
  our trainings before the first data bit** (`HST_ONES_N`, [OURS], V.17's
  segment 4 length): `sim/hstcall`'s receiver enters data only on random
  points, and without them our first frame after the training (our LR)
  was lost, which cost a T401 (about 2 s) on every call.
- **The back channel's presence, for the 5 s watchdog, is a back
  receiver's lock,** not its carrier detect: our own forward signal's echo
  holds the carrier detect on with no back channel (the Task 13 review).
- **The back channel's bits go on through our retrains** (the forward
  channel alone trains): the endpoint gets them while data is stopped at
  the API.
- **Our own echo, holding the forward channel: about 12 dB of margin in
  data, 3 dB while we train.** The spec's real-line corner is our forward
  signal at -10 dBm0 coming back at 6 dB echo return loss (-16 dBm0, 17 dB
  over a back channel received at -33 dBm0, with white noise 20 dB under
  it). With the real forward transmitter (`hst_ftx`, data at 14400) as
  the echo, `test_hst_back` `echo_fwd` gives no bit in error and no loss
  of lock at both speeds (2 x 20000 bits a speed); with `HST_VERBOSE` it
  lowers the ERL a dB at a time over 4 lines (+-7 Hz, +-100 ppm), 80000
  bits a step: none in error down to -6 dB ERL (echo -4 dBm0, 29 dB over
  the back channel), the first errors at -7 dB (8 at 450, 3 at 300) and
  -8 dB (239, 70), never a loss of lock. That margin is our pulse's: it is
  some 40 dB down at 400 Hz and below (V.32's pulse, the Task 13 stand-in,
  failed at 13 dB less echo). A whole call (`tools/rec_hst -e ERL -b -33
  -n -53`, our level -12 dBm0, 6 seeds a step) is tighter while we train:
  the caller's LR arrives during our long training, and its AB (600 Hz
  and 3000 Hz) costs the back receiver its lock where data does not. Up
  to 1 dB ERL (echo -13 dBm0, 20 dB over the back channel) every call
  reaches 14400 at the same time as on a clean line; at 0 dB the 300
  bit/s calls (6 of 6) and 2 of 6 at 450 lose the LR once, and MNP's
  resend puts data 2.3-2.7 s later; the calls still come up. Measured
  against `sim/hstcall` and our own transmitter, not a real line.
- **A lasting level drop of the back channel keeps its lock** (the Task
  13 review's N1, settled in Task 23). Before, a drop of 12 dB or more
  for good lost the lock 140-160 ms after it (the fade rule took the drop
  for the back channel's end) and found it again 0.2-1.1 s later; MNP
  resent what was lost. Now, when a fade has run long enough to lose the
  lock (11 symbols at 450, 8 at 300), its last 8 (450) or 5 (300) symbols
  are looked at: steady (the strongest at most twice the weakest's power)
  and on the decision grid but for one at most, they are a step, the
  symbols' mean is taken from them and the lock kept; noise alone passes
  that 1 time in 10^5 at 450 and 1 in 550 at 300 (then held until the
  quality rules end it, a few symbols' bits wrong). `test_hst_back`
  `lasting_drop`: 12, 15 and 20 dB down for good (30 dB SNR before, +7,
  -7, +3 Hz, +100 ppm, 8 seeds), the lock held on every line, at most 40
  wrong bits, at both speeds; the dropouts (`fades`, 100 ms off: lock
  lost, no wrong bit) as before. A whole call (`tools/rec_hst -p 450|300
  -x -12@1000` and `-20@1000`, 2 seeds): no loss of lock, and the answerer
  gets 832 octets in 19 s at 450 and 576 at 300, an undropped line's.
- **Rate changes by marks (0x3R, Task 22a, the DSP half; the policy
  follows):** our transmitter sends 36 symbols of ones at the old code and
  36 at the new, its scrambler, differential and trellis encoders running
  on (`hst_ftx_marks_switch`); our receiver, armed (`hst_frx_arm_switch`),
  waits for 24 symbols of decoded ones, decodes the new code as well from
  where they end (the last 24 points again, then at most 48 symbols of
  both), and switches on 24 symbols of ones at the new code, its
  descrambler and differential memory taken from the last of the old
  code's ones. Nothing is adapted from 8 symbols of ones on until the
  switch: fed the old code's decisions on the new code's points for 20-odd
  symbols, the carrier loop was kicked and the data after the marks lost
  for 200 symbols (46 of 144 switches in a sweep of every pair of codes 3..6
  at 30, 26 and 22 dB, 4 seeds each; with the hold, 2 of 144, both at 22 dB
  to 14400, under 14400's 23.5 dB). Codes 3..6 only: with 4800 on either
  side the transmitter trains instead. Armed, S or S-bar for 16 symbols (a
  training instead of the marks, as BinModem does) or 2 s without a
  switch gives the acquisition at the new code (`test_hst_fwd`
  `marks_switch`, `marks_missed`). Never run against a real HST modem: R2
  (spec, "Evidence") is to show where the new rate starts.
- **"Good" for the upshift** (`hst_good_mse`, `make hst-thresh`): our
  receiver on v32line, a long training on a 40 dB line, then white noise
  added to the SNR (against the signal at the receiver, 0-4 kHz), runs of
  20 s of data each until 2 000 000 bits or 200 errors a point (a lost
  lock counts as 200), going down by 0.5 dB to the second point over
  1e-5:

  | code | rate | SNR at BER 1e-5 | the receiver's error 3 dB above | `hst_good_mse` |
  |---|---|---|---|---|
  | 3 | 7200 | 13.5 dB | -17.95 dB | 1051 |
  | 4 | 9600 | 16.5 dB | -20.86 dB | 538 |
  | 5 | 12000 | 21.0 dB | -25.28 dB | 194 |
  | 6 | 14400 | 23.5 dB | -27.42 dB | 119 |
  | 7 | 16800 | 26.5 dB | -29.97 dB | 66 |

  Near the crossing the errors come as events (a burst, or a lost lock),
  not as a smooth curve: at 12000, 20.5 dB had 26 errors in 2 000 000 bits,
  20.0 and 19.5 none, 19.0 a lost lock. The crossing is taken at the
  first point over 1e-5 going down, so it errs high. The receiver's error
  follows the line: -28.3 dB at 27.5 dB of SNR, -30.7 dB at 30.5 dB.
- **The forward receiver in long calls** (`test_hst_fwd` `long_drift`;
  the full set `make hst-drift`). Until Task 22c the data mode's gain loop
  and the equaliser drifted apart on a noisy line: the loop held the
  points' power at the set's, the equaliser (least squares) at the set's
  less its error's, and nothing fixed the scale between them, so the gain
  climbed and the taps shrank with it (7200 at 19 dB: +4.9 dB in 60 s;
  300 s at codes 3..6, 1 and 3 dB over BER 1e-5: 5 of 8 calls lost the
  lock, at 31 to 130 s). The loop now leaks back to the gain as last set
  (0.85 s) and stays within 1 dB of it; the slow scale is the
  equaliser's. The same 8 calls: no lock lost, no error in 300 s, the
  gain within -0.83..+0.63 dB of its value at 10 s, the receiver's error
  at the end within 0.2 dB of a frozen gain's. Short calls are unchanged:
  `test_hst_fwd`'s 23 earlier cases print the same, level steps of -3..+6
  dB at 9600 and 14400 (8 seeds each, a scratch sweep) fail 3 of 96 before
  and after, and `make hst-thresh` again gives the crossings above.
  The thresholds' runs of
  20 s were chosen to keep the drift out; they are kept.
- **The forward receiver's first training and the band's lower edge**
  (Task 23b and its fix round; `test_hstcall fwd_edge`, `test_hstcall
  sweep [SEEDS [v17|long [HZ [PPM]]]]`, `sim/v32line`'s `edge_*`). The
  first training starts from a matched filter; a line's high-pass near 600
  Hz (channel banks, ATAs) bends the phase where the forward band starts
  (500-700 Hz). The edge model is Butterworth only (high-passes of even
  order, and a second-order all-pass): elliptic or Chebyshev filters, with
  more phase ripple near the corner, are not modelled, and neither are
  real ATAs' or channel banks' filters, nor a real Courier's pulse (we
  assume the sharp one).

  Before (one start, our pulse's matched filter), codes 2..6, our pulse and
  V.17's 25 % roll-off, hstcall's long training and V.17's, 5 seeds, a
  mu-law line at 30 dB, no offset: phase alone (an all-pass, 0.5 to 3 ms at
  600 Hz over 1800's) never failed; a high-pass of order 4 never failed
  from 300 to 650 Hz; of order 10 it failed at 550 Hz (39 and 45 of 50
  passing, our pulse and V.17's) and nearly always at 600 Hz (5 and 8 of
  50), the error stuck near -4 dB.

  Now the receiver measures, over the first 128 training symbols, its own
  pulse's matched filter and that pulse's through a 550 Hz 6th-order
  high-pass, by the spread of each one's point power, and starts again
  from the second unless its spread is 1.25 times the first's or more
  (`mf_choose`; the rule leans to the second start). The restart takes
  AB's symbol timing later by `HST_FMF_AB_SHIFT` (0.45 symbol): the second
  start's own high-pass reads AB's two tones that much early. Without it
  (Task 23b as first committed) a caller's clock 100 ppm slow moved the
  timing the rest of the way out: on steep edges 3 to 34 % of first
  trainings failed (below). A scratch probe of the restart's timing
  showed the failures on the early side: 0.12 to 0.38 sample earlier than
  AB's reading failed up to 61 % of a cell at -100 ppm, while 0.12 to
  1.75 samples later failed at most 2 of 80 at -100, 0 and +100 ppm
  (the shift, 1.5 samples, sits inside that).

  Failures out of 80 a cell (codes 2..6, both shapes, both trainings, 4
  seeds; failure = no data, or a bit in error in the first 2000 or so;
  scratch grid, the same `sweep_one`), before this round and now:

  | Hz, ppm | hp 525/10 | 550/10 | 575/10 | 600/10 | 550/6 | 625/6 | 500/8 | 525/8 | gd 3 ms |
  |---|---|---|---|---|---|---|---|---|---|
  | 0, 0 | 0 / 0 | 1 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 1 / 1 | 2 / 1 | 0 / 0 |
  | 0, +100 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 5 / 5 | 4 / 4 | 1 / 1 |
  | 0, -100 | 11 / 0 | 7 / 0 | 8 / 0 | 2 / 0 | 0 / 0 | 32 / 0 | 1 / 1 | 0 / 0 | 0 / 0 |
  | +7, -100 | 10 / 0 | 27 / 0-1 | 13 / 0 | 4 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 |
  | -7, +100 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 7 / 7 | 78 / 78 | 0 / 0 | 0 / 1 | 0 / 0 |
  | +7, +100 | 0 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 3 / 3 | 0 / 0 | 0 / 0 | 0 / 0 | 2 / 2 |
  | -7, -100 | 12 / 0 | 3 / 0 | 0 / 0 | 0 / 0 | 0 / 0 | 74 / 74 | 0 / 0 | 6 / 0 | 0 / 0 |

  (+7 Hz, -100 ppm at 550/10: 0 or 1 of 80 between runs of the grid.)
  No edge, hp 500/4 and hp 300/10: 0 at every offset, before and now.
  What is left:
  - 550 Hz order 6 with the carrier 7 Hz off and the clock +100 ppm: 7
    and 3 of 80. The rule keeps our pulse's start there (its spread
    ratio 1.26 and up, the review's measure), and it fails as it did
    before Task 23b.
  - 625 Hz order 6 with the carrier -7 Hz off: AB is never heard (74, 78
    of 80), and the same at 625-650 Hz of order 10 and 650 Hz of order 6
    and 8 with no offset (a 3-seed scratch sweep: 240 of 240). The 600
    Hz tone is too far down for the detector, so there the margin's edge
    is AB, not the training; such a cut also takes the bottom of the
    forward band.
  - 500 and 525 Hz of order 8, and the all-pass at 3 ms: a few single
    misses, none of them switching, the same before and now.
  - Pure group delay is the closest call on a line with no high-pass: at
    3 ms and 20-22 dB the second start's spread is 1.53 times the first's
    (the review's sweep; the rule switches under 1.25). The 0.5-3 ms the
    brief asked for are covered; more delay than that is not measured, and
    there a switch would hurt: started from the second filter with AB's
    timing as read, the 3 ms line failed 68 to 103 of 160 (the review's
    control).
  - Noise: the review swept 18-30 dB with offsets (11 200 runs); no line
    without a steep edge ever switched (the largest spread ratio 3.3 at 18
    dB with no edge), and on steep edges the choice held at 18-22 dB.

  Lines with no edge, and every existing case, train exactly as before
  (the second start is never chosen: only test_hstcall's golden output
  changed, by fwd_edge's lines).
- **"Good", read at the rate in force** (Task 22b; `test_hst_fwd
  upshift`, which `make hst-thresh` runs after the sweep). The policy asks
  for code c while running at c - 1, so it reads `hst_good_mse[c]`, a
  figure measured at c, off a receiver at c - 1. On the line where c is
  good (its SNR of BER 1e-5 + 3 dB), 4 runs of 20 s each, the receiver's
  error at c - 1 and at c:

  | up to | line | error at c - 1 | error at c | `hst_good_mse[c]` |
  |---|---|---|---|---|
  | 3 (from 4800) | 16.5 dB | 1038 (-18.00 dB) | 1053 | 1051 |
  | 4 | 19.5 dB | 539 (-20.85 dB) | 538 | 538 |
  | 5 | 24.0 dB | 201 (-25.14 dB) | 195 | 194 |
  | 6 | 26.5 dB | 117 (-27.47 dB) | 118 | 119 |
  | 7 | 29.5 dB | 67 (-29.93 dB) | 66 | 66 |

  The error is the line's, not the code's (within 0.13 dB), so the table
  is used as it is, read at c - 1: no table per code. But "good" is
  90 % of the time, and the error over 256 symbols swings about its mean:
  at the line of each threshold the receiver is under it 24 to 61 % of the
  time, and 1 dB higher 93 to 100 %. So an upshift comes on lines 1 dB
  better than its definition.
- **The rate policy** (`modem/ans_hst.c`; spec "Rate changes"; hst.h
  `HST_UP_MS` ...). Holding the back channel: an upshift every 10 s at 90 %
  good, none within 10 s of a downshift; one agreed rate lower on 15
  frame errors (the endpoint's `rx_bad`: bad FCS, too long, not parsed)
  within 10 s of the first, or on 3 failed retrains within 10 s of the
  first. A retrain fails when the receiver is not in data at its rate 4 s
  after the request left (`HST_RC_BOUND_MS`; not counted while the
  request waits in the mailbox), when its training ends without data
  (TRAINFAIL), or when it loses the data mode it reached within 2 s
  (`HST_RC_HOLD_MS`); a failed one is asked again at the same rate. The
  receiver losing data mode by itself with the carrier there (UNLOCKED,
  TRAINFAIL) is a retrain at the rate in force. At 15 dB SNR from 12000
  (`test_answer_hst` `fallback`): three retrains at 12000 fail (data, then
  the lock lost within 0.5 s), then at 9600 the same, then 7200 holds;
  10 s from the noise to 7200, 7 retrains. At 15 dB a short training at
  7200 fails three times in a row on about 2 lines in 5 (seeds 2206-2225:
  9 to 12 of 20 end at 7200, the rest go on to 4800), before Task 23 as
  after it: the training's start, not the policy. At the lowest agreed
  rate, 3 failures within 10 s end the call `V90M_END_RETRAIN_FAILED`
  (`retrain_failed`: 9600 alone agreed, 3 dB SNR, the end 6.6 s after the
  noise). A retrain that holds data over 2 s is a success, so a line that
  unlocks every few seconds retrained at one rate for ever (the Task 22b
  review's M2): now each retrain for a lost data mode (UNLOCKED, TRAINFAIL,
  NOCARRIER with the carrier back) counts in a 30 s window opened by the
  first (`HST_CY_N`, `HST_CY_MS`), and the 4th asks one agreed rate lower,
  or at the lowest ends the call likewise (`unlock_loop`: 10 dB SNR for
  0.8 s every 4 s at 12000: 3 retrains there, then 9600, 3 more, the end;
  18 retrains at 12000 in 70 s before). Untested against a real HST: what
  a Courier counts as good, and whether it retrains or marks (R2).
- **Watchdogs, cleardown and the end codes** (Task 23; spec "Retrain,
  watchdogs, cleardown and end codes", [OURS] each). Holding forward, 5 s
  without either back receiver locked ends the call `V90M_END_LOST` (5.0
  to 5.3 s after the caller's carriers stop). Holding back, 1 s without
  the far modem's forward signal (`hst_frx_alive`: the receiver hearing
  AB, or in training or data with the guard's output not under -48 dBm0
  nor 10 dB under its level for 20 ms) asks 0x2R at the rate in force;
  5 s takes the forward channel back with a short training (a retrain),
  and the first rule follows: LOST 10.0-10.3 s after the caller went
  (`back_silent`), also with a reorder tone (480 + 620 Hz, -24 dBm0 each)
  or white noise at -40 dBm0 on the line after it; a caller gone at our
  switch to the back channel: taken back after 3 s, LOST at 8 s. No call
  stays up without a far signal for more than 12 s. Until audit 2
  (HST-B1) the watchdog took any power over -45 dBm0 outside training
  and data for the far carrier, and the forward receiver's AB detector
  started from the last AB's tones, so it could start a training on
  noise: with the tone or the noise the call went on 61 s and ended
  `V90M_END_RETRAIN_FAILED`. A dropout over 200 ms in data ends the
  forward receiver in NOCARRIER (Task 16's hold); the carrier back without a training, our
  0x2R at once. The far end's LD (`far_ld`) ends the call
  `V90M_END_CLEARDOWN_FAR` when its carrier goes (the back receivers' lock
  lost within 300 ms; the forward carrier within 100 ms) or 2 s after our
  endpoint had it. Ours: the host releases the endpoint (LD 255), waits for
  `v90m_ec_tx_busy` 0 (at most 1 s), then `v90m_cleardown`; with MNP up the
  host's bits go on 30 ms holding forward, 200 ms holding back, then both
  carriers stop (`ours`: the caller has the LD both ways). `tx_busy` is 0
  from the LD's closing flag's first bit: a host that stopped the modem
  then would cut the flag (the caller saw an abort at 450 bit/s; Task 23
  found it). Every end has its `v90m_get_diag` error: `ANS_ERR_HST_LINK`
  (no MNP link in 15 s), `ANS_ERR_HST_CARRIER` (the watchdogs' LOST),
  `ANS_ERR_RETRAINS` (RETRAIN_FAILED), 0 for an orderly cleardown.
- **A dropout in a long AB starts the forward receiver** (0.7.3, the
  review's M1): the AB stage starts the receiver when AB ends after 16 ms
  (`HST_FRX_AB_MIN_MS`, a Courier's 72-symbol AB), and a silent dropout in
  a long AB ends it too: the receiver starts in the gap. Over a sweep of
  our 180-symbol AB with a dropout of 5 to 40 ms at 40 to 76 ms into the
  training (codes 4 and 6, 208 cells x 6 line variants), runs that reach
  data clean went from 661 (0.7.2, which restarted AB and often never
  started) to 1080 of 1248, but runs that reach data with a burst of bit
  errors from 3 to 118: 10 ms dropouts at 52 to 58 ms enter data at some
  139 ms with errors MNP takes back. Requiring AB to end into CD (power
  held) would give the gain up with the burst; holding the AB count
  through a short power drop instead is for 0.8.0.
- **AB louder than the data** (the Task 16 review's Minor F): the forward
  receiver's level, against which a fade or a loss is judged, is taken
  again where data mode begins, so a far end whose AB is up to 4 dB over
  its data loses nothing (`test_hst_fwd` `ab_loud`: AB 4 dB over, then a
  6.5 dB step down in data, kept; from AB's level it was a carrier loss).
  Our training itself (Task 23e) now takes the level again from the
  training's own points: qamrx's gain is set from AB's power; when 5 or
  more of the last 8 points are off and their power stays over 3 dB off
  A..D's for 8 symbols, the next 16 symbols' power sets the gain again
  (the equaliser's line and the points scaled by the root of the ratio; at
  most 4 such measures a training, each taking the level or not); the carrier's level starts 6 dB under AB's (the
  relative clamp 16 dB under AB) and is taken again then. Before, the pass
  edge was AB 3 dB under to 5 dB over the rest: 6 to 9 dB over gave
  TRAINFAIL (every point off the 4, nothing adapted), 10 dB and more
  NOCARRIER (the clamp 10 dB under AB's level), 4 dB under TRAINFAIL. Now
  `test_hst_fwd ab_sweep` passes every cell from AB 8 dB under to 14 dB
  over, codes 2..6 (3 seeds, 30 dB; 2 seeds at +7 Hz -100 ppm). On a 20 dB
  line, code 5 (the Task 23e review, 30 seeds): with AB 4 and 5 dB over
  the data, 18/30 and 25/30 pass, against 30/30 for BASE (no re-take, the
  points starting smaller: a smaller equaliser step) and 24/30 at equal
  levels; a re-taken training matches an equal-level one only from about
  6 dB off (10 seeds: 5..8 of 10 from 6 dB on, 8 at 0 dB). The training's
  own scale on a noisy line is untuned. Unchanged from BASE: AB 2 to 3 dB
  quieter than the data fails code 5 on a 20 dB line (10 seeds: 0/10 at
  -2 and -3 dB, before and after).
  Limits: measured on our own caller only, a real Courier's AB level
  against its data is unknown; a level 3 to 5 dB off that leaves the points
  on the 4 is not taken (the equaliser takes it, a slower training at code
  2); a level step of 10 to 16 dB later in a training is not clamped (a cut
  under -48 dBm0 still is); its points are off and nothing adapts on them.
- **The level-step residuals** (a 6.5 dB drop at 14400 on a 30 dB line
  loses the forward receiver's lock on about 15 % of calls: 6 of 40 seeds,
  the Task 23e review; Task 16 had counted about 5 in 96 over a mix of
  steps and rates; 14400 recovering slowly from some 100 ms
  dropouts): left as they are. An UNLOCKED is now a retrain at once (0x2R,
  counted as above), and a slow recovery keeps data mode while MNP
  resends. `levels` (`test_answer_hst`: -9 to -33 dBm0, +-100 ppm, 25 dB,
  60 s each with 25 reversals and 5 rate changes) delivers every octet at
  every level with no retrain beyond those asked.
- **Frame errors** are the endpoint's broken frames alone: hst-facts
  (P2:538) also counts 50 ms blocks of fill characters, which the spec
  narrows to CRC failures.
- **An attention superseded** (v42/mnp.c, [OURS], a departure from Annex
  A's "sent again every T401 until its LNA"). Holding back, a failed
  retrain's next 0x2R/0x3R replaces ours still waiting for its LNA, V(SA)
  moving on without it: that LNA comes on the forward receiver that
  failed, and waiting for it ran to N400 and the link's end. It does so
  only on evidence that the far end has the LN: the pump saw the
  holder's training for it (`ln_acted`, set only for the pump's own
  request and cleared at every LN sent, the endpoint's cap and reversal
  requests included), or it has gone twice (both lost on the healthy back
  channel: p squared). Sent once only, it is sent again at once, ahead of
  the new request, and superseded once that copy has gone: not at its
  T401, which holding back is 11 s at 450/9600 and more at 300 (our
  transmit rate is the back channel's), well over the 4 s bound (that
  bound does not run while the request waits; the wait itself is bounded
  next). The failure mode if the guess is wrong: our N(SA) one ahead of
  the far V(RA), so the far end acknowledges every later LN, a 0x1R too,
  and acts on none, for the rest of the call (`v42/test/test_ec_hst`
  `attn_lost`: our LN lost, then a new request: both reach the far end in
  order; the rule without the evidence fails it so). Task 23 and the
  interop runs (R2) watch for a far end that acknowledges attentions and
  does nothing.
- **A request behind our own 0x1R** (the final review's m2; `hst.h`
  `HST_RC_UNTAKEN_MS`, [OURS]). The supersede above covers 0x2R/0x3R
  only: while our 0x1R waits for its LNA, holding back, the endpoint takes
  no request of the pump's. Such a request untaken for 3 s counts as a
  failed retrain (an 0x2R: asked again, 3 failures then one agreed rate
  lower, at the lowest the end) or is dropped (an 0x3R). A far end that
  never acknowledges our 0x1R thus ends the call with
  `V90M_END_RETRAIN_FAILED` some 9 s an agreed rate after our first
  request (45 s from 14400 with five rates agreed; `test_answer_hst`
  `retrain_untaken`), where before the request waited for that LN's N400
  x T401, some 2 min at 450 bit/s. The cost: a far end that delays its LNA
  to our 0x1R by 3 s or more (an LNA lost, resent at T401) while our
  receiver asks for a retrain steps the rate down for nothing; never
  seen in simulation. When the LNA does come, our reversal wins (audit 2
  HST-B2): the far end has stopped its forward carrier for our training,
  so the request pending (or a holder's change being followed) is
  withdrawn and we switch at once (`test_answer_hst` `rev_ours_pending`:
  the host's `v90m_retrain` while our 0x1R waits; the switch at the LNA,
  2 reversals counted at both ends). Before, the request blocked the
  switch until the 5 s watchdog took the forward channel back (a retrain,
  5 s without data, the reversal counts apart). Still open, on the MNP
  side: the endpoint takes the request into an LN in the same poll that
  hands the LNA over, so that LN (our 0x26 there) still goes to the far
  end after its switch; `sim/hstcall` ignores an LN while it holds the
  back channel, and what a Courier does with one is unknown.
- **Receive throughput while the caller holds the fast channel** (Task 24
  run 4: some 700 B/s from BinModem at 14400 after its reversals, no
  frame lost or sent again). MNP's window, not a fault: the far sender
  may have k LTs of N401 octets unacknowledged, k 8 and N401 64 by default
  (`mnp.k`, `mnp.n401`, `mnp.opt` 2), 512 octets, and every
  acknowledgement (LA) crosses the 450 or 300 bit/s back channel: 11
  octets with flags in the standard layout, 195 ms at 450 bit/s; 6, 107
  ms, streamlined. Simulated (`sim/hstcall` holding the fast channel at
  14400 after its reversal, a full backlog, we send nothing; 20 s; a
  scratch harness over `test_answer_hst`'s line, not a committed test;
  hstcall sends no parameter 8, so these LAs are the standard layout's):
  867 octets/s with the 450 bit/s back channel, 726 with 300, against
  some 1640 the line carries (64 data octets in about 71 on the line,
  bit stuffing). Our LAs go back to back (102 in 20 s, every one moving
  N(R) on), and the sender is blocked by its window 65 % of the time: it
  sends its 8 LTs in some 310 ms and the LA covering the last of them
  reaches it some 280 ms later (the LA's length plus both receivers'
  delays), 8 LTs every 586 ms. Our acknowledging changes little: an LA
  on a 450 bit/s channel takes longer than the window's 8 LTs leave room
  for; holding each LA until k/2 LTs wait (A.7.3.3's other trigger), not
  sending it at once when we have nothing else to send, gave 947 and 762
  octets/s in the same runs, +9 and +5 %, not worth leaving the rule for.
  What does: N401 256, parameter 8 bit 0 (`mnp.opt` 3, `mnp.n401` left
  at 64: some modems refuse an LR that names a size other than 64), when the caller's LR offers it (BinModem's does, parameter 8 = 3,
  [BM]): 1728 octets/s in the same run at 450 and at 300 bit/s. Not the
  default, because it is both ways (A.6.4.1.8): our own LTs on the back
  channel then carry up to 256 octets, 4.6 s each at 450 bit/s (7 s at
  300), and an LA waits behind the one going out; T401 grows with N401.
  For an ISP whose callers mostly download, `mnp.opt` 3 is the setting to
  try. k is at most 8 (`MNP_MAX_K`). BinModem's LR carries parameter 8 =
  3, so with our default (2) its calls agree the streamlined layout, LAs
  of some 107 ms, and still gave about 700 octets/s: its own delays (its
  back receiver, its turnaround) are longer than hstcall's.
- **The armed receiver's S detection** (`hst_frx_arm_switch`,
  `hst_frx_arm_train`; Task 22b, which found both limits of 22a's): a
  training is seen in data mode as S or S-bar, 16 symbols each the point
  two before and a quarter turn from the last, within 30 % of its power.
  22a's test of A..D themselves, 1.2 units, missed it when data mode held
  the carrier a quarter turn round (S showed as D A), when the data-mode
  loops had pulled the points 15 degrees and 1.2 dB off A..D a dozen
  symbols in, and on any line under some 20 dB (the difference of two
  points carries twice the noise). A random point passes the test with a
  chance of 1 in 8 at 4 points (TRN) and about 1 in 38 in data (16 to 128
  points, the tolerance taking in neighbours; the Task 22b review's Monte
  Carlo): 16 in a row, 4e-15 or less.

- **A real Courier's resend ring at the start of MNP (#66; a Courier
  limit, not ours).** A U.S. Robotics Courier V.Everything, in either
  role, sends a go-back from a V(A) of 0xAF early in the link: N(S) 0xB0
  round to its V(S) - 1, 85 frames when we call and 81 or 82 when it
  calls, each carrying its slot's old contents (`docs/history/hst-facts.md`,
  the ring's entries). When we call, it starts when the Courier receives
  our first LT, which it does not take; sent again 1.1 to 2.1 s later,
  byte for byte the same, it is taken. Every change tried on our side
  left it as it was, on the bench, 2026-12-09: that LT held 1 s, sent
  twice, an XID with P=1 (the Courier ignores it), V.42 bis off. Where
  0xAF comes from is not proven (it is our XID's second octet and the
  Courier's own). Its cost: ATI6's "Blocks resent" counts it (some 85 to
  103 of a call's 180 or so), and when the Courier calls us, PPP comes up
  about 10 s late on about 1 call in 3. No data is lost or corrupted:
  MNP takes every frame in order once the ring is done.

## V.23 (either role)

Added in 0.8.0, off by default (`V90M_MOD_V23`). From Matthew Harrold's
`add_v23` branch remain the V.8 path (V.8's V.23 selection in both roles),
the receive band-passes (`tools/gen_v21_bpf.py`, `modem/v23_bpf.h`,
`modem/v23h_bpf.h`), `test/test_v23.c` and test_orig's V.8-then-V.23 case;
his start and data path were replaced by `modem/v23`. Its start, its
half-duplex turnaround (the waits' roles, the preamble, the hang, the
fade) and its calling side's ear for a V.23 answer after ANS follow
BinModem (by ArcLamp, taken with the author's permission):
`crates/datapump/src/bell202.rs` (in the local checkout; its turnaround
constants and comments) and `crates/datapump/src/v23.rs` and
`crates/modem/src/automode.rs` (on BinModem's GitHub main, not in the
local checkout). The clamp, the waits' lengths, the carrier detector's
line level and drop, and the time limits are this library's.

- **No real modem or terminal.** Every V.23 call so far is this library
  against itself or against raw V.23 ends in `test/test_v23call.c`, over
  the simulated line. No Minitel, Prestel terminal or V.23 modem has called
  or been called. In particular a Minitel's reaction to ANSam (V.8's answer
  tone, with its 15 Hz amplitude modulation and phase reversals) in place
  of plain ANS is not known; the answering side sends ANSam for every call.
- **V.8 says only "V.23" and "V.23 half duplex".** It cannot say which end
  sends the forward channel, nor mode 1: `V90M_OPT_V23_CALLER_FWD` and the
  mode-1 ceilings must be set alike at both ends. Turned round wrongly,
  the call does not start (each end waits for a carrier at a mark the
  other does not send). Mode 1 against mode 2 is not seen: the marks are
  the same 1300 Hz, the call connects, and the forward channel's
  characters come out wrong.
- **A V.23 caller without V.8 waits: V.23 without V.8 is practical only on
  a port where it is the only legacy modulation offered.**
  With V.22 or V.21 also on offer, V.23 comes only where their waits end and the call would end: after
  V.21's 20 s (some 28 s after the answer tone) when V.21 is offered, after
  V.22's 30 s when it is not, so that V.23 never shortens them (tested: a
  V.22bis caller, a V.21 caller 12 s late and a Bell 103 caller connect at
  the same moment with V.23 on, asymmetric or half duplex, as without it).
  A terminal must wait that long for our forward carrier; with V.23 the
  only one of the three it comes right after the answer tone.
- **Half duplex needs a host that drives circuit 105.** The turn is the
  host's (`v90m_v23_rts`): there is no automatic turnaround on an empty
  transmit queue. Without V.8 a half-duplex call is not `CONNECTED` until
  one carrier of the far end's has brought two characters (30 s of
  speech-like noise on the line connected nothing, tested); as a fallback
  (V.21's or V.22's wait over, or the caller's 10 s after ANS) it starts no
  turn before that, and it ends (`V90M_END_FAILED`) 60 s after it began
  if the far end was never heard (a V.25 calling tone repeated for 180 s,
  tested: ended at 61 s).
  Once heard, a quiet line never ends a call (70 s tested): the host hangs
  up.
- **Half duplex and the round trip.** The receive clamp after our turn is
  8.5 i)'s 150 ms, or `echo_delay` and 40 ms when `echo_delay` (taken as
  the round trip) is longer; the answering end's quiet wait is the clamp,
  `echo_delay` and 50 ms. Measured with echo 6 dB down: round trips of 40
  to 200 ms gave every turn whole and none of our own echo read back,
  `echo_delay` given or not. Two ends asking at once: the calling end goes
  first and both texts arrive up to a one-way delay of 30 ms without
  `echo_delay`; at 50 and 100 ms they collide unless `echo_delay` gives the
  round trip. Netstalgia's V.23 lines should set `echo_delay`.
- **Hiss and level steps.** The detector is on above about -46 dBm0 and,
  in half duplex, 6 dB over the line's own level learnt while no carrier
  is there; a carrier that has brought no character for 500 ms is dropped
  6 dB under its own loudest. In hiss at -42 dBm0 (over V.23 8.4's -43 dBm
  on threshold) the carrier was on for none of 5 s of a quiet line, no
  character came out of it, and four turns were whole with each read 3 s
  on. A forward level stepping 8 dB down 2 s into 600 octets of continuous
  text lost none of them, asymmetric or half duplex. A turn that waits 10 s
  for a quiet line while no far carrier is believed ends the call
  `V90M_END_LOST` (tested with a 2100 Hz pulse, 5 ms in 50); the far end's
  own long turn is waited out (an 1800-octet page, tested). Asymmetric,
  the far carrier is lost when the energy stays under the off threshold or
  12 dB under the carrier's last level for 400 ms: a far end going silent
  on a line with noise at -55 to -45 dBm0 ended the call in 0.42 s.
- **Levels and noise (simulation, `test_v23call`, 3 line seeds each, each
  half-duplex turn read 3 s on).** Our ends send -14.5 dBm0. Received at
  -40.5 dBm0 or more, every call carried its text; at -44.5 dBm0 (between
  V.23 8.4's on and off thresholds) mode 1 and half duplex did and mode 2's
  start did not; at -50.5 none (by design). Noise at each receiver, the far
  end at -24.5 dBm0: mode 2 (1200 bit/s) carried it whole down to -40 dBm0
  of noise, 1 of 3 at -35, none at -30; mode 1 (600 bit/s) 3 of 3 at -30;
  half duplex 3 of 3 to -40, 2 of 3 at -35, none at -30. Our own forward
  channel's echo as loud as what we send does not trouble the 75 bit/s
  receiver (its band-pass is 68 dB down at 1300 Hz).
- **A V.25 calling tone** (1300 Hz, 0.5 to 0.7 s on) is V.23's forward
  mark: an answering end that receives the forward channel waits for 750 ms
  of it, and 25 s of the tone did not start one (tested).
- **No error control, no cleardown.** V.42 is not run over V.23 in any test
  (half duplex cannot carry it); a call ends when the host stops, on the
  far carrier's loss (asymmetric), or on the half-duplex limits above.
- **Not in the default answering offer**, nor in the CPU and memory
  measurements below: V.23's engine lives in the answering and calling
  unions (no growth of `v90m_mem_size`), and it has no cost-* bench.

## Included tables (x2)

x2 has no published specification. Where no rule reproduces a table, it is
included as data, in a file that names its origin
(`docs/history/x2-facts.md`, "Mapping", "Pads" and "Banks"):

- **Levels A** (sync, records), `a5 a7 ad af b7 bd c5 cf e5`, in
  `modem/x2tab.c`: as D-Modem publishes them, and the table at DSP
  `d238`-`d240` of the I-modem firmware Ie030002, read by our disassembly.
- **The level banks** of every rate (index 1 to 15, 32000 to 56000 bit/s)
  behind each pad the client can report (none, 3 dB, 6 dB), in
  `modem/x2bank.c` (4.5 KB): read from the Quad x2 firmware QF060003, as
  published by D-Modem (its bank constructor run in courier-emu), and
  generated from those published values by `tools/gen_x2_banks.py`. No
  rule we tried reproduces them, and the firmware builds them at run time
  rather than storing them (x2-facts.md "Banks"). For no pad and indices
  1, 8, 11, 12, 13 and 14 they are the I-modem's lists as seen on the
  line; index 1 with no pad is levels B, the I-modem's data levels at
  32000.

Checked, not taken on trust: index 1's octets sent behind each pad equal
those the pad rule of `tools/x2_pad.c` (`x2_pad_octet`) derives, and every
bank's octets sent arrive as its levels under the pad model, except two
levels of the 3 dB banks that the Quad and the I-modem send one code off
the model (`test/test_x2map.c`).

## Included tables (K56flex)

K56flex has no published specification either. Its data mode's tables,
per rate (32000 to 56000 bit/s) and the pad the client reports (none,
3 dB, 6 dB), are in `modem/k56tab.c` (`docs/history/k56-facts.md`,
"Tables"):

- **The ring lists** (39 lists, 468 octets: the constellation group of
  each of the shell mapper's rings) and **the constellations** (39
  lists, 1382 octets: the mu-law magnitude of each point), about 1.9 KB:
  Motorola's SM56 driver's tables as published by D-Modem
  (github.com/D-Modem/D-Modem `dsp/k56flex_tables.cpp` at `c06a380d`),
  generated from those published values by `tools/gen_k56_tables.py`.
  The project's basis for including them: they are the numbers SM56's
  driver uses, as D-Modem read them out, taken as data (facts); none of
  D-Modem's code or text is used, only the values, in our own layout.
  This is the project's position, not legal advice.
- K, u and r of each rate and the number of rings per pad are the facts'
  and are checked by the generator and `test/test_k56tab.c` (the frame
  identity K + 8 (u - 1) + 8 - 8 / r = R / 1000, M^8 >= 2^K, each ring list
  a permutation, each constellation M << (u - 1) magnitudes without
  repeats).

**A-law (0.8.0, `V90M_OPT_K56_ALAW`): no tables of its own.** The A-law
data mode uses the same ring lists and constellation indices, read as
A-law codes (`(0x80 if positive | m) ^ 0x55`). The basis is the A-law
tables' facts (`docs/history/k56-facts.md`, "A-law"):
MICA-firmware-derived data from cryan209/v90modem, used by owner ruling
(2026-12-01: "use cryan's tables"); its A-law records are index for index
our 39 tables (50000 / 3 dB's ring list aside, above). Only the facts file
was used; no code of that repository was read or used, and none of its
values is copied into the library: they equal ours. 58000 and 60000 (in
MICA's tables at 0 dB only) are inconsistent there and not adopted.

Tried as a rule first, without success: the rings in order of their
group's energy matches none of the 39 lists; the magnitudes as a
minimum-distance ladder in linear terms behind the pad reproduces 25 of
the 39 constellations, and only when each table's first point and
spacing are given, and none of the 3 dB tables but 32000's.

Rate codes 14 and 15 (58000, 60000; `V90M_OPT_K56_58_60`, experimental,
0.8.0) are of our own construction (`modem/k56tab_ours.c`,
`tools/gen_k56_tables.py --ours`; k56-facts.md "Tables"): a ladder rule,
not a vendor's tables, for our own pair only; mu-law; 60000 has no
constellation behind a 3 dB pad.

## Included tables (HST)

HST has no published specification. Its tables are in `modem/hst_tabs.c`,
generated by `tools/gen_hst_tabs.py` (`docs/history/hst-facts.md`, "Back
channel"):

- **The back channel's phase steps** (`hst_bstep`, 8 octets): the Courier
  firmware's constant 0x43705261 read a nibble at a time, as BinModem's
  author reports it (BF §3, [FW]); a fact, written as the generator's one
  number. Nothing else of BinModem's is used.
- **Everything else is our own design** [OURS], named in the generator's
  header: the transmit pulse (root-raised-cosine, beta 0.35, 10 symbols,
  Kaiser window; polyphase for 150 and 100 baud at 8000 Hz, and the
  receivers' matched filter read from it at 1600 Hz), the receivers'
  decimation band-pass (39 taps, 60 dB down only where it folds into the
  back channel at 1600 Hz), and the detector's 250-500 Hz band (at 1600
  Hz) and 600-3400 Hz high band (Kaiser-windowed FIRs). The Courier's own
  72-tap filter is unknown, so
  our pulse's band (274-476 Hz at 450 bit/s, 283-417 Hz at 300, at
  -20 dB) is chosen to sit under the forward channel's 600 Hz edge, not
  taken from it.

## Memory

- **A repeated packet** (`modem/linecopy.h`): 1816 octets of each modem hold the
  last 128 ms of received samples and the last 4096 bits, so that data the line
  brings twice reaches `putbit` once. Copies of 5 to 60 ms, whole milliseconds;
  not in FSK or HST.
- **The answering side's state sets the memory of a modem.** One modem,
  either role, is `v90m_mem_size()` octets: 106568 on x86-64 (0.7.7: 106320), 106092 on i386
  and 106256 on 32-bit ARM (0.7.7: 106016), within `V90M_MEM_SIZE` (108 KiB) on every port target. The
  calling side's state, whose modulations after V.8 share memory, is some
  52 KiB: shrinking the calling side further (such as a union inside the
  V.90 / V.92 analogue modem's state, some 6 KB) no longer lowers
  `v90m_mem_size()`; only a smaller answering state (its union of engines,
  or the V.34 and Phase 2 state outside it) would.
  (`docs/history/audit-0.6.md`, Task 29.)
- **The V.42 endpoint** (`v90m_ec_mem_size()`) is 54920 octets on x86-64
  and 54680 on i386 and 32-bit ARM, 256 of them the far end's manufacturer
  ID (`v90m_ec_get_remote_id`); 54640 and 54396 in 0.8.0 (0.7.7: 50448,
  50196 and 50200): LAPM keeps both ends' USR HST sets between the XID and the DM,
  the endpoint its commit window and what was agreed
  (`v90m_ec_get_hst_info`), and V.44's history goes up to 8192 octets
  (+4096 for its two directions); within `V90M_EC_MEM_SIZE` (56 KiB).
- **HST's engine** (`hst_t`, in the answering side's union of engines) is
  11408 octets on x86-64 and 11288 on i386 (0.7.7: 11344 and 11236; 0.8.0: the
  XID mailbox fields and the switch's state; ARMv5 11368), against the union's 45096 / 45008 (V.92's engine).

## Bounds and clocks

Every wait of a call is bounded, and every end of a call has an end code
(0.6.0). The limits a program may meet, beyond each standard's own:

- **Phase 2, answering** (V.90, V.92, V.34, x2, K56flex): the INFO
  exchange ends 20 s after its start (or a restart V.34 counts), and V.90's
  recoveries (9.2.1.2.3; since 0.8.0 also our retrain within Phase 2 when
  no Tone A follows our L2, 9.2.1.2.5, and when no INFO1a comes and the
  caller sends Tone A or INFOMARKSa, 9.2.1.2.6) are tried at most 4 times
  together, and with neither Tone A nor INFOMARKSa within 2 s and a round
  trip of INFO1a's time-out Phase 2 ends; a caller's INFO0a
  after the INFO0 exchange (9.2.1.2.1: it lost our INFO1d, or started over)
  takes Phase 2 back to INFO0 at most twice (0.6.1). Behind those, a backstop
  ends the call when V.90's or V.92's Phase 2 (a retrain's included) or
  V.34's lasts 30 s, or V.90's or V.92's Phases 3 and 4 last 60 s. A normal
  Phase 2 takes 3 to 5 s.
- **Phase 2, calling** (V.90, V.92): with no INFO1d within 2000 ms and two
  round trips the caller sends Tone A again after 70 ms of silence
  (9.2.2.2.4, 9.5.2.1) and goes on from its reversal; the same when the
  answerer's reversal before its L1 has not come within 3 s. Those, the other
  time-outs (9.2.2.2.2, 9.2.2.2.3) and a repeated INFO0d are tried at most 4
  times together. A far end gone from its INFO1d on ends the call some 10 s
  later, 8 s more than up to 0.9.7.
- **A retrain's Phase 2, calling** (V.90, V.92, V.34): each repeated INFO0
  of the answerer counts as one of Phase 2's 4 restarts, and a retrain's
  Phase 2 ends after 30 s: `V90M_END_RETRAIN_FAILED`. Start-up as a whole
  has the 60 s limit.
- **Phases 3 and 4, calling** (V.90, V.92): each wait has its own limit,
  and one that runs out, or a training that fails, is a retrain, the
  start-up's as a later one's; three without a minute of data mode, then
  the end. So an answerer gone as Phase 3 begins ends the call some 13 s
  after V.8 (5 s up to 0.9.7: no Sd within 2 s of Ja), and one that does
  every Phase 2 and no Phase 3 some 21 s after it. One that fails late in
  every Phase 4 (15 or 20 s each) meets the start-up's 60 s. No rate that
  fits what was measured gets one retrain, the start-up's first; on a line
  that carries none the call ends some 11 to 13 s after V.8 (5 to 7 s up to
  0.9.7), `V90M_END_FAILED` and `V90A_ERR_RATE`. After data mode each such
  measurement is a retrain within the same limit of three. These times are
  without a round trip; at 800 ms they are 17, 37 and 24 to 29 s.
- **V.22bis, both roles:** the wait for the end of a far S1 ends after 1 s
  (S1 is 100 ms).
- **V.92 cleardown, answering:** a caller that never acknowledges our
  cleardown is given 3.5 s.
- **LAPM** (`v90m_ec`): `n400` recoveries in a row with I frames
  unacknowledged release the link (`V90M_EC_R_N400`, some 11 s with the
  defaults); a busy peer (RNR) is not bounded, by V.42 8.4.7
  ([error-control.md](error-control.md)).
- **MNP** (`v90m_ec`, `mnp.enable`): `mnp.n400` go-backs or T401
  recoveries with N(R) not moving, or `mnp.n400` retransmissions of our LN
  (on T401 or on a wrong LNA), end the link (`V90M_EC_R_N400`). A far end
  answering with credit N(k) 0 is not counted (as LAPM's RNR), nor, on an
  HST call, a T401 inside an attention's hold of our LTs (at most 12 s).
- **Long calls:** the sample clocks and counters wrap as unsigned values or
  stop at their limit; the receivers bring their sample and symbol numbers
  back every 2^30 in data mode. No call length has a limit of its own; up
  to 0.5.0 the V.34 receiver stopped after 58 to 62 hours of data mode and
  the V.90 calling receiver after 74.6 hours. A host that keeps calling
  `v90m_process_*` after `V90M_EV_ENDED` meets no overflow either.
- **What is not bounded, by ruling:** V.42 with T403 off (the default)
  does not notice a silent peer while nothing is unacknowledged: the
  modem's loss of carrier does (an x2 call whose upstream decodes badly
  but holds its carrier is bounded since 0.8.0: its deaf watchdog, above). MNP
  has no inactivity timer at all: with nothing outstanding it sends an LA
  every 3 s (T404) to a silent far end for ever, and with LTs outstanding
  a far end that answers each T401 with N(k) 0 holds them for ever; the
  loss of carrier ends both.

## CPU

All figures are ARM instructions counted under qemu (ARMv5, gcc -O2);
cycles on a real ARM926 have not been measured. v90d's box, an ARM926EJ-S
at 400 MHz, ran 0.5.0's answering V.90 data mode at 32 % of its CPU, which
makes it about 122 M counted instructions a second.

Every cost target is counted by `make cost-check` and compared with
`test/golden/costs.txt`: a count more than 1 % over its stored value
fails (docs/testing.md, "make cost-check"). The figures of audit 2 (for
0.8.0) and of 0.9.8 (audit 3) are those counts. 0.6.0's are from its audit
(`docs/history/audit-0.6.md`, "after Phase 3"), 0.7.5's from audit 2's
measurement of 0.7.5's code (`docs/history/audit-0.8.md`, "Figures").
M instructions a second of line, data mode, unless the row says otherwise:

| count (`costs.txt` name) | 0.6.0 (0.7.0 for HST) | 0.7.5 | audit 2 (for 0.8.0) | 0.9.8 |
|---|---|---|---|---|
| answering x2, 32000 (`x2`) | 56.58 | 56.70 | 55.25 | 51.13 |
| answering V.90 (`v90`; `v90.s10` the same at second 10) | 31.19 | 31.36 | 30.74 | 31.31 |
| answering V.92, PCM upstream, through the API (`v92a`) | not counted | 29.16 | 28.97 | 26.49 |
| answering V.34 (`v34`) | 33.42 | 33.39 | 31.80 | 32.46 |
| answering K56flex, 56000 (`k56`) | 32.12 | 32.11 | 31.52 | 31.81 |
| answering K56flex, a client that ignores our MP (`K56_ARGS=heavy`, not in costs.txt) | 58.60 | 58.58 | 57.22 | 52.90 |
| V.90 downstream receiver, 0 / 100 ppm (`v90a`) | 36.46 / 40.92 | 36.45 / 40.91 | 36.32 / 40.75 | 35.45 / 39.81 |
| calling V.90, 0 / 100 ppm (`v90c`) | 46.97 / 50.95 | 46.96 / 50.94 | 46.87 / 50.81 | 46.80 / 51.07 |
| calling V.92, 0 / 100 ppm (`v92c`) | 62.12 / 66.52 | 62.11 / 66.52 | 60.17 / 64.59 | 59.76 / 64.13 |
| calling Bell 103 / Bell 212A, the first second (`bell103`, `bell212A`) | 9.88 / 4.66 | 9.88 / 4.73 | 9.88 / 4.73 | 9.85 / 4.74 |
| V.42 endpoint, 56 kbit/s both ways: none / V.42bis / V.44 (`v42.*`) | 5.21 / 9.08 / 9.48 | 7.26 / 11.13 / 11.53 | 6.02 / 9.89 / 10.29 | 6.07 / 9.95 / 10.36 |
| x2 + V.42 at 32000: none / V.42bis / V.44 (`x2v42.32000.*`) | 58.89 / 69.24 / 89.25 | 60.04 / 70.39 / 90.40 | 57.99 / 68.35 / 88.35 | 53.98 / 64.40 / 84.44 |
| x2 + V.42 at 56000: none / V.42bis / V.44 (`x2v42.56000.*`) | 61.50 / 77.19 / 108.78 | 63.04 / 78.72 / 110.32 | 60.82 / 76.51 / 108.10 | 56.76 / 72.52 / 104.11 |
| HST holding the forward channel (`hst.fwdhold`) | 14.47 | 14.58 | 13.48 | 13.50 |
| HST holding the back channel (`hst.backhold`) | 29.29 | 29.42 | 28.32 | 28.59 |
| HST forward receiver alone, 14400 data (`hstfwd.frx`) | 19.37 | 19.45 | 19.45 | 19.50 |
| HST switch by marks, the forward receiver's 20 ms, instructions (`hstfwd.switch20ms`) | 443 923 | 445 616 | 445 616 | 446 806 |
| HST 0x3R parallel decode, the whole modem, its 20 ms (cost-hst's line) | 31.98 | 32.11 | 31.01 | 31.28 |
| HST two back receivers, caller at 450 / 300, net (`hstback.rx*`) | 1.89 / 1.88 | 2.01 / 2.01 | 2.03 / 2.03 | 2.03 / 2.03 |
| HST back-channel detector, caller at 450 / 300, net (`hstback.det*`) | 3.70 | 3.89 / 3.89 | 3.91 / 3.90 | 3.91 / 3.90 |

The history of these counts:
- **0.6.0** did the same arithmetic in fewer instructions, output
  identical bit for bit (`docs/history/audit-0.6.md`, Tasks 30 to 36).
- **0.7.0 to 0.7.5 counted nothing** (0.7.0's CHANGELOG: "the CPU costs
  were not run for it"), and three regressions shipped unseen:
  - V.42 per endpoint +2.05 M, +39 % with no compression (5.21 to 7.26),
    +23 % with V.42bis, +22 % with V.44, from 0.7.0: the MNP and HST
    work put a link check, a protocol test and an out-of-line receive
    step with its own stack frame on every line bit (bisected: three
    commits of 0.7.0 gave +0.90, +0.97 and +0.11 M of it). x2 with V.42 rose with
    it, to 110.32 M of the box's 122 M with V.44 at 56000.
  - Bell 212A calling +1.5 % (4.66 to 4.73) in 0.7.1: the retrain
    bookkeeping of `v90m_get_restarts` on every V.22 sample. Still there.
  - V.90 answering +0.17 M (+0.55 %) in 0.7.5: the guard tone in the
    tone detector and the Phase 4 check of the 9.4.1 limit. HST's 0.7.0
    figures were already 0.4 to 4 % low at the 0.7.0 tag, and 0.7.1 to
    0.7.5 added 0.11 / 0.13 M to holding forward / back.
- **Audit 2 (for 0.8.0)**, every change proven bit-identical (golden outputs,
  742 replays, bench hashes, exhaustive or wide random tests of each
  replaced expression): the 64-bit software divisions with a 32-bit
  numerator or divisor done in 32 bits (`div_s64_u32`, `divrcp_rcp`,
  v90arx's estimate), G.711 encoding and V.92's Table 1 search by segment
  instead of binary search, V.92's division by three skipping zero words,
  and V.42's per-bit fast paths for LAPM, the protocol tested first so
  that HST's MNP pays nothing for them. V.42 -1.24 M per endpoint (7.26 to
  6.02: 1.24 of the 2.05 M won back), x2 -1.45 M, V.34 -1.59 M, V.92
  calling -1.94 M, HST holding -1.10 M both ways. Bell 212A's +1.5 % stays
  (0.8.0 list). Phase 1's fixes of audit 2 added work where they watch
  the line: the V.92 answerer's watch on its upstream decisions (the
  caller gone into noise) costs 0.52 M of V.92 answering, a little more
  than the Table 1 search saved there (0.47 M).

- **One V.92 call on the calling side is some 49 to 53 % of that box**
  (59.76 M a second at 0 ppm clock offset, 64.13 M at 100 ppm, data
  mode, 0.9.8); V.90 calling 38 to 42 % (46.80 / 51.07 M). One call fits
  with room; two V.92 calls at once (2 x 59.76 = 119.52 M, 128.26 M at
  100 ppm) do not. (`docs/history/PROGRESS.md`, cpu.)
- The heaviest single tick of a calling V.90 / V.92 call was some 98 k
  instructions at 0.5.0 (8 % of a 10 ms block of the box), after the
  heavy designs were spread over many samples; 100 063 at 0.7.5 (audit 2,
  `make prof-v90c prof-v92c` at 100 ppm: V.90 at 3.04 s, V.92 at 3.08 s).
- The answering V.92 modem measures the caller's gain once per B1u. In
  any call whose B1u does not sit well on the designed points at scale 1
  (21 of the 26 recorded calls that reach B1u, working ones among them)
  that is one tick of some 175 k instructions (14 % of a 10 ms block);
  14 k otherwise. Not yet spread over ticks. With linear receive it first
  fits an offset and a time error, some 160 k in the same tick, and measures
  the gain only when that fit fails (some 480 k together then). Correcting the
  time error costs some 1.1 M instructions a second in data mode, and following
  the echo and the time error some 3 M more (counted on x86-64).
- **x2 data mode: one x2 call per box.** 51.13 M instructions a second
  at 32000 in 0.9.8 (audit 2: 55.25; 0.5.0: 82.57), about 1.6 times V.90
  answering's 31.31 M measured the same way (`make cost-x2`, second 15 to
  16 of the call). With V.42 running at both ends (`make cost-x2-v42`,
  our endpoint counted), at 32000 / 56000:
  53.98 / 56.76 M with no compression, 64.40 / 72.52 M with V.42bis,
  84.44 / 104.11 M with V.44, on text that compresses far beyond real
  traffic (a ceiling). Two x2 calls with V.42bis would need 2 x 72.52 =
  145.04 M of about 122 M, and even without compression 2 x 56.76 =
  113.52 M, 93 % of the box, too close to count on: one x2 call per box.
  The cause of the difference from V.90 is the upstream the client
  dictates: V.34 with the 64-state trellis, non-linear encoding and
  expanded shaping, which x2 gives the server no way to refuse.
  (`docs/history/PROGRESS.md`, x2 6 and x2 8; `docs/history/audit-0.6.md`.)
- **K56flex data mode costs about what V.90's does.** 31.81 M
  instructions a second at 56000 in 0.9.8 (0.5.0: 39.27), against V.90
  answering's 31.31 M (`make cost-k56`, ARMv5, second 20 to 21 of the call,
  after V.8bis). It asks the client in its MP for the upstream V.90 has
  (16 states, linear encoding, minimum shaping), and SM56 honours that. A
  client that ignores the request and sends x2's upstream is decoded (see
  "K56flex (answering)" above) and costs about what x2 does: 52.90 M in
  0.9.8 (audit 2: 57.22; 0.5.0: 84.43).
- **V.42:** an endpoint at 56 kbit/s both ways costs 6.07 / 9.95 / 10.36 M
  a second with no compression / V.42bis / V.44 in 0.9.8 (`make cost-v42`;
  audit 2: 6.02 / 9.89 / 10.29; 0.6.0:
  5.21 / 9.08 / 9.48, 0.7.0 to 0.7.5: 7.26 / 11.13 / 11.53; before 0.6.0's
  V.42 work: 7.96 / 11.81 / 12.19). The 0.86 M a second still above
  0.6.0 was not split further; the fast paths still test the protocol
  and the link on every bit. 0.05 M of it is 0.9.8's: what keeps
  acknowledged data readable after the link's end.
- **HST, as 0.7.0's work measured it.** The HST items below are the
  counts of 0.7.0's tasks, kept for their targets, profiles and levers;
  the table above has audit 2's (holding forward 13.48 M, back 28.32 M).
  Audit 2's G.711 encoder by segment took 0.97 M from each, and V.42's
  fast paths and MNP's attention part skipped when it has nothing to do
  0.11 / 0.15 M more; the link is still polled at every bit.
- **HST's forward receiver (0.7.0 work):** 25.43 M instructions a second
  in 14400 data mode (`make cost-hst-fwd`; the budget 26 M; 25.40 M before
  the gain loop's leak, Task 22c), unchanged by the switch by marks while
  none is armed. A switch by marks from 12000 to
  14400 costs 636 939 instructions in the 20 ms from where both codes are
  decoded (the new code's decoder run over 24 points kept, then both
  decoders, the switch 23 symbols in): 31.70 M a second for those 20 ms
  (the bench's loop taken off), against the plan's 40 M.
- **HST's back channel (0.7.0 work):** the two back
  receivers (450 and 300) on one band-pass, as the pump runs them while it
  holds the forward channel, cost 1.89 M instructions a second with the
  caller at 450 and 1.88 M at 300 (`make cost-hst-back`, the third second
  of `rig/bench_hst`'s recording, its own loop of 0.11 M taken off; 2.00 M
  with it); the target was 2.0 M, the spec's "about 1 M a second each".
  The worst case is not the locked one: echo (our forward signal at
  -16 dBm0) or noise at -30 dBm0 holding the carrier detect on with no
  back channel keeps both receivers acquiring, 1.90 / 1.91 M net (2.02 M
  with the loop; the Task 13 review's recordings). Task 12's receivers,
  with a 243-tap band-pass, were 3.70 M (some 1.1 M of that the bench
  reading its file inside the counted second). The detector of
  ANS_HST_WAIT (the two receivers, its 250-500 Hz band and the 189-tap
  600-3400 Hz band at every 4th sample) is 3.70 M, for at most W (650 ms,
  2000 ms while the band holds energy) when nothing else runs; its high
  band is 1.26 M of that. In ANS_HST the detector's receivers carry on
  without its two bands (`hst_det_rx`): the 1.89 M above.
- **HST holding the forward channel (0.7.0 work): 13.19 M instructions a
  second** (`make cost-hst`, target 15 M): a whole simulated call
  (`tools/rec_hst`: `sim/hstcall` calling, MNP up, the retrain to 14400,
  text both ways) replayed into the answerer alone through the public API
  in 10 ms blocks (`rig/bench_hst -c`), the second from 1 s into data at
  14400 counted, the bench's own loop and its endpoint's text included.
  By qemu's profile (`tools/qprof`) about 3.8 M is the forward
  transmitter (`v32tx_tick` with HST's 30-symbol pulse 3.15 M), 1.7 M the
  two back receivers, 3.3 M V.42 / MNP with the HST link (the link polled
  at every bit: `link_poll` 1.05 M, `mnp_hst_poll` 0.82 M, `v42ec_tx_bit`
  0.90 M), 1.7 M G.711 (encoding what we send, decoding what we hear),
  1.9 M the answerer's and the API's per-sample work. The first count was
  16.64 M: a bench that processed and polled a sample at a time (1.3 M of
  harness) and V.32's echo canceller's reference computed for HST too
  (1.12 M; `v32tx_tick` now makes it only with V.32's own pulse: HST has
  no canceller). Polling the HST link once per tick rather than per bit
  is the next lever (some 2 M). Task 23's run of the same bench: **14.44
  M** (14 441 425; the reversal, rate-change, watchdog and cleardown
  logic of Tasks 21 to 23 in the per-sample path since Task 19's count;
  not split further).
- **HST holding the back channel: 29.29 M instructions a second**
  (target 30 M; `make cost-hst`: `tools/rec_hst -R`, the caller taking
  the forward channel and keeping it, our endpoint writing nothing;
  `rig/bench_hst -k`, the second from 1 s into the caller's data at 14400
  coming in; 2688 octets received in 3 s). Task 23's run was 38.44 M.
  Task 23c's profile of that second (`tools/qprof`): the forward receiver
  25.5 M (its trellis decoder `v32_vit_step` 9.35 M, qamrx's interpolator,
  equaliser output and update 9.5 M, the guard 3.14 M), our idle forward
  transmitter 2.87 M (`v32tx_tick` filtering a line of zeros), the back
  transmitter 1.72 M, the HST link polled at every bit 2.3 M
  (`link_poll`, `mnp_hst_poll`), G.711 1.65 M, the answerer's and the
  API's per-sample work and MNP the rest. Two cuts, both with the same
  output to the bit (every golden, bench hash and replay identical):
  the trellis decoder as `v32_vit_step` (each subset's nearest point by
  rounding on its grid, `hst_vgrid_*`; the add-compare-select written
  out): 9.35 -> 3.32 M; the forward transmitter stopped and rung out keeps
  its count alone: 2.87 -> 0.15 M. The forward receiver alone in 14400
  data is now 19.37 M (cost-hst-fwd's -r). Not done, the next levers: the
  link polled per tick rather than per bit (about 2 M, in v42/), a
  shorter interpolator for HST in qamrx (about 1.6 M, changes the
  receiver's output). The equaliser at T/2 is not one: qamrx's equaliser
  is pass-band, and at 4800 Hz a 600-3000 Hz signal's image falls on
  1800-4200 Hz, half the band (Task CPU-frx measured 5.4 dB through the
  receiver's start against 33.0 at T/3).
- **The 0x3R parallel decode: 31.98 M a second for its 20 ms, the whole
  modem** (target 40 M; Task 23's run 32.04 M for the forward receiver
  alone, about 45 M on this basis). `make cost-hst` gives it as the
  forward receiver's 20 ms (cost-hst-fwd's -p: 443 923 instructions,
  22.05 M a second, the two trellis decoders and the 24 points replayed
  into the new one) plus the rest of holding back (holding back less the
  forward receiver alone in 14400 data: 9.92 M).
- **HST holding the forward channel after Task 23c: 14.47 M** (target 15
  M; 14.44 M before it: the transmitter's stopped test on every sample).

## Not implemented

- Modem-on-hold, either role. V.92 Quick Connect and its short Phase 2 only
  as the answering digital modem (above, "V.92 Quick Connect"): not QC2a,
  not QC1d, not the calling side.
- The K56flex client's own rate renegotiation and retrain, and its answer
  to a server's (above, "K56flex (calling)").
- Half-duplex V.34 (fax has its own library and limits, [fax.md](fax.md));
  V.23's mode 1 forward
  channel at 600 bit/s only by the ceilings (no V.8 way to agree it), and
  V.23 with error control.
- A public call for a rate renegotiation of the calling side's own: the
  analogue V.90 / V.92 modem does one by itself when its receiver needs it.
- V.8 never falls back to Bell: a caller that has heard ANSam with a V.8
  modulation on offer goes V.8. A V.8 exchange with nothing in common
  listens, from 0.9.0, for HST's back channel when HST is offered and linked
  ("The start of a call"), and ends the call (`V90M_END_NO_COMMON`) when none
  comes.
- A V.8 CJ cut short by the caller (its carrier ending inside the third
  zero octet) is taken from 0.7.6 when, after two zero octets, the V.21(L)
  carrier falls below our squelch (about -46 dBm0) before a third octet or
  within 10 ms of a spoiled one. V.8 8.2.3: "In the case that CJ is not
  correctly received, other criteria may be used to terminate transmission
  of JM, such as detection of sigC corresponding to the selected modulation
  mode, or the absence of CM for a suitably long period of time." Two zero
  octets are a partial CJ, so the CM is over and we act within about 12 ms,
  inside the caller's 75 ms of silence. The test is the first single sample
  under the squelch (`quiet` in modem/v8ans.c, the V.21 demodulator's energy
  over a sliding window one baud long); smoothing that energy would miss
  the cut CJ. Consequences:
  - On a line whose noise in that band stays above the squelch a cut CJ is
    not taken, and our JM runs its 5 s as before 0.7.6.
  - After a caller that stopped without any CJ, echo of our JM and noise
    near the squelch can make two zero octets and a dip and end JM early
    (test_v8ans 8b: 12 of 303 runs at echo 0.35-0.5 and -45 dBFS, each
    after the caller had stopped). Harmless: a JM that runs out (NO_CJ)
    also goes on to Phase 2. A caller still sending CM was never taken for
    a CJ. A 44 ms window and 4 ms of continuous quiet were tried against it
    by the 0.7.6 review and did not work.
  - One real caller of 47 heard did this (Gough Lui's conexant-hsfi-31200).
- The calling V.90 / V.92 modem (0.8.0) measures the echo delay with
  `v90m_cfg.echo_delay` -1, as the answering modems do, and has the same
  reach (about 3510 samples, 439 ms) with one canceller: a near echo and a
  far one together, it cancels the stronger only
  ([line-interface.md](line-interface.md), "Echo delay").
- An own sample path (`echo_delay`) over 202 samples (the 40 ms turn-round
  less the reversal detector's and the transmitter's delays is 203, and the
  sending state starts one sample after the far end's is heard), makes the
  reversals we owe in Phase 2 late at the line by the difference, and the
  far end's round-trip measure as long (0.7.8, PR #21, in 0.8.0 too; before it, Phase 2 failed;
  `test/test_p2call.c`, `test/test_p2v90.c`). Seen on a real line with
  v90d's answerer only (an HT813's FXO, 295 samples).
- The answering V.90, V.92, x2 and K56flex modems' echo search (echo delay
  -1) reaches about 3510 samples (439 ms) after the sample is sent; a far
  echo later than that is not cancelled. With a round trip over 128 ms it
  covers only the round trip less 128 ms to the round trip plus 32 ms, so
  a near echo earlier than that is not cancelled
  ([line-interface.md](line-interface.md), "Echo delay"). V.34 answering
  has a second canceller for the far echo and reaches about 500 ms.
- The answering side (V.34, V.90, V.92) still reads the caller's L2 for
  460 ms of the 500 V.34 11.2.1.2.8 / V.90 9.2.1.1.5 allow; the calling
  side reads 280 ms since 0.6.0. Shortening it moves the answerer's Tone A
  and its probe analysis, which changes 624 of the 636 replays of recorded
  calls, so it waits for those to be checked against the recordings.
- After the answering V.92 modem retrains because the upstream did not hold
  even the lowest PCM rate, the call goes on as V.90 for its rest, by
  design (`DESIGN.md`, 4.2a).

## Ports

- **m68k: build with `-fno-omit-frame-pointer`.** GCC 12.3 for m68k (Bootlin
  stable-2023.08-1), with the frame pointer omitted (-O1 and up), reads an
  incoming argument from the wrong stack slot around a 64-bit division.
  The two places in the library where it did are written so that it
  compiles them right (an assembly scan of the tree finds no other), and
  the port matrix builds m68k with the flag as well; other versions of gcc,
  or new code, may meet it elsewhere.
  Only qemu-m68k has run it; there is no m68k hardware here.
  ([testing.md](testing.md); `docs/history/PROGRESS.md`, "m68k".)

The API itself is not stable before 1.0 (`CHANGELOG.md`).
