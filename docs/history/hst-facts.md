# HST and MNP on the answering side: the facts

2026-11-24. The single source of values for the HST and MNP work
(`docs/superpowers/specs/2026-11-24-hst-mnp-design.md`, plan
`docs/superpowers/plans/2026-11-24-hst-mnp.md`). Later tasks take their
values from here, by section name. The `sim/` peers (`mnppeer`, `hstcall`)
are written from this file and V.42 Annex A, never from library code.
No code or prose of BinModem (GPL-3.0), D-Modem or courier-emu is in this
repository; what follows are facts in our words, each with where it came
from.

## Tags and sources

Every value below carries exactly one tag, in square brackets at the end of
its bullet or table row:

- `[FW]`: from Courier firmware (a V.Everything flash build of 06/09/95), as
  BinModem's author reports it. Strong but second-hand: BinModem has never
  talked to a Courier.
- `[PUB]`: from a public document: a USR manual, a patent, or an ITU
  Recommendation (V.42 Annex A, V.17).
- `[BM]`: BinModem's own choice. Not evidence about HST; we may match it to
  talk to BinModem, but nothing else rests on it.
- `[OURS]`: our guess or decision, with its reason. A recording or a test
  settles it. When a recording settles one, the tag becomes `[OURS ->
  observed]` and the recording's hash is named (section `Recordings`).
- `[IM]`: read by us in the firmware of a Courier I-Modem, its behaviour in
  our words. First-hand, but of another product than the V.Everything of
  `[FW]`; not yet seen on a call unless a `[REC]` stands beside it.
- `[REC]`: observed in the Retrocet 2024 public recording (section
  `Recordings`, row REC: a Courier V.Everything calling a Courier I-Modem,
  connected at 16800 HST), measured by us from its audio
  (`build/hst-recording-report.md`; the audio and our derived files are not
  in this repository). A value from another source that the recording
  confirms is tagged `[X -> REC]`, X its first source.

Citations:

- **BF §n**: `docs/hst/binmodem-facts.md`, section n (our digest of
  BinModem at `2a1bfcc`; its `file:line` tags are in that file).
- **PS §n**: `docs/hst/public-sources.md`, section n (manuals, patents,
  V.42 Annex A).
- **A.x**: clause x of ITU-T V.42 (03/93) Annex A, text in
  `build/hst-sources/itu/v42-93.txt` (Annex A at lines 3100 to 4420).
- **V.17 §x**: ITU-T V.17 (02/91), text in `build/hst-sources/itu/v17-91.txt`
  (made with `pdftotext -layout` from `V17-199102.pdf`, fetched from itu.int,
  sha256 `2198a1457f4c7b5c4ce12c01e7c3a9bf19c89cae5fc90069870cd62290446cc9`;
  the V.42 (03/93) PDF is
  `dbf193fb78dff78324ee74a1b37422addea0d495a05a1d12eb5bd727474f7bda`). The
  figures were read from rendered page images.
- **P1, P2, P3**: US 5,008,901, US 4,890,316, US 5,579,305. The local text
  files (`build/hst-sources/patents/*.txt`) carry no column numbers, so a
  patent is cited by its text-file line: `P1:416` is `US5008901.txt` line 416.
- **SPEC Dn**: decision n of the spec's "Decided how" table.

`build/` is untracked: the sources are not committed, only named here.

## Call start

What the answerer does, and what we do:

| value | source | tag |
|---|---|---|
| Plain 2100 Hz answer tone (V.25 style), no phase reversals, no V.8. | BF §1 | [FW] |
| Not on the recorded path: the answering I-Modem sent ANSam (2100 Hz, reversals every 450 ms, 15 Hz AM), the caller V.8's CM offering V.22/V.22bis only, the answerer JM with the same content. The [FW] row may hold for `B1` or another unit; the recording's S-registers are unknown. | `Recordings` REC | [REC] |
| The Courier's DSP entry for the answering side is 0xC29D: answer tone, then the forward transmitter and the back receiver start together. | BF §1 | [FW] |
| The answerer holds the fast (forward) channel at the start; the caller has the back channel. | BF §1, §4; PS §1.4 item 3 | [FW] |
| With `B1` the Courier answers with a Bell 2225 Hz tone and no V.32 tones; with `B0` with the V.25 2100 Hz sequence plus V.32 tones ("takes slightly longer"). | PS §1.4, §2.3 | [PUB] |
| The modems "begin handshaking by training at 2400 bps", negotiate error control, then "shift up and train at 9600", then up to 12K, 14.4K, 16.8K, or fall back to 7200 and 4800. | PS §1.4 items 1-2 | [PUB] |
| A Dual Standard Courier at `B0` goes HST only if the other end is HST; otherwise V.32bis. | PS §1.4 | [PUB] |
| HST modems "drop to 2400 bps" if error control cannot be set up; with `&N0` and no error control a Courier connects only at 2400 or lower. | PS §1.4 items 4-5 | [PUB] |
| The caller starts its back transmitter and forward receiver together once the tone has stopped (DSP entry 0xC573). | BF §1 | [FW] |
| BinModem's answerer timeline: 2000 ms silence, 2100 Hz tone 3300 ms (peak 0.3 of the data level), 75 ms silence, then the session. | BF §1 | [BM] |
| BinModem's caller treats the tone as present after 400 ms and as over after 30 ms of absence; a shorter burst resets the count. | BF §1 | [BM] |
| BinModem's caller sends its LR on the back channel at 450 bit/s whatever back speed it wants in the end. | BF §1, §3 | [BM] |
| BinModem picks HST only on `AT+MS=HST` or `HST96`: no automode, no fallback to V.32, V.32bis, V.22bis or V.21. | BF §1 | [BM] |
| BinModem's result codes: `CONNECT <rate>/ARQ/HST` (BinModem says the format copies a Courier's); plain `CONNECT` at X0. | BF §1 | [BM] |
| BinModem ends the call if MNP is not up 60 s after it goes off hook (`NO ANSWER` if no tone was heard, else `NO CARRIER`). | BF §1 | [BM] |
| Front panel: AA goes out at the answering end while the channels are reversed; HS is off during link negotiation. | PS §1.4 item 7; BF §4 | [PUB] |
| We keep ANSam (2100 Hz with reversals) for every caller, after V.8 and the existing CM and AA listening; we send no plain 2100 Hz and no 2225 Hz tone. Reason: the box answers every caller on one number, and V.8 callers must be untouched. | SPEC D9 | [OURS] |
| We assume a Courier caller accepts ANSam as an answer tone (Couriers call V.34 answerers, which send ANSam). If wrong, an HST caller never starts its back channel and the call goes V.22bis as in 0.6.0: nothing is lost. The recorded Courier caller accepted ANSam: it sent CM. | spec "Conflicts" row 1; `Recordings` REC | [OURS -> REC] |
| After ANSam ends with no CM and no AA, stay silent for W = 650 ms (`HST_W_MS`), and on up to 2000 ms (`HST_W_MAX_MS`) while the detector's energy stage holds, and run the back-channel detector; if it fires, enter `ANS_HST`, else V.22bis or V.21 as today. W was sized in Task 18 so that every line of `make hst-wsize` keeps 100 ms between its detection and the wait's end (`docs/limits.md`); the spec's first guess was 400 ms. | SPEC D9, D25; `docs/limits.md` | [OURS] |
| `ANS_HST` is the point of no return; a false detection costs a V.22bis call (no LR, so `NO_EC`). | spec "The answering sequence" | [OURS] |
| Backstop: no MNP link within 15 s of entering `ANS_HST` ends the call `V90M_END_HST_FAILED`. | spec "Retrain, watchdogs" | [OURS] |
| The forward channel starts straight after the tone, with no V.22bis stage first, unless R1 shows a V.22bis carrier. | spec "Conflicts" row 2 | [OURS] |
| The recorded start-up goes through V.22bis and V.42: ANSam; V.8 (CM and JM, V.22bis only); V.22bis at 2400/2400; V.42 detection (ODP, then ADP "E C"); an LAPM XID exchange (command and response, 56 octets each) whose user data subfield carries a USR "HST" parameter set (section `LR and 0xC0`); then a DM (`01 0F`) from the caller; both V.22bis carriers off; 0.93 s of silence; the answerer's HST forward channel starts blind (AB, CD, TRN at 9600), and the caller's back channel follows 75 ms later at the tap. There is no LR (section `Establishment`). The manual's "train at 2400 bps, negotiate error control, then shift up and train at 9600" is this path. | `Recordings` REC; PS §1.4 | [REC] |
| 0.7 does not take that path: a caller with CM goes V.22bis and V.42 as in 0.6.0, our XID response carries no "HST" set, and `ANS_HST_WAIT` is never entered for it. 0.8.0 takes it with `V90M_OPT_HST_XID` (off by default): our set in the XID response, the DM switch, the blind forward start, MNP with no LR (the HST-XID spec). | `build/hst-recording-report.md` "Proposed fixes" 5; the HST-XID spec | [OURS] |
| The XID path, as recorded. The caller's XID command (56 octets before the FCS): `03 AF 82`, the parameter group `80 00 13` (HDLC options `03 03 8E 89 00`, N401 `05 02 07 A0` and `06 02 07 A0`, k `07 01 0F` and `08 01 0F`), the V.42 bis group `F0 00 0F` (`00 03 "V42"`, P0 3, P1 2048, P2 32), then the user data subfield `FF` with the USR set `FF 03 "HST"`, `C0 02 07 FC`, `F1 01 06`. The answerer's response the same with N401 `04 00` both ways. | `Recordings` REC | [REC] |
| The DM (`01 0F`: a response, F 0) about 70 ms after the response's closing flag; the caller's V.22bis carrier off 113 ms after the DM's end (the answerer's ~90 ms after it). | `Recordings` REC | [REC] |
| Silence: 935 ms on the answerer's side, from its carrier off to its first AB; 969 ms on the caller's, from its carrier off to its back channel. The answerer's AB comes first; the caller's back channel follows 75 ms later at the tap. | `Recordings` REC | [REC] |
| MNP with no LR: the caller's first frame is LA `05 00 08` (N(R) 0, N(k) 8), after some 110-120 ms of scrambled ones and 190 ms of flags; idle, it repeats its last LA every ~1.85 s. | `Recordings` REC | [REC] |
| Opening rate of the forward channel, before MNP agrees on rates: 9600 (`HST_OPEN_CODE` 4). Reason: the manual says the modems "shift up and train at 9600". | PS §1.4; spec "Forward training" | [OURS] |
| BinModem's opening rate is 7200; used by us only under `-DHST_PROFILE_BM`. | BF §1 | [BM] |

## Back channel

Differential 8-PSK, 3 bits a symbol. The table is from one place in the
firmware's DSP (BF §3).

| variant | NCO increment | polyphase step | tick rate | symbol rate | carrier | bit rate | source | tag |
|---|---|---|---|---|---|---|---|---|
| fast | 0x6AAA | 6 of 72 taps | 300/s | 150 baud | 375 Hz | 450 bit/s | BF §3; REC (375.000 Hz, 150.0 baud) | [FW -> REC] |
| slow | 0x638E | 4 of 72 taps | 200/s | 100 baud | 350 Hz | 300 bit/s | BF §3 | [FW] |

- Phase step for each tribit, in eighths of a turn. The firmware keeps the
  eight steps packed in the 32-bit constant 0x43705261, one nibble each,
  lowest nibble first (BF §3). Every recorded back-channel frame passes its
  CRC with this table. [FW -> REC]

  | tribit t | 0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 |
  |---|---|---|---|---|---|---|---|---|
  | step | 1 | 6 | 2 | 5 | 0 | 7 | 3 | 4 |

- New phase = (phase + step) mod 8; the signal points sit at 22.5 degrees +
  45 degrees x k, k = 0..7 (BF §3). [FW]
- The DSP's tick rate is twice the symbol rate: alternate ticks are zeros, so
  a symbol takes two ticks (BF §3). [FW]
- Bits are sent least significant bit first everywhere on the Courier (BF §0,
  §3); the recorded back channel's HDLC frames decode LSB first. [FW -> REC]
- Within a tribit the first bit sent is the tribit's least significant bit:
  inferred from "LSB first" (BF §3), and the order that decodes the
  recording. [BM -> REC]
- Scrambler 1 + x^-14 + x^-17, self-synchronising: output = input XOR
  out[n-14] XOR out[n-17]; the descrambler uses the received history (BF §3);
  the recording descrambles with it. [FW -> REC]
- The shaping filter has 72 taps and its start-up lasts 17 ticks; coefficients and
  contents are unknown (BF §3). [FW]
- Carriers by role: originate-mode transmitter 375 Hz (450 bit/s) or 350 Hz
  (300 bit/s), answer-mode transmitter 1800 Hz; the receiver table is the
  mirror (PS §1.2). [PUB]
- The carriers are tied to the role, so after a reversal they presumably swap
  with the direction of the fast channel; the manual does not say so (PS §1.2,
  flagged there as inference). [OURS]
- The NCO increments are the carrier in units of 7200/2^19 Hz: 375 gives
  27306 = 0x6AAA, 350 gives 25486 = 0x638E (arithmetic on BF §3's table).
  [OURS]
- Manual analogue facts: back-channel band-pass zeros at 550 and 750 Hz, a
  forward-channel notch under the back channel, AGC time constant 1.5 s on
  the back channel and 15 ms on the forward one (PS §1.2; P2 "Analog
  Architecture"). [PUB]
- Back-channel band: the 450 variant about 274 to 476 Hz, the 300 variant 350
  +- 68 Hz; the forward channel's lower edge is 600 Hz at -3 dB and 400 Hz at
  -36 dB (BF §3, "Spectral coexistence"). [FW]
- BinModem starts the transmitter's phase at 0 and its scrambler at zero at
  each start (BF §3). [BM]
- BinModem's end holding the forward channel listens for both speeds at once
  (two receivers, two HDLC decoders), so a speed change needs no coordination
  (BF §3). [BM]
- BinModem chooses a 300 bit/s call if either end sets its 300 flag (0x08) in 0xC0; the
  change waits until the confirming LA has been sent, then 250 ms (BF §3).
  [BM]
- BinModem's pulse is a 35 % RRC over +-4 symbols and its preamble 60 symbols
  of scrambled ones, 0.4 s at 450 and 0.6 s at 300 (BF §3). [BM]
- Our transmit pulse: root-raised-cosine, beta = 0.35, 274 to 476 Hz at 450
  and 283 to 417 Hz at 300; at 8000 Hz a symbol is 53 1/3 or 80 samples
  (spec "Back channel"). [OURS]
- Our preamble: 300 ms of scrambled ones, phase and scrambler starting at
  zero; our receivers never rely on it (spec "Back channel"). [OURS]
- The recorded caller's back channel: about 110 to 120 ms of scrambled ones
  (at least 34 descrambled ones after the descrambler's 17 bits), then
  scrambled HDLC flags, at -12.1 dBm0 at the tap; its spectrum -2 to -5 dB
  over 300 to 450 Hz, -13.7 dB at 475 Hz, -35 dB at 500 Hz, the best matched
  filter an RRC of beta 0.2 to 0.35 (ours, 0.35, consistent). `sim/hstcall`'s
  `bpre_syms` 17 sends that preamble. [REC]
- Our receivers before the carrier is detected (0.7.3): `GAIN0` at -8 dBm0
  (0.7.2: -20, which clipped the recorded -12 dBm0 caller), and the baseband
  the matched filter holds from before the carrier taken to the new gain when
  the carrier comes (0.7.2 left it at the old one). On the recording the
  lone 450 receiver's first confirmed lock came 1.20 s after the back
  channel's start at any level over about -23.5 dBm0, 0.35 s under; now
  0.39 s at every level. Started afresh at 262 points through the call, the
  detector fires within W from 49 % of them at the recorded level (0.7.2:
  37 %). What still holds it back there is the recording's error, 6 to 8
  degrees RMS through our receiver against the 7 degrees `HST_BRX_RMS`
  allows a lock (Opus-coded audio; the report's own demodulator measured
  3.5 degrees). A synthetic Courier at -6 to -12 dBm0 (`test_hst_det`
  `courier`) fires within W from 97 % of its start phases, and within W less
  100 ms from 93 % (0.7.2: 78 %). [OURS]

## Forward channel

- Symbol rate 2400 baud, carrier 1800 Hz (BF §2); the recorded answerer's
  forward channel too, its symbol clock locked to the network's 8 kHz.
  [FW -> REC]
- A secondary source agrees (2400 baud forward at 1800 Hz, 350 Hz and 300
  baud back); unverified, from a snippet of a Cloudflare-blocked page (PS
  §1.2). [PUB]
- HST.bis (a later, different modem) has a 16-point eye at 3200 baud for 9600
  bit/s; not used (PS §1.3; P3). [PUB]
- Rate code n = 2..7 carries n bits a symbol, rate 2400 x n (BF §2). [FW]

  | code | rate | coding |
  |---|---|---|
  | 2 | 4800 | uncoded, V.32's 4800 (4 points) |
  | 3 | 7200 | trellis coded as V.32bis |
  | 4 | 9600 | trellis coded as V.32bis |
  | 5 | 12000 | trellis coded as V.32bis |
  | 6 | 14400 | trellis coded as V.32bis |
  | 7 | 16800 | trellis coded, HST's own 256 points (`16800` below) |

- Mapper: the V.32bis signal sets, 8-state trellis encoder and differential
  encoding, looked up by the same tables and indices as the firmware's V.32
  transmitter uses (BF §2). [FW]
- Trellis coding at 7200 and above, none at 4800 ("TCM" listed for 7200 and
  above; 4800 "QAM" alone) (PS §1.1; P2 "Receiver 103 routines"). [PUB]
- Scrambler 1 + x^-18 + x^-23 (V.32's calling-modem polynomial, "GPC"), the
  same polynomial whichever end sends, since the forward channel carries one
  transmitter at a time (BF §2); the recorded TRN descrambles to ones with
  it, and with no other of 48 combinations of mapping, bit order and
  polynomial. [FW -> REC]
- Bit order: least significant bit first (BF §2). [FW]
- Pulse: flat out to 1100 Hz from the carrier, -3 dB at 1200 Hz from the
  carrier, -36 dB at 1400 Hz from the carrier (BF §2). The recording: flat
  to +-1100 Hz, -4.0 / -4.3 dB at 600 / 3000 Hz, -22.8 / -21.3 dB at +-1300,
  -34 / -26.5 dB at 400 / 3200 Hz: our beta 1/12 is a little narrower.
  [FW -> REC]
- So the forward channel fills about 600 to 3000 Hz and leaves the band below
  about 450 Hz free for the back channel; the two channels are kept apart by
  frequency alone, with no echo canceller (BF §2, §0). [FW]
- Classic HST has no echo cancellation: "an echo cancellation mechanism is not
  necessary" (PS §1.3; P3 background). [PUB]
- The DSP sample rate is 7200 Hz (BF §0). [FW]
- Our pulse: root-raised-cosine with beta = 1/12. Flat to (1 - beta) x 1200 =
  1100 Hz, -3 dB at 1200 Hz, nominally zero beyond 1300 Hz; the channel spans
  500 to 3100 Hz. `gen_hst_tabs.py` makes the table 30 symbols long
  (Kaiser window, beta 1.75), for -40 dB at 400 Hz and below with the -3 dB
  points within 0.2 dB (at 24 symbols the window pulls them to about -3.5
  dB); a unit test checks the three firmware points (SPEC D11; spec
  "Forward channel: transmitter"; hst 14 in PROGRESS.md). [OURS]
- `v32tx` gets a pulse-table pointer and length defaulting to V.32's own 25 %
  table, so V.32's output stays byte-identical (spec "`v32tx` change"). [OURS]
- Guard filters: a high-pass before the forward receiver (stop below 480 Hz,
  pass above 560 Hz, at least 50 dB against the back band) and the back
  receiver's band-pass at least 50 dB down at 600 Hz and above (spec "No echo
  canceller"). [OURS]
- BinModem uses V.17's 25 % RRC pulse and a 10th-order Butterworth high-pass
  at 560 Hz on its forward transmitter output and in front of its forward
  receiver (BF §2). [BM]
- `16800`: a square of 16 by 16 points, one signal space unit apart, at
  +-0.5 to +-7.5 on both axes: mean power 42.5 (14400's is 41). Five uncoded
  bits and the three of the trellis, with the encoder and the differential
  encoding of the lower rates. It is not V.32terbo's set: another geometry,
  other labels and no radial stretch. The labels Y0 Y1 Y2 Q3 .. Q7, in hex,
  Y0 the most significant bit; y from 7.5 down, x from -7.5 up:

        23 81 73 F3 2B 8D 6F EF 2E 9D 7F FF 27 91 63 E3
        A3 01 C5 45 AB 0D CC 4C AE 1D C9 49 A7 11 C1 41
        71 F1 3B 99 77 F7 2A 9C 7E FE 26 95 7B FB 25 93
        C7 47 BB 19 C4 44 AA 1C C8 48 A6 15 D9 59 A5 13
        3F 89 75 F5 3A 98 76 F6 22 94 7A FA 24 97 6B EB
        BF 09 C6 46 BA 18 C0 40 A2 14 D8 58 A4 17 CD 4D
        7D FD 3E 88 74 F4 32 90 72 F2 20 96 6A EA 2C 8F
        CE 4E BE 08 C2 42 B2 10 D0 50 A0 16 DC 5C AC 0F
        2F 8C 7C FC 36 80 70 F0 30 92 62 E2 28 9E 6E EE
        AF 0C CA 4A B6 00 D2 52 B0 12 D4 54 A8 1E DD 5D
        6D ED 37 84 78 F8 34 82 60 E0 38 9A 66 E6 29 9F
        CB 4B B7 04 DA 5A B4 02 D6 56 B8 1A D5 55 A9 1F
        33 85 79 F9 35 86 68 E8 3C 8A 64 E4 39 9B 67 E7
        B3 05 DB 5B B5 06 DE 5E BC 0A D7 57 B9 1B D1 51
        61 E1 31 87 69 E9 3D 8E 6C EC 2D 8B 65 E5 21 83
        C3 43 B1 07 DF 5F BD 0E CF 4F AD 0B D3 53 A1 03

  How it was read: the receiver of the I-Modem's firmware has, for each rate,
  a table that takes a cell of the plane to the uncoded bits of the point in
  it. Those of 7200 to 14400, read as points and labels, are V.32bis's sets
  label for label; the same reading of 16800's gives this square, with 256
  different labels and a quarter turn that changes Y0 Y1 Y2 only. The
  transmitter's own table is not in the firmware image, and no recording
  shows the set: the public one, through Opus (some 14 dB SNR on the forward
  channel), cannot tell 12000, 14400 and 16800 apart. [IM]
- Rates we offer: forward 4800 to 14400, and 16800 with
  v90m_set_hst_16800; back 450 and 300. The recorded Couriers offered all
  six (rates 0xFC), and the caller asked for 16800 (0x37). It waits for a call
  that shows the points right: a simulated far end with some labels exchanged
  was asked down to 14400, up again 11 s later, and then ended the call. [OURS]
- Our receiver, built on `qamrx` (2400 baud, carrier 3/4): guard high-pass
  and carrier detect in 600 to 3000 Hz; AB detection on both band-edge tones
  (600 and 3000 Hz) for 40 ms, or (0.7.3) for 16 ms and then ended, as a
  Courier's 72-symbol AB does (section `Training`); decision-directed training on the 4 points A
  to D; data once more than 3 of 8 points fall off the 4-point grid; stored
  equaliser per direction (SPEC D10, D12; spec "Forward channel: receiver").
  [OURS]

## Training

- The I-Modem's training, the same in every case (the opening, a retrain, a
  reversal, 0x2R): AB 72 symbols from A; TRN, scrambled ones by Table 4, 200
  symbols at 4800 to 9600 bit/s and 3096 at 12000 to 16800; scrambled ones at
  the data rate, 16 symbols up to 9600 and 24 above; data. The scrambler
  starts TRN from a fixed state (GPC, 0x04677C with the newest bit in bit 0).
  A training that begins while the forward transmitter is already sending has
  75 ms (180 symbols) of silence before AB. [IM]
- This agrees with the recordings below. TRN's first 12 symbols from that
  state are C D C D C D C D A C C B, so the recorded "CD 8" and "A C C B" are
  TRN's beginning and the recorded 189 symbols its remaining 188; 23 bits
  fill the scrambler, so TRN also reads as one that carries on from them. The
  V.Everything's trainings: some 0.1 s at 9600, 1.3 s at 12000 (`Rate
  changes`). The [FW] 180, 72, 200 or 3096 are the silence, AB and TRN.
  [IM, REC]
- Ours, every training of a call (`hst_ftx_train_courier`): AB 72, TRN 200 or
  3096 by the rate from that state, then the `HST_ONES_N` ones the pump
  already sent, 48 symbols, which cover the 16 or 24; then data. Without the
  75 ms of silence. The 0.7 training (180 + 72 + 3096 or 200, below) is sent
  by tests only. [OURS]

- The Courier's forward start-up is 180 symbols, then 72, then either 200
  or 3096 (written 180 + 72 + 200 or 3096). What the segments hold and which length goes when: above. (BF §2; BF "Open
  questions" 1) [FW]
- There is no in-band rate signal: the rates are agreed in the LR's 0xC0
  before the forward retrain, unlike V.32's R sequences (BF §2). [BM]
- In the firmware, a change of rate alters the bits sent per symbol with no
  new training (BF §2, §6). [FW]
- HST.bis (later, different) trains with `wink 64 Tf`, `AB 72 Tf`, `CD 8 Tf`,
  `TRN1 N1 Tf` (N1 = 1600 symbols, for a 16-point eye at 3200 baud), and has
  quick and full retrains and "quick turnaround" with stored echo canceller
  and equaliser (PS §1.3; P3 "Modem Training"). [PUB]
- The recorded answerer's first training (the only one in the recording):
  AB 72 symbols (30 ms), CD 8, then 4 symbols A C C B, then TRN, about 189
  symbols (193 from the end of CD), then data: about 113 ms in all. HST.bis's
  AB 72 and CD 8 (P3) with a short TRN. The 4 symbols descramble to `01 10 01
  01`: TRN's beginning (above). [REC]
- Its TRN: scrambled ones under GPC, the dibits mapped by V.32's Table 4 (00
  A, 01 B, 11 C, 10 D, the first bit the left digit) on all four points from
  its first symbol; the scrambler is not reset at TRN but carries on from the
  line bits of AB and CD (the descrambled bits are ones from symbol 111 with
  CD's dibits as the history). [REC]
- Our receiver (0.7.3) acquires on that training: a 72-symbol AB starts it
  (`HST_FRX_AB_MIN_MS` 16), and it needs nothing of the TRN's length or its
  scrambler's start (`test_hstcall` `fwd_to_ours`, codes 4 to 6;
  `test_answer_hst` `courier`). `sim/hstcall`'s `courier_train` sends it
  (`hc_ftx_courier`). [OURS]
- The training 0.7 sent, V.32's segment generators with the firmware's
  lengths (spec "Forward training"), now in tests only (`hst_ftx_train`):
  [OURS]

  | segment | symbols | contents |
  |---|---|---|
  | S1 | 180 | AB alternation (V.32's S) |
  | S2 | 72 | CD alternation (V.32's S-bar) |
  | S3 | 3096 (long) or 200 (short) | TRN: scrambled ones as V.32 TRN dibits on the 4 points |
  | then | | data at the rate in force (HDLC flags from the endpoint) |

- Totals: long 3348 symbols (1.395 s), short 452 symbols (188.3 ms), at 2400
  baud (180 + 72 + 3096; 180 + 72 + 200). [OURS]
- 0.7 sent the long one for the first training of each direction (the far receiver has nothing
  stored), the short one for later ones in the same direction (the post-agreement
  retrain, 0x2R, recovery, a reversal back). [OURS]
- V.17's long train is 3344 symbols, a hint that the long form is equaliser
  training, not proof (spec "Forward training"). [OURS]
- Constants, each commented provisional (Task 20 / R1): `HST_S1_SYMS` 180,
  `HST_S2_SYMS` 72, `HST_S3_LONG` 3096, `HST_S3_SHORT` 200, `HST_OPEN_CODE` 4
  (plan Task 15). [OURS]
- S3 maps its dibits by V.32's Table 4 from its first symbol, on all 4
  points: our receiver, once it has found AB, trains decision-directed on
  the 4 points A to D (spec "Forward channel: receiver"). V.32's own TRN
  begins with 256 symbols on A and C alone, for V.32's receiver. The scrambler (v32tx's, `answer` 0: GPC) starts
  from zero at each training and runs on into the data (hst 15 in
  PROGRESS.md). The mapping is as recorded; the reset is not (the recorded
  scrambler carries on from AB and CD, above). [OURS]
- BinModem sends V.17's long train (section `V.17 long train`) and V.17's
  turn-off (32 symbols of ones, 48 quiet): stand-ins, not HST (BF §2). [BM]
- The `-DHST_PROFILE_BM` test build: opening code 3 (7200), every training
  (long or short) V.17's long train, rate requests 0x3R with a retrain
  (hst 15 and its review fixes in PROGRESS.md). Release builds and golden
  files never use it (SPEC D16). [OURS]

## V.17 long train

From ITU-T V.17 (02/91), Table 3/V.17 and clause 5.1. These drive the
`-DHST_PROFILE_BM` training (Task 15).

| value | source | tag |
|---|---|---|
| The scrambler is 1 + x^-18 + x^-23 (the same as the HST forward channel's); the scrambled data divide by the polynomial at the transmitter. | V.17 §4 | [PUB] |
| Long train = four segments: 256 symbols of ABAB alternations, 2976 of equaliser conditioning, 64 of bridge, 48 of scrambled ONEs; 3344 symbols in all, about 1393 ms. | V.17 Table 3, §5.1 | [PUB] |
| Segment 1: alternations between states A and B, 256 symbols (A, B, A, B ...). | V.17 §5.1.1 | [PUB] |
| Segment 2: the states A, B, C, D sent from a pseudo-random 4800 bit/s pattern of the 1 + x^-18 + x^-23 scrambler with binary ONE at its input; differential encoding off; scrambled dibits encode as 00 = C, 01 = D, 11 = A, 10 = B. | V.17 §5.1.2, Table 4 | [PUB] |
| Segment 2's initial scrambler state is the one that outputs, with ONE at the input, the first 16 dibits `00 01 00 01 00 01 00 01 00 01 00 01 10 01 10 01` (C D C D C D C D C D C D B D B D), the first bit of a dibit first in time. | V.17 §5.1.2, Table 4 | [PUB] |
| That state, as the 23 bits sent before the first output (oldest first), is `01011101100110111010101`, which is 0x2ECDD5 with the most recent bit as the least significant bit. We found it by running out(n) = 1 + out(n-18) + out(n-23) backwards from the table's first 23 output bits; the table's other 9 output bits pass as a check. | derived from V.17 Table 4 | [PUB] |
| Segment 3 (bridge, long train only): a 16-bit sequence sent 8 times (128 bits, 64 symbols at 4800 bit/s), B0 the first bit into the scrambler; B7, B11 and B15 are 1 and the rest 0 (`0000 0001 0001 0001`). Bits 4-6, 8-10, 12-14 are for further study; a receiver ignores them. | V.17 §5.1.3, Table 5 | [PUB] |
| Segment 3 is scrambled and its dibits differentially encoded: 00 = +90 degrees, 01 = 0, 10 = 180, 11 = -90 (Table 6), starting from the last symbol of segment 2; the scrambler carries on from the state segment 2 left. | V.17 §5.1.3, Table 6; §5.1.4 | [PUB] |
| Segment 4: scrambled binary ONEs at the channel rate for 48 symbols; for the long train the differential encoder starts from the first symbol of segment 3; the convolutional encoder starts at state zero; the scrambler continues from the last symbol of the previous segment. | V.17 §5.1.4 | [PUB] |
| The points segments 1 to 3 use are the synchronising elements A, B, C, D of Figures 2 to 5/V.17, the same four at every rate: A = (-6, -2), B = (2, -6), C = (6, 2), D = (-2, 6), each the previous one turned +90 degrees. Read from the drawn markers on Figure 3 (12000 bit/s). | V.17 Figs 2-5 | [PUB] |
| Turn-off: 32 symbols of scrambled ONEs, then 48 symbols of no energy (80 symbols, 33 ms). | V.17 §5.2, Table 7 | [PUB] |
| Talker echo protection (optional, not used): unmodulated carrier 185 to 200 ms, then silence 20 to 25 ms. | V.17 §5.3 | [PUB] |
| BinModem sends these four segments: 3344 symbols, 1.39 s. | BF §2 | [BM] |

The resync row of Table 3 is damaged in the PDF's text layer (it prints 2938
and 3342 where 38 and 342 fit the 142 ms printed beside them); Task 15 uses
the long train only.

## MNP framing

- Annex A has two framings, chosen by the LR's framing mode parameter: mode 2,
  start-stop octet-oriented, used for the establishment phase, and mode 3,
  bit-oriented HDLC. An entity that supports mode 3 supports mode 2; the
  responder answers with the lesser mode (A.3, A.4, A.6.4.1.5; PS §3.1).
  [PUB]
- Mode 2: each octet carries a start and a stop bit (10 bits an octet). A
  frame is SYN DLE STX (`16 10 02`), the body (header and information), DLE
  ETX (`10 03`), then the 16-bit FCS (A.3, Figure A.1). [PUB]
- Mode 2 transparency: a DLE in the body is followed by a second DLE (the
  receiver discards the second); the DLEs of the start and end flags are not
  doubled (A.3.4). [PUB]
- Mode 2 FCS: generated by x^16 + x^15 + x^2 + 1; the body and the ETX octet
  are in the calculation, the start flag and the doubling DLEs are not
  (A.3.6). [PUB]
- Mode 2 FCS initial value and octet order are in no public text. We take
  CRC-16/ARC: initial 0, reflected, low octet first; check value 0xBB3D for
  "123456789". All four variants sit behind one constant (`MNP_FCS2`); R3
  settles it. [OURS]
- Mode 3: flag 0x7E, zero insertion after five ones, FCS-16 of V.42 8.1.1.6.1,
  flag, bits LSB first (A.4, A.4.1, A.4.4). [PUB]
- CRC-16/X.25 (CCITT, reflected): preset 0xFFFF, the ones' complement is sent,
  low octet first; "123456789" gives 0x906E, which goes out as `6E 90`; the
  good-frame residue (the register after a frame and its FCS) is 0xF0B8. The
  firmware routine is at 8FBB:1874 (BF §5); we checked the check value and
  the residue by computation. [FW]
- Idle: flags in mode 3, mark in mode 2, mark before the protocol is known
  (V.42 7.2.1.3, as today) (spec "Framings"). [PUB]
- HST runs MNP class 3, the synchronous class; MNP's own start-stop framing
  is not used on HST (BF §5). [FW]
- BinModem sends its LR in HDLC only (BF §5). [BM]
- An answerer leaves detection "on receipt of continuous flags, or of an LAPM
  or alternative procedure protocol frame" (V.42 7.2.1.3; spec "Detection of
  an MNP caller"). [PUB]
- The ODP is DC1 with even parity (0x88), one or two 0xFF, DC1 with odd parity
  (0x89), then as many 0xFF; the ADP is `E $FF [$FF] C $FF [$FF]` or `E $FF
  [$FF] NUL $FF [$FF]` sent at least ten times; then LR, LR, LA within T401
  (PS §4.2). [PUB]
- Our detection, with `mnp.enable` 1: an ODP leads to LAPM as today; a
  CRC-valid LR leads to MNP, in mode 2 (SYN DLE STX in the start-stop stream)
  or mode 3 (an HDLC frame whose header is `LI 01 02 ...` with LI the header
  length; an LAPM frame cannot pass, its third octet is never the constant 2);
  we reply in the framing the LR came in (spec "Detection of an MNP caller").
  [OURS]
- Off HST, nothing within T400 = 750 ms leads to start-stop, as today; R3 may
  change it. [OURS]

## MNP frames

- Types (Table A.1): LR 1, LD 2, LT 4, LA 5, LN 6, LNA 7; type 3 unused
  (A.6.2.2; PS §3.1). [PUB]
- The header is a length indication (LI: the number of header octets after it;
  255 means a 16-bit extended length follows), the type, fixed parameters,
  then variable parameters, each `type (1..254), length (1), value` (A.6.2).
  [PUB]
- The same type numbers on the Courier (BF §5). [FW]

Standard layouts, the whole header shown with its LI (A.6.4 to A.6.7; PS §3.1)
[PUB]:

| frame | layout | clause |
|---|---|---|
| LT | `04 04 01 01 N(S)` + information, 1..N401 octets, never empty | A.6.6.1, Table A.6a |
| LA | `07 05 01 01 N(R) 02 01 N(k)` | A.6.4.2, Table A.3a |
| LN | `07 06 01 01 N(SA) 02 01 type` | A.6.7.1, Table A.7 |
| LNA | `04 07 01 01 N(RA)` | A.6.7.2, Table A.8 |
| LD | `04 02 01 01 reason`, or LI 7 with `02 01 user-code` | A.6.5.1, Table A.4 |

- Annex A optimised layouts (LR parameter 8 bit 2, "fixed field LT and LA
  frames"): LT `02 04 N(S)` + information, LA `03 05 N(R) N(k)`; the LI is
  kept; LN, LNA and LD are unchanged (A.6.4.1.8, Tables A.3b and A.6b). [PUB]

Streamlined (HST) layouts: the LI is dropped from every frame, the first octet
is the type. From the firmware's receive path 8FBB:1892 and frame builders at
0x862B8, 0x861E1, 0x85F8C, 0x91DC2 (BF §5). [FW]

| frame | streamlined layout |
|---|---|
| LT | `04 N(S) data...` |
| LA | `05 N(R) N(k)` |
| LN | `06 N(SA) code` |
| LNA | `07 N(RA)` |
| LD | `02 reason` |

- The patent says the same: formats "streamlined to eliminate redundant
  bytes ... the process applies to all frame types, and the first Length
  indicator byte found in standard MNP has been removed" (P1:446; PS §3.2
  item 1). [PUB]
- An LR is always in the standard layout, even after optimisation; a decoder
  in streamlined mode recognises an LR by its second octet 0x01 (BF §5). [FW]
- A Courier V.Everything on the bench (2026-12-04, HST through the XID,
  `test/fixtures/courier-hst-rev.raw.xz` and the whole call) sent two more
  short forms on the back channel, with good FCS: an LT of one octet,
  `N(S)<<4 | 9, octet` (`19 0D` at 16.151 s, `29 7E`, `59 7E`, `89 7E`), each
  but the last sent again 0.1 to 1.3 s later as `04 N(S) octet` with the same
  N(S) and octet; and an LT with an LA, `08 N(S) N(R) N(k) octets` (`08 08 17
  08 7E` ten times, 3.6 s apart: the N(S) and octet of its `89 7E`, N(R) our
  last LT 0x17, N(k) 8). Unacknowledged, its N(S) 8 was never sent any other
  way, so everything it sent after it was stuck. [REC]
- It also sent `03 N(R) N(k)` (`03 00 08` at 19.958 s, `03 12 08`), each with
  the N(R) and N(k) of an LA it sent 0.14 or 0.64 s around it; what it asks
  is not known. [REC]
- Ours: on HST, connected, the caller's layout streamlined (no streamlined
  type is 8 or ends in 9): a 2-octet frame whose first octet ends in 9 is an
  LT of one octet, its N(S) the one nearest V(R) with those 4 high bits; a
  frame `08` of 5 octets or more is an LA (N(R), N(k)) and then an LT (N(S),
  the rest). `03` stays an unknown frame (counted, not acted on). [OURS]
- Longer short forms (hstcall3 and hstcall4, 2026-12-09, both channels):
  `FA 7E 2F` (hstcall4-courier-calls-1, 41.397 s; sent again as `04 2F 7E
  2F` at 42.971 s) and `9B`, `BB`, `FB 2B 2B 2B` (the `+++` before a
  hang-up, 6 calls): an LT of n octets is `N(S)<<4 | (8 + n), octets`. We
  took only n 1, so it sent 2F again and 30, the LT after it. [REC]
- The I-Modem has 1 to 3 octets by that rule, `x9`, `xA`, `xB`, and two
  forms of one octet: `xC`, the LT with that number holds the last short data
  again, and `xD`, the last short data twice. Short data is that of the last
  LT, in any form, of fewer than 5 octets; what `xC` and `xD` bring does not
  replace it. Their FCS is computed over that octet and then one octet FF
  that is not sent (the patent's "phantom 0FFH"); `xE` and `xF` are ignored.
  It sends the short forms on the back channel only, each closed with a flag,
  and an LT sent again goes as `04`. [IM]
- Ours: n 1 to 3, `xC` and `xD`, in both channels, since a V.Everything sent
  the first three in both (`v42/mnp.c` `usr_short`, `v42/v42_hdlc.c`
  `short_rep`; `test_mnp_xid` `usr_short`, `test_ec_hst` `short_lts`). `xC`
  and `xD` are not in a recording yet. We send none of the short forms.
  [OURS]
- What `03` asks (bench, 2026-12-05, six calls on 183e45e, 5a751bb and
  e388491, both directions; each of our LTs lined up with its LAs): it comes
  straight after an LA with the same N(R) and N(k), and its N(R) is the
  last LT it took before one it lost (30 of 40 named the LT before a lost
  one; the rest fall where our decode of the call has gaps). It never
  repeated an LA for each LT out of sequence after the lost one, and
  acknowledged a bad frame with nothing, so without acting on the `03` we
  went back only at its next LA with that N(R) (its idle LA, ~1.9 s on)
  or at T401: 1.5 to 3 s a loss. Our LTs it lost first (not behind another
  loss): 13 to 41 a call, 12 to 23 % of our LTs, mostly 66-octet ones on
  the forward channel at 9600, each costing the rest of the window
  (go-back, nothing kept out of sequence); of our LTs sent again, 0 to 2 a call had been acknowledged
  before. Its LTs to us, on the same line: 1 sent again in 126. [REC]
- Rates on the bench, our LTs to it (a2eceec call 3, we holding forward):
  at 9600 some 40 % not taken (losses and the window behind them), at
  12000 and 14400, which it asked for itself (0x35, 0x36), some 80 %. Its
  LTs to us at 14400 on the same line: clean. [REC]
- Its start-of-call run (bench, 13 calls on 685bd63, 7f5e84c and e743171
  with ATI6; 6 of them, and 15 of 33 older captures since 12-04): right
  after its first LT (pppd chat's CR, `19 0D`, then `04 01 0D`) and our LA
  `05 01 08`, it sends on the back channel `04 B0 74`, `04 B1 0D`, ... to
  `04 00 74`, the octet `0D` at every N(S) ending in 1, `74` at the rest,
  some carrying `08 N(S) N(R) N(k)` with its LAs for our LTs (taken: they
  advance). Always N(S) 0xB0 to 0x00, 81 frames, 9.3 to 9.5 s, then `08 01
  ...` (its real LT 1 again) and an LN 0x14; its data starts at N(S) 2
  after the reversal, PPP some 10 s late. Each is out of sequence to us
  (V(R) 2): LA `05 01 08` to each within 0.06 s, on the forward channel it
  was taking our LTs from; it went on regardless. ATI6 counts all 81 as
  sent again: its "Blocks resent" less the 81 is 1 to 66 in those calls,
  12 to 47 in the rest (e743171: 105 - 81 = 24, against 27 in the call
  without it). What starts it (our splash text, the timing up to it and
  the level all seen both ways) is not known. [REC]
- Our LAs on the back channel while it holds forward (e743171 call 2):
  one per 0.107 s, N(k) 8 always, none held for a reversal; an LA due
  while our own LT is on the back channel waits for its end (a 66-octet
  LT 1.2 s at 450), and its window of 8 (0.46 s at 12000) stands for the
  rest, some 1.1 s each time, with nothing sent again after. [REC]
- Its 0x24 (a2eceec calls 3 and 4, 3 of 3): our LNA, 20 ms of ones, our
  training at 9600; it asked again with the same N(SA) (it never had the
  LNA) and took none of our LTs after. Ours from then: HST_REV_DRAIN_MS
  100 ms, as the reversal's hold (`test_answer_hst` `rc_lna_hold`). [REC,
  OURS]
- Our 0x2R/0x3R, it holding forward (every call since 5a751bb where it
  held forward; 072280f calls 1, 2, 3, 5, 6): no LNA ever. Our 0x35 went
  twice, then our 0x25 (the supersede); it retrained at R for it, and
  again at each repeat of that LN, every T401 (some 11 s), to the call's
  end (call 6: its trainings at 101.69, 113.15, 136.16, 159.10 s, each
  some 50 ms before we decoded our repeat). [REC]
- Ours from then: the holder's training for our 0x2R/0x3R, the change
  done, acknowledges it (`v42/mnp.c` `mnp_hst_poll`; `test_answer_hst`
  `retrain_no_lna`). [OURS]
- Ours from then: `03 N(R) N(k)` is an LA and the go-back it asks, at once
  (`v42/mnp.c` `usr_short`, counted in `rx_rej`; `test_ec_hst` `rej_03`,
  sim/mnppeer `rej_03`). [OURS]
- BinModem's standard layouts of LA, LN, LNA and LD follow MNP's published
  parameter form, not the Courier (BF §5). [BM]
- We send streamlined layouts when HST is agreed and both LRs carry a non-zero
  parameter 8; otherwise standard, or Annex A's optimised ones if parameter 8
  says so. The rule is BinModem's (BF §5) and we follow it to talk to it.
  [OURS]
- We receive every layout: standard when octet 0 is a consistent LI and octet
  1 a known type; streamlined when octet 0 is a known type and the length
  fits; when both fit the agreed layout wins and the expected N(S) breaks a
  tie. Reason: the Courier's LR template has no parameter 8, yet the patent
  streamlines all frames, so which one a Courier sends is unknown (spec "HST
  profile"). [OURS]
- Before the caller's layout is known (no parameter 8 from both), it is
  learned from its first frame that settles it, an in-sequence LT
  included; a frame read two ways as two types, neither an LT in
  sequence, is not acted on (spec "HST profile", review of Task 8). [OURS]
- Frame lengths for T401 (Lf the frame overhead, Llt the LT header, Lla the LA
  header): octet-oriented Lf 7, bit-oriented Lf 4; non-optimised Llt 5 and Lla
  8; optimised Llt 3 and Lla 4 (A.7.5.1). [PUB]
- Streamlined: Llt 2 (type and N(S)) and Lla 3 (type, N(R), N(k)). Annex A
  has no streamlined case; these are the layouts above counted (plan Task 1
  Step 3). [OURS]
- LD reasons (Table A.5): 1 "LR expected but not received", 2 "LR constant
  parameter 1 contains an unexpected value", 3 "LR received with incompatible
  or unknown parameter value", 4 to 254 reserved, 255 user-initiated
  (A.6.5.1.3; PS §3.1). [PUB]
- Who may send code 3: the Note under Table A.5 says "Code 3 is only used
  during the protocol establishment phase by the establishment initiator";
  codes 1, 2 and 3 are the establishment failures (A.5, Table A.5 and its
  Note, in A.6.5.1.3). A responder that cannot take an LR's parameters does
  not send 3. [PUB]
- The Courier's S17 (disconnect reason) list: 1 "Received data different than
  requested", 2 "Incompatible MNP protocol", 3 "Connection request parameters
  unknown", 4 "Remote modem retry timeout", 5 "Inactivity timeout", 6
  "Destination user not found", 254 "Peer protocol error", 255 "User
  initiated disconnect" (PS §2.1, [S6]). [PUB]
- We send reason 4 when retries run out ("remote modem retry timeout"; spec
  "Status, end reasons"). [OURS]
- USR frame types of the patent (we receive them as `03`, `08` and `x9` to `xD`,
  above, and send none): NAK (a double ACK: the last good LT,
  later ones out of sequence), LTA (a data frame and an acknowledgement
  combined), and on the back channel only LT1, LT2, LT3 (fixed frames of 1, 2
  or 3 data octets; the low 4 bits of the sequence number in the upper nibble
  of the frame-id octet), LTR and LTDR ("repeat" and "double repeat" the last
  data frame, only if it was under 5 octets, with "a phantom 0FFH shifted
  into the CRC"). A receiver checks the first octet for one of these and
  checks the CRC without waiting for the closing flag; a retransmission of
  one "is reformatted into a standard LT frame". Frame ids and layouts (FIG.
  5 of the patent, an image) are not public (P1:446-460; PS §3.2). [PUB]
- A CRC-valid frame with an unknown first octet is counted (`rx_unknown`,
  `rx_unknown_id`, the first octet only) and dropped, unacknowledged (spec
  "HST profile"). [OURS]
- BinModem leaves out four things: USR's acknowledgement-variant frame, a
  data frame that also acknowledges, the short data frames, and MNP 5 (BF §5).
  [BM]
- Back-channel data frames are at most 64 octets (P1:416). [PUB]

## LR and 0xC0

On the XID path (`Call start`, [REC]) the 0xC0 parameter travels in the
LAPM XID's user data subfield, not in an LR: inside a manufacturer-ID set
(V.42 Table 11c) opened by PI 0xFF with PV "HST", which holds `C0 02 07
FC` (flags 0x07: HST, rate changes during the call, 450 bit/s back; rates
0xFC, 4800 to 16800) and `F1 01 06` (PI 0xF1, meaning unknown). Both XIDs
carry the set. Our answer (0.8.0, the HST-XID spec's decisions 1 to 4,
[OURS]): flags theirs & 0x07 (bits 1 and 2 only if theirs has them), rates theirs & ours
(0x7C), 0xF1 echoed, and no compression set in that response.

The Courier's link request template, byte for byte, from firmware address
0x856E7 (BF §5). [FW]

```
14  01  02  01 06 01 00 00 00 00 FF  02 01 03  03 01 08  04 02 40 00
LI  LR  c1  p1: len 6 "1,0,0,0,0,255"  p2: 3  p3: k = 8  p4: N401 = 0x0040 = 64
```

- LI 0x14 = 20 is the frame length (21 octets) minus 1; the octet after the
  type (0x02) is Annex A's constant parameter 1, which must be 2 or
  negotiation fails with LD reason 2 (A.6.4.1.3, A.7.1.5.1; BF §5). [FW]
- Constant parameter 2 is `01 06 01 00 00 00 00 FF` ("1,6,1,0,0,0,0,255"); any
  received value is accepted and the constant is always produced (A.6.4.1.4,
  A.7.1.5.2). [PUB]
- Parameter 2, the framing mode, is 3 in the template (BF §5). [FW]
- Parameter 3, k, is 8 in the template (BF §5). [FW]
- Annex A: "Applications should support k = 8" and N401 = 64; k never exceeds
  255 (A.7.5.6, A.7.5.7). [PUB]
- Parameter 4, N401, is two octets, little-endian in the template (`40 00` =
  64); Annex A gives no order (BF §5). [FW]
- The template has no parameter 8. BinModem appends parameter 8 = 3 when it
  wants optimised headers, and the USR parameter 0xC0 (BF §5). [BM]
- Parameter 8 (A.6.4.1.8) is a bit map: bit 1 = 1 means a maximum information
  field of 256 octets; bit 2 = 1 means fixed field LT and LA frames; bits 3 to
  8 reserved, zero on transmission, ignored on receipt. [PUB]
- Negotiation: framing mode the lower, k the lower, N401 the smaller, unknown
  parameters ignored and left out of the reply (A.7.1.5). [PUB]
- We offer k = 8; N401 = 64 (256 only if the host sets `n401` 256 and `opt`
  bit 1); parameter 8 = bit 2 only; framing mode 3 (SPEC D23; spec
  "Establishment"). [OURS]
- The USR parameter is `C0 02 flags rates`. The firmware routine that
  assembles it is at 0x85A82 and the one that reads it at 0x85422 (BF §5).
  [FW]
- flags: bit 0 (0x01) is HST. Bit 1 (0x02): rate changes during the call are
  allowed (off with S15 bit value 2 or a fixed rate). Bit 2 (0x04): the back
  channel at 450 bit/s; clear means 300 (off with S15 bit value 4). The
  answering end sends bits 1 and 2 only if the caller's flags have them, and
  both ends then hold to the answer. Bit 3 (0x08) is neither sent nor read.
  An LR's 0xC0 and the XID's mean the same. [IM]
- BinModem's author reports bit 3 (0x08) as the 300 bit/s back channel and
  the other bits as unknown (BF §5) [FW]; the reading above replaces it. A
  caller with 0x01 alone, as BinModem sends, so gets 300. We do not act on
  bit 1 beyond answering it.
- On the recorded path the parameter travels in a V.42 XID, not an LR: in
  the user data subfield (GI 0xFF, no length), a USR set with PI 0xFF =
  "HST", then PI 0xC0, length 2, flags 0x07 and rates 0xFC (codes 2 to 7,
  4800 to 16800), and PI 0xF1 = 0x06 (unknown). Both ends sent the same set
  (the response's N401 aside). Flags 0x07: HST, rate changes during
  the call, 450 bit/s back. Rates 0xFC: both Couriers offered
  16800. [REC]
- rates: a bit mask, bit n set when rate code n (2400 x n bit/s) is acceptable,
  n = 2..7. Examples: 7200 to 14400 is 0x78; 9600 only is 0x10; all six rates
  0xFC (BF §5). [FW]
- The answering end's reply carries the intersection of the two rate masks
  (BF §5). [FW]
- Merge details: HST is agreed only if both ends set bit 0; the agreed flags
  are the AND plus the OR of bit 3, its 300 bit/s bit; the agreed rates are the AND of both masks, then AND 0xFC;
  the best rate is the highest bit set, 7 down to 2 (BF §5). [BM]
- Our merge: flags = ours AND theirs AND 0x07 [IM]; rates = ours AND theirs AND 0xFC (spec
  "HST profile"). [OURS]
- Our offer: flags 0x07; rates = the codes n = 2..7 with 2400 x n <=
  `max_down_bps` (0x7C at the default, 0xFC with
  v90m_set_hst_16800), because the mask governs our fast
  channel at connect; `max_up_bps` does not trim the mask and is enforced at
  reversal (SPEC D20). [OURS]
- No 0xC0, or an empty agreed mask: plain MNP over the HST channels, the pump
  staying at the opening rate (spec "HST profile"). [OURS]
- BinModem's HST96 (the 1986 unit as it models it) is rates 0x10 with the
  0x08 back-300 flag set on top of HST's 0x01 (flags 0x09), so an HST96 end
  meets a later HST at 9600/300; whether the 1986 unit
  shares the LR, 0xC0, framing or training is not established (BF §7). [BM]
- The Courier's setting for "disable 450 bps back channel" is S15 bit 2 (value
  4) (PS §2.1). [PUB]

## Establishment

As responder (we answer), from Annex A.7.1 (PS §3.1):

- The responder is ready to respond immediately after the physical connection
  and starts T401; on an LR it negotiates; on success it sends its LR and
  starts T401; on the confirming LA it enters the data phase (A.7.1.1,
  A.7.1.3). [PUB]
- It sends its LR again if T401 expires waiting for the LA, if a frame
  arrives with a bad FCS, or if another LR arrives; if it expires or fails a
  second time it rejects and enters the disconnect phase (A.7.1.3, A.7.1.4).
  [PUB]
- The initiator sends the LR, starts T401, negotiates on the reply LR, sends
  the confirming LA and enters the data phase; in that LA N(R) is 0 and N(k)
  is the credit from the response LR (A.7.1.2, A.6.4.2.3, A.6.4.2.4). [PUB]
- LD reason 2 when constant parameter 1 is not 2, reason 3 for parameters that
  fail negotiation, reason 1 when no LR arrives (A.6.5.1.3, A.7.1.4). [PUB]
- Our reply LR carries the lower framing mode, the minimum k and N401,
  parameter 8 (the AND) only if the caller sent it, and 0xC0 only if the
  caller sent it and the HST profile is active (spec "Establishment"). [OURS]
- The originator, on the responder's LR, counts as connected and sends an LA
  with N(R) 0 and credit = the window as its last standard-layout frame (BF
  §5, "Link establishment"). [BM]
- The responder counts as connected on that LA or on an LT arriving first (a
  lost confirmation); then it drops that LT and asks for a resend with an LA
  (BF §5). [BM]
- A repeated LR to the originator is confirmed again in the standard layout
  (BF §5). [BM]
- On the recorded path there is no LR on the HST channels: MNP starts in the
  data phase, the caller's first frame an LA with N(R) 0 and credit 8 (`05
  00 08`), 0.33 s after its back channel began. The parameters were agreed
  in the XID (section `LR and 0xC0`). Our D18 and D19 below do not meet that
  path; the 0.8.0 gap (section `Call start`). [REC]
- On an HST-linked call the endpoint hunts for an LR from the first sample,
  not from `CONNECTED`; T400 and the start-stop fallback do not apply; the
  window is our training's end plus 5 s; with no LR the endpoint ends with
  `V90M_EC_R_NO_EC` (SPEC D18, D19). [OURS]
- The post-agreement retrain starts when the caller's LA arrives, at the
  highest agreed rate with the short training, and stops data at the API
  (`retraining` 1) (SPEC D21; spec "The answering sequence" 7). [OURS]
- The firmware's connect step has the same shape: idle, set the agreed rate,
  start the forward transmitter (8FBB:1C70; BF §2). [FW]
- Establishment T401 is 2 s (Annex A allows 0.5 to 9 s; A.7.5.1). [OURS]
- Our LR unconfirmed after its one resend ends with LD reason 1, not 4:
  Table A.5 leaves the responder only code 1 (3 is the initiator's, 4 to
  254 reserved) and A.7.2.2 wants an LD once protocol messages came; the
  Courier's S17 code 4 names a retry timeout, which we send in the data
  phase (spec decision 26). [OURS]

## Data and attention

- LT: V(S) starts at 1 and counts modulo 256; N(S) = V(S) when the frame is
  designated for transmission; the information field is 1 to N401 octets
  (A.6.6.1.3, A.6.6.1). [PUB]
- LA acknowledges all LT frames up to and including N(R); an LA is sent for an
  invalid frame, an out-of-sequence frame, no credit, or T404; an LA whose
  N(R) equals the previous LA's means "send again from the first
  unacknowledged LT"; "the first reception of an LT frame with N(S) = V(R) -
  1 is ignored and does not cause transmission of an LA" (A.6.6.2, A.7; PS
  §3.1). [PUB]
- Credit N(k) is the number of maximum-length LT frames the receiver can
  accept now; zero halts the sender until an LA with a non-zero credit
  (A.6.6.2.2). [PUB]
- The receiver accepts only the next expected N(S), discards out-of-order
  frames and acknowledges the last in-order one: go-back-N (BF §5). [BM]
- LN has its own sequence N(SA) with V(SA) starting at 1; one LN outstanding;
  sent again every T401 until its LNA, each delivered once, up to N400 tries;
  types 1 destructive and expedited break, 2 non-destructive expedited, 3
  non-destructive non-expedited (A.6.7, A.7.4; PS §3.1). [PUB]
- A Courier V.Everything holding forward (32c9f41 call 2, 2026-12-08):
  our LNs `06 01 14`, `06 02 14`, `06 03 14` were granted; then `06 04 35`
  (twice) and `06 05 25`, neither acknowledged, the 0x25 carried out (its
  training); then `06 06 15` ten times, 11 to 12 s apart over 104 s:
  neither acknowledged nor acted on, while its LAs took our LTs. Its own
  LNs after a 0x24 of its go with the same N(SA) (`03 24` then `03 35`,
  `04 24` then `04 35`; a2eceec call 3), and it carried out our 0x26 each
  time we sent it with the same N(SA) (072280f). Read together: it keeps
  its V(RA) on a 0x2R/0x3R, and takes a 0x1R only at that V(RA). [REC]
- Ours, on HST holding the back channel: a new 0x2R/0x3R of the pump
  supersedes ours still waiting for its LNA. V(SA) stays where it is
  until the far end has acknowledged a 0x2R/0x3R of ours (a Courier never
  does, above); after that, Annex A's way: it moves on without the LNA
  only when the far end has it (the holder's training for it was seen, or
  it has gone twice: sent once only, it goes again at once, ahead of the
  new request). If the far end did not have it, our N(SA) is left one
  ahead of the far V(RA): the far end acknowledges every later LN, a 0x1R
  too, and acts on none, for the rest of the call. The other way round: a
  far end that steps V(RA) the Annex A way and loses every LNA it sends
  (a bad forward channel) takes our next LN for a repeat, acknowledged and
  not acted on, until one of its LNAs gets through (spec "MNP endpoint";
  Task 22b review I1; `mnp.c` `hst_attention`, `rate_lna`; `test_answer_hst`
  `retrain_no_lna_rev`). [OURS]
- An LNA to a 0x2R/0x3R of ours that comes once we are done with that LN
  (our own as holder is carried out as its LN leaves; the LNA is up to a
  second behind on the back channel) still moves V(SA) on, when it is the
  first (`ln_late`). BinModem's came so: our 0x1R then went with the same
  N(SA), was acknowledged as a repeat, and both ends held the forward
  channel until the call ended (2026-12-29; `far_above_turn`). [OURS]
- Outside HST, LN types 1 to 3 map to `v90m_ec_send_break` and
  `v90m_ec_get_break`; on HST the octet carries the attention codes (spec
  "Frames, data transfer"). [OURS]
- Attention codes on HST: 0x1R asks for the forward channel at rate code R,
  0x3R asks the forward holder to change to rate R; the low nibble is the rate
  code (BF §4, §5, §6). The recorded caller sent 0x35, 0x36 and 0x37, each
  followed by a change of the forward constellation. [FW -> REC]
- The recorded caller sent those three LNs all with N(SA) 1 (`06 01 35`, `06
  01 36`, `06 01 37`, some 1.9 s apart), and the answerer carried out each.
  Annex A steps V(SA) on each LNA, so a second LN with the same N(SA) is a
  repeat (an LNA, nothing done). [REC]
- Ours (0.7.3), on HST: an LN whose N(SA) is the last one taken (V(RA) - 1)
  but whose code differs from that LN's is a new attention: acted on and
  acknowledged, V(RA) left as it is. The same code again is a repeat, as in
  Annex A (an LNA alone), until our own LN is acknowledged, a reversal, or
  a change of the forward rate to other than that code's R: then the same
  code is a new request too (the 0.7.3 review's I1; `test_ec_hst`
  `attn_same_code`). Off HST, Annex A unchanged (`v42/mnp.c` `on_ln`;
  `test_ec_hst` `attn_same_nsa`; `sim/mnppeer`'s `ln_nsa_fixed`). [OURS]
- The patent's three examples of LN type octets: `atn_reverse_9600 equ 14h`
  (reversal at 9600), `atn_retrain_7200 equ 23h` (fall back to 7200 with a
  retrain), `atn_upshift_9600 equ 34h` (speed increase to 9600). The low
  nibble is the rate code in all three (4 is 9600, 3 is 7200) and the high
  nibble the action; the full code space is not published (P2:547; PS §1.5).
  [PUB]
- 0x2R, "retrain at rate R", is read from `23h`; the patent does not say the
  whole class 2 means that (spec "HST profile"). [OURS]
- BinModem sends 0x1R with R = the current forward rate for a reversal; on
  0x1R the holder takes R as the rate of the new direction; BinModem sends
  0x3R for every rate change and retrains (BF §4, §6). [BM]
- Reversal is "at the current speed" (P1:466), so we send 0x1R with R = the
  current forward rate. [PUB]
- We send 0x3R for upshifts and 0x2R for downshifts and recovery (SPEC D15).
  [OURS]
- As holder we accept 0x1R (reversal), 0x2R (retrain at R) and 0x3R (switch to
  R); any other code gets an LNA, a count and no action (spec "HST profile").
  [OURS]
- While a reversal or a rate change is pending, only control frames (LA, LN,
  LNA, LD) go out, never an LT, until the pump reports the new state (spec
  "HST profile"). [OURS]
- BinModem sends no LT frame while a handover or rate change is waiting to
  finish (BF §4). [BM]
- HST session defaults: window 8, max data 64, class 3 (BF §5). [BM]
- The recorded caller's LAs carry credit 8 (`05 N(R) 08`), its first N(R) 0;
  idle, it sent the same LA again every 1.85 s or so (harmless with our
  "once per N(R)" rule below). [REC]
- On HST a repeated N(R) sends us back once per N(R) value; a loss of the
  LT sent again is left to T401. Read literally, A.7.3.5 a sends us back
  at every LA the loss draws, and on the slow back channel they come one
  by one (spec "HST profile"). [OURS]

## Timers

- T401 for LT and LN frames (A.7.5.1) is at least
  `2 x ((k/2) x Lb x (Lf + Llt + N401) + Lb x (Lf + Lla)) / bps + Trt`, with
  Lb = 10 (mode 2) or 8 (mode 3), Lf, Llt and Lla from `MNP frames`, and Trt
  the round trip including remote processing and queuing. [PUB]
- Table A.9, N401 = 64: 6 s at 1200 bit/s and 4 s at 2400 bit/s; N401 = 256:
  16 s at 1200 and 9 s at 2400 (A.7.5.1; the PDF's text layer has 19, the
  page 9). [PUB]
- All four follow the formula with mode 3, k = 8 and Trt = 2 s. We treat
  N401 = 256 as optional. [OURS]
- `MNP_TRT_MS` = 1000. Annex A leaves Trt to the implementer. With k = 8, mode
  2 and N401 = 64 the formula's first term is 5.32 s at 1200 and 2.66 s at
  2400, so Table A.9's 6 s and 4 s imply a Trt of about 0.7 to 1.3 s; 1000
  sits inside both. [OURS]
- Where the formula has one rate, the LT term uses our transmit rate
  (`tx_bps`) and the LA term the far end's (`rx_bps`), since over HST they
  differ 30-fold; recomputed at every rate change or reversal, never below
  1500 ms (`t401_min_ms`), rounded up to the ms (spec "MNP timers"). [OURS]
- The values the plan's `mnp_t401_ms` test pins (framing mode, layout, k = 8,
  N401 = 64, `tx_bps`, `rx_bps`, floor 1500, Trt 1000): mode 2 standard at
  2400/2400 gives 3659 ms; mode 2 standard at 1200/1200 gives 6317 ms; mode 3
  streamlined at 14400/450 gives 1560 ms; mode 3 optimised at 14400/450
  gives 1600 ms; a fast link returns the floor, 1500 ms. Worked by hand from
  the formula. [OURS]
- On HST, T401 also counts the far end's one LT ahead of its LA (an LT
  at `rx_bps`, Trt's "queuing delay") and, when we receive the back
  channel, its receiver's hold-back: 127 ms at 450 bit/s, 180 ms at 300
  (the back receiver of track B, Task 12). 14400/450 streamlined: 1560 +
  1245 + 127 = 2932 ms (spec "MNP timers"). [OURS]
- T402, the LA timer, is 0.5 x T401 (A.7.5.2). [PUB]
- T403, the inactivity timer, is optional with a period of at least 59 s
  (A.7.5.3). [PUB]
- Ours is off (spec "MNP timers"). [OURS]
- T404, the flow-control timer (Table A.10): 7 s at 1200 bit/s, 3 s at 2400 or
  faster (A.7.5.4). [PUB]
- We take T404 from the rate at which we receive LT frames: at 2400 and above
  3 s, below it 7 s. Reason: Annex A's "physical connection speed" has no one
  value on an asymmetric link, and T404 times our acknowledgement of what the
  far end sends (plan Task 1 Step 3). [OURS]
- N400 = 12 attempts (A.7.5.5). [PUB]
- When N400 is exhausted: LD reason 4 and `V90M_EC_R_N400` (spec "MNP timers").
  [OURS]
- T401 in establishment may be 0.5 to 9 s (A.7.5.1). [PUB]
- During a retrain the host calls `v90m_ec_line_stopped` and `line_restored`;
  MNP holds T401, T402 and T404 between them and resumes from where they
  stood (SPEC D21). [OURS]
- BinModem's HST session retransmits after 3000 ms with no progress, up to 15
  tries (its MNP defaults 2000 ms and 12); on a timeout every unacknowledged
  frame is marked for resend and an LA tells the far end where this end has
  got to (BF §5). [BM]
- T400 off HST is 750 ms; R3 may change it (spec "Detection of an MNP
  caller"). [OURS]
- The HST window in place of T400 and `fallback`: from the first sample until
  our training's end plus 5 s (SPEC D19). [OURS]
- A Courier answering, holding forward at 9600 with an XID-started call
  (eight calls on 2026-12-09: hstcall- to hstcall4-we-call-1 and -2, four
  builds): its LT 1 at 6.17 to 6.18 s, before our back channel was up,
  its LTs 2 to 4 at 7.17 to 7.24 s. At 8.69 to 8.73 s in every call its
  LA `05 00 08` and then its 16-slot ring from N(S) 0xB0 to 4: 85 frames
  5 ms apart, slot N(S) mod 16's contents (0xB1, 0xC1, 0xF1 and 0x01
  alike), then (not in hstcall2) `03 00 08` and `05 00 08`, its LT 5 at
  10.2 s. 1.5 s after its LT 4 is its T401; the ring is a go-back from a
  V(A) of 0xAF: it took none of our LAs before it, whenever they went
  (`05 04 08` at 9.40 s in hstcall2, at 7.61 s in hstcall3 and 4) and
  whatever came first (`05 01 08` in hstcall to 3; `05 00 08` at 6.645 s
  in hstcall4). It heard hstcall4's `05 00 08`: its frame at 6.89 s, `05
  00 08` in the six calls before, was `08 01 00 08 0D` (its LT 1 again
  with its LA) in both hstcall4 calls. It took our LA 04 sent again at
  9.52 s. Our LT 1, ending at 8.76 s inside the ring, was not taken
  (`03 00 08`); sent again at 10.67 s it was taken. ATI6's "Blocks
  resent" is the ring and 0 to 5 more (87 and 90 of 178 and 185,
  hstcall4; 85 of 190, 89 of 177, hstcall3; 89 in hstcall2, 103 in
  hstcall). The same ring as `Its start-of-call run` (`Data and
  attention`) when it calls. What starts it is not known: neither the
  ack's time nor the confirming LA. [REC]
- What starts that ring when we call: the Courier receiving our first LT.
  In every call (12 of 12, hstcall to hstcall5 and hstring, 2026-12-09)
  it starts 48 to 51 ms before that LT's closing flag on our record
  (whose back receiver puts the flag about 43 ms late), whatever its
  length (61 or 68 octets); with our first LT held 1 s (hstring A1, A2)
  it came at 9.72 s instead of 8.7, the same 50 ms before that LT's
  end. The Courier's own 1.85 s tick (`05 00 08` at 8.73, 10.58 s) did
  not start it, nor did V.42 bis (off in hstring B1, B2: the ring the
  same). That LT is not taken; sent again 1.1 to 2.1 s later, byte for
  byte the same (long form `04 01`, FCS and all, six calls), it is. No
  XID parameter sets the LT's form (both XIDs byte-identical in all 21
  calls it made, ring or not). Why it refuses the first is not known.
  [REC]
- The ring is a go-back from a V(A) of 0xAF, in both roles: every ring
  recorded starts at N(S) 0xB0 (18 calls of ours, hstcall to hstringD;
  7 of the Courier's, 32c9f41, 685bd63, 7f5e84c, hstcall5) and runs to
  the Courier's V(S) - 1, then its new LTs follow: 0xB0 to 0x04, 85
  frames, when we call (its LTs 1 to 4 out, V(S) 5); 0xB0 to 0x01, 82,
  when it calls (its LT 1 out, V(S) 2; the last is that LT 1, `08 01`).
  Each carries the contents of its slot N(S) & 15: 0xB1 to 0xB4 are its
  LTs 1 to 4 again, the rest an old `74`. Its credit is no bound on it.
  Where 0xAF comes from is not proven. It is our XID's second octet and
  its own in both roles (`03 AF 82 80 ...`, command and response), and
  read as the Courier's streamlined frames an XID is its go-back,
  `03 N(R) N(k)`, with N(R) 0xAF and N(k) 0x82: a stale XID taken as a
  go-back would give every ring seen. The one test of it, our XID with P
  set (0xBF, hstringC, 2026-12-09), the Courier never answered (11 XIDs,
  no HST, no link), so the source of the 0xAF is untested and a constant
  of its own fits as well. Not known either: why it rings in 7 of the 21
  calls it made to us and in every one of ours. [REC]
- What we can do about the ring: nothing that stops it. Our XID can have
  no other control octet (0xBF goes unanswered), and when we call nothing
  of ours but our first LT sets it off. Its cost is our first LT to the
  Courier: refused, sent again on T401 1.1 to 2.1 s later. Sending it
  twice at once (hstringD, test only) had the second copy taken, about
  1.7 s sooner, but our back channel spent 3.5 s on that LT and a third
  copy went on T401 before the Courier's next LA (it acknowledges on its
  1.85 s tick), so it was not kept. The 85 frames themselves go on the
  forward channel in about 0.6 s and are dropped as out of sequence.
  [REC]
- A Courier holding forward goes back at every LA repeating the N(R) of
  the one before, 0.05 s after it on our record, the whole window from
  N(R) + 1 each time (hstcall3-courier-calls-1 at 26.0 s: our LA 06 a
  second time, its 07 to 0B again; at 35.3 s our LA 22 three times 0.107
  s apart, its 23 to 28 three times; hstcall4-courier-calls-1 at 33.10
  and 34.83 s: our LA 21 again, its 22 on again). An LA with a new N(R)
  below its V(S) draws nothing. [REC]
- Holding back, it sends the same way, from the LT in flight: our LA 03
  again after our LNA (hstcall4-courier-calls-1, 18.81 s), its LT 04 again
  right after the first. [REC]
- Its resends, the Courier calling, each decoded from both channels
  (hstcall2/3/4-courier-calls-1: 9, 33 and 14 resent): 4, 27 and 10 of
  them fall in the 4 s after our 0x35, when it switched by marks with no
  LNA and our receiver did not follow (`Rate changes`); the go-backs our
  LAs drew in that time, the LTs it lost included, were most of round 3's.
  In hstcall4 two more were its `FA 7E 2F` (a 2-octet short LT, `MNP
  frames`) we did not take, and the LT after it. [REC]
- A Courier calling, holding back at 450: its LAs go back to back while
  the forward LTs keep coming (about 0.11 to 0.13 s apart, each 2 more),
  and its own LT only once none is owed; that LT is 61 octets on the line
  at most (57 of information) (hstcall2-courier-calls-1,
  hstcall-courier-calls-1). Ours on the slow channel, either role, does the
  same (#66, mnp.h `MNP_HST_BACK_N401`). [REC]

## Reversal

- At the start the answerer holds the forward channel and the caller the back
  channel (BF §4). [FW]
- The back-channel end asks for the forward channel with an LN, attention
  0x1R; the holder answers with an LNA and then stops sending the forward
  carrier and takes up the back channel instead (firmware event 0x73); the
  requester, once the LNA is in, stops its back channel and starts forward
  training (firmware event 0x76) (BF §4). [FW]
- Both ends reset their HDLC encoder and decoder at the switch; the new
  forward holder restarts its back-channel receivers (BF §4). [BM]
- The patent's rule: the direction reverses "whenever the modem currently
  transmitting over the backchannel accumulates more than a predetermined
  maximum backlog of untransmitted data": more than 64 bytes (the largest
  back-channel frame), provided the far modem has had the fast channel for at
  least a predetermined minimum (for example 2 seconds). The LN is "a type 4
  LN" sent by the back channel; "a LNA is sent at the current speed, and then
  the reversal takes place" (P1:416, P1:466; PS §1.5). [PUB]
- Our policy: ask when the backlog of untransmitted (queued) octets is over
  64, the far end has held the forward channel at least 2 s, and no other
  attention is outstanding (SPEC D14, from the patent). [OURS] Amended in
  Task 21's review (controller's ruling): D14 first counted unacknowledged
  octets too; an LA lost at a reversal's switch then kept the backlog over
  64 until T401 and asked for a needless reversal 2 s on, against a far end
  that does not acknowledge anew after a reversal (4 reversals for 2 in
  rev_ours, 6 at 300). [OURS]
- BinModem's policy: backlog over 256 octets, at least 3000 ms since the last
  switch, link up, nothing pending (BF §4). [BM]
- Our steps: the holder, once its LNA and closing flag have left, plus 20 ms,
  stops the forward carrier and starts the back transmitter (preamble) and the
  forward receiver; the requester, on the LNA, stops the back transmitter at
  once, waits 200 ms, then sends the forward training at R, long or short
  (spec "Channel reversal"). [OURS] Amended 2026-12-04: the holder's 20 ms
  is now `HST_REV_HOLD_MS`, 100 ms (below).
- A Courier V.Everything as requester, on the bench (2026-12-04, HST through
  the XID, at 14400 / 450; `test/fixtures/courier-hst-rev.raw.xz`): its LN
  `06 03 14` at 30.198 s; our LNA `07 03` went out, and our forward carrier
  stopped about 30 ms after that LNA's closing flag (20 ms of flags, 20
  symbols of ones). It never took that LNA: the same LN every 2.5 s, its back
  channel on throughout, no forward training in our 3 s of listening; nine
  times in 40 s, each ending in our retrain, and the link died. Its two
  earlier LNs (0x35, 0x36), whose LNAs our carrier went on after, were taken:
  its next LN came with the next N(SA). [REC]
- Our own forward receiver (`hst_frx`, the same recording's transmit) gives
  that LNA's last octet about 37 ms after it is on the line, 10 ms after our
  carrier had stopped. A receiver that drops what its decoder holds when the
  carrier goes loses it. [REC]
- Ours from then: the holder sends `HST_REV_HOLD_MS` (100 ms) of the
  endpoint's flags after the granting LNA's closing flag, then the cut and
  `HST_REV_TAIL`. Reason: the Courier's receive delay is not known; 100 ms is
  well over our own receiver's 37 ms, near BinModem's holder (120 ms [BM]),
  and under our requester's 200 ms gap and BinModem's 400 [BM], so a
  requester's training is not met by our carrier. A rate change by training
  (0x2R) keeps its 20 ms: the carrier does not stop there. [OURS]
- The same Courier, second bench call (2026-12-04, build e2a9140, HST
  through the XID, `hst-e2a9140-rec-2026-12-04.cap`): with the forward
  channel at 9600 and ours, it sent the LN `06 07 04` (attention 0x04) at
  55.800 s. Our LNA `07 07` went out at 55.852 s and we kept the forward
  channel. The Courier then stopped its back channel (our back receiver
  lost it at 56.303 s) and trained forward (AB from 56.001 s, in data at
  9600). Both ends sent forward until the call ended 5 s later. Before
  that it had asked for the forward channel with 0x14 twice in the same
  call (`06 03 14`, `06 06 14`). [REC]
- Ours from then: on HST, 0x0R is a reversal, as 0x1R: granted holding
  forward, a violation holding back (`v42/mnp.c` `hst_attn`;
  `test_ec_hst` `attn_0r`). The patent calls the reversal LN "a type 4 LN"
  (P1:416), which this does not settle. [OURS]
- The same Courier, third bench call (2026-12-04, build 46f00c2, HST
  through the XID, 14400 / 450, `hst-46f00c2-rec-2026-12-04.cap`): holding
  the back channel, our forward channel at 12000, it sent the LN `06 05 36`
  (attention 0x36) at 35.443 s; our LNA `07 05` went out at 35.494 s and we
  switched to 14400 by marks. It then stopped its back channel (its last
  frame ended 35.676 s) and trained forward: AB from 35.644 s, a TRN of 25
  symbols, its LTs `04 0C` to `04 0E` at 9600 from 35.941 s (9600 the rate
  of its one earlier forward run, from its 0x14 at 25.639 s). Both ends sent
  forward until its LD (`02 03`, reason 3) at 37.311 s. Its 0x35 at 32.697
  s and its 0x35 and 0x36 at 18.652 s and 20.526 s, granted the same way,
  were upshifts: no training of its own followed. [REC]
- Ours from then: holding forward, after an 0x3R we grant and carry out by
  marks, the forward receiver listens `HST_TAKE_MS` (1 s) for the far
  end's own training, at the code it last sent forward at, else
  `HST_TAKE_CODE` (4, 9600); while our forward transmitter is in data only
  (no AB of ours on the line). AB and the training begun: the far end
  holds forward, and we switch to the back channel as at a reversal
  (`modem/ans_hst.c` `take_rx`; `test_answer_hst` `courier_take`). At the
  training's start, not at its data: in the simulation (our echo 15 dB
  down) our carrier on its training kept the receiver out of data at 9600.
  A false start costs `HST_REV_BOUND_MS` and a retrain. [OURS]
- The same Courier, fourth bench call (2026-12-04, build a7a9368, 9600 /
  450, `hst-a7a9368-rec-2026-12-04.cap`): holding back, our forward channel
  at 12000, its LN `06 05 36` ended at 34.677 s and, straight after it, its
  LN `06 05 14` (the same N(SA)) at 34.803 s. Our LNAs `07 05` went out at
  34.728 s and 34.854 s. It trained forward from 34.877 s (AB 88 symbols,
  TRN 43), 150 ms after the first LNA and 23 ms after the second, inside
  our `HST_REV_HOLD_MS`; its back channel ended about 34.91 s. Our
  forward carrier stopped and our back channel ran from about 34.8 s to
  37.8 s with no frame on it. Its LTs `08 09`, `04 0A` to `04 10` (pppd's
  ConfReq id 2, new N(S)) came at 9600 from 35.858 s, its LA `05 24 08` at
  37.646 s, then `04 09` and `08 0A` again from 39.52 s. We took the forward
  channel back with a training at 37.95 s, both ends forward to the
  recording's end (39.7 s); no LD in it. [REC]
- Ours from then: the watch also runs from a reversal's grant until our
  switch, at the grant's R, and the switch keeps a training it has heard
  (AB or on) instead of starting the receiver again after it (`test_answer_hst`
  `courier_take_ln`). Before, the grant ended the 0x36's watch and the
  switch, 100 ms on, restarted the receiver after the Courier's AB: it
  never reached data, and `HST_REV_BOUND_MS` (3 s) took the forward
  channel back. [OURS]
- BinModem's: the holder waits until its encoder and queue are empty plus 120
  ms; the requester waits 400 ms (BF §4). [BM]
- Our endpoint sends an LA as its first frame on its new channel once the
  reversal is done (at the pump's epoch): the LAs in flight at the switch
  are lost by construction (the holder stops listening at its switch, the
  requester stops at once on the LNA), and a far end whose policy counts
  unacknowledged octets would ask for a needless reversal before its T401
  (Task 21). sim/hstcall does the same only with `la_after_rev` set (off by
  default: nothing says a Courier does). [OURS]
- That LA needs an opening flag of its own. On the bench (2026-12-04, build
  183e45e, `hst-183e45e-fwdfail-2026-12-04.cap`, we held forward at 9600)
  our switch to the forward channel came twice while our back channel sent
  flags; our training's ones ended that flag, and the epoch's LA went out
  straight after them (`05 27 08` at 53.09 s, `05 39 08` at 65.82 s: ones,
  then `0`, then the LA and its closing flag). The Courier never had it,
  and in those two epochs it sent no LA for our LTs on its back channel
  (in the two whose LA it had, it did within 1 s of starting that
  channel); from 65.7 s it acknowledged nothing and asked for the forward
  channel (`06 07 04`) every 2.5 s, our LNAs (`07 07`) not acted on, to
  the call's end. [REC]
- Ours from then: the pump sets the mailbox's `tx_break` while it puts
  ones in place of the endpoint's bits or switches channel, and the
  endpoint, clearing it, sends a flag before its next frame (`test_answer_hst`
  `flag_after_ones`). [OURS]
- A missed LNA (bench, 2026-12-05, build 5a751bb,
  `hst-5a751bb-call3-fwd-2026-12-05.cap`, we held forward at 9600): the
  Courier's LN `06 04 04` at 27.13 s, our LNA `07 04` at 27.18 s, framed
  like the ones it took (and as fast, 51 ms after its LN); its back channel
  did not stop (in the reversals it took, it stopped within 80 ms of our
  LNA, with our carrier). It asked again every 2.5 s to the end, took none
  of our later LNAs nor delivered our later LTs. Our LD then left the line
  silent (our carrier off, no back channel) and it trained forward 50 ms
  after our carrier stopped, and held it 13 s. The same happened on
  183e45e from 67.99 s (`06 07 04`). [REC]
- Ours from then: after a grant our back transmitter waits for the far
  end's training before its preamble (`test_answer_hst` `rev_quiet`).
  [OURS]
- An LNA run on after a cut LT (bench, 2026-12-05, build e388491,
  `hst-e388491-call1-fwd-2026-12-05.cap`): the Courier holding forward,
  its LTs 246 octets (the XID's N401) back to back, our LN `06 05 14` at
  64.6 s. It cut its LT 7F after 182 octets and sent `07 05` and that
  LNA's own FCS (`E2 15`) straight after, no flag or abort between, then
  the closing flag, and stopped its carrier 8 ms later, as after every
  LNA of its. [REC]
- Ours from then: on HST our HDLC receiver takes such a tail (a bad-FCS
  frame ending in `07 N` with a good FCS over those 4 octets) as the LNA
  (`v42hdlc_rx_t.tail_id`; `test_hdlc` on the recorded bits). [OURS]
- Its 0x0R requests on e388491: 16 of 16 across three calls were followed
  by its forward training within 1 s of our LNA. [REC]
- At the holder's switch our back receivers' held bits are given, and a back
  receiver losing a lock gives its held bits but for the faded symbols', so
  a frame sent just before a far carrier stop arrives whole (Task 21). [OURS]
- Under the BinModem profile the holder ends its forward burst with V.17's
  turn-off (section `V.17 long train`) before the switch (Task 21). [OURS]
- Bound: if the new forward signal is not detected within 3 s of the switch,
  the watchdogs take over (spec "Channel reversal"). [OURS]
- At the API: `moving` stays 1; `bitrate` and `rx_bitrate` swap, so
  `V90M_EV_RATES` fires with `tx_bps` and `rx_bps` exchanged;
  `v90m_stats.reversals` counts it; it is neither a renegotiation nor a
  retrain (SPEC D13). [OURS]
- Watchdogs: holding forward, no back carrier for 5 s ends the call
  `V90M_END_LOST`; holding back with no forward carrier, after 1 s ask 0x2R at
  the current rate, after 5 s take the forward channel back; no call stays
  connected without a far signal for more than 12 s (spec "Retrain,
  watchdogs"). [OURS]
- BinModem's watchdog: no far carrier for 5000 ms with nothing pending resets
  the roles to the defaults, and the call ends after 12 000 ms without a far
  carrier once linked (BF §4, §6). [BM]
- The fast channel's transmit buffer signals the DTE to stop (CTS low or XOFF)
  above 90 % full and to resume below half (P1:414; PS §1.5). [PUB]
- The Courier's `ATI6` counts "Line Reversals" (PS §2.2). [PUB]

## Rate changes

- Upshift: decided at 10 s intervals; if signal quality is good for 90 % of
  the interval a speed-up is requested; a speed-up request is inhibited for an
  interval after a speed-down request (P2:534; PS §1.5). [PUB]
- The recorded caller asked far faster after the connect: 0x35, 0x36, 0x37
  about 1.9 s apart (9600 to 16800 in 4 s). [REC]
- Downshift: whenever 15 frame errors occur within a 10 s interval that begins
  at the first error, and on "three failed attempts" to retrain within ten
  seconds (P2:536-538; PS §1.5). [PUB]
- Frame errors counted: CRC errors on MNP frames plus 50 ms blocks of fill
  characters, which count as frames when no MNP frame is being received
  (P2:538). [PUB]
- Signalling: an LN on the back channel whose type is the action (section
  `Data and attention`; P2:547). [PUB]
- Executing a rate-change request on the forward channel: at the end of the
  frame being sent, a 15 ms sustained mark at the current speed, then a 15 ms
  constant mark at the newly requested speed; marks are not otherwise sent,
  fill characters of a unique value fill the gaps (P2:561). [PUB]
- In the firmware a rate change needs no new training: only the bits per
  symbol change (BF §2, §6). Recorded: no AB, CD, TRN or gap; the
  constellation changes 60 to 220 ms after each LN. [FW -> REC]
- Our 0x3R as holder: finish the frame; 15 ms (36 symbols) of ones at the old
  rate; switch the encoder's rate index (scrambler, differential and trellis
  states continue); 15 ms of ones at the new rate; resume (spec "Rate
  changes"). [OURS]
- Our receipt: arm a detector for at least 10 ms of ones at the old rate; then
  decode both rates in parallel for up to 48 symbols and switch when the new
  rate gives 24 ones in a row; with no switch within 2 s, or a training
  instead, the generic acquisition takes over. [OURS]
- A Courier V.Everything holding forward, our 0x35 (every call, either
  direction, hstcall2 to hstcall4, 2026-12-09: 6 of 6): it switched to
  12000 by marks 19 to 22 ms after our LN's closing flag (heard side, our
  back receiver's 43 ms taken off our own stamp), and sent no LNA we could
  decode. Our pump armed the receiver for the switch only at that LNA, so
  every frame after the switch was bad, we asked 0x25 0.9 s on, and it
  trained 1.3 s. Our receiver armed before the switch takes it: its LTs 22
  to 24 at 12000 clean from 32.457 s (hstcall4-courier-calls-1; armed at
  32.29 s or later, all bad, as on the bench). [REC]
- Ours from #66: holding back, our 0x3R by marks arms the receiver as the
  endpoint takes it, and the switch, LNA or not, carries it out
  (`modem/hst_pump.h` `rate_back`; `test/fixtures/replay-courier-ans.sh`).
  [OURS]
- 0x2R as holder: the training at R (spec "Rate changes"). [OURS]
- The end that receives the forward channel and has lost it can ask for a
  training without a frame: 100 ms of a plain tone on the back channel, half
  the symbol rate from its carrier (75 Hz at 450 bit/s, 50 Hz at 300), then 17
  symbols of scrambled ones, then data. The holder trains at the rate in
  force, after 75 ms of silence. It does so as well when the back channel's
  carrier is lost. [IM]
- That tone is above the carrier (450 Hz, 400 Hz) by the sign of its phase
  step in the program, not from a signal heard; as holder we take it below the
  carrier too. Heard for 70 ms (60 ms at 300 bit/s) it is our training at the
  rate in force, without the silence; we never send it, as our 0x2R asks the
  same. [OURS]
- Recovery: holding the forward channel, with the back channel showing the far
  end alive but nothing acknowledged for 2 x T401, send the training at
  the current rate. [OURS]
- Who asks: the forward channel's receiver. "Good" is our MSE under the next
  rate's threshold: the SNR for a bit error ratio of 1e-5 at that rate plus 3
  dB, from simulation (SPEC D14). [OURS]
- When the caller holds the fast channel we never ask for a rate above
  `max_up_bps`; we never grant a 0x3R above it either (an LNA, a count, and
  our own 0x2R at the cap) (SPEC D20). [OURS]
- BinModem retrains on every rate change; its asker's working SNRs are 14400:
  27 dB, 12000: 24 dB, 9600: 21 dB, 7200: 18 dB ("3 dB above the 1e-5
  point"); down if SNR is under working(current) - 2 dB, up if over
  working(next) + 1 dB, only after 1000 ms in data since the last training;
  the holder waits for its LNA to drain plus 120 ms; the asker retrains anyway
  after 2500 ms without an LNA (BF §6). [BM]
- The Courier's `S15` bit 1 (value 2) disables online fallback (PS §2.1).
  [PUB]
- 3 failed retrains within 10 s at the lowest agreed rate end the call
  `V90M_END_RETRAIN_FAILED` (spec "end codes"). [OURS]

## Level

- A USR Courier V.Everything on the bench (685bd63, our answerer on the
  HT802, light load: a ping every 2 to 3 s), by our transmit level (v90d
  `tx_level`: rms 15770 x 10^(dBm0/20)) [REC] 2026-12-08:

  | Our level | Result |
  |---|---|
  | -6 dBm0 | failed: the Courier took none of our blocks, 47 retrains |
  | -12 dBm0 (the port's default then) | 25 to 35 % of its blocks resent; our LTs lost mostly while it sent on its back channel (50 to 90 % of those, 0 to 5 % of the rest); one call of four never got PPP up |
  | -18 dBm0 | clean: our I frames 137 (5 again) and 147 (1 again), its BLER 5, round trip 2.8 to 3.0 s, PPP up first time |
  | -24 dBm0 | worse again: 17 of 163 of ours again, 143 of its 411 resent |

  Recordings `hst-685bd63-{tx6-call1,tx18-call1,tx18-call2,tx24-call1}`.
- Ours from 0.9.0: every HST signal (both channels: trainings, marks,
  data, cleardown) 6 dB under the configured level, half its RMS
  (`ans_hst.c` `hst_level`); `V90M_OPT_HST_FULL_LEVEL` keeps it at the
  configured level. The V.22bis start-up of the XID path, before the
  switch, and every other modulation are unchanged (`test_answer_hst_xid`
  `xid_level`). [OURS]

## Cleardown

- The LD layout is the Courier's, `04 02 01 01 reason` (standard) or `02
  reason` (streamlined) (BF §5). [FW]
- `ATH` sends an LD with reason 0xFF (255) and holds the line 1000 ms for it
  to get out (BF §6). [BM]
- Ours: `v90m_ec_release()` sends LD 255 and waits until `tx_busy` is 0, at
  most 1 s, then the host calls `v90m_cleardown()` (spec "Retrain, watchdogs,
  cleardown"). [OURS]
- Annex A advises not to send an LD on user disconnect "to promote proper
  interworking with the installed base" (A.6.5.1; PS §3.1). [PUB]
- We send it anyway: a Courier expects an LD (spec "Frames, data transfer").
  [OURS]
- Theirs: the endpoint gets an LD and writes it to the mailbox; the modem ends
  when the far carrier drops or after 2 s, whichever is first
  (`V90M_END_CLEARDOWN_FAR`) (spec "Retrain, watchdogs, cleardown"). [OURS]
- MNP retries exhausted: LD with reason 4 (BF §6). [BM]
- No LR answer within the retry limit ends the call with reason 1 and no LD is
  sent (BF §6). [BM]
- No LR on HST: the endpoint's `V90M_EC_R_NO_EC`, then the host clears down
  (`V90M_END_CLEARDOWN_OURS`) (SPEC D19). [OURS]
- End codes: `V90M_END_HST_FAILED` (backstop, no link in 15 s),
  `V90M_END_LOST` (far carrier gone), `V90M_END_RETRAIN_FAILED`,
  `V90M_END_CLEARDOWN_FAR`, `V90M_END_CLEARDOWN_OURS` (spec "Retrain,
  watchdogs, cleardown"). [OURS]
- The Courier's S20 holds the reason for NO CARRIER, values 0 to 7 (PS §2.1).
  [PUB]

## Evidence plan

Three recordings settle the provisional parts. R1 needs none of our code
(SPEC D17), so it goes to the owner now, alongside milestone 1; the owner's
plain-language version of the R1 procedure is made from this section. R3 is
made after Task 10; R2 at milestone 7. Everything in this section is our
plan. [OURS]

Where recordings go: `HSTRECS=/home/georgica/sync-build/hst-recs` (outside the
repository; created by the owner). File names: `r1-<b1|b0|...>-<nn>.pcap` and
`.wav`, `r2-<nn>.*`, `r3-<modem>-<mod>-<nn>.*`. Only `sha256sum` lines enter
the repository, in `test/golden/hst-recordings.sha256`. A recording that shows
a fault becomes a fixture (CONTRIBUTING.md), truncated before the first LT.

Privacy: R1 uses test text only, between the owner's Courier and BinModem on
the owner's own lines; R2 uses test text only; nothing is recorded past
error control up on the ISP: R2 and R3 are cut at MNP link-up (the LA that
completes establishment) at record time.

### R1: a Courier answering BinModem, tapped at the ATA

1. Equipment: the owner's Courier on an ATA port (the Cisco VG202XM
   preferred: RFC 2198, about 40 ms jitter buffer; the HT802v2 works with its
   known limits); a computer running BinModem's `modem-sip`, with a SIP route
   to the ATA port's number; a capture point that sees the ATA's RTP in both
   directions (tcpdump on its VLAN, or a mirrored port).
2. ATA: G.711 only, no VAD or comfort noise, no echo cancellation, a fixed
   jitter buffer, and the modem or fax pass-through settings the owner uses
   for modem calls.
3. Courier, run 1: `AT&F`, then `ATB1 &N0 &M4 &B1 &A3 S0=1` (HST handshake,
   negotiate the highest speed, error control, fixed DTE rate, extended
   result codes, auto-answer). Run 2: the same with `ATB0`. Note the model and
   `ATI7`, and `ATI4`, for each.
4. BinModem: `modem-sip --accounts sip.txt --account test --type "AT+MS=HST"
   --type "ATD sip:<port>@<ata>" --send "<test text>" --hold 20 --seconds 120
   --record r1-<b>-<nn>.wav` (BF §9, with its build workaround if rustc is
   1.93; BinModem's `--drive` sets the line level, default 0.1).
5. Capture: tcpdump of the RTP at the ATA, whole packets (`-s 0`), both
   directions, from before the call to after it ends (`HSTRECS`); BinModem's
   `--record` wav as the second copy (16 kHz).
6. Runs: (a) `B1`, short text, three calls; (b) `B0`, the same; (c) `B1` with a
   test text of 4 KB or more, so that BinModem's back-channel backlog passes
   256 octets and it asks for a reversal; (d) optional: `AT+MS=HST96`, and a
   Courier with `S15=4` (no 450 bit/s back channel).
7. After each call, on the Courier's terminal: the result-code line and
   `ATI6`, copied as text.
8. Cut: the original stays whole in `HSTRECS` (test text only); a fixture made
   from it is cut before the first LT.
9. Send back: the `HSTRECS` listing with `sha256sum`, the Courier's model,
   `ATI4`, `ATI6`, `ATI7` text, the terminal screen text, the ATA's model and
   firmware, and a line of notes per call (did it answer, what the terminal
   said, whether it connected).

Even if BinModem's stand-in back channel brings up no link, the tone and the
training are recorded: they precede any frame.

### R2: the owner's Courier calling us (Task 25, milestone 7; 0.8.0's XID path)

1. Equipment: the owner's Courier on the box's line; the local nsdiald test
   build (SPEC D22) with `V90M_MOD_HST` and `V90M_OPT_HST_XID`; our
   recorder on the box.
2. Courier: `AT&F`, `ATB1 &N0 &M4 &B1 &A3`; one run with `S15=4` (300 bit/s
   back channel); note `ATI7`.
3. Dial the test number; test text only; a long file for a reversal and a
   forced rate change.
4. Capture on the box: audio cut at MNP link-up (the first LA); after it,
   status only (`v90m_ec_status` fields, `v90m_ec_get_hst_info` and the
   stats timestamps). Privacy: nothing is recorded past error control up;
   data-mode behaviour comes from those status fields alone.
5. Send back: the Courier's result line, `ATI6`, `ATI7`.

The questions it settles (the HST-XID spec's "Unknowns the owner's
Courier settles", verbatim, questions 1 to 11; 12 from the line A review), each with what to try and what settles it:

1. Does it put the HST set in its XID when calling us (ANSam, CM with V.22
   only)? Which settings make it do so (`&B`, `B0`/`B1`, S-registers)? Does
   it still offer V.32bis in CM, and if so, does it ever reach V.22bis?
   Try: `B0` and `B1`, `&B0`/`&B1`. Settled by: `v90m_get_negotiation`'s
   CM modes and the `hst-xid` lines of `v90m-replay -H -X -F` on the cut
   (our response with the set, or the 0.7 one).
2. Flags bits 1 and 2, and F1 = 0x06: what are they? Does it accept a
   response with flags 0x01 (not echoed) or a different F1?
   Try: test builds whose response sends flags 0x01, and leaves F1 out.
   Settled by: a DM (or not) after each.
3. Does it switch when our response has no V.42bis set? Does it compress
   (V.42bis or MNP 5) over MNP-HST when compression was agreed in the XID?
   Try: the default (no compression set), then a test build that keeps
   the V.42 bis set. Settled by: its DM, and the LTs' contents (the
   endpoint's `rx_unknown`, `violations` and the data the host reads).
   In part [REC] 2026-12-09 (hstcall-we-call-1, a Courier answering our
   caller): its response agrees V.42 bis (P0 3, P1 2048, P2 32) beside
   the set, and its LTs over MNP-HST run V.42 bis, one codeword stream
   across LTs, compressed mode (ESC ECM) from about 5 s after the switch
   (ATI6 "Data Compression V42BIS 2048/32", 1083 chars, 461 octets).
   Calling us, with our response leaving it out, it compresses nothing.
4. Rates 0xFC (with 16800): does it take our 16800 without frame errors, and
   do we take its?
   Try: V90M_OPT_HST_FWD_FULL, its forward channel and ours.
   Settled by: the rates after its 0x37 or ours, and the frame errors there.
5. Does it start its back channel on hearing our AB, or on a timer? How
   much does our gap (try 700-1200 ms) and our carrier-off delay after DM
   matter?
   Try: test builds with `-DHST_XID_GAP_MS=n` for n in 700, 935, 1200.
   Settled by: the cut's back-channel start against our first AB.
   With the DM lost (the commit by its carrier's loss, some 280 ms late),
   our gap is counted from where the DM would have ended: shortened by
   `cd_run`, our V.22bis carrier detect's release (`HST_XID_CD_REL_MS`,
   85 ms, measured) and the recorded 113 ms from DM to carrier off
   (`HST_XID_DM_OFF_MS`), so our AB comes some 0.85 s after its carrier
   off, as after a DM [OURS]. Shortened by the first two alone (145 ms)
   it came at 0.96 s, on the caller's own back-channel start, and the
   simulated caller missed it. Try: a DM lost on purpose (a test build
   that drops its first DM response, or a line hit at the DM). Settled
   by: its back channel and first LA after our AB, or not.
6. The N401 it sends on MNP-HST (64, 128, 244?), and the longest it
   accepts: can we raise ours from 64?
   Try: a long file from it; a test build with `mnp.n401` 128. Settled
   by: `rx_i` and the LT lengths in the status, `t401_expiries`.
7. Does it accept our LA and LTs before its first LA? Does it ever send an
   LR on this path?
   Try: data written before the commit (the default host writes as soon
   as it may). Settled by: the cut up to its first LA; `v90m_ec_get_hst_info`.
8. Does its receiver need the TRN scrambler to continue, the four A C C B
   symbols, and the short training? Which opening rate does it expect
   (9600)?
   Try: the default; then test builds without the marker, with the
   scrambler reset, at code 3. Settled by: its back channel and first LA,
   or not, after each.
9. Is our 0x3R switch by marks (60-220 ms after the LN in the recording)
   heard correctly by its receiver? How does it treat our refusal of 0x37?
   Try: the default. Settled by: `rx_frames_bad` and `t401_expiries` after
   each RATES; its LNs after our refusal.
10. Does it ever reverse the channels on this path? At what backlog?
    Try: a long upload from it. Settled by: `v90m_stats.reversals`.
11. Does it still switch if V.22bis fell back to 1200?
    Try: a noisy line, or the Courier forced to 1200. Settled by: our
    response at 1200 (no set: the call stays LAPM) and whether it then
    asks for anything.
12. After a line hit or a reversal, which training does it accept? (Added by
    the line A review, not the spec's.) Ours is AB 72 and TRN 200 or 3096 by
    the rate in every case (`Training`).
    Try: `v90m_retrain` in data; a long upload from it for a reversal, at
    9600 and at 14400. Settled by: data moving
    again after each (`DATA_MOVING`, `rx_frames_bad`, `t401_expiries`),
    or the call lost.

### R3: real MNP-only callers over V.32bis and V.22bis (Task 10, milestone 1)

1. Equipment: the owner's modems forced to MNP: the USR with `&M4 S27=32` (V.42
   detection and LAPM off); the Rockwell and Conexant parts with the setting
   their manuals give (Task 10 fills the commands in); the local nsdiald test
   build.
2. Force V.32bis, then V.22bis, with each modem's own command (Task 10 fills
   these in).
3. Each calls the test number; the box records up to link-up only.
4. Capture: audio from the first sample to the end of establishment (the LA),
   cut there at record time; note the time at which the first LR arrives.
5. Send back: nothing past the cut; the modem's model and settings.

### What each settles

| item | spec Open question | R1 | R2 | R3 |
|---|---|---|---|---|
| a Courier caller accepts ANSam, then sends its back channel | 1 | | yes | |
| the answerer's tone (2100 or 2225 Hz; `B0` against `B1`), the gap, any V.22bis stage, the opening rate, the forward pulse and level | 2 | yes | | |
| the training's contents and the long/short rule | 3 | first training; after a reversal (c) | after a reversal | |
| the back channel's pulse, preamble, start and tribit order | 4 | after a reversal (c) | yes | |
| the other 0xC0 bits; parameter 8; which layout a Courier sends | 5 | the Courier's reply LR, if BinModem's back channel gets through | yes | |
| the IDs and layouts of NAK, LTA, LT1-3, LTR, LTDR | 6 | | `rx_unknown_id`; FIG. 5 read by a person | |
| how a Courier takes a reply 0xC0 with an empty rate mask (`C0 02 01 00`, its offer 16800 only) | 5 | | a run with the Courier's rates set to 16800 only, if it allows | |
| the rate change on the line (marks, trellis and scrambler continuity); reversal timing | 7 | after a reversal (c) | a long call with a forced shift, from status timestamps | |
| the mode 2 FCS's initial value and octet order; how soon MNP callers send their LR (is T400 = 750 ms enough?) | 8 | | | yes |
| when a Courier moves to the 300 back channel | 9 | (d) | `S15` bit 2 | |
| low-band loss through the ATAs (a high-pass near 300 Hz hurts the back channel) | 10 | | the back receiver's SNR status on the HT802v2 and the VG202XM; recorded in `limits.md` | |
| 16800's set on the line (read in the firmware's receiver, never recorded); whether the 1986 HST shares the framing | 11 | `&N9`, or a 1986 unit if one turns up; out of scope for 0.7.0 | | |

## Recordings

R1 to R3 not made yet. A row is added for each, with its hash; each item a
recording settles is re-tagged `[OURS -> observed]` in its section above.

REC is public: the Retrocet 2024 recording (YouTube), a Courier
V.Everything on a Cisco IAD2431 FXS, over PRI to Asterisk (Dialogic Diva),
then over PRI to the answering Courier I-Modem; connected at 16800 HST.
Asterisk recorded the caller on the left channel and the answerer on the
right; Opus at 48 kHz stereo. The second clip holds the first (from 33.3
ms earlier). Its audio, our cuts and our analysis tools stay out of the
repository (third-party audio; `build/hst-recording-report.md`, untracked);
every test written from it is synthetic, from the measured figures. Items
it settles are tagged `[REC]` or `[X -> REC]` above.

| id | date | setup | file in HSTRECS | sha256 | cut | settles |
|---|---|---|---|---|---|---|
| REC | 2024 (published) | public: https://www.youtube.com/watch?v=itkYiepHEJY ("US Robotics Courier HST", 30.7 s: dial to the gap before HST) and https://youtu.be/NwTigdJsMFs ("After Connecting", 34.6 s: the same, then the HST phase) | not kept; its cut, local only: `hst-call.rec` (companded) and `hst-call.lin.rec` (`V90DLIN1`) | `itkYiepHEJY.webm` cbb2974f3feeff9212803c2b88524054fa34e868e4aba814f297a63c7084467c; `NwTigdJsMFs.webm` e3cb1e52b8614c2d507bb1d511835c7151df8f54054919d391705fff85b4d916; `hst-call.rec` 02145b0f9837ef23eb593f44e359ffb7d43cf6436d7495368cb3be042b2f17c6; `hst-call.lin.rec` 7df3cf2d84e17e320f68df8b8a4693b9fe5472b5aea9735fc0767dabce97a6ea | the second clip from 19.0 s | the start-up path; back channel; forward training; XID "HST" set; LN N(SA); no LR; 0.8.0's local acceptance (docs/testing.md) |
| R1 | not yet made | | | | | |
| R2 | not yet made | | | | | |
| R3 | not yet made | | | | | |

## Unsettled

Every provisional value above and what settles it. Q is the spec's open
question number (last table of `Evidence plan`).

R3 (MNP-only callers) not yet made, 2026-11-25: no MNP-only modem is
reachable from the local nsdiald test build, and that build waits on a v90d
branch (the EC glue is v90d's dce/dce.c). `MNP_FCS2` (ARC, low octet first)
and T400 (750 ms, held for an LR's start) stay as they are until R3.

| item | provisional value | settled by |
|---|---|---|
| ANSam accepted by a Courier caller (Q1) | assumed | R2 |
| the answerer's tone, gap, V.22bis stage, opening rate (Q2) | ANSam; W 650 ms (to 2000 ms on energy); none; 9600 | R1. REC: ANSam and V.8 with a V.22bis and V.42 XID stage, then 0.93 s and a blind forward start; 9600 likely; the XID path is 0.8.0 |
| forward training contents and long/short rule (Q3) | V.32 S, S-bar and TRN, 180, 72, 3096 or 200 | R1, R2. REC: the contents and the scrambler's carrying on; a first training of AB 72, CD 8, TRN ~189 (we receive it; our own sending is for 0.8.0); the long form not seen |
| forward pulse and level | RRC beta = 1/12 from three points | R1 |
| back pulse, preamble, start, tribit order (Q4) | 35 % RRC; 300 ms scrambled ones; tribit LSB first | R2; R1 after a reversal. REC: the tribit order; RRC 0.2 to 0.35; a caller's preamble of 110 to 120 ms |
| parameter 8; the layout a Courier sends (Q5) | ignored; both offered, every layout received | R1, R2 |
| NAK, LTA, LT1-3, LTR, LTDR ids (Q6) | counted and dropped | FIG. 5; R2 |
| rate change without retrain: marks, state continuity (Q7) | 0x3R with 15 ms marks, 0x2R retrain, recovery | R2 |
| reversal gap and thresholds (Q7) | 20 ms, 200 ms; 64 octets and 2 s | R1, R2 |
| mode 2 FCS initial value and octet order; T400 (Q8) | CRC-16/ARC, low octet first; 750 ms | R3 |
| the 300 bit/s back-channel switch (Q9) | by LR flag, after the confirming LA plus 250 ms | R2 |
| low-band loss through ATAs (Q10) | none assumed | R2 |
| 16800 set; the 1986 HST (Q11) | the set of `16800` (section `Forward channel`) [IM]; assumed the same | a call that reaches 16800. REC: offered (0xFC) and asked for (0x37), the set not measurable through Opus |
| LN N(SA) on HST | a new code with the last N(SA) is a new attention (0.7.3) | REC (seen as the caller); R2 for our side's LNs to a Courier |
| symbol rate at 9600 | 2400 baud (HST.bis's 3200 is a later modem) | R1 |
| answer tone, 2100 or 2225 Hz | ANSam | R1, R2 |
| the Table A.9 N401 = 256 column and `MNP_TRT_MS` | formula; 1000 ms | R3 (time to the first LA) |
| the Courier's 0x2R | read from `23h` | R2 |
| MNP 5 over HST; HST without error control | not offered | follow-up |
| V.42bis over MNP-HST, agreed in the XID | taken as the response agrees (calling, #66); answering, not offered | settled for a Courier answering, [REC] 2026-12-09 |
| XID path: whether a Courier calling us puts the set in its XID, and with which settings (R2 question 1) | assumed as recorded | R2 |
| XID path: 0xF1 = 0x06 (constant, not read by the I-Modem [IM]); another F1 (R2 question 2) | echoed | R2 |
| XID path: compression over MNP-HST; a response with no V.42 bis set (R2 question 3) | no compression set offered | R2 |
| XID path: rates 0xFC, 16800 taken (R2 question 4) | 0x7C, 0xFC with v90m_set_hst_16800 | R2 |
| XID path: the caller's back channel on our AB or on a timer; our gap and our carrier off after the DM (R2 question 5) | 935 ms, off within 100 ms | R2 |
| XID path: the caller's N401 on MNP-HST; the longest it takes (R2 question 6) | we send 64, take 256 | R2 |
| XID path: our LA and LTs before its first LA; an LR on this path (R2 question 7) | sent at once, none expected | R2 |
| XID path: our short training (TRN scrambler, A C C B, length), the opening rate (R2 question 8) | as recorded, 9600 | R2 |
| XID path: our 0x3R switch by marks, our refusal of 0x37 (R2 question 9) | marks; 0x37 refused | R2 |
| XID path: reversals on this path (R2 question 10) | as 0.7 | R2 |
| XID path: V.22bis fallen back to 1200 (R2 question 11) | no set at 1200 | R2 |
| XID path: the training it takes after a line hit or a reversal (R2 question 12) | the Courier's short form for every short training of ours | R2 |
