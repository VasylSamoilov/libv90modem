# Error control

Once connected, the modem is a synchronous bit pump: it calls `getbit` for
every bit it transmits and `putbit` for every bit it receives, from inside
`v90m_process_*`. Two objects of the library sit on that pump, each with
its own memory and no allocation after create or init:

- `v90m_async_*`: start-stop characters (V.14 basic), no error control;
- `v90m_ec_*`: a V.42 endpoint (LAPM, detection phase, start-stop fallback,
  breaks) with V.42bis or V.44 compression, and optionally MNP (V.42
  Annex A) for an answering modem.

Use one of them, or framing of your own. Neither makes callbacks: the
program moves bits between the modem's callbacks and the object, and
octets in and out with write / read.

## Start-stop characters (V.14)

Characters of 1 start bit, 8 data bits LSB first and 1 stop bit, mark when
idle. Pass `v90m_async_getbit` and `v90m_async_putbit` as the modem's
`getbit` / `putbit`, with the object as `user` (or call them from your own
callbacks, as `examples/call_loop.c` does). The queues are fixed at 512
octets each way, and all 512 hold an octet (up to 0.5.0 they held 511). A
character received while the receive queue is full is dropped and not
counted: read often enough, or use the V.42 endpoint, whose start-stop
mode counts its overruns (`async_overruns`).

| | |
|---|---|
| `v90m_async_create(&err)`, `v90m_async_init(mem, len, &err)` | NULL on failure, `*err` as for `v90m_create` / `v90m_init`; memory `V90M_ASYNC_MEM_SIZE` |
| `v90m_async_reset`, `v90m_async_destroy` | |
| `v90m_async_write(a, buf, n)` | octets accepted |
| `v90m_async_read(a, buf, max)` | octets delivered |
| `v90m_async_tx_pending(a)` | queued or being sent |
| `v90m_async_frame_errors(a)` | characters with a framing error |

This is what V.21, Bell 103 and any modem without error control speak. A
V.42 endpoint falls back to start-stop by itself when the far end has no
V.42 (below), so a program that always uses `v90m_ec_*` needs no framer of
its own.

## The V.42 endpoint

One endpoint on the bit pump of a connected modem:

```
getbit  -> v90m_ec_tx_bit(ec)          every bit the modem sends
putbit  -> v90m_ec_rx_bit(ec, bit)     every bit the modem receives
getbits -> v90m_ec_tx_bits(ec, n)      V.34's bits by groups instead, where
putbits -> v90m_ec_rx_bits(ec, w, n)   v90m_set_bit_groups has set them
every ms   v90m_ec_tick_modem(ec, m, ms)
                                       timers (T400, T401, T403; MNP's T401, T402, T404)
octets     v90m_ec_write / v90m_ec_read
data stops, moves, new rates (the modem's events)
           v90m_ec_line_stopped, v90m_ec_line_restored, v90m_ec_set_rates
```

`v90m_ec_cfg_default(&cfg, originator)` fills the configuration:
`originator` 1 for the calling end, 0 for the answering end. The defaults
(`v42/v42.c`): detection on, start-stop fallback on, `t400_ms` 750 calling
and 3000 answering (a caller with V.42 may send only marks for a while after
CONNECT before its ODP; hardware answerers wait as long),
`establish_ms` 30000, `V90M_COMP_AUTO`, V.42bis and V.44 wanted both ways
(V.42bis 2048 codewords, strings of 32; V.44 2048 codewords, strings of
255, history 4096 offered, a caller's up to 8192 taken). `v90m_ec_create`,
`v90m_ec_init` and `v90m_ec_reset` check every value against its range
([api.md](api.md), `v90m_ec_cfg`) and
give `V90M_EINVAL` outside it; `v90m_ec_reset` restarts the endpoint with
a new configuration.

**When to start it.** At connection (`V90M_EV_CONNECTED`, or
`v90m_state.connected` turning 1), with `v90m_ec_reset`. Until then
`getbit` may return 1 (mark) and `putbit` may drop the bit, as the
examples do. When answering and `v90m_state.odp_bypass` is 1 (two V.92
modems that both named LAPM in V.8, V.92 9.3.1), set `detect = 0`: the
caller skips the detection phase.

*For an HST-capable call* (`V90M_MOD_HST` offered, `mnp.enable` 1), link
before the first sample; resetting at `CONNECTED` is harmless:

1. Create and configure the endpoint (`mnp.enable` 1) and the modem.
2. `v90m_ec_link_hst(ec, m)` before the first `v90m_process_*` call. The
   modem offers HST only to a linked endpoint, and decides at the end of
   ANSam; after that the call gives `V90M_ESTATE`.
3. At `V90M_EV_CONNECTED`, `v90m_ec_reset` as above. It keeps the link and
   an LR the caller sent during our training, which is answered at our
   first bit. Give the rates with `v90m_ec_set_rates` after that reset and
   at each `V90M_EV_RATES`, as for any MNP call.
4. For the next call, link again before its first sample, whether you
   reset the modem (`v90m_reset`) or create a new one: both start
   unlinked. Linking starts the endpoint's call afresh, as
   `v90m_ec_reset` with its configuration does, so the link alone
   readies the endpoint for the next call.

On an HST call, `CONNECTED` comes at the opening rate (9600 bit/s
forward); once MNP is up, the forward channel retrains at the best rate
both ends agreed: `DATA_STOPPED`, `DATA_MOVING` and `RATES`, handled as
for any retrain (`v90m_ec_line_stopped`, `v90m_ec_line_restored`,
`v90m_ec_set_rates`). An HST caller that sends no LR ends the endpoint
with `V90M_EC_R_NO_EC` at our training's end plus 5 s: clear the call down
then (`v90m_cleardown`, `V90M_END_CLEARDOWN_OURS`); a host that does not
has the modem end it 15 s after HST began, with `V90M_END_HST_FAILED`.

*HST through the V.42 XID* (`V90M_OPT_HST_XID` too) needs nothing more
of the host: the same link, the reset at `CONNECTED` (a V.22bis call),
the rates at each `RATES`, `v90m_ec_line_stopped` and
`v90m_ec_line_restored` on the data's stops and starts. On such a call
the endpoint is the unlinked one (T400, ODP, LAPM) while LAPM answers
the caller's USR "HST" set in its XID with ours, and gives no
compression set in that response. The caller's DM within
`V42EC_XID_COMMIT_MS` (3 s) of that response, or its V.22bis carrier
lost then (the DM lost), commits the call: MNP-HST takes LAPM's place in
the endpoint with no LR (framing mode 3, FCS-16, the streamlined
layouts, the XID's rates, k 8 as recorded whatever `mnp.link.k` says; we send LTs of at most `mnp.n401` octets and
take up to 256), and the data written before is kept. The modem's
switch is `DATA_STOPPED` (`connected` stays), then `RATES` and
`DATA_MOVING` once our training is out and the back channel heard. The
caller's first frame (its LA, N(R) 0) confirms the link; none by our
training's end plus 5 s ends the endpoint with `V90M_EC_R_NO_EC`, as on
the LR path. `v90m_ec_get_hst_info` reports which path agreed HST, both
ends' 0xC0 values and the trigger.

The link is two-way, and either side ends it: `v90m_destroy` and
`v90m_reset` of the modem; `v90m_ec_destroy` of the endpoint, a
`v90m_ec_reset` with `mnp.enable` 0, or linking it to another modem.
Linking a second endpoint to a modem unlinks the first. So the two may be
destroyed in either order, and one endpoint may serve a new modem per
call. An unlinked endpoint (its modem gone, say) is the plain one, with
T400 counted from its next tick.

A host may also feed and tick the linked endpoint from the first sample
on, through the start-up. Until the modem connects on another path, the
endpoint holds T400; from then on it is the unlinked endpoint, with T400
counted from `CONNECTED`. Between calls, reset the endpoint as usual;
for a linked endpoint that reset is optional, since linking it for the
next call starts it afresh. An endpoint neither reset nor linked again
starts again by itself only when the next call is an HST call (it sees
the new call's mailbox); a following non-HST call would meet the last
call's state, as with any endpoint that is not reset.
Use one pattern or the other, not both: a host that feeds the endpoint
before `CONNECTED` does not reset it at `CONNECTED`. Once the endpoint has
sent a bit, a reset is a fresh start: the LR it took during our training
and the MNP link begun on it are dropped, and the call then rests on the
caller repeating its LR within that window.
A frame half-received when the endpoint is reset is lost, and the caller
repeats it (an LR, within the HST window of our training's end plus 5 s).

**The detection phase** (V.42 7.2.1). The originator sends the ODP until
two ADPs are seen, or the answerer's flags (an answerer without the
detection phase), or T400 passes; the answerer sends mark until the ODP,
then the ADP. Without an ODP, a frame starts LAPM at once, and so do flags
in a row: 32 of them when the receive rate given (`v90m_ec_set_rates`) is
14400 bit/s or more (18 ms there, 7 ms at 34667), three on a slower line,
on an HST call or with no rate given. Fewer flags do not, and mark goes on:
a USR Courier V.92 caller (3453C) opens its data with a stuck transmit
buffer of up to five flags and an abort, over and over, then sends mark,
then the ODP. So give the rates right after the create or the reset, before
the first bit. An ODP that follows the flags before any frame still gets
the ADP, once. If T400 passes without an error-correcting peer, the
endpoint goes to `V90M_EC_ASYNC` (start-stop, no correction) with
`fallback` 1, or disconnects (`V90M_EC_R_NO_EC`) with `fallback` 0
(`v42/v42.h`).

**Partial ODP at the deadline.** A fast answerer can receive the first
two DC1 characters of an originator detection pattern (ODP) in one
decoder block and the next two in another. With the default T400
(`t400_ms` 0 or the default, 750 or 3000) and a receive rate of at least 14400 bit/s supplied
by `v90m_ec_set_rates`, the answerer allows up to 5 ms once to finish
a pattern in progress. This applies across modulations using the normal
V.42 detection path. The separate HST window and MNP frame hold still
apply as before.

The two most recent characters must be DC1 with alternating parity,
with at most 22 marks between them and at most 22 since the last.
Two more characters with those gaps take at most 64 bits. The full
four-character pattern is still required to select LAPM by ODP.
A broken pattern or an expired hold follows the configured fallback
policy. Start-stop fallback preserves buffered characters. Silence,
ordinary text and a lone DC1 get no extra time.

**States** (`v90m_ec_state`): `V90M_EC_DETECT`, `V90M_EC_ESTABLISH`,
`V90M_EC_CONNECTED`, `V90M_EC_ASYNC`, `V90M_EC_RELEASING`,
`V90M_EC_DISCONNECTED`; the reason for the last is in
`v90m_ec_status.reason` (`V90M_EC_R_*`). Data moves in
`V90M_EC_CONNECTED` and `V90M_EC_ASYNC`.

**Compression.** V.42bis or V.44 when both ends agree in the XID exchange;
V.44 is preferred where both ends have both. `comp_policy`
(`V90M_COMP_AUTO`, `_ALWAYS`, `_NEVER`) is for our encoder. A decoder
error releases the connection (`V90M_EC_R_COMPRESSION`).
`v90m_ec_get_status` reports what was agreed (`comp_alg`, `comp_tx`,
`comp_rx`, the parameters per direction) and what is in use now (`enc_on`,
`dec_on`, `alg_on`). V.42bis's P1 (`v42bis_p1`) has a ceiling of
`V42COMP_MAX_CODEWORDS` (2048 in this build: the size of the dictionary
arrays); the endpoint never proposes more. Should a direction be agreed
that the encoder or decoder cannot run (only a bug could do it), the
connection is released with `V90M_EC_R_COMPRESSION` rather than run
uncompressed while the far end compresses.

**The XID exchange.** Our XID command gives the HDLC optional functions in
three octets (bit 16 set, bit 17 for the 32-bit FCS), the form real modems
send: some take nothing after a mask of another length, our compression
offer included. An answer has the form of the command it answers, three
octets or four. The V.44 parameters go last, in the user data subfield,
which has no group length (V.42 12.2.1.3). A responder that answers a
smaller window `k` or a shorter `N401` than we proposed for our sending
direction is taken at its word. Compression values answered above ours
(V.42bis P1, P2; V.44 P1, P2, P3) are not an error: "the lower value
shall be selected" by both ends (V.42bis 5.1, V.44 7.4), so ours are
taken, and a far end that then encodes above them is a compression error
(`V90M_EC_R_COMPRESSION`). V.44's history (P3) is offered as configured,
4096 by default, and since 0.8.0 a caller's XID that offers more is
taken up to 8192 in either direction (MNP-C4, owner D-F4) unless
`lapm.v44_p3_*` is set below 4096; `v90m_ec_status` has the values in
force (`v44_n8_tx`, `v44_n8_rx`).

**An SABME after data.** In the connected state an SABME ends the link
(`V90M_EC_R_PROTOCOL`), as V.42 8.4.9.1 has it ("the receipt, while in the
connected state, of an SABME" is a criterion for termination); LAPM does
not reset the link as LAPD does. The one exception is the clause's own: an
answerer that receives the originator's SABME again before any data has
moved (our UA was lost) answers UA once more.

**Bounded waits** (a ruling that departs from V.42). V.42, like HDLC,
starts the retransmission count again at each timer recovery (8.4.8): a
peer that answers every poll (RR with F=1) but never acknowledges an I
frame keeps the link up for ever with nothing moving, and so does one that
answers every I frame with a REJ that acknowledges nothing. Here every
wait is bounded: after `n400` recoveries (timer recoveries, and go-backs
on a REJ that acknowledges nothing, counted once a `t401_ms` at most
however fast they come) with I frames unacknowledged and V(A)
not moving, the next one releases the link with `V90M_EC_R_N400` (about
(`n400` + 1) x `t401_ms`: 11 s with the defaults). With `n400` 1 one
recovery is still made. Acknowledged data starts the count again; a
destructive break, which resets the data path but moves no data, does
not. A peer that says it is busy (RNR) is not counted: V.42 8.4.7 lets
that last, and the program, which stops being able to write, decides.
T403 is off by default (`t403_ms` 0): with nothing unacknowledged a peer
that has gone silently is not noticed by V.42 itself; the modem's loss of
carrier (`V90M_EV_ENDED`) is what tells. Set `t403_ms` to have an idle
link polled.

**A frame lost twice.** A frame that does not arrive is asked for with a
REJ. When the frames after it show that the far end has sent it again and
it was lost again, one more REJ goes (V.42 8.5.1 allows it); after that the
far end's own timer (T401, often a second or more) brings it. The second
REJ is what keeps short losses on a noisy line from stopping the data for
that long. There is only one because a far end may count REJs against its
retransmission limit, and would drop the link in a long noise. Bench
results are in [limits.md](limits.md).

**Flow control.** `v90m_ec_write` takes what fits (`v90m_ec_write_space`
says how much); `v90m_ec_read` gives what has arrived
(`v90m_ec_read_avail`). In error-corrected mode the far end is held off
when the program does not read, and nothing is dropped; in
`V90M_EC_ASYNC` there is no flow control and receive overruns are counted
(`async_overruns`). `v90m_ec_tx_idle` is 1 when everything written was
acknowledged; `v90m_ec_tx_busy` when a frame is still leaving the
transmitter.

**Retrains and renegotiations.** The modem stops the data
(`V90M_EV_DATA_STOPPED`, `v90m_state.moving` falling to 0) and reports when
it moves again both ways (`V90M_EV_DATA_MOVING`, `moving` back to 1). Pass
both on, within the sample they happen (from the event callback, or by
checking `v90m_get_state` after each sample): `v90m_ec_line_stopped` on the
falling edge, `v90m_ec_line_restored` on the rising one.

- `v90m_ec_line_stopped` notes the frame in flight and begins no new frame
  until the line is back: the modem may take our bits again a round trip
  before data moves both ways, and they are flags then.
- `v90m_ec_line_restored` aborts the frame the stop cut, if it is still
  going (its head went before the stop; an I frame comes again through
  LAPM's poll), opens the next frame with two whole flags (an x2 rate change
  resumes after fill ones, our last flag cut short), and has LAPM poll the
  far end when frames are still unacknowledged. Frames begun after the
  restore are never touched. Without a `v90m_ec_line_stopped` before it,
  only the poll happens.

The receiver for its part takes a frame whose opening flag was lost after a
run of ones when its FCS holds (`v42/v42_hdlc.h`), which is how a U.S.
Robotics x2 client resumes after its rate change.

The endpoint's timers are held between the two calls, whatever it is doing:
the detection phase's T400 (both roles), the establishment's
(`establish_ms`), the wait for an MNP caller's LR on an HST call, a
connected link's. Nothing can arrive or be answered then, and a retrain in
the first seconds of data mode must neither end in start-stop mode nor use
up `n400`. A release begun meanwhile still runs out, and so does the window
of a switch to HST through the XID, which is itself a stop (5 s from the end
of our training). Without the two calls the stop counts against every one of
them.

**A far end that stops answering.** A modem can lose its place in the data
while its carrier stays good: it answers no poll, neither modem sees
anything to repair, and after `n400` polls the link ends. With the modem
at hand, the endpoint has it retrain first: after 3 polls in a row without
any answer (some 4 s with the defaults), or 2 (3 s) where the far end goes on
sending good frames, data mode up and our own receiver not lost. That takes `v90m_ec_tick_modem` in the place of `v90m_ec_tick`
(an endpoint linked with `v90m_ec_link_hst` needs no change), and both
calls above. `v90m_get_restarts` gives the cause as `V90M_CAUSE_EC_SILENT`.
At most 2 such retrains, forgotten after a minute of data with the polls
answered; then, or when the modem refuses (`v90m_retrain`'s limits, or a
modulation without one), `n400` ends the link. Not asked for: a far end
that answers but acknowledges nothing ("Bounded waits"), one that is busy,
or `n400` of 3 or less.

**A link that lives on repeats.** A receiver out of step can still read a few
frames: the polls are answered, REJs come, and next to nothing gets through.
The endpoint asks for the same retrain, with the same cause and limits, when
recoveries fill more than three quarters of the time: a level rises by the
time spent in recovery, falls by three times the rest, and the retrain comes
at eight full windows and T401s (12 s at 33600 bit/s, 62 s at 2400). A
recovery of ours lasts from the last acknowledgement before a frame is sent
again until all that was sent then is acknowledged. LAPM watches the far
end's frames too, by the time a REJ of ours is open. MNP also asks when one
LT has been sent again `mnp.n400` - 2 times. In simulated links at 33600 and
2400 bit/s nothing is asked for at bit error rates up to 3e-5 in 20 minutes,
nor after single bursts of up to 1 s; at 33600 bit/s and 1e-5 not once in 20
hours, also where the far end sends no REJ; half of the eight would be
reached there once or twice an hour.

**The end.** `v90m_ec_release` is orderly (DISC, then wait for UA);
`v90m_ec_abort` stops without a word when the line is gone, in every
state (detection and start-stop mode included), and the state is
`V90M_EC_DISCONNECTED` (`V90M_EC_R_LOCAL`) on return. After
`V90M_EC_DISCONNECTED`, if the line is still up, keep the bits moving for a
few dozen more so that a final UA or DM gets out. Then the modem's
cleardown, where there is one.

What the far end was told had arrived is the program's, also after the
end: a far end may release the moment its last frame is acknowledged,
with the program still behind. If the modem ends while the line is stopped
(`V90M_EV_ENDED` with no `V90M_EV_DATA_MOVING` before it), no timer will end
the endpoint: call `v90m_ec_abort`. Read until `v90m_ec_read_avail` is 0 before
`v90m_ec_reset`, `v90m_ec_link_hst` or `v90m_ec_destroy`; more can stand behind it than it says
(a compressed frame is many times its size). Two ends leave less: after
our own `v90m_ec_release` only what `v90m_ec_read_avail` gave then, and what
follows a decompression error is dropped (`V90M_EC_R_COMPRESSION`, also
when the error is met only in this reading).

**Breaks** (V.42 12.3.1). `v90m_ec_send_break(ec, opt, len10ms)`, `opt`
one of `V90M_BRK_NONDESTRUCTIVE_INSEQ`, `V90M_BRK_NONDESTRUCTIVE_EXPEDITED`,
`V90M_BRK_DESTRUCTIVE_EXPEDITED`, the length in 10 ms units: `V90M_OK` when
the break is on its way, `V90M_ESTATE` when error control is not up or a
break of ours is still pending. `v90m_ec_get_break` returns 1 with `*opt`
and `*len10ms` when a break came, in its place among the octets read, else
0. After a destructive break from the far end nothing of ours goes until it
has answered a poll that follows our BRKACK (one round trip): V.42 does not
say whether it numbers its frames from 0 as it sends the break or when it has
the BRKACK, and until that answer a frame with an old N(R) is dropped, not
taken for a protocol error.

**MNP** (V.42, 1996 Annex A) is off by default. Set `cfg.mnp.enable = 1`
on the answerer to accept a caller's link request (LR) in start-stop
(framing mode 2) or HDLC (mode 3) during detection.

A caller that sends the originator detection pattern (ODP) first may
miss our answer pattern and try MNP instead (7.2.1.2). In that case
`v90m_ec_status.protocol` initially reports LAPM. During detection only,
a valid start-stop LR with a good checksum can change it to MNP. We
finish the answer pattern and reply in start-stop even when the LR
requests HDLC for data (A.6.4). Once that caller starts LAPM with flags
or a frame, a later LR cannot change the protocol. This choice is
independent of `cfg.fallback`, which controls uncorrected start-stop
operation at T400.

Calling, `v90m_ec_set_mnp_call(ec, V90M_MNP_CALL_AFTER)` asks for MNP with
an LR of our own when T400 ends and the far end has shown no V.42
(7.2.1.2 leaves this to the originator); `V90M_MNP_CALL_DIRECT` does so at
once and looks for no V.42. The LR goes out in start-stop, up to three
times. A reply LR gives MNP, an LD ends the link, and with no reply
`cfg.fallback` decides between start-stop with what has arrived and
`V90M_EC_R_NO_EC`. Set `cfg.mnp.enable = 1` and call it after each reset.

Breaks are LNs (types 1 to 3, the three `V90M_BRK_*`); `v90m_ec_release`
sends LD 255 and the state is `V90M_EC_DISCONNECTED` at once: keep the bits
moving until `v90m_ec_tx_busy` is 0.

- *Line rates.* MNP's T401 depends on the line's speed (A.7.5.1: the
  time a window of LTs and an LA take, plus a round trip; T404 too, Table
  A.10). Give the rates with `v90m_ec_set_rates(ec, st.tx_bps,
  st.rx_bps)` after the `v90m_ec_reset` at `V90M_EV_CONNECTED` (a reset
  forgets them: call it after each one), and again at each
  `V90M_EV_RATES`. The answering program of
  [getting-started.md](getting-started.md) does both. Until then MNP counts 2400 bit/s: T401 is then
  3.0 s (framing 3, k 8, N401 64) where 14400 bit/s needs only the 1.5 s
  floor, and far too short below 2400 (at 300 bit/s about half the LTs
  went twice). The rates are kept
  through detection and taken by the link when it starts; LAPM ignores
  them (its timers are `lapm.t401_ms` and `t403_ms`). The endpoint does
  not read them from the modem itself: it is an object of its own with no
  handle on a `v90m_t` (it runs as well over another modem, a recording or
  a test rig), and the host already handles both moments, so one call
  keeps the two objects apart.
- *T400 at 300 bit/s.* A mode 2 LR at 300 bit/s takes about 1 s, longer
  than a T400 of 750 ms (a host's setting; the answering default is 3000). When T400 runs out while a start-stop frame that begins
  as an LR is under way (SYN DLE STX, an LI of 2 to 254, type 1), it is
  held once, until that frame ends, and at most 2000 ms
  (`V42EC_T400_LR_HOLD_MS`): an LR then gives MNP, anything else
  start-stop at the frame's end. Other frames, typed text with SYN DLE STX
  included, and HDLC frames are not waited for, so a caller that sends no
  LR gets start-stop when T400 ends, as with MNP off. The hold needs the LR's
  first octets: an LR begun in the last ~165 ms before T400 at 300 bit/s
  falls to start-stop.
- *The start-stop FCS.* The FCS of framing mode 2 (its initial value and
  octet order) is not given by the text; the code takes CRC-16/ARC
  (initial 0, low octet first), as the framing code of a U.S. Robotics
  modem does. No recording of an MNP-only caller exists yet
  ([limits.md](limits.md), "Not checked against a specification"). HST
  calls are not affected (MNP in HDLC, mode 3).
- *Repeats.* An LA with an unchanged N(R) starts a retransmission
  (A.7.3.5 a); one that comes while that retransmission is still going out
  is met by it. From the third retransmission in a row on, no new LT follows
  until all are acknowledged and one round trip has passed: the far end
  answers each LT it already has with such an LA, and repeats would feed
  themselves otherwise. N400 counts how often one LT is sent again
  (A.7.3.6). HST goes back once for each N(R).
- *Bounded waits.* As LAPM's: `mnp.n400` go-backs and T401 recoveries with
  N(R) not moving end the link (`V90M_EC_R_N400`), and so do `mnp.n400`
  retransmissions of our LN, on T401 or on an LNA with the wrong N(RA). Not
  counted: a far end that answers each T401 with an LA of credit N(k) 0
  (as LAPM's RNR), and on an HST call a T401 that runs out while an
  attention holds our LTs (at most 12 s). MNP has no inactivity timer: a
  far end gone silent with nothing of ours outstanding gets an LA every 3 s
  (T404; 7 s below 2400 bit/s, and below 1200, for which the table has no
  value, longer in proportion) for ever, and the modem's loss of carrier is
  what ends the call.

**Memory.** At most `V90M_EC_MEM_SIZE` (56 KiB; `v90m_ec_mem_size()` gives
the exact size, 54920 octets on x86-64, 54680 on i386 and 32-bit ARM).

More on the V.42 code, the compression and the readings taken where the
Recommendations leave a choice: `v42/README.md`.

## Automatic link supervision

Each connected endpoint watches the far end's acknowledgments on every
tick. This works in either role with LAPM or MNP, including HST. Start-stop
data has no acknowledgments and bypasses this policy. The detector runs
after negotiation and cannot affect the initial choice of modulation.

The endpoint looks for two recovery attempts with outstanding data and no
ACK advance. It counts timer expiries or go-back attempts, so sending a
whole window again counts once. LAPM also looks for two valid RR command
polls with no intervening progress in either direction after recent traffic.
Events must be at least 400 ms apart within a window of three T401 periods
plus 500 ms, with a minimum window of 3.5 s. Busy indications, zero credit,
HST attention holds and line stops interrupt the observation. After the
peer's RNR (V.42 8.4.6) the clean time counted for a raise, below, goes on
where it stood; after the others it begins again.

HST uses its own training after two T401 periods without an ACK.
The supervisor reports HST stalls and leaves frame sizes alone so the
two recovery mechanisms do not compete.

On other links each stall halves the payload ceiling for new frames, stopping at 32 bytes
or the negotiated size if smaller. Stored frames retain their bytes and
sequence numbers. The peer's negotiated limit and the modem rate stay
unchanged. Eight acknowledgment advances and two clean seconds allow
one quarter of the negotiated size back. Repeated cuts within 30 seconds
double the clean interval up to 16 seconds. An idle link cannot earn a raise.

`v90m_ec_get_link_status(ec, &status)` returns `V90M_ESTATE` before
establishment. It reports the current and negotiated ceilings in octets
(`limit` and `normal`), whether observation is blocked, and counts of retry
stalls, poll stalls, reductions and increases since establishment. The state
is `V90M_LINK_NORMAL`, `V90M_LINK_RETRY`, `V90M_LINK_POLL` or
`V90M_LINK_RECOVER`. Final counters remain readable after disconnect.

For physical feedback call `v90m_ec_tick_modem(ec, modem, ms)` in place
of `v90m_ec_tick(ec, ms)` once per interval, outside modem callbacks.
Pass the local modem and its own error-control endpoint. Tick every
millisecond when possible. A null pointer or role mismatch returns
`V90M_EINVAL`. A busy modem or conflicting pairing returns `V90M_ESTATE`.
Both errors leave timers unchanged.
The call retains no pointer. A host already pairing the objects with
`v90m_ec_link_hst` gets the same feedback on the ordinary tick. The only
new gain trial is the WebTV V.FC answerer case in [the V.FC notes](../vfc/README.md).
External reports via `v90m_link_report` remain diagnostic.

## A sketch

```c
static int  get_bit(void *u) { (void)u; return ec_on ? v90m_ec_tx_bit(ec) : 1; }
static void put_bit(void *u, int bit) { (void)u; if (ec_on) v90m_ec_rx_bit(ec, bit); }

/* cfg.on_event: without the first two a retrain runs the endpoint's timers
 * out (start-stop mode in the detection phase, n400 later) */
static void on_event(void *u, v90m_event ev)
{
    v90m_state s;
    (void)u;
    if (!ec_on) return;
    if (ev == V90M_EV_DATA_STOPPED) v90m_ec_line_stopped(ec);
    if (ev == V90M_EV_DATA_MOVING) v90m_ec_line_restored(ec);
    if (ev == V90M_EV_RATES) { v90m_get_state(m, &s); v90m_ec_set_rates(ec, s.tx_bps, s.rx_bps); }
}

/* after each block of n samples */
v90m_get_state(m, &st);
if (st.connected && !ec_on) {
    v90m_ec_cfg_default(&c, originator);
    c.detect = !st.odp_bypass;
    v90m_ec_reset(ec, &c);
    v90m_ec_set_rates(ec, st.tx_bps, st.rx_bps);    /* MNP's T401 */
    ec_on = 1;
}
if (ec_on) v90m_ec_tick_modem(ec, m, n / 8);
while (ec_on && (k = v90m_ec_read(ec, buf, sizeof buf)) > 0) user_data(buf, k);     /* also after the end */
```

The complete programs are in [getting-started.md](getting-started.md).
