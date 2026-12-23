# Audit 4 (after 0.9.10): findings, figures and what is left

The owner asked on 2026-12-23 for "an audit refactor and optimize on the
latest code". It read what was new since audit 3 (audit-0.9.8.md): the fax
library, 0.9.9 and 0.9.10. Base 50bd8025, put on efa3861e at the end. All of it is simulation on x86-64;
nothing was run or counted on ARM.

## Findings

Each of these was reproduced, and each fix but the last has a test that fails
without it.

| What | Where | Since |
|---|---|---|
| a loud burst of 10 to 20 ms ends a good call | `modem/linegone.h`, V.32bis calling's `pw_data` | 0.9.10, V.32bis calling before |
| noise of 200 ms or more: no retrain, garbage (V.90) or the end (V.34) | `v34up_watch` | 0.9.9 |
| LAPM: a second break lost or misplaced while the first is unread | `v42/v42_lapm.c`, `v42/v42.c` | always |
| MNP5: old data after our own destructive break (EC-8) | `v42/v42.c` | always |
| LAPM: no REJ with a receive window of 127 | `v42/v42_lapm.c` | 0.9.9 |
| fax: over V.34 a repeated MCF confirms a block that never came, and nobody notices | `fax/t30.c` | not released |
| fax: V.34's control channel does not start with a far end at -3 dBm0 or louder | `fax/fp34_cc.c` | not released |
| fax: a stop shortly after a good page cuts its confirmation | `fax/t30.c` | not released |
| fax: a document our own program cut short ends as done | `fax/t30.c`, `fax/v90mfax.c` | not released |
| fax: CRP before any answer brings a frame of number 0, or an old MCF | `fax/t30.c` | not released |
| fax: the API's two structs could not grow | `include/v90mfax.h` | not released |
| fax: a refused picture still costs all its decoding | `fax/v90mfax_pic.c`, `fax/t44.c` | not released |
| `fax_pipe` confirms a page it could not write | `examples/fax_pipe.c` | not released |

Tried and found sound: the fax decoders with 280,000 damaged pages (124,000 of
them under ASan and UBSan), 6,000 T.30 sessions with frames lost, late, damaged
and repeated, the fax pumps with 120 hostile signals under the sanitizers (which
found the -3 dBm0 fault), V.42 with 8,000 hostile calls.

## Figures

Instructions, x86, callgrind, output the same:

| | before | after |
|---|---|---|
| V.32bis, a recorded call | 159.2 M | 138.3 M |
| V.92 answering, a recorded call | 382.4 M | 366.5 M |
| V.34, a recorded call | 401.3 M | 397.2 M |
| fax, receiving a V.17 call, a sample | 1673 | 1157 |
| JBIG, a letter page at 200 dots an inch, coded / decoded | 199 / 197 M | 82 / 77 M |
| JPEG in colour, the same | 1783 / 2002 M | 1146 / 1027 M |
| T.43 in colour | 6323 / 7508 M | 3430 / 3665 M |
| T.44 | 2276 / 2199 M | 1264 / 1228 M |

## Refactors

The fax page coders have a file of their own (`fax/v90mfax_pic.c`). The
recorders' and benches' 21 Makefile rules are two templates, and cost-v90c and
cost-v92c one recipe. A deleted source leaves the archives.

## Left open

- V.32bis can stay deaf after noise and deliver garbage for 60 s (1 of the 80
  calls; 0.9.8 the same).
- V.32bis answering: a lasting drop of the line by 16 dB ends the call after
  2.6 s (0.9.10); without the line's watch it retrained.
- V.42: a far end that answers polls and acknowledges nothing (EC-L1) ends the
  link after 11.8 s; a retrain first might save it.
- Fax: a sender that gives each page the same page number loses all but the
  first of one block; a page repeated after two lost answers is called the
  next one; HDLC goes out bit by bit (some 10 % of a V.34 sender).
- V.32bis has no line in test/golden/costs.txt.
- test/golden/abi-fax-arm.txt was worked out by hand from the reserved
  members (no ARM compiler here): `make abi-record-arm` says whether it is
  right.
- `fax/t45.c` is still in no library.
- `v90m_phase2_t` aside, nothing in the modem's API grew since 0.9.0:
  the open question of 0.8.32 is settled by the explicit SONAME and check-abi.
