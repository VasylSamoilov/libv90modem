# Audit 3 (for 0.9.8): findings, figures and what is left

The owner asked on 2026-12-20 for "a full audit refactor and optimize"
once the V.90 retrain fix of #160 was in. The audit read 0.9.7 plus that
fix (2b0a5da1); the branch is `audit3`.

## How it went

- **Six audits, one per area,** each with reproducers: the answering modem's
  call control and start-ups (ANS-), the calling modem (CALL-), V.92's
  digital engine with the PCM and V.34 cores (PCM-), the other modulations
  (MOD-), error control and the public API (EC-), and cost, structure,
  build, tests and docs (CPU-, BLD-, REF-).
- **Fixes, each with a test that fails without it,** then a review by someone
  who had not written them, with programs, lines and noise seeds of their
  own. What a review found was fixed and reviewed again.
- **Refactors and CPU work** with the same output: golden files, replays and
  the decoders' state compared step by step.

All of it is simulation unless a line says otherwise.

## Findings

The thread through most of them: a modem in the middle of a start-up or a
retrain listened for one signal only, and one lost packet, or a far end that
asked again, ended the call. The Recommendations order a retrain there.

| # | Finding | Now |
|---|---|---|
| ANS-1, 2, 4 | V.90 answering did not hear the caller's retrain request in Phase 3, nor did the V.34 modem a V.90 caller may choose | heard (6e1cde99) |
| ANS-3, 5 | Phase 3's limits ended the call where V.90 9.3.1 has a retrain | a retrain, 3 in a row at most |
| ANS-6, ANS-R1, R2 | V.34's Phase 3 hears no retrain tone and books the retrain as ours; two refactors | open |
| CALL-01 to 04 | V.90 and V.92 calling: a lost INFO1d, a lost reversal before L1, a Phase 3 or 4 that fails, no rate that fits, each ended the call, some with a wrong end code | a retrain each, and true end codes |
| CALL-05 | V.34 calling does not hear the answerer's Tone A in Phase 3 | heard in `DX_P3_WAIT_S`; open in `DX_P3_RX`, `TX` and `J` |
| CALL-06 | the caller's retrain after a lost INFO1a came after our answerer had given up | waited for 1 s longer |
| CALL-07 | V.92 calling: our cleardown sent 12 symbols of TRN2u, not 2400 | sent whole |
| PCM-1 | V.92 answering: 20 ms lost on the caller's way to us cost 4000 bit/s or V.92 itself | the rate stays |
| PCM-2, 3 | one fault in a renegotiation or in the start-up after a retrain gave V.92 up | one more try in a call that has had V.92 data |
| PCM-5 | the caller's Tone A in place of Ru went unheard for some 6 s | answered in 0.1 s |
| PCM-4, PCM-R2 | good data can be retrained as garbled (docs/limits.md); a refactor | open |
| MOD-1, 2 | V.32bis: a retrain asked for again was not heard, and one failed step ended the call | heard; three in a row and 60 s at most |
| MOD-3 | x2 answering: the client's Tone A in a retrain's training | answered |
| MOD-4 | K56flex calling: a damaged MP' of the server's | its E stands for it |
| EC-1 | T400 and the establishment timers ran while the line was stopped | they stand still |
| EC-2 | acknowledged data was lost at the link's end with a slow reader | readable until it is read |
| EC-3 to 7 | the ABI check missed 38 enumerators; MNP5's permission lost on linking; `v90m_process_*` from a callback; two gaps in the docs | fixed |
| BLD-1 to 12 | docs that refused what the code does, checks that passed without checking, stale ARM benches | fixed; no check passes any more without having checked something, in the 12 cases found |

Two more came out of the reviews and the work on MOD-1:

- **V.32bis calling, a short S.** After a round trip measured short, the
  caller's S in a repeated retrain was too short and the call waited out 10 s.
- **V.32bis calling, group delay.** Where 600 and 3000 Hz arrive 0.83 ms or
  more apart the caller missed the answerer's reversal and never started.

## Figures from the simulations

| What | Before | After |
|---|---|---|
| calling, one disturbance in the start-up or in data, 640 calls: carried on | 487 | 640 |
| V.92 answering, a line that loses packets again and again: the rate kept, of 44 | 17 | 44 |
| V.92 answering, 176 calls with a second fault: ended in V.90 | 106 | 34 |
| V.32bis, a second request in a retrain, 3,580 calls: lost | 84 to 93 % | 1 call |
| the same at 800 ms round trip: over 20 s, normal and strong echo, of 700 | 89 and 79 | 3 and 23 |
| V.32bis calling, 3,000 random lines with group delay, echo or noise: started | 1,985 | 2,591 |

The last two rows' "before" is this branch before the two fixes above, not
0.9.7. The one call lost has strong echo and 800 ms round trip: two round
trips in a row were measured far too long.

What got slower, on purpose: a call that cannot succeed takes longer to say
so (a V.90 or V.92 caller whose answerer is gone as Phase 3 begins: 13 s for
5 s; V.32bis in a retrain: 12 to 20 s for 10 s), and a line that carries no
V.92 any more gets to V.90 after 21.3 s for 13.3 s.

## Refactors

One copy now of: the resync rules (`modem/resync.c`), the add-compare-select
of V.34's and V.92's decoders (`v34_acs`), V.90's and V.92's sequence writer
and reader, V.FC's cleardown symbols and lost-carrier watch, the sine lookup
and `phase_inc`. `v92_info` moved to the tests, the only place that used it;
functions nothing called are gone.

## CPU

The counts are in README.md, "Memory and CPU", and docs/limits.md, "CPU".
The savings: x2's 64-state decoder compares its paths in packed words, the
V.92 decoder's slice is made once and its residue classes are looked up for
the winning pairs only, V.32bis's trellis decoder finds a subset's nearest
point on its grid, the V.90 receiver's channel estimate takes one product a
tap, and divisions go by a reciprocal.

V.42 without compression costs 0.9 % more than in 0.9.7: what keeps
acknowledged data readable after the link's end (EC-2). Accepted.

## The gates

`tools/cost-check.sh since [REF]` counts this tree and the last release with
one compiler and the same benches; a nightly CI job runs it.
`tools/test-check-tools.sh` breaks the check scripts on purpose and expects
each to fail.

## Left open

- **A lost packet that nothing sees** (V.92 answering, 24000 bit/s up or
  more, hardly any echo): after 20 ms lost or a slip of 4 samples the
  receiver can stay wrong with a good error figure. Error control finds it
  4 to 5 s after we next have something to send. A watch that found it
  sooner also retrained a good, noisy, idle line, and was not merged
  (docs/limits.md).
- V.92 upstream at 25333 and 26666 bit/s goes to V.90 without trying 24000.
- V.92 answering, reasoned and not run: a slip repair that moves back over a
  window's boundary (U-2) or lands in some 190 symbols before Ru (U-3), and a
  missed E2u that waits out its 20 s (U-4).
- V.34 calling: Tone A in the rest of Phase 3 (CALL-05).
- V.32bis: a far end that trains and asks again without end is bounded only
  by the 60 s; one that sends AC for ever after R3 likewise.
- V.32bis: a renegotiation comes out of step in 12 of the 36 directions tried
  on the shaped lines of `test_caller` (bits lost or added; the data after it
  is clean).
- V.42: a far end that answers polls and acknowledges nothing (EC-L1); our
  destructive break leaves old MNP5 data (EC-8); a lost break in LAPM.
- The refactors REF-3 and REF-6 to 8, and CPU-6.
- The Makefile's source lists are wildcards: with a source deleted, the old
  archive counts as up to date until `make clean`.
