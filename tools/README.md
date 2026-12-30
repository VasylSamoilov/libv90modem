# tools

| | |
|---|---|
| `v90m_replay.c` (`make replay`, installed as `v90m-replay`) | plays a recorded call into the answering modem and reports what it made of it; `-H`: HST offered and the V.42 endpoint linked (MNP on), as a host offering HST runs them; a caller without CM or AA then meets the HST wait, and the report ends with `HST:` lines (the wait and what the detector heard, our forward training's segments and codes, the back receivers' locks, the rates and MNP's agreed ones, the reversals, the end); a caller with CM or AA gets the report it gets without `-H`; `-X` with `-H`: HST through the V.42 XID offered too (`V90M_OPT_HST_XID`), and with `-F` the `hst-xid:` report (docs/testing.md) |
| `replay-proof.sh` (`make replay-proof`) | the private recordings (`RECS`, default `/home/georgica/sync-build/live-050`, 106 of them, never in the repository) through `v90m-replay` in eight flag sets (`""`, `-9 -Q`, `-x`, `-x -9 -Q`, `-K`, `-K -9 -Q`, `-H`, `-H -X`; `-Q` takes no V.92 QC1a and `-K` is 0.7.1's K56flex CL, as the recordings were answered: the sets are still named `k56`, and `diff REF` gives a REF from before 0.7.2 `-k`): trace, decided bits (`-b FILE`) and exit code of each run hashed against `test/golden/replay.sha256`; `check` stops at once on a set the manifest has no lines for (`record` it first); `record` writes it, `diff REF` compares this tree's outputs with the tool built from git REF's, in the sets REF's own proof has; `V90M_NO_RECS=1` skips |
| `verify.sh` (`make verify`) | per commit, seven stages at once, one line each: host `check`, `golden.sh check` and `split-check.sh`, `replay-proof.sh check`, `bench-hashes.sh check`, `check-ubsan`, the armv7hf short suite (less `ports-slow.txt`) and the same for aarch64be (big-endian) against the host's `-DTEST_FORCE_SHORT` set (`short-cmp.sh`), `check-fixed` and `check-symbols`; then `VERIFY PASS (S s)`; logs in `build/verify/log` |
| `verify-phase.sh` (`make verify-phase RECS=...`) | the release proof (hours; `docs/history/audit-0.6.md`): armv5 `check-arm`, `check-ports.sh` over every target (whole suites on host gcc, armv5, s390x, riscv64, QUICK on the rest; every target gates, m68k included), the armv7hf short suite in full, the benches' hashes host against qemu, the `cost-*` counts into `build/costs.txt`, `crd-scan`; then `VERIFY-PHASE PASS` |
| `golden.sh check\|record BUILD` (`make golden`, `make golden-record`) | every test program's output (`make check PAR=N`'s logs, filtered by `out-filter.sh`) against `test/golden/out/<dir>/<program>.txt`; a golden file is re-recorded only when a change explains it, and the commit says which and why (`docs/testing.md`) |
| `bench-hashes.sh check\|record` (`make bench-hashes`) | the benches' transmit and received-bit hashes on the host against `test/golden/bench.txt` (`check` stops at once on a `JOBS` line the file has no hashes for) |
| `out-filter.sh` | a test program's output without the lines that measure the host (CPU and wall time, structure sizes): what `golden.sh` and `check-ports.sh` compare |
| `short-cmp.sh HOSTBUILD TARGETBUILD [SKIPFILE]` | a target's `check-arm` outputs against the host short set's, program by program (a split program's cases joined); runs the host short set itself when HOSTBUILD has none (CI); a program the target did not run fails unless SKIPFILE lists it |
| `check-fixed.sh` (`make check-fixed`) | each library object's undefined symbols against an allowlist (integer helpers, mem*): no soft-float helper, no libm, malloc/free only in `api/v90modem.o` |
| `split-check.sh [BUILD]` (in `make verify`) | each program of `SPLIT_TESTS` (run case by case on ARM: `prog --cases`, `prog N`): its cases one after another print what the whole program prints |
| `v90m_fields.c` (`make build/v90m-fields`, not installed) | what the caller of a recorded call sent, field by field: the answering modem run as `v90m-replay` runs it, the library's V.21 and Phase 2 receivers on the caller's signal, the caller's level per state; each sequence's bits rebuilt with the caller's builders and compared (`docs/history/PROGRESS.md`, "realcheck") |
| `rec_orig.c` (`make build/rec_orig`, host only) | a simulated call of the library's caller recorded at the answerer in the format above, the answerer set up as `v90m-replay` sets it up: `v90m-fields` reads it as it reads a real one; `rec_orig v34 OUT ec` with V.42 on both sides, for `v90m-replay -F` (`test/fixtures/replay-opts.sh`) |
| `trace.c`, `trace.h` | the replay's report: the trace hooks of the modem (built with `-DP34D_TRACE`) and the lines printed per phase; v90d's server replay prints the same |
| `rec_v90.c`, `rec_v34.c` | record a simulated call (`make bench-v90`, `make bench-v34`) |
| `rec_hst.c` (`make build/rec_hst`, host only) | a simulated HST call (sim/hstcall calling our answerer through the public API, MNP up, the retrain to 14400, then SECONDS of data both ways) recorded at the answerer in the format below; the answerer run in 10 ms blocks by `rig/hst_side.h`, as `rig/bench_hst -c` replays it (`make bench-hst`, `make cost-hst`, the `hst` line of `bench-hashes.sh`); `v90m-replay -H` follows it until the endpoint starts. Options for the real line's corners: `-e ERL` our echo, `-b DBM0` the back channel's level at us, `-n DBM0` noise, `-p 300` the back channel's speed, `-r SEED`, `-x DB@MS` a lasting level step of the caller's signal MS ms into data at 14400 (it then prints the back receivers' losses of lock and relocks, the end if any, the octets received per second) |
| `rtp2rec.py` (host only, Python 3) | a pcap or pcapng capture's two G.711 RTP directions (RFC 2198 redundancy over G.711 too) as a recording in the format below, for the HST evidence tapped at an ATA (R1, R2): `--list` the streams, `--sent ADDR:PORT` the answering modem's (else the one with the answer tone), `--from`/`--to` seconds; lost packets are silence and counted; `--self-test` checks it on captures it makes itself. It writes only the file it is given |
| `g711_path.py` (host only, Python 3) | whether an RTP stream's G.711 payload passed a path octet for octet, from one capture holding both ends or from two (where it entered, where it left): below, "Proving a path transparent" |
| `ab-run.sh A B` | two builds compared on the same faults: each trial of `bearer-trial` (MOD PROFILE SEED) run on A and on B, alternately (A then B, B then A), over `-s` seeds, `-p` profiles, `-m` modulations (`-r` rounds, `-x` more arguments); each arm's passes with a 95 % Wilson interval, the passes per modulation and profile, the trials where the arms differ, McNemar's exact two-sided p and a verdict (B better or worse at p < 0.05, or no difference shown). An arm is a program, a build directory with `bearer-trial`, `.` (this tree), or `git:REF` (the tree at REF from `git archive` under `build/ab/`, its library built there and this tree's harness linked against it, so that a base from before the harness works). The trials' lines in `build/ab/trials.txt` |
| `bearer_trial.c` (`make build/bearer-trial`, host only) | one call of this library's modems over a packet bearer with one of `sim/impair`'s profiles (`test/bearerrun.h`): `bearer-trial [-s SECS] [-f FIRST] [-g PERMILLE] [-o OPTIONS] [-n RMS [-b MS]] MOD PROFILE SEED`, one line (PASS or FAIL, up or LOST, the share delivered right, the restarts, the bits, each end's rate at the end); `-n` adds a burst of noise heard by the answerer 5 s into data (0.9.0, #31). The share is of what the rates at the end would carry: a trial that ends at a higher rate is held to more. Exit 0 for a pass, 1 for a fail; the trial of `ab-run.sh` |
| `ber_v90.c` | bit error rate of V.90 over the simulated line |
| `qprof.c` (`make prof-v90c`, `make prof-v92c`, host only) | ARM instructions per tick and per function, from qemu's log of a bench run with a mark before every tick (`rig/bench_v90c -t`) |
| `hot-check.sh` (`make check-hot`, host only) | whether every function that takes time in some 10 ms of a V.34, V.90, V.92 or x2 call answered (with V.42), or of a V.34 call made, is marked `V90M_HOT`: `rig/bench_hot.c` under qemu, `qprof -peak`; `hot_section.h` is the mark it builds with (docs/testing.md) |
| `capinfo.py`, `spec.py`, `hdlc.py` | a recording's level per 200 ms; its strongest spectral lines; the HDLC frames in a bit dump |
| `gen_*.py` | generators of the constant tables in `modem/` |
| `gen_hst_tabs.py` | `modem/hst_tabs.[ch]`, HST's tables: the back channel's phase steps (the firmware's constant), its transmit pulse, the receivers' matched filter read from it, and the band-pass filters (our own design, named in its header) |
| `hst_scan.c` (`make build/hst-scan`; `make hst-scan RECS=...`, host only) | what is on each side of a recorded call (v90m-replay's formats, or `-w` a 16-bit WAV at 8000 or 16000 Hz): each channel's tones (frequency, start, length, level) and silences; `-b`: HST's back-channel detector (`hst_det`) over what the answerer heard, each detection's time (and its distance from the end of our answer tone), then the receiver of that speed: the preamble's length and the HDLC frames as headers and parameters only (an LR's parameters, an LT's N(S) and length, never its data). `make hst-scan` runs `-b` over every recording: none of them is an HST call, so a detection is a false one (exit 1). `-f`: the forward channel on each side, through HST's forward receiver at each rate code: each training's segments by the statistics of the decided points (AB, CD, TRN, data) with their starts and lengths in symbols, the data's constellation (the code that decodes it best: its points and rate), and how the receiver left it; exit 1 when a training was heard |
| `v32_scan.c` (`make build/v32-scan`; `make v32-scan [RECS=... CALLED=1]`, host only) | V.32bis's start-up on each side of a recorded call (v90m-replay's formats, or `-w` a 16-bit WAV; `-a` A-law; `-c`: we were the caller), read with our own receiver (`v32rx_t`) and a sequencer like `v32_call.c`'s: per side the 1800 Hz tone or AC and its phase reversals, S and S-bar and TRN trained (with the error), each rate signal (R1, R2, R3, the rate signal after a retrain, E) as `0xHHHH, B0..B15 <16 bits>, rates <list>, B13 x, B14 y`, what E names, the descrambler's state at E's end and the last 4800 bit/s state, the number of points after E, and `-b N`: from E on, the first N symbols predicted from that state (scrambled ones: the scrambler, Table 1's differential coding and the trellis encoder run forward from what the receiver saw) against the points received (how many within 0.6 units, how many with the predicted label), and `-p CSV` every point with its predicted one (`-m N` caps it). Made for V.32terbo's bench captures (issue #42): the unknown rate-word bits and the unknown E words print as they are, an E that names no rate we know says so and the points after it are still listed. `-r R` (rate index; 5 and 6 are 16800 and 19200, which V.32bis has no table for): the equaliser and carrier frequency frozen at E and the far end's points analysed at that rate, as `docs/v32terbo-spec.md` describes: where the scrambled ones end, how each coding hypothesis predicts a label seen again, each label's point (from the ones, HDLC flag runs, the quarter-turn rule, the trellis), the data decoded with that map (trellis breaks, flags, frames with a good FCS), the lattice and the radial warp; `-M CSV` writes the map (label, Y0, Y1Y2, Q3..Qn, x, y, source, sightings, lattice site, warp point); `-d FILE` the data bits (our receiver's in its data mode, and those `-r` decodes). `-t`, which `make v32-scan` and `make check` run: a simulated V.32bis call (library answerer against `sim/v32call`), each direction scanned, the words and the predicted points checked against typed-in values; `-r 4` on the same call (the map must be V.32bis's 14400 table, unwarped); `-r 5` and `-r 6` on synthetic terbo-like signals (exit 1 on a failure). With `RECS=<dir>` `make v32-scan` prints the rate-signal lines of each `*.raw` in it |
| `qc_scan.c` (`make qc-scan RECS=<dir>`, host only) | V.92's QC1a (Table 2) in what the answering modem heard in recorded calls (`*.raw`, `*.raw.xz`): the modem's V.8 receiver with Quick Connect offered, started as `v90m-replay` starts it, and the tracker over the whole heard side; each QC1a with its time and information octet, then a count. Real V.92 callers send one: exit 0 with or without a hit, 2 on a file it cannot read |
| `v8bis_scan.c` (`make v8bis-scan RECS=<dir>`, host only) | V.8bis frames with a good FCS in what the answering modem heard, on both V.21 channels: K56flex's, an MS for V.8 (with or without ACK(1) asked for), or other; a recording with an MS for V.8 that asks for ACK(1) replays otherwise from 0.7.4. Exit 0 with or without a hit |
| `gen_x2_banks.py` | `modem/x2bank.c`, x2's level banks, from D-Modem's published values (its `dsp/x2_tables.cpp`, kept outside the repository; the numbers only, `docs/limits.md` "Included tables (x2)") |
| `x2_pad.c`, `x2_pad.h` (host only, tested by `build/test_x2_pad`) | x2's pad octets: the octet the server sends so that the client receives a given level behind a 3 or 6 dB digital pad (`docs/history/x2-facts.md`, "Pads") |
| `k56enc_dump.c` (`make k56-dump`, host only) | K56flex's data encoder on the oracle's pipeline at every rate, pad and robbed mask: `build/k56dump/r<R>p<PAD>m<MASK>.{oct,bits}` for SM56's decoder harness outside the repository (`docs/history/k56-facts.md`, "Oracle") |

## The call recording format

A recording holds, for every 10 ms (80 samples) of a call, what the codec
received from the line and what it sent, in that order:

- **companded**: 80 octets heard, then 80 octets sent: G.711 codewords
  (mu-law or A-law, as the line was). 160 octets per block.
- **linear receive**: the file starts with the 8 octets `V90DLIN1`; then per
  block 80 heard samples as little-endian signed 16-bit values on the scale
  of V.90 Table 1 (what `v90m_g711_decode` gives for a codeword), then 80
  codewords sent. 240 octets per block.

The recording starts before the call is answered (v90d records from
off-hook); the replay finds the answer tone in what was sent (the first
sound after 200 ms of silence) and starts the modem so that its own answer
tone begins at that moment.

A host that is linear both ways (`v90m_process_linear`, as audiosocket-modem
is behind Asterisk's AudioSocket, which does the G.711) is replayed with
`-W`: a linear receive recording, whose sent codewords are what Asterisk
put on the line.

A recording that starts at the answer tone, with no silence before it (the
replay's search needs 200 ms of it), is played with `-s SAMPLE`: the modem
starts at that sample (0-based, in samples of the heard stream) and the
times in the report stay the recording's (with `-k`, the alignment after
V.8bis is skipped). `-l` takes decimals (`-14.4`), to 0.01 dB; a bad value
for either exits 2 with the usage message.

K56flex: `-k` offers it as the library does from 0.7.2 on (our CL's
version octet 0x43, versions 1 and 2; a version-1 selection declined),
`-K` as 0.7.1 did (0x42, version 2 alone, every selection acknowledged:
`V90M_OPT_K56_V2_ONLY`), and `-1` acknowledges a version-1 selection
(`V90M_OPT_K56_V1`). A call recorded from a host running 0.7.1 or earlier
replays with `-K`: with `-k` the replay's CL is one bit longer and its
transmit parts from the recording there.

For the replay to follow the call, the modem must be set up as the recording
modem was (level, modulations offered, rate ceilings, V.92): what it hears
contains the echo of what that modem sent. The replay's last line counts the
samples where its transmit differs from the recording's; 0 until data mode
(where the data were the recording modem's own) means it was set up right.

### Replaying V.34 startup

Match the recording host's V.8 offer and MP settings. For example, a
linear host offering V.23 and V.FC with V.90 disabled and the V.34
transmit cap enabled can be replayed with

```sh
build/v90m-replay -W -V -C --v23 --v34-tx-cap -r 3963 -u 48000 -s 0 startup.cap
```

Use the host's transmit RMS for `-r` and upstream limit for `-u`.
`--v23` adds V.23 to the V.8 menu. `--v34-tx-cap` limits the answerer's
offer to the caller's INFO1 projection and prints the projection, the
caller's MP request and whether the limit applied. A different answer
can change the echo that reaches the receiver during B1. Check the
first differing transmit sample against the real length of the recording,
excluding any silence padding in the last block.

## Proving a path transparent

A modem call over VoIP works only where every G.711 octet one end sends
reaches the other unaltered: no transcoding, no packet loss concealment or
comfort noise in place of audio, no echo canceller or level change, no
playout that drops or repeats samples. `g711_path.py` checks that from
captures of the RTP stream where it enters a path and where it leaves it
(both in one capture, as on an SBC with both legs, or one capture each):

    tools/g711_path.py --list in.pcap                     # the streams
    tools/g711_path.py in.pcap out.pcap                   # A from the first, B from the second
    tools/g711_path.py --a 10.0.0.1:5004 both.pcap        # one capture: A by its source
    tools/g711_path.py --a ssrc=a5a5 --b '10.0.0.9:7000>10.0.0.2:6000' both.pcap

Reads pcap and pcapng as `rtp2rec.py` does (Ethernet with VLAN tags, Linux
cooked, raw IP, loopback; IPv4, IPv6). Each stream goes on a timeline by its
RTP timestamps (wrapping), its sequence numbers counted for lost, repeated
and reordered packets, its payload types listed with each change: PCMU (0)
and PCMA (8) are G.711, RFC 2198 over G.711 gives its primary block (a
redundant block fills a lost packet), comfort noise (13) and anything else
is not G.711. The two timelines are lined up by content (timestamp bases,
SSRCs and packet sizes may differ: a gateway re-packetising 20 ms into
10 ms is transparent if the octets are the same), then compared sample by
sample; where they stop matching the audio is looked for again within
`--slip` samples (100 ms), and a new alignment is reported as a slip. A
stream in the other law is turned back through the linear value to line
it up, and reported as a law change.

The verdict: `TRANSPARENT` (exit 0), every G.711 octet of A that B carried
arrived unaltered at one alignment and in the same law, with the samples
lost on the way counted (a loss is not an alteration, but say how many);
or `NOT TRANSPARENT` (exit 1) with what was found: octets altered (the
first five shown with their time), slips, the law changed, comfort noise or
another payload where A had G.711. Exit 2: a usage error, or no two streams
with the same audio. `--self-test` builds captures with each of these
(other packet sizes and timestamps, two captures, losses, RFC 2198; and as
negative controls one octet altered, one sample dropped, A-law, comfort
noise) and checks each verdict; `make check` runs it. It reads the
captures and writes nothing.
