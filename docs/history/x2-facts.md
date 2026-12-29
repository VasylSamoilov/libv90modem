# x2 on the answering side: the facts

2026-11-20. The single source of values for the x2 work
(`docs/superpowers/specs/2026-11-20-x2-answering-design.md`). Later tasks
take their values from here, by section name. No code or table file of
D-Modem (AGPL-3.0) or courier-emu (no licence) is in this repository; what
follows are facts, each with where it came from.

## Tags and sources

Every value carries one tag:

- **documented**: in a USR document or a standard (ITU-T V.34, G.711).
- **RE (D-Modem)** / **RE (courier-emu)**: reverse-engineered by that
  project, by running the original USR firmware in courier-emu and watching
  the line octets or the DSP.
- **our disassembly**: read by us from the firmware image at the address
  given. Nothing was transcribed as code.
- **derived**: computed by us from the values above (the computation is
  stated, and where it is a tool or test, named).

Sources, as read:

| Short name | What | Version read |
| --- | --- | --- |
| D-Modem docs | `docs/dsp/x2-details.md`, `docs/dsp/x2.md` of github.com/D-Modem/D-Modem | `main` at `bbeb8741e6c1` (2026-11-20) |
| D-Modem code | `dsp/x2.cpp`, `dsp/x2.h`, `dsp/x2_tables.cpp`, `dsp/v34_x2.h`, `dsp/k56flex.cpp`, read for values only | same commit |
| courier-emu | github.com/cryan209/courier-emu: `docs/x2-v90-protocol-selection.md`, `artifacts/x2-spec-20261004/x2-technical-specification.docx` ("Draft 0.33"), `artifacts/x2-server-script-20261004/script.json`, `artifacts/x2-server-decomp-20261004/README.md` | `186d653f5624` |
| x2shoot4 | USR, "x2 Understanding the Issues / Troubleshooting Problems" v1.0, 1997 (ftp.desync.com/pub/files/USRobotics_3Com/Modems/x2shoot4.pdf) | |
| x2comref | USR, "x2 Commands & Technical Reference", 1997 (unicom.usr.com/support/s-modem/s-modem-docs/x2comref.pdf) | |

Firmware images (kept outside the repository, in
`~/modem-research/sources/fw/`):

| Image | Role | Origin | SHA-256 |
| --- | --- | --- | --- |
| `Ie030002.nac` | I-modem 3.00.02 server; 386EX host, TMS320C5x DSP | courier-emu `firmware/legacy-usrobotics/2332-sdl302.zip` | `3f9a7aa8033323c28eebfee950b53267a67b7ad9141ebf30271918d0babbe358` |
| `QF060003.NAC` | Total Control Quad x2 NAC 6.0.3; 80186 host, TMS320C50 DSP | courier-emu `docs/x2/Qf060003.zip` | `0eafde5a534c2270d9cd58755ad5af461eacc2d671a5422005d0471d5860e69a` |
| `IDSDL302.ROM` | Courier (client) SDL 3.02 | courier-emu repository root | `49f4182cc961aef983ff43468b7b7e55c03205c9dba80e9689fe20aa6ff2ccc5` |

"Ie030002 DSP `xxxx`" below is a C5x program-word address. The `.nac` was
flattened with courier-emu's `NacImage` (load base `40000`); the DSP
overlays were laid down as courier-emu's `tools/imodem_x2_map.py`
(`V90_IMAGES`) names them for this build: image 5 (flat offset `A8690`) at
`8000`, image 6 (`90D60`) at `A000`, image 10 (`9CEB0`) at `D100`. The x2
training script and level tables are in image 6; the V.8 code in image 10.
The disassembler was courier-emu's `tools/c5x_disasm.py`, run locally.
"IDSDL302.ROM +`xxxxx`" is a byte offset in that file (16-bit words, little
endian).

The octets below are G.711 mu-law octets as on the line (bit 7 set:
positive; `ff`/`7f` zero; `80` the largest positive). "Linear" values are on
the V.90 Table 1 scale of `sim/g711.c` (`ulaw_to_linear`); D-Modem's
"14-bit" values are that divided by 4.

## Phase 1

V.8, the server's JM:

- The JM is V.34's JM. After each complete JM the server inverts the sign
  of the V.21 carrier (a 180 degree phase step). The JM octets are not
  changed by it. **RE (D-Modem)**, x2-details.md "Phase 1: V.8";
  **RE (courier-emu)**, x2-v90-protocol-selection.md.
  **Our disassembly**: Ie030002 DSP `dd62`-`dd64` negates `@63` (the
  carrier amplitude cell `03e3`) after a message unless `@70` bit 5 is set;
  `dd74`-`dd76` negates it again between the following CJ octets.
- Observed octets (courier-emu notation, after the sync octet): the
  Courier's CM `e0 c1 45 10 10 0d`, the I-modem's JM `e0 c1 45 10 10 8d`.
  The JM's last octet is the CM's with the PSTN-access "DCE on digital
  network" bit set. **RE (courier-emu)**. The client's CM offers V.34 and
  no PCM. **RE (D-Modem)**.
- x2 needs V.8 and the 3200 baud symbol rate. **documented**, x2shoot4
  ("S32=0 ... disables V.8, which effectively disables x2"; "3200 symbol
  rate -- an x2 requirement").

## Phase 2 marker

INFO0a (the server's):

- The Courier recognises an x2 server when its own INFO0 has ITU bit 18
  (3200 baud on the high carrier) and the remote INFO0 has **bit 23 or bit
  24** set. **Our disassembly**: IDSDL302.ROM +`2b174`-`2b192`: the remote
  INFO0 word (`ff00`) is loaded, the local word (`ff18`) bit 5 is tested,
  then `and #0c00` on the remote word, failing when zero. The packing that
  puts ITU bit 13 + j at word bit j (so word bits 10, 11 are ITU 23, 24, and
  word bit 5 is ITU 18) is **RE (courier-emu)**, x2-v90-protocol-selection.md
  "And it explains the peer test"; it is consistent with bit 5 being the
  3200-high-carrier capability that x2 needs.
- The I-modem sends bits 20 to 25 as `1 0 1 1 1 1`: power reduction 1,
  `max_sr_diff` = 6 (bits 22, 23), CME = 1, bit 25 = 1. The Courier's INFO0c
  has bits 21 to 24 clear. **RE (courier-emu / D-Modem)**: observed bodies,
  bits 12-28, I-modem `11111111101111000`, Courier `11111111100001000`.
- **Settled**: our INFO0a, when x2 is offered, sets `max_sr_diff` = 4
  (bit 23 alone of bits 21-23) and `cme` = 1 (bit 24). Either bit alone
  satisfies the Courier's test; both are set as the design asks. The
  I-modem's 6 is not used because V.34 allows 0 to 5 in that field and a
  non-x2 V.34 caller also reads it. Everything else of INFO0a is as today.
  **derived**.

After our L1:

- Our L1 is sent as today (the I-modem's: about 160 ms, at L2's level;
  **RE (D-Modem)**, **RE (courier-emu)**: "an I-modem server sent a V.34
  multitone L1 probe of about 160 ms").
- The client sends no L1, L2 or INFO1c. It sends one INFO frame (the
  marker), then goes to Phase 3. On the bearer of a Courier to I-modem call:
  I-modem L1 about 5.01-5.17 s, Courier marker 5.27-5.35 s; D-Modem's client
  sends it 170 ms after the server's L1 began. **RE (courier-emu, D-Modem)**.
- If no marker comes within **800 ms** (counted from the end of our L1),
  the server goes on as V.34 (waits for the caller's L2). **RE (D-Modem)**,
  x2-details.md "Phase 2"; D-Modem `dsp/v34_x2.h` lines 306-316 (the state `P2A_X2MARK`, "silence after L1 until the client's marker", `dsp/dp_v34.cpp` line 233).
- **For our receiver (derived from the three above):** our L1 lasts
  160 ms. The marker frame begins **170 to 260 ms after the start of our
  L1**, that is **10 to 100 ms after its end** (D-Modem's client: 170 ms
  after the start = 10 ms after the end; the Courier against the I-modem:
  5.27 s against L1 5.01-5.17 s = 260 ms after the start, 100 ms after the
  end; courier-emu's times are bearer times read to about 10 ms, at the
  server's side of the line, so they include the round trip). The frame
  (2 + 35 + 4 bits at 600 bit/s, about 68 ms) has ended by about 170 ms
  after the end of L1 (5.35 s observed: 180 ms). We **accept it until
  800 ms after the end of our L1** (960 ms after its start); with nothing
  by then the call goes on as V.34. That leaves more than four times the
  latest observed arrival for a long round trip.

The marker frame (as V.34's INFO frames, DPSK at 600 bit/s, from the
client):

| Part | Bits | Value |
| --- | --- | --- |
| lead-in | 2 | phase reference before the frame (courier-emu: two ones; D-Modem: "two symbols of our tone") |
| fill | 4 | `1111` |
| sync | 8 | `01110010` (as INFO0/INFO1, `info.c`) |
| body | 7 | LSB first |
| CRC | 16 | V.34 INFO CRC over the 7 body bits (`info_crc`: from FFFF, 0x8408 reflected), LSB first |
| closing fill | 4 | `1111` |

- 35 bits from the fill to the end of the CRC. **RE (D-Modem)**; the 2 + 12
  + 7 + 16 + 4 layout **RE (courier-emu)**, specification 5.1.
- Body: bit 0 the carrier (1 high); bits 1-3 the first modulation index;
  bits 4-6 the second. For a server holding the answering role, bits 1-3
  must be **6** (the PCM direction) for x2; bits 4-6 are the client's V.34
  symbol-rate index (4 = 3200 baud). Any other value of bits 1-3: not x2,
  go on as V.34. **RE (courier-emu)**, specification 4.2 and 5.2 (the
  Quad's parse executed for all 128 bodies and both roles). D-Modem's server
  does not check bits 1-3.
- The Courier sends `4d` (high carrier, 6, 3200 baud). `69` is the answerer
  form, `48`/`49` are plain V.34 (not x2). **RE (courier-emu)**.
- **A marker that is not x2 is still the end of Phase 2.** The caller sends no
  L1, L2 or INFO1c after it; it waits for the server's Phase 3. A
  V.Everything with Advanced Voice 2.4 build 209 on an HT802 (mu-law,
  2026-12-28, two calls alike, `courier-x2.raw.xz`) sent `36`
  (low carrier, 3, 3: 3000 baud both ways, CRC `b664`) 200 ms after the start
  of our L1 and then nothing for 10 s, while we sent L2 and Tone A.
  **recorded**. The I-modem as the answering server drops x2 there, takes the
  caller's symbol rate from bits 4-6 and the carrier from bit 0, sets
  pre-emphasis and power reduction to 0, and goes to the address it goes to
  after its own INFO1a. **Our disassembly**: Ie030002 DSP `95f1`-`9647`,
  `953e`-`954a`. We do the same where both symbol rates are equal (`p2ans.c`
  `v34_marker`); our engine has one symbol rate for both directions, so any
  other marker is passed over as before.
- The CRC of body `4d` is `24dd`. **derived** (`info_crc` over the 7 bits).
- The server does not answer the marker on the line; it is silent until the
  client's J. **RE (D-Modem, courier-emu)**.

### INFO0 bits 21-24 in x2's reading (spec 3.2, X6; 0.8.0 Task 20)

[spec 3.2, FW]: in x2 these are capability bits: 21 A-law, 22 the louder
constellation, 23 **symmetric** x2 (digital to digital), 24 CME (which
side holds the PCM direction). Their 17-bit word is ITU bit 12 + j, the
firmware's store one bit right of it, which gives our 13 + j: both
readings agree on the Courier's test (bit 23 or 24). So our INFO0a
(max_sr_diff 4, CME 1) advertises symmetric x2, which we do not have.

- `[our run: courier-emu 186d653 403, 2026-11-30]`, `make test-x2-courier
  MODS=x2 X2_INFO0A=24` (a build whose INFO0a has bit 24 alone,
  max_sr_diff 0): the Courier takes x2 all the same (`CONNECT
  48000/ARQ/x2/LAPM/V42BIS`, ATI11 `x2/V.34+`; our side 32000/24000 x2),
  as "Disagreements settled" 3 has it (`and #0c00`).
- Kept: bit 23 and 24 (max_sr_diff 4, CME 1) `[OURS]`: changing it
  changes INFO0a for every V.34 caller of a port offering x2, and an
  analogue client needs nothing more. A digital caller choosing symmetric
  would send a marker whose bits 1-3 are not 6 (PCM on our side); such a
  marker is not taken for x2 and V.34's Phase 2 goes on (test_answer_x2
  4b: none of the 7 other values taken).
- **Symmetric x2 data mode: no behaviour spec; not built** [spec X6: by
  reference only].

## Phase 3 script

The client sends V.34 S (128), S-bar (16), PP (288), TRN (about 6400
symbols on 4 points) and J at its symbol rate and carrier, scrambled with
**GPA** (1 + x^-5 + x^-23, the answerer's). **RE (courier-emu)** spec 3.4;
**RE (D-Modem)**. The server's PCM is digital silence (`7f`) until the
client's J; then it sends, in G.711 octets, without a gap:

| Segment | Octets | Content |
| --- | --- | --- |
| lead | 20 | `7f` |
| Preamble | 363 | the 22 octets below 16 times (352), then their first 11 with bit 7 inverted |
| TRN | 20004 | scrambled ones, GPC from state 0, one bit per octet: `b1` for a scrambled 0, `31` for a 1 |
| J words | 1200 | the 12-bit word `09B0` 99 times then `099F` once, each LSB first, scrambled (GPC continuing), at `b1`/`31` |
| Ones | 6000 | scrambled ones (GPC continuing) at `c1`/`41` |
| Alignment | 1152 | 192 frames; frame f is `9e 28 a1 21 a8 1e` rotated f places left |
| Sync | >= 10002, whole frames | mapped frames of ones in levels A ("Mapping"), until the client's MP, ending on a frame |
| Record | whole records | our record ("Records") in levels A, until the client's E |
| Start | 4086 (681 frames) | 1 frame of ones in levels A, then 680 frames of ones in the data levels |
| Data | | mapped data frames |

- The script, segment lengths and order: **our disassembly**, Ie030002 DSP
  `c915`-`c935` is the script (state, parameter, count): `c919` 20 x `7f`;
  `c91c` 352 and `c91f` 11 (parameter `0080`: the sign turn); `c922` 20004;
  `c925` `09B0`, a halt word, `c929` `099F`; `c92c` 6000; `c92f` 1152;
  `c932` 10002 with a halt after it. Matches **RE (D-Modem)** x2-details.md
  "Phase 3" and **RE (courier-emu)** script.json.
- The J words' count is not fixed: `c925` (`09B0`) repeats until the
  server has the client's S; `a5da` then moves the script to `c929`
  (`099F` once). `[our run: the I-modem's DSP program, bit-exact path,
  2026-12-27]`: 87, 94, 160, 220, 227 and 374 words `09B0` at 281, 321,
  721, 1081, 1121 and 2001 octets each way. Our client follows the words;
  our server sends 99.
- The 20 lead octets: **our disassembly** (`c919`). D-Modem's segment table
  starts at the preamble; whether its silence covers them does not matter to
  the client.
- TRN has a fixed length because the client starts its Phase 4 on the J
  words. **RE (D-Modem)**.
- The client sends its J until our preamble has been there about 150 ms
  (the Courier's), then is quiet until our J words. **RE (D-Modem)**,
  x2-details.md "The client: Phase 3", and `dsp/v34_x2.h`'s server
  ("the client quiet after its J"). Our echo canceller trains on our TRN
  in that quiet (`modem/x2d`); the Courier calls of "Harness" show it is
  there.

The preamble's 22 octets (**RE (D-Modem)**, `dsp/x2.cpp` line 28;
rule **RE (courier-emu)**):

```
ab bd ab 2b 3d 2b ab 2b 3d bd 3d bd ab bd 3d 2b 3d bd 3d 2b ab 2b
```

- Rule: signs from the 11-bit register `05b8`, LSB first, a 1 negative
  (`+++---+--+-`, Barker-11), the same each 11 octets; magnitude from
  `0712`, LSB first, 0 `ab`, 1 `bd`, complemented every other 11 octets.
  **Our disassembly**: Ie030002 DSP `c9d9` `splk @62,#0712`; `ca1b`
  `splk @63,#05b8`; `ca1d`-`ca21` complements `@62` each cycle; `c9d7`
  copies the two levels `ab`, `bd` from the table at `d235`/`d236`. The 22
  octets follow from the rule exactly (**derived**).

Levels (**settled**, see "Disagreements settled" 1):

- TRN and J words: `b1` / `31` (magnitude 3772 linear). **Our
  disassembly**: `c9db` `splk @69,#00b1`; TRN state `ca2e` copies `@69` to
  the level cell `04bc`. **RE (D-Modem)** `X2_TRN_LEVEL 0xb1`.
- Ones: `c1` / `41` (magnitude 1820 linear, 6.3 dB below TRN). **Our
  disassembly**: ones state `ca22`-`ca24` copies the table word at `d237`
  (`00c1`) to `04bc`. **RE (D-Modem)** `X2_ONES_LEVEL 0xc1`.
- The sign: the octet sent is the level with bit 7 inverted by the
  scrambled bit (`ca4c`-`ca53`: the scrambler bit is shifted to bit 7 and
  XORed with the level). A scrambled 0 is positive. **RE (D-Modem)**, the
  XOR **our disassembly**.

The alignment pattern: `9e 28 a1 21 a8 1e`, frame f (from 0) sends entry
`(k + f) mod 6` at position k; the period is 36 octets. **Our
disassembly**: table at `cb06`-`cb0b`; state `cb0c`-`cb22` steps the index
by one each octet and once more each frame. **RE (D-Modem)**, x2.cpp
lines 35, 258.

The scrambler: GPC (1 + x^-18 + x^-23), from state 0 at TRN's first octet,
running on through the J words, the ones, and every mapped frame after
the alignment (the alignment does not use it), until a rate change resets
it. **RE (D-Modem)** (`X2Map::scr` shared with `X2Train`); the TX
scrambler entry is GPC **RE (courier-emu)** (`8faa` in IM020104).

## Records

Format, both directions (**RE (D-Modem, courier-emu)**; **our
disassembly**: Ie030002 DSP `b54c`-`b589` is the server's serializer):

- 17 ones (`b54c`: a count of `0x11`), a zero;
- each 16-bit word, LSB first, followed by a zero (`b557`);
- the CRC-16 of the word bits only (not the zeros): register from `FFFF`
  (`b552`), polynomial `8408` reflected (`b571`), no final inversion, sent
  LSB first (`b57f`).

Check values (**derived**, the CRC above):

| Words | CRC |
| --- | --- |
| `0344 03FE 0000 0500` (Courier MP) | `14AD` (also published by courier-emu: confirms the model) |
| `8344 03FE 0000 0500` (its MP') | `92B0` |
| `F33C 7FFF 0000` (server record, acknowledged) | `73F3` |
| `733C 7FFF 0000` (server record, not acknowledged) | `F9A6` |

The client's MP: 4 words; after each, 2 zeros (104 bits); E is 20 ones in
place of the next sync. **RE (D-Modem, courier-emu)**. Fields (**RE
(D-Modem)**, Courier `0344 03FE 0000 0500`):

| Field | Bits | Courier |
| --- | --- | --- |
| highest downstream rate index accepted (n) | word 0, 2-5 | 1 at start-up; 12, 14 ... at a renegotiation |
| (courier-emu: N2, 13) | word 0, 6-9 | 13 |
| digital pad measured (mode) | word 0, 11-14 | 0 none, 1 3 dB (`0B44`), 2 6 dB (`1344`) |
| acknowledge | word 0, 15 | MP' `8344` |
| upstream rates it can send | word 1, 0-11 (bit n-1: n x 2400) | `03FE` (up to 24000); `1FFE` at a renegotiation |
| downstream signs MD | word 3, high byte | 5 |
| (behind a pad) | words 2, 3 | `8888 0588` |

The server's record: 3 words `F33C 7FFF 0000` (bit 15 of word 0 the
acknowledge; `733C` without it), padded with zeros to 96 bits (4 frames of
24 bits). **RE (D-Modem, courier-emu)**. Word 0's fields [spec X2, 3.3,
FW]: bits 2-5 the highest downstream index allowed (a ceiling), 6-9 the
highest V.34 upstream N the client may send (12: 28800, 13: 31200), 12 the
client's 64-state trellis, 13 its non-linear encoder, 14 its expanded
shaping, 15 the acknowledge; 0-1 and 10-11 zero; word 2 zero. So `F33C`
held the client at 28800; the I-modem sends `F37C` (N 13; CRC `7122`,
`737C` `FB77`). We send `F33C` by default (`x2rec_w0`, as 0.7.x), and
`F37C` with `V90M_OPT_X2_UP31200` (0.8.0; `F33C` again under a host's
max_up_bps below 31200). A Courier ran 31200 up on 10 of 10 calls at 50666
down [spec X2, HW]. The ceiling bits had no effect on the emulated
Courier's request ("Our record's word 1"). We send word 1 as the indices
we have banks for: see "Our record's word 1" below. The words are not in the DSP image (the host supplies
them); **our disassembly** found no `f33c`/`733c` word there.

Our record's word 1 (**derived**, and the Courier runs of "Harness"):
the I-modem's `7FFF` has one bit for each of the 15 rate indices, which
makes word 1 the likeliest place for the downstream rates the server
offers. The design asks our record to name only the indices we have banks
for; from x2 6 to x2 7 we sent `0001`: bit n - 1 for index n, as in the
MP's word 1 (its upstream mask). Against the emulated Courier (2026-11-20, PAD=0):
- `0001`: as with `7FFF` in every respect: CONNECT 48000 (50666 at
  PAD=3), V.42 up, its rate change 12.1 s into data mode.
- `0002`: the Courier never prints CONNECT; our data mode starts, V.42
  never comes up, and the Courier hangs up 7.1 s later (NO CARRIER).
So the Courier reads word 1 (`0002` alone fails), and bit 0 is the bit it
needs for index 1, which agrees with the n - 1 convention. What else it
does with the field is not confirmed: its CONNECT figure and its rate
change do not move with it. 48000 and 50666 are exactly the rates of
index 9 and index 11 ("Banks"), so the rate change presumably asks for one
of those from what it measured itself, not from our record.
Since x2 8 we have banks for all 15 indices in each pad mode ("Banks"), so
word 1 is `7FFF`, the I-modem's.

Sequence (**RE (D-Modem)**; there TRN is on 4, then 16 points, ours is on 16
throughout, the points the J words ask, V.34 10.1.3.8: the I-modem decides on
16 from TRN's start): the client sends Phase 4 (S, S-bar, TRN), its MP until
our record has been decoded, then MP', then E, then V.34 data. The server sends
sync frames until the MP, then its record, whole records, until E, then the
start segment.

- The client's MP, MP' and E are on 16 points: E is five symbols of four
  ones. **RE (D-Modem)**, x2-details.md "Phase 4" ("E (20 ones, 5
  symbols)"); **RE (courier-emu)**, `docs/x2-courier-mp-fields.md`: the
  Courier sets its flag `006F` bit 9 when the J words it received are
  `09B0`, and with it E's ones go to "the same AF7D scrambler/16-point
  transmitter used by MP".
- After E the client sends V.34's B1, then data. **RE (courier-emu)**,
  `artifacts/x2-upstream-b1-20261005` (B1 acquired from a Courier
  recording, with expanded shaping and 64 states).

## Mapping

Each 6-octet frame takes MD + B scrambled bits (GPC). **RE (D-Modem)**,
x2-details.md "Data"; **RE (courier-emu)** spec 10, 11.

1. The first MD bits are the signs, in order; the next B bits, LSB first,
   are a number x.
2. Mixed radix: position i (0 to 5) gets digit `x mod n_i`, then
   `x = x / n_i`; position 0 is the lowest digit.
3. The digit selects the level in the position's list, sorted largest
   magnitude first (smallest octet first).
4. The MD signs go to the MD positions of the smallest selected levels (by
   level, not by digit, where the lists differ; of equal levels, the first
   position), in position order. Each is sent as a change: `last ^= bit`;
   the octet is positive when `last` is 1. `last` starts at 1 (positive) at
   the first sync frame and again after a rate change's scrambler reset.
5. The remaining position (the largest level; of equal levels the last)
   carries the free sign ("Free sign").

At index 1 (32000 bit/s): B = 19, MD = 5, 9 levels in each position.

- Levels A (sync, records, the start's first frame):
  `a5 a7 ad af b7 bd c5 cf e5`. **RE (D-Modem)**; **our disassembly**: the
  table at Ie030002 DSP `d238`-`d240`, loaded by `d229` when `ffd9` bit 2
  is clear. With bit 2 set, `d241`-`d249` is used instead:
  `95 97 9d 9f a7 ad b5 bf d5` (each 16 codes, one segment, louder). What
  sets bit 2 is not known (courier-emu: "chosen from one of two tables by a
  flag set during the exchange"); the Courier calls show the first.
- Levels B (data at 32000): `a5 a8 ab ae b3 b9 bf cb df`. **RE (D-Modem,
  courier-emu)**, line octets of the I-modem after E. Not a stored table in
  either image (**our disassembly**: no such 9-word run in Ie030002 or
  QF060003); the bank constructor builds it.

## Oracle: D-Modem's mapper

D-Modem's mapper (`X2Map`, its `dsp/x2.cpp` and `dsp/x2_tables.cpp` at the
commit of "Tags and sources"; unchanged at `c06a380d`) was built and run as
a black box outside the repository (x2 8b, 2026-11-20); none of its code is
here. **Observed (oracle run)**:

- Given the same bits (xorshift32, GPC from state 0, `last` positive and
  the running sum zero at the first frame), its octets and those of our
  `x2map_frame` are identical at all 15 rate indices in pad modes 0, 1 and
  2, for 20000 frames from each of three seeds: the digit order, the list
  of each position, the sign positions, the differential signs, the free
  sign and the octets sent behind each pad.
- `test/test_x2map.c` keeps its output for indices 1, 8, 12 and 14 in each
  mode (frames 0, 1 and 3999 and an FNV-1a of 4000 frames) as data, so
  that our mapper is held to it independently of our own unframe.
- The I-modem's own octets (Ie030002 in courier-emu's I-modem pair, the
  run of "Harness", x2 8b) agree as well: its 106 570 data frames at
  index 14 each decode with our index 14 lists (`x2map_unframe`), and,
  descrambled, give HDLC frames with good FCS (its LAPM I frames). Its
  free sign in the data levels differs from ours, as "Free sign" says.

## Free sign

The sixth sign carries no data; the client does not check it. **RE
(D-Modem)**: the Courier sent the same data with the I-modem's octets and
with only these signs changed.

- In levels A (sync, records, first start frame): negative when the sum of
  the other five, as signed values in D-Modem's 14-bit units (our linear /
  4), is more than **805** (our linear: 3220); otherwise positive. Agrees
  with every frame the I-modem sent. **RE (D-Modem)**, `X2_FRAME_DC`.
- In the data levels: **unsettled** (see "Disagreements settled" 2). Use a
  running sum: `rds` is the sum of all signed values sent (from the first
  sync frame, the five data values of this frame included); the free sign
  is negative when `rds > 0`, then its value is added. **RE (D-Modem)**,
  x2.cpp `X2Map::frame`; agrees with the I-modem about 87% of the time.

## Rate change

Client-initiated only; the server never sends the marker first. **RE
(D-Modem)**, x2-details.md "The rate change", `dsp/v34_x2.h`.

1. The client, in data mode, sends S, S-bar, a short TRN on 4 points and
   its MP (word 0 bits 2-5 the rate index n it asks for, word 1 `1FFE`).
2. The server answers, on a frame boundary, at the current data rate's
   frame clock:
   - 8 frames `a5 a5 a5 25 25 25` and 1 frame `25 25 25 a5 a5 a5`, with no
     differential signs (`a5`: the largest level of index 1; at another
     current rate its largest level, e.g. `9e`/`9f` at 52000). Each
     position is at the largest level of its own list: at 52000 position
     0's list begins at `9e`, the others' at `9f` ("Banks"; **derived**,
     and D-Modem's client looks for "each position at its largest level");
   - the scrambler reset to 0 and `last` to positive;
   - its record in levels B (the start-up's data levels, at every rate),
     10 times `733C 7FFF 0000` and 33 times `F33C 7FFF 0000` (4 frames
     each);
   - 1 more frame of ones (levels B), then the levels of rate n: 681 frames
     of ones, then data. In all: 9 + 172 + 1 = 182 frames to the switch.
3. The client acknowledges (MP') during the records, then E; its upstream
   then goes up (28800 at the Courier).

- The new rate is exactly the n the MP asks for; a client given another
  rate's levels renegotiates and hangs up. A marker sent before the
  client's S makes the Courier retrain on 16 points without an MP and hang
  up. **RE (D-Modem)**.
- **Observed (digital capture, 2026-12-27, mu-law, index 1)**: the I-modem's
  marker came 154 ms after our S began, on a round trip of 91 ms and some 50 ms
  before our MP. Its records were `733C` 62 times, then `F33C` once it had our
  MP, and went on for 1887 records, to the end of the call: no E of ours came.
  So neither the MP before the marker nor the count of 43 can be relied on.
- The I-modem itself sends the marker at frame 16882 of the data levels
  (12.66 s, frames from the start segment); D-Modem waits for the MP and
  sends its own only 16000 frames later if none came. Our design answers
  the MP only. **RE (D-Modem)**.
- The client's TRN in a rate change is 512 symbols on 4 points; its MP
  follows, then (after our first record) MP' and E, and its upstream goes
  on at 28800. **RE (D-Modem)**, x2-details.md "Our renegotiation"
  (D-Modem's client does it as the Courier).
- The rate change's MP is on **4 points**, not 16 as the start-up's (the
  start-up's 16 points follow from our J words, "Records"). The emulated
  Courier, 2026-11-20 ("Harness"): 16-point decisions after its S-bar found
  no MP in 6 s; 4-point decisions found `0378 1FFE 0000 0500` twice, the
  first some 80 ms after its S was detected. Its MP' and E are on 4 points
  as well, and B1 follows E, then data, as at the start-up: the Courier
  runs of x2 8 ("Harness"; `modem/x2d` decoded its MP' and E on 4 points and
  checked its B1).
- Behind a pad (**derived**, our choice): from the client's MP on,
  everything we send is for the pad **that MP** reports. The marker is
  each position's largest level at the rate in use, as sent for that pad
  (so that the client receives it as that level: index 1 `a5` sent as `9d`
  behind 3 dB, `95` behind 6 dB); the records go in index 1's levels for
  it (levels B as received); the new rate's levels are for it. At the
  Courier the rate change's MP reports the start-up's pad; if one reported
  another, the latest report wins (`test/test_x2tx.c`: a rate change from
  index 14 with no pad to index 8 with an MP reporting 6 dB: marker `8d`
  / `8e`, index 14's largest levels sent for 6 dB). D-Modem's client looks
  for "each position at its largest level" and "the levels the start-up's"
  (x2-details.md "Our renegotiation"); the I-modem's octets behind a pad in
  a rate change are not published.
- Our record in the rate change carries our word 1 ("Records"), as at
  the start-up: `7FFF` since x2 8.
- The 43 records are sent whatever the client does; the server does not
  wait for its E before the start segment (the I-modem's fixed 182
  frames). `modem/x2d` ends the call when the client is not back in data
  mode 6 s after its S.

## Pads

The network's digital pad, as modelled (the owner's ruling): decode the
octet (G.711, `ulaw_to_linear`), multiply the magnitude in Q15 by 23198
(-3 dB) or 16423 (-6 dB), round (`+16384 >> 15`), encode to the nearest
octet (`linear_to_ulaw`). The client reports the pad in MP word 0 bits
11-14 (mode 0, 1, 2); the Quad builds banks only for these. **RE
(D-Modem)**.

Index 1, the level the client receives and the octet the server sends (the
Quad's, **RE (D-Modem)** `dsp/x2_tables.cpp` lines 218-225, 602-605, read
by D-Modem from QF060003's bank constructor in courier-emu):

| | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| mode 0: received = sent | a5 | a8 | ab | ae | b3 | b9 | bf | cb | df |
| mode 1 (3 dB): received | a5 | a8 | ab | ae | b4 | ba | c0 | cc | e0 |
| mode 1: sent | 9d | 9f | a3 | a7 | ac | b2 | ba | c5 | db |
| mode 2 (6 dB): received | a5 | a8 | ab | ae | b3 | b9 | bf | cb | df |
| mode 2: sent | 95 | 98 | 9b | 9e | a4 | aa | b0 | bc | d3 |

- **All 18 pairs are derived** by the model (`tools/x2_pad.c`,
  `x2_pad_octet`; `test/test_x2_pad.c` checks each against the Quad's).
  None has to be taken from the Quad. **derived**.
- Two octets arrive as the same level in two entries (3 dB: `b1` and `b2`
  both give `ba`; 6 dB: `d2` and `d3` both give `df`). The Quad sends the
  one of smaller magnitude (`b2`, `d3`); `x2_pad_octet` does the same.
- Behind 3 dB, levels B's `b3` cannot arrive (no octet pads to it), which
  is why the Quad's 3 dB list is not levels B. Behind 6 dB the client
  receives levels B. **derived**.
- `x2_pad_octet(0x7f, m)` returns -1 for m = 1, 2: `7f` is mu-law's
  negative zero; it decodes to 0, the pad keeps 0, and the encoder gives
  `ff` (positive zero), so no octet arrives as `7f`. Harmless: no x2
  level list contains a zero (the smallest are `e5`, `df`, `e0`, `f1`),
  and `7f` and `ff` are the same value to the client. **derived**.
- The levels A of the sync segment are sent unchanged whatever the pad
  (the client measures the pad from them). **RE (D-Modem)**, "The pad" of
  its client.

## Banks

Per rate index n (MP word 0 bits 2-5), MD = 5. **RE (D-Modem)**,
x2-details.md "The rate change", and `dsp/x2_tables.cpp`:

| n | B | bit/s | levels per position (mode 0) |
| --- | --- | --- | --- |
| 1 | 19 | 32000 | 9 each (levels B) |
| 2 | 22 | 36000 | 12, then 13 |
| 3 | 25 | 40000 | 18 each |
| 4 | 26 | 41333 | 21, then 20 |
| 5 | 27 | 42666 | 27, then 22 |
| 6 | 28 | 44000 | 28, then 25 |
| 7 | 29 | 45333 | 28, then 29 |
| 8 | 30 | 46666 | 32 each |
| 9 | 31 | 48000 | 41, then 35 |
| 10 | 32 | 49333 | 42, then 40 |
| 11 | 33 | 50666 | 47, then 45 |
| 12 | 34 | 52000 | 50, then 51 |
| 13 | 35 | 53333 | 52, then 62 |
| 14 | 36 | 54666 | 64 each |
| 15 | 37 | 56000 | 82, then 70 |

- B = 19, 22, 25 for n = 1-3, 22 + n above; the payload rate is
  (B + MD) x 8000 / 6. USR's CONNECT figures (x2comref: 33333 ... 57333) are
  one 1333 step higher. **RE (D-Modem)**; **documented** (x2comref).
- Mode 0 lists for n = 1, 8, 11, 12, 13, 14 match the I-modem's line
  octets; the other nine were only compared with the Quad's mapper. The
  level counts per position differ in modes 1 and 2 (e.g. mode 1, n = 4:
  28, then 19). **RE (D-Modem)**.
- Our check of the pad model over all of D-Modem's published mode 1 and
  2 pairs (**derived**; `test/test_x2map.c` does it again on our tables):
  every mode 2 entry is reachable by the model; in mode 1 two levels are
  not: received `e2` sent `dc`, received `f1` sent `ed`, in the banks of
  indices 5, 6, 11, 12, 14 and 15 (15 entries over the distinct lists, 49
  over the positions). The model delivers `dc` as `e1` and `ed` as `f0`
  (linear 492 x 0.708 = 348.3 and 164 x 0.708 = 116.1, each just past the
  decision boundary, 348 and 116, on the louder side); no octet arrives as
  `e2` or `f1`. The I-modem
  sends the Quad's octets behind 3 dB at indices 1 and 14 (**RE
  (D-Modem)**), so these are what servers sent; the network's real 3 dB pad
  presumably differs from the model at these two codes. We send them as
  the Quad does. The simulated client (`sim/x2call`, `x2call_level`) takes
  each octet for the level whose octet sent arrives as it, as a client that
  knows what arrives for each level. The smaller-magnitude rule for two
  candidates holds at index 1 but not in every bank (mode 1: 46 entries
  take the other candidate; mode 2: 25).

Levels per position in modes 1 and 2 (**RE (D-Modem)**, read from its
published banks; mode 2 receives mode 0's lists, position for position, and
sends other octets for them):

| n | mode 1 | mode 2 |
| --- | --- | --- |
| 1 | 9 each | 9 each |
| 2 | 12, then 13 | 12, then 13 |
| 3 | 18 each | 18 each |
| 4 | 28, then 19 | 21, then 20 |
| 5 | 19, then 26 | 27, then 22 |
| 6 | 23, then 26 | 28, then 25 |
| 7 | 27, then 29 | 28, then 29 |
| 8 | 38, then 31 | 32 each |
| 9 | 32, then 40 | 41, then 35 |
| 10 | 42, then 40 | 42, then 40 |
| 11 | 47, then 45 | 47, then 45 |
| 12 | 55, then 50 | 50, then 51 |
| 13 | 58, then 57 | 52, then 62 |
| 14 | 70, then 63 | 64 each |
| 15 | 72 each | 82, then 70 |

In every bank positions 1 to 5 share one list; position 0 may have its
own (in mode 0 and 2, index 7's first position has index 6's). Mode 2
index 8 has one received list for all six positions but sends another
octet for one of its levels at position 0 than at the others.

Where our banks come from (x2 8, 2026-11-20):

- **No rule found.** The design asks for a rule from the mu-law levels,
  the pad and the power limit that reproduces the published mode 0 banks
  for 1, 8, 11, 12, 13 and 14. In the upper segments the lists use every
  code from the top down, at the bottom a minimum spacing; but where they
  change between the two the lists skip codes irregularly (index 9's later
  positions, index 14's first position, which has one level fewer in the
  middle and one more at the top than the others). A greedy ladder (from
  the smallest level, each next level the first code at least d above the
  last, one d per list) reproduces 17 of the 30 mode 0 lists, among them
  both lists of 1, 8, 11 and 13 and the later positions' of 12 and 14, but
  not the first position's of 12 or 14; from the top down, 5. Index 12's
  and 14's first lists are I-modem line lists, so that is not enough.
  **derived** (a scratch script, not kept).
- **Not stored in the firmware.** The Quad's constructor (QF060003; its
  callers C862, C9BF, C761, C92A as courier-emu's
  `docs/x2-rate-and-data-handoff.md` and its mapper notes name them)
  builds the banks at run time from the record and a nine-entry
  constructor table (levels A, or the louder table that `d241` also holds
  in the I-modem); our scan of QF060003 found none of the lists of indices
  8, 11, 12 or 14 as bytes or as words. So they cannot be read from the
  image without running the constructor, which is what D-Modem did.
- **So the banks are included as data**: `modem/x2bank.c`, generated by
  `tools/gen_x2_banks.py` from D-Modem's published values
  (`dsp/x2_tables.cpp` at the commit of "Tags and sources", outside the
  repository; its numbers only, in our own layout), with the checks of this
  section (B, MD, mode 0's counts, index 1 = levels B, sorted lists, enough
  digits). `docs/limits.md` "Included tables (x2)" lists them. Index 1's
  octets sent behind the pads equal the pad rule's (`tools/x2_pad.c`;
  `test/test_x2map.c`).

## Upstream

V.34 data at the client's symbol rate (its marker's bits 4-6; 3200 baud
for the Courier), with GPA, expanded shaping, the 64-state trellis code
and non-linear encoding (theta 0.3125). The rate: the highest rate of the
client's MP word 1 mask, at most the N our record's word 0 allows (12,
28800, by default, as our `F33C` imposed before 0.8.0: spec 3.3; 13,
31200, with `V90M_OPT_X2_UP31200`). The
Courier sent 24000, then 28800 after its renegotiation (under `F33C`).
V.42 detection after E waits for two flags in a row. **RE (D-Modem)**.
USR's own figures for the upstream: up to 31200 (the Sportster manual;
[spec X2, HW]: a Courier at 31200 on 10 of 10 calls). No second carrier
tracker behind the receiver's own loop [spec X2: theirs cost error bursts
at 31200].

The client's data right after its B1, while our start segment (681
frames, about 0.5 s) is still going down [spec X3, NET: their server
dropped it, losing a V.14 client's first line]: **checked, spec X3**
`[our run: test_answer_x2 start_segment_up, 2026-11-30]`. x2d passes the
upstream to putbit from B1 on (`up.rx_ready`), in `X2D_START` and in a
rate change's start segment alike: 10980 bits arrived during our
start-up's start segment (the first at its octet 433 of 4086), 15990
during the rate change's (the first at its octet 2), counter words in
order, nothing before the first lock (lead 0), nothing repeated; no code
change.

## Disagreements settled

1. **TRN at +-0x31 and ones at +-0x41, against courier-emu's "lower
   amplitude".** No disagreement in fact: the octets are `b1`/`31` (TRN,
   J words) and `c1`/`41` (ones) in both sources, and in mu-law a larger
   octet is a smaller magnitude: `b1` is 3772 linear, `c1` 1820, 6.3 dB
   lower. courier-emu's "lower amplitude" is right; D-Modem's "ones at a
   higher level" (x2.h) means the octet number. Settled by **our
   disassembly** (`c9db`, `ca2e`, `ca22`-`ca24`, table `d237`).
2. **The free-sign rule.** Levels A: D-Modem's frame-sum rule (> 805)
   reproduces every I-modem frame; taken as fact. Data levels: **not
   settled by the disassembly.** The I-modem's sign choice in data mode
   (Ie030002 DSP `cd37`-`ce14`, the loop `cd94`-`cdd4`) appears to try
   candidate sign patterns and keep the one that minimises a filtered
   energy term (taps with `0e81` at `cdb2`-`cdb5`) against a running value
   at `@45:@46`: a shaping search, not a frame sum. We did not lift it
   fully. The Quad's rule (courier-emu: minimum of 8 x a running monitor of
   eighths, over the sign masks) agrees with the I-modem half the time;
   D-Modem's running sum 87%. Since the client does not check the free
   sign, the safe choice for a server is D-Modem's running sum (it keeps the
   DC down). What each says is above ("Free sign").
3. **INFO0a bits 23 and 24.** The client needs only one of them
   (IDSDL302.ROM +`2b18a`: `and #0c00` of the remote word). D-Modem's
   server sets both; the I-modem sends `max_sr_diff` 6 and CME 1. We set
   `max_sr_diff` = 4 and `cme` = 1 ("Phase 2 marker").

## Unsettled, and the choice made

- The data-mode free sign: running sum (above).
- What sets the I-modem's alternate levels A table (`d241`): not used.
- The meaning of the server record's `7FFF 0000` and of word 0's other bits:
  sent as the I-modem sends them.
- The client's full retrain during x2: answered from 0.8.0 (spec X1;
  "Retrain" below). **Live call (2026-11-21, U.S. Robotics 56K FAX EXT,
  flash 5.1.4)**: some 153 s into data mode the client fell silent for 70 ms
  and then sent Tone A with its 1800 Hz guard tone (about 80 % / 20 % of the
  power, as it does in V.90) without a break until the call ended 17.6 s
  later, unanswered; its ATI6 gave "Unable to Retrain". 0.7.x ended the
  call on it within some 70 ms (`X2D_ERR_RETRAIN`, V90M_END_RETRAIN_FAILED).
  Nothing in the recording (upstream, our downstream, the echo path, LAPM)
  changed before it.
- A rate change to an index we have no bank for (since x2 8 only index 0
  is left: D-Modem saw a Courier ask for "rate 0" once), with MD other than
  5 or a pad mode above 2: we clear down (V90M_END_X2_FAILED), as at the
  start-up, never answer with another rate.
- A-law: no client is known to have done it; offered only with
  `V90M_OPT_X2_ALAW` (0.8.0), as the spec gives it [spec X4, FW, NET]:
  Phase 2 (and a retrain's exchange) in true A-law; every other octet the
  mu-law-domain octet XOR `2A` (it keeps the 7-bit level field: mu-law
  stores it complemented, A-law XOR `55`, `7F ^ 55 = 2A`), so our silence
  `7F` goes as `55`, TRN `9B`/`1B`; INFO0 bit 21 set (their A-law server
  `3FFF`; we send max_sr_diff 5 and CME: bit 21 added to what we send). The I-modem enters A-law only when its
  operator says so, the bit alone does not switch it [spec X4, FW].
  `[our run: test_answer_x2, 2026-11-30]`: an A-law simulated client to
  data at index 1, then 14; our TRN 20004 of 20004 octets `9B`/`1B`.
- Robbed bits: no MP field for them is known; not handled.

## Retrain

From the clean-room spec of 2026-11-30, item X1 [spec X1, FW] (the
I-modem's own retrain watched in emulation; their server against the
emulated Courier and against their own client [NET]), and our runs.

- The client's request: it stops, about 70 ms of silence, then Tone A with
  its 1800 Hz guard tone [spec X1, FW; OURS live 2026-11-21].
- The server: 70 ms of digital silence, then Tone B (1200 Hz) at its Phase
  2 Tone B level; no INFO0 either way (the start-up's decisions hold). The
  client reverses Tone A once Tone B has been there 50 ms; the server
  reverses Tone B 40 ms after that reversal, sends 10 ms more, then goes
  silent; the client's second reversal; 14 ms later the server's 160 ms L1
  (the start-up probe) [spec X1, FW: the I-modem's timing].
- The marker: on the **2400 Hz** carrier (1200 Hz at the start-up), 600
  bit/s DPSK, the start-up's frame layout, some 60-90 ms after L1 ends.
  Body `69` (high carrier, first index 4: 3200 baud; second index 6: PCM).
  The I-modem clears the call on `4d` here [spec X1, FW].
- Then Phases 3 and 4 as at the start-up, index 1, the start-up's records
  and levels; the client falls forward later. A fresh upstream receiver and
  MP/E detector; V.42 carries on. At most two a call (their choice) [spec
  X1, DOC]. Data again about 8.3 s after the retrain began [spec X1, FW],
  9.8 s live [NET].
- A server's retrain is Tone B after 70 ms of silence, the client answering
  with Tone A [spec X6, FW]; their default is not to start one [spec X1, DOC].
- Their false-detection check: over every retained x2 call the longest run
  of their detector without a real Tone A was 3 of 64 steps [spec X1, FW, NET].

Ours `[OURS]`: `modem/x2rt` (the exchange), x2d's `X2D_RT` and Phases 3/4
afresh; the client's first reversal awaited 2000 ms from our Tone B plus
the round trip, its second 2000 ms from our reversal; the marker from 800
ms after L1 ends; two retrains a call, either side's (spec: "at most two");
a rate change's B1 more than 1 in 8 wrong starts our retrain (the owner's
addition, as V.34's since 0.7.5); our retrain on a lost upstream only with
`V90M_OPT_X2_SERVER_RETRAIN`.

Our runs:
- Simulation `[our run: test_x2rt, test_answer_x2, 2026-11-30]`: data again
  8.34 s after the client's Tone A (twice in a call), 9.42 s behind a 250
  ms round trip, 8.11 s after our retrain. x2d's data-mode Tone A detector
  over a 31200 upstream (scrambled data, all ones, V.42 flags; 10 seeds x
  60 s each), noise at -30 and -40 dBm0 and a click: never fires, the
  longest run 0 of the 6 blocks it needs.
- Recordings `[our run: tonea-scan through tools/replay-proof.sh scan,
  2026-11-30]`: over the heard side of the 106 private recordings and the
  caller channel of Gough's x2-42667 (mu-law) the detector fires only on
  real Tone A: the V.90-style Phase 2 and retrains of the callers (their
  Tone A and its reversals), the 17.3 s unanswered Tone A of an x2 call,
  and in Gough's call the echo of the server's own Phase 2 Tone A. None
  falls in a stretch of data between them. (The scan cannot mark data mode
  in an open-loop recording; the runs were read by their times.)
- The emulated Courier `[our run: courier-emu 186d653, 403 board,
  2026-11-30 and 2026-12-01]`, `make test-x2-courier MODS=x2 RETRAIN=1`
  (our downstream silent 1 s, 6 s into data): it retrains 0.24 s into the
  silence; our exchange completes (its marker `69` 1.35 s after its Tone A
  was taken), its Phases 3 and 4 follow (S-bar, its MP `0344 03FE 0000
  0500`: index 1, 24000 up, E). Whether its B1 then passes is the
  **emulator's scheduling**, not our receiver (the line C review,
  2026-11-30): courier-emu's host/DSP step (`--tick-ms`, 5 in the harness)
  corrupts the Courier's upstream in short bursts. The retrain B1's raw
  bits equal the start-up B1's but for two bursts (bits 540-667 and
  780-875), and keeping or re-measuring the echo canceller or freezing the
  timing and carrier loops changed nothing (127-131 wrong each time). With
  only the tick changed, the start-up B1 itself fails at ticks 6, 7 and 10
  (165, 150, 141 of 960; at 10 the first burst on the same bits), the
  retrain B1 fails at ticks 2, 5 and 8 (131 of 960), and it passes at
  ticks 3 and 4. So at tick 5 x2d ends `X2D_ERR_B1` after the Courier's
  retrain (V90M_END_RETRAIN_FAILED, data_end retrain_failed in a retrain).
- The passing retrain run `[our run: 2026-12-01, this tree with F33C]`:
  `COURIER_TICK_MS=3 make test-x2-courier MODS=x2 RETRAIN=1` (run.sh's
  knob). Its first silence brings the Courier's rate change (index 11,
  50666/28800, data moving); its second, the Courier's retrain, answered:
  index 1 again, data moving 9.0 s after its Tone A (45.08 to 54.08 s);
  its third, its second retrain, whose B1 then falls on a burst
  (`X2D_ERR_B1`, 68.9 s). x2-peer PASS. At tick 4 the same: its retrain
  answered, data moving 9.0 s later, then two rate changes at 28800 (52000,
  then 54666); at tick 2 the first retrain's B1 fails.

- Our retrain on 0.7.7's frame watch `[OURS]` (0.8.0 line E6, owner's
  decision D-E1): our receiver out of step with the client's frames in
  data mode (`V34UP_FRAMES`, cause `rx_frames`) begins this retrain of
  ours whatever `cfg.server_rt` says (that option still governs DEAD, SLOW
  and LOST). The reason: out of step, the upstream is garbled for the rest
  of the call, and V.42 then gives up after N400 retransmissions or the
  call stays up and useless; a client that cannot take our retrain drops a
  call that was lost already. Simulation only (`test_answer_x2`
  `x2_frames_late`: a 20 ms late packet, data again 10.5 s later); no
  x2 recording has a slip, and the emulated Courier's bridge cannot shift
  its upstream.
- Our retrain on a deaf upstream `[OURS]` (0.8.0 finish F12, owner's
  decision D-F2, revisiting 0.6.0's "no watchdog"): in data mode, the
  upstream receiver's error over the rate's limit (v34up's `mse_limit`,
  V.34's "rate too high") for 5 s in a row (`X2D_DEAF_S`) begins this
  retrain of ours, cause `rx_errors`; past the two a call, the end
  (`X2D_ERR_RETRAINS`). No source says what a real server does here; the
  facts above say only that a server may retrain. Simulation only
  `[our run: test_answer_x2 case 8, 2026-12-01]`: noise RMS 92 (some 23
  dB, 46 % of the upstream bits wrong for 60 s before) retrains 5.0 s
  into data mode, again 5 s into the next, and ends 15 s of deaf data mode
  in all; at RMS 68 (27 dB, the cleanest point) the error is over the
  limit 74 % of the time but never for more than 0.26 s in a row: no
  retrain, and none in any other case of the file.
## Our record F37C on the emulated Courier (0.8.0 Task 9)

`[our run: courier-emu 186d653 403, 2026-11-30; the tree with F37C as its
default]`, `make test-x2-courier MODS=x2` at PAD 0, 3, 6 (400M
instructions). The start-up as before (index 1, 24000 up, the control
burst acknowledged). At its rate change the Courier then sends **31200**
(B1 of 1248 bits), and that B1 is 280, 613 and 627 bits wrong (mse 20,
79, 92), so our retrain starts (the bad-B1 rule); the Courier answers our
Tone B (its marker `69` 1.15 s later), its Phase 3 follows, and then no MP
within 6 s: the call ends `X2D_ERR_NO_MP` some 12 s after the rate change.
The review found the 31200 rate-change B1 failing at every tick (2: 304,
3: 327, 4: 315, 5: 280 of 1248), where 28800's passes at tick 3: the
emulator's rate change (broken for every server, the README) and 31200's
thinner margin together. **Controller ruling (2026-11-30): `F33C` (N 12,
28800) is the default again; `F37C` (31200) is opt-in,
`V90M_OPT_X2_UP31200`.** The spec's evidence for 31200 is a hardware
Courier, 10 of 10 calls [spec X2, HW].

## Our record's word 1 (spec 3.1, settled)

The spec's other side [spec 3.1, FW] had the Courier fall forward to
exactly index 6, 9 and 12 under a word 1 of `003F`, `01FF` and `0FFF`.
Ours: it does not, before X1 or after.

- Before X1 `[our run: courier-emu 186d653 403, 2026-11-30;
  facts-x2k56-emulator.md Job A, a scratch tree off a4a29ca]`: word 1 does
  not cap the index the Courier asks for at its rate change (14 at PAD 0
  and 6, 12 at PAD 3, whatever word 1 and word 0's ceiling bits 2-5 say).
  But it checks the index served against word 1: an index outside it, and
  the Courier retrains 1.5 s after data moves again; inside it, never.
- With X1 `[our run: courier-emu 186d653 403, 2026-11-30; this tree at
  6e3af51 plus the X2_W1 build knob; scratch only: the B1 check skipped
  after a retrain, the emulated Courier's B1 after one being wrong, see
  "Retrain"]`, `make test-x2-courier MODS=x2 KB=0 X2_W1=<w>` (x2d serving
  every index), 800M instructions:

  | word 1 | PAD | the Courier's MP indices, in order | end |
  | --- | --- | --- | --- |
  | `7FFF` (control) | 0 | 1, 14 | the budget; no retrain |
  | `003F` | 0 | 1, 14 (retrain 1.04 s after), 1, 14 (retrain), 1, 14 | its third retrain past our limit (X2D_ERR_RETRAINS, 90.1 s) |
  | `003F` | 3 | 1, 12 (retrain), 1, 12 (retrain), 1, 12 | the same, 85.7 s |
  | `01FF` | 0 | 1, 14 (retrain), 1, 14 (retrain), 1, 14 | the same, 85.7 s |
  | `0FFF` | 0 | 1, 14 (retrain), 1, 14 (retrain), 1, 14 | the same, 108.1 s |

  After each retrain we answered, the Courier came back at index 1 (the
  start-up's MP, `0344`) and at its next rate change asked for the same
  index outside the mask, retrained again about 1.04 s after data moved,
  and so on until our two retrains a call were spent.
- **Verdict: refuted, also with X1.** Word 1 is no cap on this Courier: a
  mask under the index it wants costs a retrain per rate change and, with
  our limit, the call. The spec's "exactly 6, 9, 12" is not reproduced;
  the one thing that made this Courier ask for index 6 was its own `&N30`
  (Job A). Our record keeps word 1 = `7FFF` (every index we have a bank
  for); `max_down_bps` is not turned into a word-1 cap (Task 9: a request
  above it is served and counted, `v90m_x2.cap_ignored`).

## Harness

An emulated U.S. Robotics Courier calls our answerer: `make test-x2-courier
COURIER_EMU=<courier-emu checkout> [PAD=0|3|6]` (`tools/x2-peer/`; courier-emu
and its ROM images stay outside the repository). The Courier is courier-emu
186d653f5624 running `artifacts/courier-board-21210-capture-403/courier-board.rom`
(supervisor 7.4.16, DSP 3.1.2) with its `idsdl403` NVRAM, `--with-dsp`, its
line on a socket (`--line-link`, `COURIER_LINE_DIGITAL=1`, 20 ms frames of
8 kHz linear). `tools/x2-peer/bridge.c` is the exchange: the Courier's codec
samples to mu-law at -5.86 dB, our octets (through the pad) back at
-5.54 dB, and our answerer (public API) with a V.42 endpoint on its bit
pump. The Courier types `ATX1S32=66S54=0S58=48&A3&B1Q0DT5551234`, and after
`CONNECT`, `+++` and `ATI11`. The call lasts until the Courier's budget
(400M instructions) runs out, at 116 s of line; that takes some 33 s of wall
time.

The run, x2 not offered (2026-11-20, library 0.3.0, PAD=0):

```
[   9.54] line: seized (Courier off hook)
[  18.82] line: ringing (Courier off hook)
[  18.82] line: we answer
[  28.52] ours: CONNECT 31200/28800 V.34
[  28.98] ours: V.42 LAPM (compression 1)
[ 116.08] ours: data mode reached, V.34 31200/28800, V.8, V.42 up
courier: CONNECT 31200/ARQ/V34/LAPM/V42BIS
courier: libv90modem x2-peer bridge here
courier: USRobotics Courier V.Everything Link Diagnostics...
courier: Modulation               V.34+
courier: Carrier Freq    ( Hz )   1920/1829
courier: Symbol Rate              3200/3200
courier: Trellis Code             64S-4D/16S-4D
courier: Nonlinear Encoding       ON/OFF
courier: Precoding                OFF/OFF
courier: Shaping                  ON/OFF
courier: Preemphasis Index        0/0
courier: Recv/Xmit Level (-dBm)   17.6/3.5
courier: SNR             ( dB )   38.6
courier: Near Echo Loss  ( dB )   61.7
courier: Far Echo Loss   ( dB )   88.1
courier: Roundtrip Delay (msec)   61
courier: Timing Offset   ( ppm)   -112
courier: Carrier Offset  ( ppm)   159
courier: RX Upshifts              0
courier: RX Downshifts            0
courier: TX Speedshifts           0
courier: V.90 Status              0005
x2-peer: PASS (both sides in data mode)
```

With `PAD=6`: `CONNECT 28800/ARQ/V34/LAPM/V42BIS`, received level 26.6 dBm,
SNR 35.6 dB. The 9 dB drop at the Courier (against 6 dB of pad) is ours: the bridge measured our data-mode
signal at -17.4 dBm0 before the pad and -23.4 dBm0 after it (PAD=0: -14.4
both), so the pad is 6 dB and our V.34 transmitter itself sent 3 dB less in
that call. Open: why (presumably the power the Courier asked for in the V.34
start-up at the lower level; not traced).
The Courier's timing offset (-112 ppm) and carrier offset (159 ppm) did not
change when the bridge's instruction stamp was corrected (it ran 920 ppm
slow): the stamp does not clock the Courier, and the offsets are the
emulator's (or the Courier's estimate), not the line's. Open as well.

x2 offered (`MODS=x2`), 2026-11-20, this library at x2 6 (`modem/x2d`,
32000 down only): at each pad the Courier takes x2, and the call reaches
data mode both ways with V.42 LAPM up.

| | PAD=0 | PAD=3 | PAD=6 |
| --- | --- | --- | --- |
| ours | CONNECT 32000/24000 x2 at 30.40 s | the same | the same |
| the Courier's CONNECT | `48000/ARQ/x2/LAPM/V42BIS` | `50666/ARQ/x2/LAPM/V42BIS` | `48000/ARQ/x2/LAPM/V42BIS` |
| ATI11 Modulation | `x2/V.34+` | `x2/V.34+` | `x2/V.34+` |
| ATI11 Symbol Rate, Trellis, Nonlinear, Shaping | `8000/3200`, `NONE/64S-4D`, `NONE/ON`, `OFF/ON` | the same | the same |
| ATI11 Recv Level, SNR | 21.4 dBm, 56.3 dB | 20.7, 56.2 | 21.2, 56.0 |
| ATI11 x2 Status | `0000; 0000-0000-0000-0000-0000-0000; 01,00 4539;01` | `0001; 1000-1000-1000-1000-1000-1000; ...` | `0010; 1000-...; ...` |
| our level in data mode, before / after the pad | -16.5 / -16.5 dBm0 | -13.6 / -16.6 | -10.4 / -16.5 |

- The Courier's upstream is as "Upstream" says: 3200 baud, 64 states,
  non-linear encoding, shaping; at 24000 (its mask `03FE`).
- Its CONNECT figure is not our downstream rate (index 1: 32000 payload,
  33333 as USR prints it): 48000 and 50666 here, against the same
  downstream; they are the rates of index 9 and index 11 ("Banks").
  Presumably what its own measurement of the line allows (courier-emu: its
  MP keeps a measured ceiling and asks for index 1 at start-up). These
  runs sent our record's word 1 as the I-modem's `7FFF`; with `0001` the
  figures are the same ("Records", our record's word 1). Not settled.
- The first field of x2 Status follows the pad (`0000`, `0001`, `0010`):
  presumably the pad it measured, as its MP reports it.
- 12.1 s after our CONNECT (12.6 s after the start segment's data levels
  began; D-Modem: 12.66 s) the Courier stopped its upstream data and sent
  S: its rate change ("Rate change"). This version does not answer it;
  our call ended 6 s later, and the Courier hung up 36 s after that.

The Courier's rate change, x2d answering it (2026-11-20, this library at
x2 7; the same bridge, courier-emu and ROM as above; `X2D_TRACE` builds for
the MP words, which print each MP x2d decodes):

| | PAD=0 | PAD=3 | PAD=6 |
| --- | --- | --- | --- |
| its S (x2d's clock, from the marker) | 19.72 s | 19.72 s | 29.47 s |
| its MP, 4 points, twice | `0378 1FFE 0000 0500` | `0B70 1FFE 8888 0588` | `1378 1FFE 8888 0588` |
| index asked for (word 0 bits 2-5) | 14 (54666) | 12 (52000) | 14 (54666) |
| pad reported, MD | 0, 5 | 1, 5 | 2, 5 |
| x2d | X2D_ERR_RATE 94 ms after its S: we clear down, V90M_END_X2_FAILED ("ours: ended: x2 failed") | the same | the same |
| the Courier | on hook 47.1 s after our clear down; nothing more on its terminal (it is in command mode after `ATI11`) | the same | the same |

(On the bridge's line clock our CONNECT is at 30.40 s in every run and
the data stop at 42.50 s, 42.50 s and 52.24 s: the Courier's rate change
12.1 s into data at PAD=0 and 3, 21.8 s at PAD=6; not looked into.)

- The rate change's MP is on 4 points ("Rate change"). With 16-point
  decisions (the start-up's) x2d found no MP and ended the call 6 s later
  (X2D_ERR_RENEG); that was the first run of x2 7.
- The Courier asks for index 14 (12 behind 3 dB), above our record's word
  1 (`0001`, index 1 only). That is the rate its own measurement allows
  (its CONNECT figure, 48000 / 50666, is not it either): word 1 of our
  record does not bound its request. Until the banks of later work, x2d
  clears down there, as the design says; the call does not go on.
- Not seen yet against the Courier at x2 7: our answer (marker, records,
  start), its MP' and E on 4 points, B1 after E, its upstream at 28800.
  The x2 8 runs below show all of them.

The Courier's rate change followed (2026-11-20, this library at x2 8:
banks for indices 1 to 15 in each pad mode, our record's word 1 `7FFF`;
the same bridge, courier-emu and ROM; a normal and an `X2D_TRACE` bridge at
each pad, all six runs alike):

| | PAD=0 | PAD=3 | PAD=6 |
| --- | --- | --- | --- |
| ours, start | CONNECT 32000/24000 x2 at 30.40 s, V.42 LAPM at 32.88 s | the same | the same |
| the Courier's CONNECT | `48000/ARQ/x2/LAPM/V42BIS` | `50666/...` | `48000/...` |
| its rate change (data stopped) | 42.50 s | 42.50 s | 42.50 s |
| its MP, then MP' (4 points) | `0378`, `8378` `1FFE 0000 0500` | `0B70`, `8B70` `1FFE 8888 0588` | `1378`, `9378` `1FFE 8888 0588` |
| E, B1 (x2d) | 4 points; B1 0 of 1152 bits wrong | 48 wrong | 48 wrong |
| ours after it | **54666/28800** at 43.24 s | **52000/28800** at 43.24 s | **54666/28800** at 43.24 s |
| its second rate change | none by the budget's end | 111.56 s: `0B74` (index 13), **53333/28800** at 112.32 s (B1 57 wrong) | none |
| at 116.08 s (the budget) | x2 54666/28800, V.42 up | x2 53333/28800, V.42 up | x2 54666/28800, V.42 up |
| our level, before / after the pad | -12.2 / -12.2 dBm0 | -8.8 / -11.8 | -6.1 / -12.2 |

- The Courier's rate changes are followed to the rate each asks for: 14 at
  PAD=0 and 6, 12 and then 13 at PAD=3. Each takes 0.74 s from the stop of
  its upstream to data again both ways.
- Its MP' and E in a rate change are on 4 points, and B1 follows E: the
  assumptions of "Rate change" hold at the Courier.
- After the change the call stays up to the budget's end (73 s at the new
  rate), V.42 up, the Courier's terminal quiet (it is in command mode after
  `ATI11`, typed before the change). A Courier given the wrong levels
  renegotiates within 3 s and hangs up (**RE (D-Modem)**); this one did
  not, and at PAD=3 its next rate change, 68 s later, asked for a higher
  index. That was taken as evidence that it decodes our new rate; its own
  counts were not read. **x2 9 (below) shows it does not**: LAPM stays up
  on the Courier's answers to our polls, but no I frame of ours gets
  through after the change.
- At PAD=6 its rate change now came 12.1 s into data as at the others (x2
  7: 21.8 s); not looked into.

Without a V.42 endpoint on our side (the first try) the
Courier printed only `NO CARRIER`: it cleared down 6.4 s after V.34 data
mode (presumably its stored settings want error control; not checked).

The Courier's data after its rate change (2026-11-20, this library at x2 8,
6396873; the bridge with `-k 4`, as `make test-x2-courier MODS=x2` now runs
it; the same courier-emu and ROM). A control burst of 4096 incompressible
octets once LAPM is up, at 32000, and another after the rate change once
data moves again; the Courier is in command mode (after `ATI11`), where its
LAPM still acknowledges:

| | PAD=0 | PAD=3 | PAD=6 |
| --- | --- | --- | --- |
| control, 32.88 s, 32000 | 33 I frames, all acknowledged in 1.22 s (N(R) advanced in 23 line frames); 0 sent again, 0 REJ, 0 T401 | the same (26) | the same (25) |
| rate change, data again | 54666/28800 at 43.24 s | 52000/28800 | 54666/28800 |
| burst after it, at 116.08 s (the budget) | **0 of 615** I frames acknowledged; 600 sent again, 68 T401, 0 REJ | **1 of 658**; 642 sent again, 68 T401, **2 REJ** | **0 of 600**; 585 sent again, 68 T401, 0 REJ |
| frames received from the Courier since the burst began | 59 good (its RR F=1 to our polls) | 55 | 55 |
| `x2-peer` | FAIL | FAIL | FAIL |

Our receiver counts some 40 to 47 bad frames a second (FCS, runts,
aborts) before and after the change alike, in the control too; they are
the upstream's, not the Courier's decoding of ours. Each pad gave the same
figures in two runs.

- At 32000 (index 1) the Courier decodes our downstream end to end: the
  control is acknowledged at once, and its first 910 octets appear on the
  Courier's terminal, byte for byte, before the `+++` takes effect
  (PAD=0).
- After the change the Courier answers each poll (RR P=1 after T401) with
  an RR F=1 that acknowledges nothing: a 3-octet supervisory frame of ours
  gets through, an I frame of some 128 octets (almost) never does. At PAD=3 it
  decoded at least one I frame out of sequence (2 REJ).
- One-off diagnosis, without error control (a scratch copy of the bridge
  and of run.sh, not kept: the Courier with `&M0` and no `+++`/`ATI11`,
  numbered 64-character text lines written continuously, our endpoint in
  start-stop; PAD=0): the Courier's terminal shows the text as sent up to
  the rate change, apart from lines its DTE side dropped (its serial port
  is slower than the line). After the change (54666) the text is mostly
  corrupt: 20 % of the 7948 octets it printed lie in correct alphabet runs
  of 4 or more (median run 12 octets, about 3 frames of 41 bits, longest
  40), between stretches of octets that look like the text bit-shifted
  (start-stop resynchronising after an error). So the errors are frequent
  but not total: most of a frame's worth of bits get through between them.
- Not settled at x2 9 (settled by x2 8b, below: the emulated Courier,
  not our octets): whether our banks or mapping differ from what the Courier
  decodes at these indices, or the emulated line or DSP cannot carry
  them. Our simulated client decodes with our own mapper and banks
  (`x2call_level`, `x2map_unframe`), so its bit-exact runs cannot show a
  mismatch with a real client. Index 1 (32000) is the only rate shown to
  carry data to the Courier.

The same Courier against two other servers (x2 8b, 2026-11-20): to tell our
downstream from the emulator, the Courier of these runs (the same
courier-emu, ROM, NVRAM, AT settings, 20 ms frames and BearerLineLink
levels) was given D-Modem's x2 server (`dsp/test/courier_peer` at
`c06a380d`, built outside the repository) through a scratch copy of
`run.sh`'s exchange, and the I-modem itself (Ie030002, courier-emu's
`tools/probe_imodem_analog_pair.py` with its working settings,
`X1S27=1S54=0S58=48&A3&B1Q0&U26&N39` / `S54=0S58=48&A3&B1Q0`, sending a
numbered line about every second). **Observed**:

- The line octets: ours equal D-Modem's from the preamble through the
  alignment, the sync frames and the records (0 of 28 719 + 9 960 + 678
  octets differ), and from the marker of the rate change to the first data
  frame (863 frames) except the free sign of 102 frames (D-Modem does not
  reset its running sum at the marker). Against the I-modem's: the same
  from the preamble to the sync frames, and the 863 frames of its rate
  change differ only in the free sign of 219. Marker, records and start
  are at the same frames in all three (the marker, then 182 frames to the
  new levels, 681 frames of ones).
- The Courier decodes none of the three at the rate it asks for:

| Server | PAD | after the change | what the Courier decoded after it |
| --- | --- | --- | --- |
| ours, V.42 | 0 | 54666 | 0 of 615 I frames (128 octets) acknowledged |
| ours, no error control | 0 | 54666 | 0 of some 73 text lines intact (11 of 11 before) |
| D-Modem, V.42 | 0 | 54666 | the 2 lines sent in its first second; none in the 72 s after |
| D-Modem, no error control | 0 | 54666 | 0 of some 72 lines intact (11 of 11 before) |
| D-Modem, no error control | 3 | 52000 | 10 of some 71 lines intact (11 of 11 before) |
| D-Modem, no error control | 6 | 54666 | 0 of some 68 lines intact (11 of 11 before) |
| the I-modem, V.42 | 0 | 54666 | its 34 I frames after the change (3 to 64 octets, 429 in all) were each sent 1 to 19 times; its I frame 50 (10 octets) was first acknowledged 15.8 s after its data began; its own terminal says NO CARRIER |

  The text that does arrive after the change is mostly corrupt in the
  same way for D-Modem as for ours (runs of correct text between
  bit-shifted stretches). With the same octets from three servers, the
  original among them, failing alike, the emulated Courier of this
  harness does not decode x2 above index 1 reliably; the fault is not in
  our mapper, banks or rate change. Not looked into: why (the codec's
  8000-to-9600 Hz reconstruction, the levels, the emulator's timing).
  courier-emu's own x2 results (`docs/imodem-analog-x2-20261003.md`,
  "53333/x2") are the Courier's CONNECT figure and one message at the
  start-up's rate, before any rate change, as ours are.

Looking for a setup in which the emulated Courier decodes x2 above index 1
(x2 8b, follow-up, 2026-11-20). **Observed**, unless marked otherwise:

- D-Modem's documented setup (its `docs/x2-upgrade-details.md` 6.4,
  `docs/dsp/x2-details.md`): courier-emu's
  `tools/probe_v90modem_closed_loop.py analog` with `courier_peer`, `--fast`,
  `COURIER_AT='ATS30=1X1S54=0S58=48&A3&B1Q0&U26&N39DT5551234'`, lines "6 to
  14 dB down", and an option `COURIER_INT0_TOUT` (the frame interrupt
  following the DSP's timer). `COURIER_AT`, `COURIER_NVRAM` and
  `COURIER_INT0_TOUT` are not in courier-emu as published (`main` is
  186d653, ours; its one other branch is merged into it), so D-Modem ran a
  modified copy that we cannot reproduce. Otherwise the probe is our
  harness: the same ROM, NVRAM fixture, `--tick-ms 5`, 20 ms frames and
  BearerLineLink's AC01 levels (-5.86 / -5.54 dB, ours). D-Modem's own
  Courier emulator (`half_courier`, IDSDL302) does not finish V.34
  training between two Couriers (its `docs/interop-details.md`), so it was
  not tried for x2.
- The clock: the line is sample-locked. The bridge answers each frame
  with as many samples as it received; courier-emu stores the frame's
  instruction stamp (`peer_instructions`) and clocks nothing by it, so
  the stamp (x2 3's 920 ppm) cannot offset the line. The Courier's codec
  runs at 9600.000 Hz in data mode (MCLK 3.456 MHz, 4200 DSP cycles at
  40.32 MHz a sample), and both of courier-emu's conversions (codec to
  line, and the 128-tap reconstruction from line to codec) use that
  rate: exactly 6 codec samples to 5 line samples. ATI11's -112 / +159
  ppm are the Courier's estimates, not an offset of the line. courier-emu's
  only offset setting, `COURIER_LINE_SKEW_PPM`, is 0 by default; +112 or
  -112 (Python frame path) ends our calls in the start-up (x2 failed at
  33.7 s); 0 on that path reproduces 0 of 615.
- Other settings, our server, PAD=0, `-k 4` (a loss in the scratch
  bridge, after the codec gain):

| Setting | rate(s) asked | after the change |
| --- | --- | --- |
| line 3 dB down | 54666 | 0 of 615 I frames acknowledged |
| line 6 dB down | 52000, then 53333 | 15 of 265; ended (x2 failed) at 68.4 s, V.42 down |
| line 8 dB down | 52000, 53333, 54666 | 0 of 716, 1 REJ |
| line 10 dB down | (its rate change 6.5 s into data) | we end the call (x2 failed); not traced |
| INT0 at 2700 Hz (`--frame-hz`, measured 2401) | 54666 | 1 of 721, 1 REJ |
| INT0 at 2900 Hz | 54666 | the upstream lost after the change (V.42 down at 54.9 s) |
| INT0 at 3200 or 4800 Hz | | the Courier stops before it dials |

  D-Modem's server without error control: line 6 dB down, 52000 then
  53333 then 54666, 1 of some 71 lines intact after the change; 10 dB
  down, 52000, 3 of some 72. The AT settings of courier-emu's probe
  (`ATX1S27=1S54=0S58=48&A3&B1Q0&U26&N39`) end both servers' calls in the
  start-up.
- No setup found carries data above index 1 to the emulated Courier, from
  any server. The bridge is not at fault (its line is exact), so it is
  unchanged.


The harness since then (x2 9, the release ruling): `make test-x2-courier
MODS=x2` passes when the Courier acknowledges our V.42 data at the
start-up rate (32000, the control burst) and prints what happens after
its rate change as information; `STRICT_RENEG=1` (bridge `-r`) requires
that data to be acknowledged too, which no server does on the published
courier-emu (`tools/x2-peer/README.md`). At 0.4.0 (2026-11-20), the
default run at PAD=0, 3 and 6: PASS each (control 33 of 33 I frames
acknowledged in 1.22 s; after the change 0 of 615, 1 of 658 with 2 REJ,
0 of 600); `STRICT_RENEG=1` at PAD=0: FAIL, as expected.

## Calling side (0.8.0 calling plan)

Our client's choices where the facts give the server's side only. Each is
`[OURS]` with its reason unless tagged.

- **Phase 1.** Our CM offers V.34 and no PCM, with the PSTN access octet
  (as a V.34 caller of ours). Ten marks of carrier before the first CM,
  the V.21 carrier inverted after each complete CM [spec X6, FW].
  `[OURS]`: the inversion comes ten marks after the CM's last stop bit, not
  with its end. V.8 puts ten ONEs between two sequences (Table 1), so they end
  the CM for any receiver. The I-modem decides a bit from about one bit of signal; at
  an inversion right behind the stop bit it read that bit as a space at some
  delays of the line, and took the last octet `2a` one bit further on, as
  `15`: V.34 then, no x2 `[our run: the I-modem's DSP program, bit-exact
  path, 2026-12-27]`. With one mark in between our own answerer read an `FF`
  behind every second CM, and so never two alike in a row.
  `[OURS]`: ten marks again after each inversion. Our own answerer's V.8
  receiver reads the 180 degree step as a start bit and makes an `FF`
  character of what follows (the `jm_flip` case, `modem/v8rx.h`); without
  marks to spend on it the CM's own ten ONEs go and the next sync is not
  taken (our answerer never answered such a CM, 2026-12-01).
- **Phase 2, the server's INFO0a.** We take a server for x2 on bit 24
  (CME) `[OURS]`; bit 23 only together with 24: in x2's reading bit 23
  alone is symmetric x2 [spec 3.2, FW], a digital caller's, and we are
  analogue. On an A-law line also bit 21 and `V90M_OPT_X2_ALAW` (spec X4).
- `[our run: call-replay, Gough U/x2-42667_L, 2026-12-01]`: that server's
  INFO0a has bit 24 alone (bits 21-23 clear); the rule above takes it.
- **The marker** is sent 170 ms after the server's L1 began (D-Modem's
  client), the start of L1 taken as the server's Tone A reversal at the
  line plus its 10 ms of Tone A (V.34 11.2.1.1.5), on 1200 Hz DPSK at our
  Phase 2 level.
- **Phase 3 down, the client's reading** `[OURS]`: the preamble is the
  first of 4 octets in a row above 600 (linear, 16-bit scale) after our J
  began (its levels are 1100 and more even behind 6 dB; one loud sample of
  noise does not start it); TRN is taken at its fixed
  place from there, the J words until `099F`, and every later segment at
  its fixed place after it; 9 in 10 of the words before it must be `09B0`,
  judged from the 99th on and at the end, or the script's place is not
  trusted (`X2C_ERR_NO_SCRIPT`). Our measure
  of the line is the TRN's: one level, so the spread of its magnitude is
  the noise (`v34up_rate_n` of it).
- **The pad** `[OURS]`: measured on the first 64 sync frames (levels A
  arrive padded): the pad of the three whose padded levels A they sit
  nearest. It goes into our MP (word 0 bits 11-14).
- **The slicer** (`modem/x2demap`): each octet to the nearest level of its
  position; behind a pad an octet the model delivers a code off its level
  ("Pads") is taken by an exact match first, for at 3 dB and indices 14-15
  the nearest level is a neighbour's (1.1 % and 8 % of frames wrong
  without it, test_x2demap).
- **Records and the switch** `[OURS]`: a record is good by its CRC and
  fields (word 2 zero, an upstream N). After a good record with the
  acknowledge, one MP' then E; the first all-ones frame after it is the
  start (spec X6: whether the server heard our E or not). In a rate
  change the frame of ones after the records is taken by its ones, or by
  its place (43 records of 4 frames after the marker) when it does not
  decode.
- **Rates** `[OURS]`: index 1 at the start-up; one rate change 2 s into
  each data mode to the highest index under the ceilings (the record's
  word 0 bits 2-5, the host's) whose neighbouring levels are 8 sigma of the
  decision noise apart (4 sigma to the decision boundary: about 1 in 10^4
  at worst). Our MP offers V.34 rates from 4800 up to N 12, or N 13 with
  `V90M_OPT_X2_UP31200` and our measure of the line; the rate is the
  highest offered that the record's N allows (as x2d takes it).
- **Retrains, the client's side** `[OURS]` bounds: each wait of the
  exchange 3 s; our marker 75 ms after the server's L1 ended (its L1 by 5
  ms blocks above RMS 300); our retrain on more than 1 frame in 8 lost over
  250 ms of data, and on a rate change's start more than 1 in 8 wrong (the
  mirror of x2d's B1 rule); two a call, the third ends it.
- `[our run: test_orig_x2, 2026-12-01]` against our answerer: data at
  32000/28800 13.99 s after the call began; the rate change to index 14
  (54666) 2 s into data; pads of 3 and 6 dB to 48000; 31200 up at 42 dB
  with F37C and our option, 24000 at 35 dB (our measure N 10); the
  server's switch 45 ms after its first record without our E (50 ms each
  way) followed; our retrain and the server's Tone B both back to data;
  the third retrain ends the call; A-law both ways, and through an A to mu
  to A transcoder, at 48000 with no frame lost.
- `[our run: call-replay, Gough U/x2-42667_L, 2026-12-01]` open loop: the
  marker point, our Phase 3, the server's preamble at sample 84188 and its
  J words' place (our Phase 4 at 104552); the J words do not decode (an
  analogue capture, not the octets sent), `X2C_ERR_NO_SCRIPT`.
