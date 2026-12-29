# The line interface

The modem sits at a G.711 codec and works on samples at 8000 a second. The
program hands it what the line delivered and sends what it gives back, one
call of `v90m_process_*` per block. Everything here is in
`include/v90modem.h`; where a page says more, it says where from.

## Three ways to pass samples

| call | receive | transmit | use it when |
|---|---|---|---|
| `v90m_process_g711` | G.711 codewords | G.711 codewords | the program has the codec's codewords both ways; the interface V.90 / V.92 answering needs |
| `v90m_process_lin_rx` | 16-bit linear | G.711 codewords | the codec (or its driver) gives received samples as linear values but takes codewords to send |
| `v90m_process_linear` | 16-bit linear | 16-bit linear | linear both ways; a PCM modulation then sends the linear value of its codewords |

Use one of the three for a call. The linear scale is that of V.90 Table 1,
16-bit: what `v90m_g711_decode` gives for a codeword. `v90m_g711_encode`
and `v90m_g711_decode` convert between the two (`alaw`: 0 mu-law, 1 A-law).
0 dBm0 is an RMS of 15770 on that scale (`DESIGN.md`, 4.3).

**The law.** `v90m_cfg.alaw` is the codec's law: 0 mu-law, 1 A-law. It
applies to the codeword calls, to what the PCM modulations send, and to
the G.711 conversion around the calling modem.

**Answering, V.90 and V.92.** The digital (server) side's downstream is the
codec's exact codewords: the far modem decodes them. So the modem sends
codewords, not linear samples, wherever a PCM modulation may be offered,
and they must reach the network unchanged. Anything between the modem and
the network that changes a codeword (a gain, a transcoding, any
processing of the signal) breaks that. With `v90m_process_linear` the
modem sends the linear value of each codeword, which only works if the
codec turns it back into the same codeword.

**Answering, the receive side.** `v90m_cfg.codec_linear_rx` says whether
the received samples went through a G.711 quantiser: 1 when the codec
receives in 16-bit linear with no G.711 quantiser on the receive path; 0
when they went through G.711, also when they are handed over as linear
values. V.92 uses it when it designs the upstream constellations: with 1
it leaves out the quantiser's share of the noise. (v90d's HT802 records
linear, per `docs/history/PROGRESS.md`, answer-fix.)

**Calling, V.90 and V.92.** The analogue (client) side needs the received
samples linear as the line delivers them (`v90m_process_linear` or
`v90m_process_lin_rx`): a G.711 quantiser on our side would bury the PCM
downstream in its noise. `codec_linear_rx` is unused when calling.

## Blocks

`n` received samples in, `n` samples out, any `n` (1 included). The result
does not depend on how the samples are cut into blocks (`test/api/test_api.c`
checks it). Ten milliseconds (80 samples) is what the examples and v90d
use. The calls return `V90M_OK`, or `V90M_EINVAL` for `m` NULL, or `rx` or
`tx` NULL with `n > 0`.

Bits are made and taken inside the call: `getbit` for every bit the modem
transmits, `putbit` for every bit it receives, at the moment the bit is
needed or decided, and `on_event` right after the sample at which a state
change happened. A V.42 endpoint on the pump sees the timing it would see
sample by sample, whatever the block length.

## Clocks and timing

- **One sample in, one out.** The modem has no clock of its own: it runs
  at the rate the program feeds it. Receive and transmit must be the same
  8000 samples a second; the calling V.90 / V.92 modem assumes that its A/D
  and D/A share one clock (`modem/v90a.h`).
- **Keep up with the line.** The program must call it fast enough to keep
  the codec fed. On v90d's ARM926 at 400 MHz a design step of V.92
  answering once fell behind the line by 0.3 s at one step per sample,
  hence the paced design (`modem/answer.c`, `DESIGN.md` 4.2a). The CPU
  figures are in the README ("Memory and CPU") and in
  [limits.md](limits.md).
- **Clock offset.** The answering (digital) side runs on the codec's clock,
  which is the network's; its receivers follow the caller's clock. The
  calling V.90 / V.92 side measures its clock against the network's in
  Phase 2 and Phase 3 and follows it; the simulated lines it was tested on
  run up to +-100 ppm (`docs/history/PROGRESS.md`, C5 and C6).
- **Time-outs** are counted in samples, so line time is what counts, not
  wall time.

## The host's line events

A host behind a jitter buffer (nsdiald on RTP, an ATA) knows what the
modem can only infer: where it played fill in place of a lost or late
frame, and where it inserted or dropped a whole frame. Since 0.8.0 it can
say so: `v90m_line_gap`, `v90m_line_slip` and `v90m_line_hint`
([api.md](api.md#the-hosts-line-events) has the ranges and returns).
Positions are in the modem's own count of samples received, so the host
counts what it gives `v90m_process_*` and reports in that count; nothing
depends on the size of its blocks.

**A report is never an order.** The library weighs each one against what
its receiver sees, and a wrong one (an event that did not happen, or not
where it says) costs no more than the event itself would have; usually
nothing (Review Focus 3 of the 0.8.0 plan, `test/api/test_line_events.c`).

- **`v90m_line_gap(m, first_sample, n)`**: the fill a jitter buffer plays
  in a lost or late frame's own slot (zeros, or comfort noise), the count
  not moving. Report it before giving those samples. The V.90 and V.92
  calling receiver (the PCM downstream, the one a fill throws off: a fill's
  symbols decided as data start its feedback line running away) holds its
  adaptation and its error watches across the span, as for a hole it finds
  itself (0.8.0 line E2), wherever the signal there is 15 dB or more under
  the data's level; alone its fill watch takes a window as fill at 18 dB.
  No window of a live downstream fell more than 11 dB under the data's
  level (`test/test_v90arx_robust.c`, fill_never_on_data: 4 dB short of
  15), so a gap named on live data holds nothing and costs nothing, and
  one named at the wrong sample holds only what lies in it and is fill.
  Measured
  (`test_line_events`, 20 ms of comfort noise at -50 dBm0, with the
  receiver's own watch forced off): unreported, a retrain; reported, held,
  1114 of 281231 bits wrong in the 6 s after and no retrain (V.90; V.92
  likewise), the very call the watch makes of it alone, sample for sample.
  The span is taken 32 samples early and 128 late (a host's count a little
  off; the receiver sees the fill's end late), which costs nothing over
  live data. With the watch at work the report changes nothing for such a
  fill: the watch finds it alone. The other receivers (V.34 either way,
  V.90's V.34 upstream, x2's and K56flex's, V.32bis, V.22bis) ride a fill
  out by themselves and lose only its bits
  ([limits.md](limits.md), "A packet bearer's faults"): there the report is
  counted, nothing more.
- **`v90m_line_slip(m, delta, at_sample)`**: a whole frame inserted
  (`delta > 0`: the stream later by that much) or dropped (`delta < 0`:
  those samples never reach the modem), up to 480 samples (a 60 ms
  frame). `at_sample` is the first sample inserted, or the first given
  after the dropped ones, so the call may come before or after them.
  V.34's receiver (calling or answering) and the V.34 upstream of V.90
  and V.92 answering take it as their error watch's alarm, sooner: once a
  run of bad symbols that follows `at_sample` (over the watch's limit,
  sixteen good in a row ending it) has lasted 400 ms, the same-rate
  renegotiation whose B1 puts the decoder back in step begins, where the
  watch takes about a second. A run that ends sooner (a burst of noise up
  to 250 ms with reports every 100 ms brought a resync each before the
  wait) or none at all, and the report lapses. Measured (`test_line_events`,
  +-1 to +-480 samples, 3429 and 3200 symbols a second, both roles): most
  slips about 11000 to 13000 bits wrong reported, about 29000 unreported,
  one renegotiation either way; over every row 53 % of unreported. Nothing but
  the receiver's own runs starts a renegotiation, under the error watch's
  rules: never after a relapse, never a drop, two at once and one more
  every 5 s at most. A false report costs nothing, and a host reporting a
  slip every 100 ms for a minute brought none on a clean line, and on
  lines with slips or noise bursts the same renegotiations and rate as
  unreported.
  **The V.90 and V.92 calling PCM downstream (0.9.0, line E11)** moves
  back in step at the host's figure, with no retrain. Its symbol clock is
  the sample clock, so a slip moves every symbol after it and the data
  frame's interval (6 symbols) with them. Reported before the samples are
  given (or up to 64 samples after: nothing decided out of step yet), the
  stream is put back where it moved, ahead of the receiver's
  interpolator: an insertion is left out sample for sample (no bit wrong
  in `test_line_events`); a drop of up to 160 samples gets as many zeros
  in its place (its symbols' bits lost), a longer one only the zeros that
  put the data frame's interval back (0 to 5: whole frames lost). Reported
  later (the samples after it already decided out of step and adapted
  on), what the receiver learnt goes back to a snapshot from before the
  slip, the symbol numbers move instead of the stream, and the decisions
  since are made again under their true numbers from the outputs they
  were decided from (kept for the last 1024): a slip reported 20, 60 or
  100 ms after it costs some 750, 2600 or 4500 bits (V.90 at 46666).
  The echo canceller's reference moves with the stream, its history with
  it: the echo reaches the modem through the host's buffer like the rest
  of what it hears. Either way the adaptation holds for some 54 ms, and
  its last 24 ms check the decisions (those not held as a bearer's fill):
  more than one in 8 far off, the report was wrong, and the shift is
  undone (a false report costs some 2000 to 3000 bits). A shift of a
  multiple of 6 moves no interval and cannot be checked: it stands. A
  budget of 4 reports, one back every 5 s and one for each shift the check
  confirmed, bounds what a host whose reports are wrong can cost (a report
  every 100 ms for a minute: about 1 % of the bits, no restart). The V.92
  PCM upstream, on this receiver's clock, takes nothing of a slip (no bit
  wrong at the far end). `V90M_OK` says a report was taken and counted,
  not that the receiver acted on it: it does not with its budget spent,
  with another report ahead still waiting, outside data mode's decision
  directed operation, or past 960 samples of shift not yet confirmed (two
  of the host's largest within one hold), and no status says so (the end of `v90m_status` is
  0.9.0's link supervisor's). A host reports at once: V.92 at 53333
  retrained at some places of a call on reports 60 and 100 ms late (V.90
  on none up to 100 ms). Limits in [limits.md](limits.md): on a
  band-limited analogue line behind the host's buffer a drop still runs
  the decision feedback away (one retrain, as unreported).
  The other receivers come back in step by their own watches, as without
  the call (V.32bis and V.22bis ride it out; x2's upstream retrains;
  K56flex ends the call on a whole-frame shift, and
  since the 0.8.0 follow-up 5 s after a one-sample slip too, on a deaf
  watch of its own, `K56D_ERR_DEAF`: its upstream receiver, out of lock
  and unseen by the frame watch, had stayed garbled for the rest of
  `test_line_events`' 120 s; we neither retrain nor renegotiate there).
  Re-aligning those in place at the host's exact figure needs their slip
  hooks (line E9 and E10), not done.
- **`v90m_line_hint(m, approx_delta, at_sample)`**: for a host that cannot
  tell exactly (an ATA's report of a step of more than 4 ms, two to four
  seconds late: `at_sample` may be up to 5 s back). `approx_delta` 0 says
  the alignment was lost there by an unknown amount (a jitter buffer's
  resync): taken as a slip report is, its window from now when
  `at_sample` is past. Any other size is counted only: two to four
  seconds on, the error watch (a second) or the frame watch has acted.

All three return `V90M_ESTATE` and do nothing when no user data moves
(before data mode, in a retrain or rate renegotiation, after the end): a
slip reported after the fact may find the receiver already retraining for
it. `v90m_status.line` counts the reports taken.

The best a host can do is still not to need them: a fixed jitter buffer,
no packet loss concealment (a repeated packet is a real shift, not fill),
no adaptive playout.

## Echo delay

`v90m_cfg.echo_delay` is the number of samples from a sample leaving the
modem to its echo starting back: the driver's buffering, both ways. It is
`>= 0`, or -1 (the default) for "measure it in every start-up".

- Answering V.90 / V.92, x2, K56flex: the echo canceller spans 12 ms,
  placed where the echo is; with -1 the distance is found by correlation
  during training (`DESIGN.md`, 4.2, `modem/ecdly.h`).
  `v90m_stats.echo_delay` reports the value in use. The search covers
  1280 samples (160 ms). With a round trip (Phase 2's) under 1024 samples
  (128 ms) it covers 0 to 160 ms; with a longer one it covers the round
  trip less 128 ms to the round trip plus 32 ms, where the far hybrid's
  echo comes back when the caller is behind a packet network (an ATA's or a
  VoIP gateway's jitter buffers: 302 ms on a Cisco IOS FXS port). This
  round-trip-centred search is Will Sowerbutts's `ecdly_near` (PR #1,
  V.90), extended to V.92, x2 and K56flex in 0.6.0. Its reach ends at
  about 3510 samples (439 ms); an echo later than that is not cancelled.
  The trade-off: with a round trip over 128 ms an echo earlier than the
  round trip less 128 ms (a near hybrid's, from the line interface's own
  path) is outside the search, and there is one canceller, so it is not
  cancelled. Behind a packet link (nsdiald, RTP) the digital modem has no
  hybrid of its own and the far echo is the only one; a host whose line
  interface has a hybrid of its own as well, on a long round trip, should
  give `echo_delay` explicitly only if the near echo is the stronger.
- Answering V.34: the search finds our own path's delay (0 to 160 ms) and
  a second canceller is placed a round trip later for the far echo
  (`modem/v34dx.c`; with a round trip over 160 ms, where a second search
  near it finds that echo), so both are cancelled; its reach is about
  500 ms.
- Calling V.34: -1 has it found in training (`modem/orig.h`).
- Calling V.90 / V.92 (0.8.0): with -1 the distance is measured in every
  start-up's Phase 3, on MD (V.92's PCM upstream: TRN1u), as answering
  measures its own (`modem/v90a.h`). The canceller learns on 0 at once
  while the search covers 0 to 160 ms; with Phase 2's round trip over 128
  ms a second search covers the round trip less 128 ms to the round trip
  plus 32 ms, where the line's hybrid is when the caller is on a packet
  network (a 302 ms round trip through a Cisco IOS FXS port: test_orig_v90,
  test_orig_v92). There is one canceller: it takes the stronger of the two
  peaks if it clears the noise (a correlation coefficient of 5/16, five
  times its spread with no echo: a line with no echo keeps 0), and moves
  (learning afresh) only when that is not where it already is, so a near
  echo on a long round trip stays cancelled. The reach is about 3510
  samples (439 ms), as answering's. A given value is used as it is, up to
  1919 (over 202 samples see Phase 2, below). `v90m_stats.echo_delay` is still
  -1 when calling.
- Phase 2 (either end, when given a delay) takes it off its round-trip
  measure and sends its reversals that much early. Over 202 samples (the
  40 ms turn-round less the reversal detector's and the transmitter's
  delays is 203, and the state that sends it starts one sample after the far
  end's is heard) a reversal is due before the far end's is heard: it goes out at
  once, late at the line by the difference, and the far end's round trip
  is that much long. Before 0.7.8 such a delay stopped Phase 2.

## Levels and ceilings

- `tx_level`: transmit RMS outside the PCM modes, 16-bit units, `>= 0`;
  default 3000 (about -14.4 dBm0 on the scale above). `v90m-replay`'s
  default is -12 dBm0. V.34, and the upstream of V.90, V.92, x2 and
  K56flex, go at 7903 (-6 dBm0) at most, V.22 and V.22bis at 11000,
  V.32, V.32bis and V.32terbo at 9000. In the calling V.92 modem the
  PCM upstream is sent at this level as well (`DESIGN.md`, 4.2d).
- `max_tx_code` (answering, V.90 / V.92): the most downstream power the
  caller may ask for, -0.5 dBm0 less 0.5 dB per step, 1..31; 0 = 23 (-12
  dBm0, the figure `modem/answer.c` gives for the public network rules).
  Unused when calling (0..31 accepted).
- `max_down_bps` and `max_up_bps`: rate ceilings in bit/s, 0 = none.
  `max_down_bps` caps what we send, `max_up_bps` what we receive (named
  from the answering, server side), in V.34, V.90 and V.92, either role.
  V.92's PCM upstream (up to 48000) is under `max_up_bps` answering and
  `max_down_bps` calling; 33600 holds it at 33333. V.32bis (either role)
  runs one rate both ways, under the lower of the two. Unused in V.21,
  V.22, V.22bis and Bell.

## What the program does itself

The library is the modem from the moment the line is connected. The
program does the rest:

- **Hook and ringing.** Answering: create or `v90m_reset` the modem when
  the line goes off-hook; it begins with 200 ms of silence and the answer
  tone (`DESIGN.md`, 4.1). Go on-hook when the call has ended.
- **Dialling and call progress.** Calling: dial, and watch dial tone,
  ringing and busy, yourself. The calling role starts when the far end has
  answered; it then waits for the answer tone (10 s, then
  `V90M_END_NO_ANSWER_TONE`). `send_ci` sends CI before the answer tone
  (V.8 7.1).
- **The end of a call.** Stop when `v90m_state.end` is not
  `V90M_END_NONE` (or on `V90M_EV_ENDED`). To hang up, `v90m_cleardown`
  where the modulation has a cleardown signal (V.90, V.92, V.34); when it
  returns `V90M_ESTATE` there is nothing to send: just stop calling
  `v90m_process_*`. v90d ends every orderly call with a cleardown after
  the V.42 release, so the far modem reports the end at once (`DESIGN.md`,
  4.2).
- **Data.** The bit pump carries bits only; framing, error control and
  compression are separate objects ([error-control.md](error-control.md)).
  During a retrain or rate renegotiation the data stop
  (`V90M_EV_DATA_STOPPED`) and the program holds its side: v90d's driver
  holds V.42 and PPP, timers included, until data mode is back
  (`DESIGN.md`, 4.2).
- **Threads.** One thread per modem object at a time; callbacks run on the
  thread that called `v90m_process_*`. There is no global state, so any
  number of modems may run in one process.
