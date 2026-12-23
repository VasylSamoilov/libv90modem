# Fax: design

Approved by the owner on 2026-12-22 ("all fax standards, colour fax").

## Why
Members of a dial-up service have their own numbers and want to fax each
other. When both are at home, their own machines do the work and the
service only connects the call. When the other one does not answer, a
server takes the fax, keeps it and delivers it later: that needs a fax
terminal in software, both ways.

## Goals
1. **Group 3** (T.30): send and receive; V.21 channel 2 control, V.27ter,
   V.29 and V.17 pages; MH, MR and MMR coding (T.4, T.6); error correction
   (T.30 Annex A); all resolutions and page widths T.30 names.
2. **Super G3**: V.8, V.34 half duplex (V.34 clause 12, T.30 Annex F), to 33600.
3. **Colour and grey**: JPEG (T.81 with T.42, T.30 Annex E); JBIG (T.82,
   T.85); then T.43, T.44 (MRC) and T.45.
4. **Extras**: polling, subaddress, password, selective polling, file
   transfer (T.434), security (T.36), JBIG2 (T.88, T.89).

Not goals: Group 1 and 2 (analogue), Group 4 (ISDN). T.38 later: its
packets need no pump, only stage 1's session.
Anti-goals: a data program growing by one octet; a page reported as good
that was not; a call that never ends.

## Approaches
- **A separate library, `libv90mfax`, in this repository (picked).** Own
  header `v90mfax.h`, own directory `fax/`, linked only by who wants it.
  It takes in the few objects it shares (V.32bis's coding, V.21, HDLC's
  FCS), its internals renamed as the modem library's are, so both link
  into one program.
- Fax as one more modulation of `v90m_t`: one API, but the static library
  is one object, so every box would carry it (an HT802 image has 1.4 kB
  left), and T.30 is no stream of bits, which that API is made for.
- Fax outside, on raw pump calls: the timing between T.30 and the pumps
  (75 ms, 55 ms, echo) is the hard part and would be every user's own.

## Parts
| part | file | does |
|---|---|---|
| pumps | `fax/fpump.h` | one direction at a time: V.21 ch. 2, V.27ter, V.29, V.17 (long and short train); sends a bit stream, finds and receives one |
| coding | `fax/t4.h` | rows of run lengths to and from MH, MR, MMR; no pump, no session |
| session | `fax/t30.h` | T.30's phases, both roles, over an abstract pump, so that it is tested without audio |
| API | `include/v90mfax.h` | samples in and out, callbacks for pages |

Rules, as for the modem: portable C99, fixed point in the signal path, no
allocation after create, no global state, the same output on every target.
Pages cross the API as coded data with their parameters (width, resolution,
coding), so a server can store what came in; the coder is there for who
wants pixels or another coding for the far end. A page in ECM is handed on
when its partial page is confirmed; without ECM the bad rows are counted
and the page is reported with that count.

## Testing
Each part alone; then two terminals over the simulated line (noise, group
delay, clock offset, echo, G.711, packet loss and late packets); every
start-up failure and lost command in T.30's flow; hostile input to every
decoder. ECM must deliver the exact octets. Then, before any pull request,
real calls both ways with two peers that share no code with us:
- **BinModem**, run as a black box over a call (its fax source stays unread).
  Its manual names V.17, V.29, V.27ter, Super G3, ECM and JPEG colour, and
  says its V.17 and Super G3 have worked with real fax machines; its colour
  has met only itself. It is the peer for all three first stages.
- the owner's **U.S. Robotics 56K** as a fax modem, for stage 1.
There is no real fax machine here: what only BinModem has confirmed is
said to be so, colour above all.

## Settled by us
- V.17's short train is used only after a good long one, as T.30 5.3.6 has it.
- G.711 pass-through only; echo of our own pages is kept out by T.30's turns:
  a receiver is deaf while its side sends, and for 75 ms after.
- Stages 1 to 3 are released together (the owner, 2026-12-23); stage 4 follows.

## Stages 2 and 3: the parts (2026-12-23)
The owner wants normal fax, Super G3 and colour in one release.

| part | file | does |
|---|---|---|
| V.34 fax pump | `fax/fp34.h` | V.8 for fax, V.34 clause 12: phase 2 to 4, control channel, primary channel, resynchronisation |
| session | `fax/t30.h` | T.30 Annex F over that pump; Annex E's and T.85's negotiation; the call falls back to V.21 when the far end has no V.8 |
| colour coding | `fax/jpeg.h`, `fax/jbig.h` | rows of samples to and from T.81 baseline with T.42's CIELAB; T.82 with T.85's profile |

**fp34**, one object for both directions, 8000 samples a second:
- `fp34_init(p, calling, source, cfg, cb, user)`; `int16_t fp34_tick(p, int16_t x)`.
- Callbacks: control channel `cc_get`, `cc_put`; primary channel `pc_get`
  (-1: the block is over, turn off), `pc_put`; `event(user, what)`.
- Events: V8_NONE (the far end has no V.8 or no V.34 fax: go on with V.21),
  CC_UP, PC_UP, PC_DOWN, RETRAIN, FAILED.
- Requests: `fp34_primary(p)` (source: control channel off, resynchronise,
  send the primary channel), `fp34_control(p)` (back to the control channel),
  `fp34_rates(p, max)` (new MPh), `fp34_stop(p)`.
- The recipient follows the source by itself and says so with events.

**Session.** Annex F has ECM always, no TCF, no CFR after training and no
V.21 once V.34 is up. A far end without it gets today's session unchanged.

**Coding.** `v90mfax_coding` grows by JBIG and JPEG; a page grows by its
colour kind, bits a component and subsampling, in `reserved`, so no struct
changes size. Coded data still crosses the API as it is; the coders are for
who has or wants samples. JPEG and JBIG need ECM.

**Order.** JPEG, JBIG, then T.43, T.44 and T.45. BinModem has Super G3, JPEG and
JBIG to test against; what it does not have is tested against ourselves only, and
the documentation says so.
