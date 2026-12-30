# API reference

The authority is [`include/v90modem.h`](../include/v90modem.h): every
field and function is commented there with the roles it applies to and
its error returns. This page groups the same content by topic and adds
nothing the header does not say, except where it names another source.
The API is not stable before 1.0; any 0.x version may change it
(`CHANGELOG.md`).

Rules the library keeps: C99, fixed-point arithmetic in the signal path,
no memory allocation after `v90m_create()` / `v90m_ec_create()`, no global
state (any number of modems in one process, one thread per object at a
time). Callbacks (`getbit`, `putbit`, `on_event`) are only ever made from
inside `v90m_process_*()` on the calling thread.

What a callback may do to the modem that calls it: `v90m_retrain`, `v90m_renegotiate`,
`v90m_cleardown`, `v90m_get_state`, `v90m_get_stats`, `v90m_get_diag`,
`v90m_get_v34_cap`, `v90m_get_restarts`, `v90m_get_k56`, `v90m_get_qc`,
`v90m_get_data_end`, `v90m_get_negotiation`, `v90m_get_x2`, `v90m_get_x2_refused`, `v90m_get_status`, `v90m_get_phase2`, `v90m_get_line`, `v90m_get_mp_snr`, `v90m_v90_transparent`, `v90m_get_echo`, `v90m_get_vfc`, `v90m_get_vfc_start`, `v90m_get_v32_start`, `v90m_get_step`, `v90m_get_decision`, `v90m_get_conn`, `v90m_link_report`, `v90m_spec_attach` to detach (both NULL) (and anything on another object: every `v90m_ec_*`, `v90m_async_*` and `v90m_spec_*` function).
`v90m_reset` and `v90m_process_*` return `V90M_ESTATE` and change nothing
(the sample under way is not done yet). `v90m_destroy`
takes effect at the end of the sample under way: no event after it, the
rest of the block is silence (linear 0, mu-law 0xFF, A-law 0xD5), the
modem is freed (when it came from `v90m_create`) and `v90m_process_*`
returns `V90M_OK`. After a `v90m_destroy` from `getbit` or `putbit` the
rest of that sample still calls `getbit` and `putbit` with the host's
`user` pointer: free the user object (a `v90m_ec_t`, a `v90m_async_t`)
only after `v90m_process_*` returns, and never from a callback of a modem
that goes on. `v90m_init` on the modem's own memory is not allowed.

NULL: every function checks the object it is given (and the struct that
`v90m_get_state`, `v90m_get_stats`, `v90m_get_diag`, `v90m_get_v34_cap`,
`v90m_get_restarts`, `v90m_get_k56`, `v90m_get_qc`, `v90m_get_data_end`,
`v90m_get_negotiation`, `v90m_get_x2`, `v90m_get_x2_refused`, `v90m_get_status`, `v90m_get_phase2`, `v90m_get_line`, `v90m_get_echo`, `v90m_get_vfc`, `v90m_get_vfc_start`, `v90m_get_v32_start`, `v90m_get_step` and `v90m_ec_get_status` fill): with
NULL a function returning `int` returns `V90M_EINVAL`, one returning
`size_t` or `unsigned long` 0, a `void` one does nothing. Except those
called for the line's bits, `v90m_ec_tx_bit`, `v90m_ec_rx_bit`,
`v90m_ec_tx_bits`, `v90m_ec_rx_bits`,
`v90m_async_getbit` and `v90m_async_putbit`: their object must not be
NULL. The three that read as yes or no give for NULL the answer that ends
a wait on them: `v90m_ec_tx_idle` 1 (nothing is owed), `v90m_ec_tx_busy`
and `v90m_ec_get_break` 0 (up to 0.7.7 all three returned `V90M_EINVAL`,
-1, which is true in C). A NULL buffer with a
length above 0 is refused the same way: `v90m_process_*` return
`V90M_EINVAL`, `v90m_ec_write`, `v90m_ec_read`, `v90m_async_write` and
`v90m_async_read` return 0 and move nothing, and `v90m_ec_get_break` with
`opt` or `len10ms` NULL returns 0 and keeps the break for the next call.

## Version

| | |
|---|---|
| `V90M_VERSION_MAJOR`, `V90M_VERSION_MINOR`, `V90M_VERSION_PATCH` | the header's version: 0, 10, 7 |
| `const char *v90m_version(void)` | "0.10.7": the version of the library linked in (may differ from the header) |

## Error codes

Negative returns.

| | value | meaning |
|---|---|---|
| `V90M_OK` | 0 | |
| `V90M_EINVAL` | -1 | a NULL or misaligned argument, or a configuration value out of range |
| `V90M_ENOTSUP` | -2 | a combination not implemented in this version: V.92 without V.90; x2 or K56flex without V.34; answering Bell 212A without V.22; calling, no modulation the calling role has |
| `V90M_ENOMEM` | -3 | create could not allocate, or init was given too little memory |
| `V90M_ESTATE` | -4 | not possible in the present state of the call |

## Lifecycle

| | |
|---|---|
| `void v90m_cfg_default(v90m_cfg *cfg)` | answering, the default modulations, `tx_level` 3000, `echo_delay` -1, the rest 0 or NULL |
| `v90m_t *v90m_create(const v90m_cfg *cfg, int *err)` | one modem; the only allocation the library makes for it. NULL on failure with `*err` (`err` may be NULL): `V90M_EINVAL` (cfg NULL or a value out of range), `V90M_ENOTSUP`, `V90M_ENOMEM`; `V90M_OK` otherwise |
| `size_t v90m_mem_size(void)` | octets `v90m_init` needs |
| `v90m_t *v90m_init(void *mem, size_t len, const v90m_cfg *cfg, int *err)` | the modem in memory of the caller's, at least `v90m_mem_size()` octets, aligned for any type; nothing is allocated, and `v90m_destroy()` frees no memory but still ends the call and releases any linked HST endpoint. Errors as `v90m_create`, and `V90M_EINVAL` for mem NULL or misaligned, `V90M_ENOMEM` for len too small |
| `int v90m_set_legacy(v90m_t *m, v90m_conn mode)` | Before the first sample select `V90M_CONN_V22` with only `V90M_MOD_V22`, or `V90M_CONN_V32` with only `V90M_MOD_V32BIS`. `V90M_CONN_BELL212A` needs both V.22 and Bell 212A enabled: the answerer sends the Bell tone at once, the caller takes Bell 212A or V.22 at 1200 bit/s, whichever tone it hears, and sends no V.8 menu. `V90M_CONN_BELL103` needs only Bell 103 enabled: the answerer sends its 2225 Hz mark at once. Returns `V90M_OK` on success, `V90M_EINVAL` for NULL or an incompatible offer, or `V90M_ESTATE` after startup. Reset clears the selection. |
| `int v90m_set_v34_precoding(v90m_t *m, v90m_v34_precoding mode)` | Answering, before the first sample: what V.34 does when the caller's MP asks us to precode. `V90M_V34_PRECODING_ON` (the default, and what V.34 asks): with the caller's coefficients, at every rate. `V90M_V34_PRECODING_OFF`: the coefficients are ignored, which V.34 does not allow; for a caller that fails with precoding. `V90M_V34_PRECODING_28800`: as ON, but at 3429 baud such a caller is sent 28800 bit/s at most for the whole call (rule `precode_cap`), for the Trust Communicator 28K8 of #133. `V90M_OK`; `V90M_EINVAL` for NULL, a calling modem or another value; `V90M_ESTATE` after start-up. Reset restores ON |
| `int v90m_set_bit_groups(v90m_t *m, v90m_getbits_fn getbits, v90m_putbits_fn putbits)` | (`V90M_HAS_BIT_GROUPS`) V.34 data by groups of 1 to 32 bits, which costs less than a call for every bit: `uint32_t getbits(void *user, int n)` in the place of `getbit`, `void putbits(void *user, uint32_t bits, int n)` in the place of `putbit`, the first bit in time in bit 0, with `cfg.user`. Every other modulation goes on with `cfg.getbit` and `cfg.putbit`. The lengths of the groups carry no meaning. Either may be NULL: bit by bit. At any time, also from a callback. `V90M_OK`, or `V90M_EINVAL` for NULL. Reset takes both away |

| `int v90m_set_v34_symbol_rates(v90m_t *m, unsigned on)` | Either role, before the first sample: V.34's optional symbol rates 2743 and 2800 (V.34 Table 1; 4800 to 26400 bit/s, Table 8), both off as created. `on`: `V90M_V34_SR_2743` (1), `V90M_V34_SR_2800` (2), either or both; 0 turns both off. Our INFO0 then says those rates (Table 14 bits 12 and 13), and Phase 2 takes one where the far modem has it too and the probing projects more for it than for 2400, 3000, 3200 and 3429: a line that ends between some 2900 and 3200 Hz. V.90's, V.92's, x2's and K56flex's V.34 upstream is never at them. `V90M_OK`; `V90M_EINVAL` for NULL, other bits, or without `V90M_MOD_V34`; `V90M_ESTATE` after start-up. Reset turns both off. Answering at 2800 was tried in one call with a real modem, 2743 and calling in simulation only ([limits.md](limits.md)). `V90M_HAS_V34_SYMBOL_RATES` says the header has it |
| `int v90m_reset(v90m_t *m, const v90m_cfg *cfg)` | back to the start of a new call (the line went off-hook), same memory, the role and everything else from cfg. `V90M_OK`; or `V90M_EINVAL` (m or cfg NULL, a value out of range), `V90M_ENOTSUP`, or `V90M_ESTATE` (from a callback of m's), the modem left as it was |
| `void v90m_destroy(v90m_t *m)` | NULL is fine; from a callback it takes effect at the end of the sample under way (above) |

Memory bounds for this version, on every platform (they change with the
version; the init functions check the length given):

| | |
|---|---|
| `V90M_MEM_SIZE` | 108 KiB, for `v90m_init` |
| `V90M_EC_MEM_SIZE` | 56 KiB, for `v90m_ec_init` |
| `V90M_ASYNC_MEM_SIZE` | 2048, for `v90m_async_init` |
| `v90m_align` | a union for the alignment: `union { v90m_align a; uint8_t b[V90M_MEM_SIZE]; } mem;` |

## Configuration: `v90m_cfg`

| field | |
|---|---|
| `role` | `V90M_ROLE_ANSWER` (0, the called modem) or `V90M_ROLE_ORIGINATE` (1, the calling modem) |
| `modulations` | `V90M_MOD_*`; default all but V.92, Bell, x2, K56flex, HST, V.23, V.32terbo and V.FC. Either role: at least one (0 gives `V90M_EINVAL`), V.92 only with V.90 and V.32terbo only with V.32bis (else `V90M_ENOTSUP`); x2 and K56flex only with V.34 (else `V90M_ENOTSUP`); HST calling only with V.22 (else `V90M_ENOTSUP`) |
| `alaw` | the codec's law: 0 mu-law, 1 A-law |
| `codec_linear_rx` | answering: 1 = the codec receives in 16-bit linear, with no G.711 quantiser on the receive path (V.92 then designs the upstream constellation without its share of the noise); 0 = the received samples went through G.711, also when handed over as linear values. Calling: unused |
| `tx_level` | transmit RMS outside PCM modes, 16-bit units, 0 .. `V90M_TX_LEVEL_MAX` (16384; else `V90M_EINVAL`); default 3000. From Phase 2 on V.34 and the upstream of V.90, V.92, x2 and K56flex go at 7903 at most, whatever is set above it: that is -6 dBm0, the highest nominal power V.90's INFO0d can state, and their peaks, up to 3.8 times the RMS, then stay under full scale. For the same reason V.22 and V.22bis go at 11000 at most, V.32, V.32bis and V.32terbo at 9000. The other modulations, and V.8 before Phase 2, go at the level set |
| `max_tx_code` | answering, V.90 / V.92: the most downstream power the caller may ask for, -0.5 dBm0 less 0.5 dB per step, 1..31; 0 = 23 (-12 dBm0). Calling: unused (0..31 accepted) |
| `max_down_bps`, `max_up_bps` | rate ceilings, bit/s, >= 0; 0 = none. `max_down` caps what we send, `max_up` what we receive (named from the answering, server side), in V.34, V.90 and V.92, either role: V.92's PCM upstream (up to 48000) under `max_up` answering, `max_down` calling; 33600 holds it at 33333. V.32bis (either role): one rate both ways, under the lower of the two. V.21, V.22, V.22bis, Bell: unused. With x2 or K56flex, `max_up` 1..2399 is `V90M_EINVAL` (their V.34 upstream starts at 2400). HST (answering): `max_down` 1..4799 (under its lowest rate) and HST is not offered, the modem answers as without `V90M_MOD_HST`; from 4800 the call still opens at 9600, and from the retrain after MNP's LRs our forward rate is the best agreed one under `max_down`; the far end's forward channel (after a reversal) is held under `max_up`, at least 4800. A plain MNP agreement (the caller's LR with no HST rate in common) has no retrain: it stays at 9600 for the call |
| `echo_delay` | samples from a sample leaving to its echo starting back (the driver's buffering), >= 0; -1 = measure it in every start-up. Give at most the true one-way buffering: a large over-estimate can make answering V.34 fail (300 samples did in the audit reproducer), while answering V.90 / V.92 / x2 / K56flex clamps it to 1919. Calling V.90 / V.92: -1 measured in Phase 3 as answering measures it (0.8.0; before, -1 was taken as 0), a given value clamped to 1919 (over 202 samples Phase 2's reversals go out late by the difference; see [limits.md](limits.md)); see [line-interface.md](line-interface.md) |
| `getbit` | `int (*)(void *user)`: the next bit to send, 0 or 1. NULL sends idle ones |
| `putbit` | `void (*)(void *user, int bit)`: a bit received. NULL discards received bits |
| `on_event` | `void (*)(void *user, v90m_event ev)`; may be NULL: poll `v90m_get_state()` instead |
| `send_ci` | calling: send CI before the answer tone (V.8 7.1) |
| `user` | passed to `getbit`, `putbit` and `on_event` |
| `k56_shift` | (added in 0.8.0, **experimental**) answering K56flex: our first data symbol this many symbols past the grid of 24 the client counts (from TRN1B's first symbol), 0..23 (else `V90M_EINVAL`, either role); default 0, the grid itself. For a live A/B with a client whose grid is found off ours; the first value to try is 12 (Gough Lui's real server starts its data there, k56-facts.md "The grid from R2"). Calling: unused |
| `options` | (added in 0.8.0) the `V90M_OPT_*` bits in a field of their own: see "Options" below. Default 0; a bit that is no `V90M_OPT_*` is `V90M_EINVAL` |
| `qc_level_db10` | (appended in 0.9.0, **experimental**) answering V.92 Quick Connect: the ANSpcm level, in 0.1 dBm0: -95, -120, -150 or -180; 0 (the default) is -15 dBm0 since 0.9.0 (it was -12, the nearest to our Phase 2 power: -120 gives that back); anything else is `V90M_EINVAL`, either role. Never above what INFO0d allows (`max_tx_code`, -12 dBm0 by default): then the next lower one. `v90m_get_qc` reports the level used. Nothing else changes: not INFO0d, not the power of Phase 2 or of data mode. See [answering.md](answering.md), "V.92 Quick Connect". Calling: ignored. On 32-bit hosts `v90m_cfg` grows 64 -> 68; on 64-bit hosts it stays 88 (a hole after `options`) |

0.8.0 adds `k56_shift` after `send_ci`, not at the end: there it fills a
hole on 64-bit hosts (before `options` was appended, `v90m_cfg` stayed 80
octets and `v90m_mem_size()` unchanged); at the end it would have moved
both. On 32-bit hosts the struct grew 56 -> 60 with it. `user` and the fields after `send_ci` move: rebuild
against the new header (the SONAME changes with 0.8.0).

### Options: `v90m_cfg.options` (0.8.0)

The `V90M_OPT_*` values below are options, not modulations. Up to 0.7
they could only be given in bits 16 and up of `modulations`, and 0.8.0
fills nearly every one of those bits. From 0.8.0 they have their own
field, `options` (`uint32_t`, appended to `v90m_cfg`), with the same
values. The rule:

- New code puts options in `options`, modulations in `modulations`.
- In 0.8 an option is still taken from `modulations` too (0.7 programs
  build and behave unchanged); the two are joined, so an option set in
  either is on.
- `options` takes only `V90M_OPT_*` bits; any other bit (a `V90M_MOD_*`
  among them) is `V90M_EINVAL`. From 0.9.0, with `V90M_OPT_V23_EARLY` in
  0x0010, every one of its 32 bits is an option: the field is full, and a
  `V90M_MOD_*` put there by mistake is read as the option of that bit.
- An option added after 0.8 may be valid in `options` only; taking them
  from `modulations` may end in a later release. `V90M_OPT_NO_V8`
  (0.9.0) is valid in `options` only, in the bit 0x8000 that is free there.
  A V.8 exchange that finds no common mode (a data call) listens for HST's back channel from 0.9.0 when HST is offered and linked ([answering.md](answering.md), "The start of a call").

`v90m_cfg` grows by this field (x86-64 80 -> 88 octets, 32-bit 60 -> 64; over 0.7.7, with `k56_shift`,
80 -> 88 and 56 -> 64; `.so.0.8` is a new SONAME anyway); every other field keeps its offset.

### Modulations: `V90M_MOD_*`

| | value | |
|---|---|---|
| `V90M_MOD_V21` | 0x0001 | |
| `V90M_MOD_V22` | 0x0002 | V.22 and V.22bis |
| `V90M_MOD_V32BIS` | 0x0004 | V.32bis and V.32 (both roles) |
| `V90M_MOD_V34` | 0x0008 | both roles |
| `V90M_MOD_V90` | 0x0010 | answering: the digital (server) side; calling: the analogue (client) side |
| `V90M_MOD_V92` | 0x0020 | with `V90M_MOD_V90` (alone: `V90M_ENOTSUP`): PCM upstream on offer (answering), or asked for (calling); not in the defaults |
| `V90M_MOD_BELL103` | 0x0040 | not in the defaults, either role |
| `V90M_MOD_BELL212A` | 0x0080 | not in the defaults, either role; answering only with `V90M_MOD_V22` (without: `V90M_ENOTSUP`) |
| `V90M_MOD_X2` | 0x0100 | with `V90M_MOD_V34` (without: `V90M_ENOTSUP`), not in the defaults. Answering: x2 as its server, offered on a mu-law line to a caller whose CM offers V.34 and no PCM; see [answering.md](answering.md), "x2". Calling (0.8.0; before, `V90M_ENOTSUP`): x2's client, our own answerer's test peer, on a digital path; see [calling.md](calling.md), "x2 and K56flex" |
| `V90M_MOD_K56` | 0x0200 | with `V90M_MOD_V34` (without: `V90M_ENOTSUP`), not in the defaults. Calling (0.8.0; before, `V90M_ENOTSUP`): K56flex's client, V.8bis as the responding station, our own answerer's test peer, on a digital path; see [calling.md](calling.md), "x2 and K56flex". Answering, experimental: K56flex as its server, offered on a mu-law line in V.8bis before V.8 (every caller then hears our answer tone later: 1.790 s without V.8bis, 3.807 s for a V.8bis caller without K56flex, 3.413 s for a K56flex client, as measured with 0.7.1's CL; 0.7.2's adds 3 to 4 ms to the last two, and a client declined for version 1 hears it 3.420 s later; from 0.7.4 a V.8bis caller whose MS has no K56flex block, leaves the modulation to V.8 and asks for ACK(1) gets it and hears it about 3.46 s later); see [answering.md](answering.md), "K56flex" |
| `V90M_MOD_HST` | 0x0400 | either role (calling since 0.9.0, #66), not in the defaults: HST, U.S. Robotics' asymmetric modem (a fast forward channel and a 450 or 300 bit/s back channel, MNP error control). Calling: needs `V90M_MOD_V22` (else `V90M_ENOTSUP`) and an originator's endpoint with `mnp.enable` linked with `v90m_ec_link_hst` before the first sample; HST through the V.42 XID only, as a Courier calls a Courier. A V.22 answerer's 2250 Hz with no answer tone before it (a Courier answering with HST forced, `ATB1`) starts V.22bis without V.8; on a V.22bis call at 2400 bit/s our XID carries the USR "HST" set (not when `max_down_bps` is under 9600), a response that takes it gets our DM, and the call switches: our carrier off, the far end's forward channel at 9600 (`rx_bps`), our back channel (`tx_bps` 450 or 300), MNP with no LR; `DATA_STOPPED` at the switch, then `RATES` and `DATA_MOVING`. A response without the set gets our SABME: LAPM at V.22bis. The switch not in data within 5 s: `V90M_END_HST_FAILED`. Answering, needs no other bit. Offered only when an MNP endpoint is linked with `v90m_ec_link_hst` before the modem decides (the end of ANSam), and `max_down_bps` is 0 or 4800 and up. A caller that sends neither CM nor AA is listened to for its back channel for 650 ms after ANSam (up to 2 s while 250-500 Hz energy is there): heard, HST (`V90M_CONN_HST`); not heard, V.22bis or V.21 as without HST, that much later. Callers that send CM or AA are answered exactly as without HST. No MNP link within 15 s: `V90M_END_HST_FAILED`. See [error-control.md](error-control.md) for the host's side |
| `V90M_MOD_V23` | 0x0800 | either role, not in the defaults: V.23 FSK, a 1200 bit/s forward channel (1300 / 2100 Hz; 600 bit/s, 1300 / 1700 Hz, in mode 1) and a 75 bit/s backward channel (390 / 450 Hz), start-stop as V.21, no error control; by default the answering end sends forward (videotex); see "V.23" below, [answering.md](answering.md) and [calling.md](calling.md). (Not to be read as `V90M_V8_V23HD`, also 0x0800: that is a bit of V.8's menu in `v90m_negotiation`, a different word) |
| `V90M_MOD_VFC` | 0x4000 | either role, needs no other bit, not in the defaults, **experimental** (issue #43): V.FC, Rockwell's V.Fast Class, at one negotiated rate from 14400 to 28800 bit/s both ways, from our own measurements of a USR Courier (`vfc/README.md`). A caller's 800 Hz heard under our answer tone, before any CM, starts it; any other call goes as without the flag. With it the answer tone carries V.FC's PN and "ROCK" ID (what makes a V.FC caller send its 800 Hz), 11 dB under the tone, for every caller; V.FC signals normally sit under `tx_level` as a Courier's under its answer tone (the data 7.1 dB, `vfc/README.md` "Level"). Both roles have connected to a USR Courier at every supported rate. Calling: an answer tone with V.FC's ID takes the call to V.FC, our 800 Hz exactly 11,540 samples after the tone's onset; from the onset until then nothing else is sent (CI, AA wait), so a call answered with a plain tone without ID resumes negotiation up to 1.44 s later. ANSam with V.8 on offer ends the watch: CM is not delayed. With V.FC alone and no ID, the caller also probes plain 2100 Hz without phase reversals. ANSam or phase reversals without ID give `V90M_END_NO_COMMON`. See [calling.md](calling.md). The frames of its 800-baud start-up: `v90m_get_vfc`. When answering, a retrain request of the caller's in data mode is answered (`v90m_state.retraining`, `v90m_stats.retrains`; [answering.md](answering.md), "V.FC"; not yet confirmed live). See [answering.md](answering.md), "V.FC". (0x4000 is also `V90M_OPT_HST_FWD_FULL`'s value, an option of `.options`, a different word; 0x2000, `V90M_OPT_DECISION_EVENTS`'s, stays invalid in `.modulations`) |
| `V90M_MOD_V32TERBO` | 0x1000 | either role, not in the defaults, **experimental** (issue #42): V.32terbo, V.32bis's rates 16800 and 19200, from our own measurements of a real one (`docs/v32terbo-spec.md`). Needs `V90M_MOD_V32BIS` (without: `V90M_ENOTSUP`, as V.92 without V.90). Answering: tested in simulation against an independent terbo caller, not yet against a real modem; calling: offered too, tested only against our own answerer so far. A far end without it, or a ceiling (`max_down_bps`, `max_up_bps`) of 14400, gives V.32bis as before. Reported as `V90M_CONN_V32BIS` with the rate in `tx_bps` and `rx_bps`; a renegotiation across 14400 / 16800 / 19200 is a `V90M_EV_RATES`. (Not to be read as `V90M_V8_V21`, also 0x1000: a bit of V.8's menu in `v90m_negotiation`, a different word) |
| `V90M_OPT_V34_TX_CAP` | 0x10000 | not a modulation (alone: `V90M_EINVAL`; bits 16 and up are options); off by default. Answering, V.34: cap our V.34 transmit at the caller's own INFO1c / INFO1a projection (our MP offers the lower of `max_down_bps` and the projection); for a host to set per call, see [answering.md](answering.md), "The V.34 transmit cap"; calling: ignored |
| `V90M_OPT_K56_V2_ONLY` | 0x20000 | an option (added in 0.7.2), off by default. Answering, with `V90M_MOD_K56`: our V.8bis CL offers K56flex version 2 alone (version octet 0x42) instead of versions 1 and 2 (0x43, the default from 0.7.2 on), and every K56flex selection is acknowledged: 0.7.1's exchange, for a replay of a call 0.7.1 answered or a client that dislikes 0x43; `V90M_OPT_K56_V1` then changes nothing; see [answering.md](answering.md), "K56flex versions"; calling: ignored |
| `V90M_OPT_NO_QC` | 0x100000 | an option (added in 0.7.4), off by default. Answering, with `V90M_MOD_V92`: a caller's V.92 Quick Connect request (QC1a) is not taken, and the call starts with V.8 as in 0.7.3. Without it Quick Connect is part of V.92: a QC1a heard during our answer tone is answered with short Phase 1 (QCA1d, QTS, ANSpcm), and a caller that does not finish it within 2 s gets the answer tone again and V.8. A safety valve per port, and what a replay of a call answered by 0.7.3 or earlier needs (`v90m-replay -Q`); calling: ignored |
| `V90M_OPT_HST_XID` | 0x80000 | an option (added in 0.8.0), off by default. Answering, with `V90M_MOD_HST` and an endpoint linked (`v90m_ec_link_hst`): HST started through the V.42 XID, as a U.S. Robotics Courier calling a Courier does it. On a V.22bis call at 2400 bit/s our LAPM answers a caller's USR "HST" set in its XID with ours (and offers no compression in that response), and the caller's DM switches the call to HST: our V.22bis carrier off, 935 ms of silence (`HST_XID_GAP_MS`), our forward channel at 9600 with the Courier's short training, the caller's back channel, MNP with no LR; `DATA_STOPPED` at the switch, then `RATES` and `DATA_MOVING`, no second `CONNECTED`. A caller whose XID has no such set, or that answers ours with SABME, gets LAPM as without it. Without `V90M_MOD_HST` or a linked endpoint it changes nothing; `v90m_ec_get_hst_info` tells how HST was agreed; see [answering.md](answering.md), "HST"; calling: ignored (a caller with `V90M_MOD_HST` and a linked endpoint always offers its set) |
| `V90M_OPT_K56_V1` | 0x40000 | an option (added in 0.7.2), off by default, **experimental**. Answering, with `V90M_MOD_K56`: a client that selects K56flex version 1 is acknowledged and our (version 2) start-up runs; it may fail in training, past the point where V.34 could still be had (`V90M_END_K56_FAILED`). Without it such a client is declined (NAK(3)) and goes on to V.8 as without K56flex. For a test number; see [answering.md](answering.md), "K56flex versions". Calling (0.8.0): our MS offers versions 1 and 2 (else 2 alone) |
| `V90M_OPT_NEG_EVENTS` | 0x200000 | an option (added in 0.8.0), off by default, either role: report `V90M_EV_NEGOTIATION`, see "The negotiation" |
| `V90M_OPT_DECISION_EVENTS` | 0x2000 | (added in 0.9.0) in `.options` only (in `.modulations`, where bits 0 to 15 are the modulations', `V90M_EINVAL`), off by default, either role: report `V90M_EV_DECISION`, see "The link supervisor's decision records". Off, the event never comes; the records are kept either way |
| `V90M_OPT_ECHO_SEARCH` | 0x0400 | (added in 0.9.0, #26) in `.options` only (in `.modulations` 0x0400 is `V90M_MOD_HST`), either role: turned the echo search on until #69; on by default since, so it changes nothing, and is still taken. `V90M_OPT_NO_ECHO_SEARCH` wins over it |
| `V90M_OPT_NO_ECHO_SEARCH` | 0x0002 | (added in 0.9.0, #69) in `.options` only (in `.modulations` 0x0002 is `V90M_MOD_V22`), either role: the echo search (Will Sowerbutts's, #26; on by default since #69) off, also when `V90M_OPT_ECHO_SEARCH` is set. It runs in V.34 when V.8 chose it (not V.90's or V.92's V.34 upstream, nor V.34 from V.90's Phase 2, where neither option changes anything); see "The echo search" |
| `V90M_OPT_V32_SLIP_REPAIR` | 0x1000 | (added in 0.9.0, #58) in `.options` only (in `.modulations` 0x1000 is `V90M_MOD_V32TERBO`), off by default, either role, V.32bis and V.32terbo: the slip watch, a sample dropped or repeated on a packet bearer repaired in place; see "The slip watch" |
| `V90M_OPT_RETRAIN_CLEAN` | 0x0040 | (added in 0.9.0, #30) in `.options` only (in `.modulations` 0x0040 is `V90M_MOD_BELL103`), off by default, either role, V.34 when V.8 chose it and the V.90 / V.92 answerer's V.34 upstream: the training watch, a retrain once the noise a start-up trained in has gone; see "The training watch" |
| `V90M_OPT_V92_RATE_UP` | 0x0020 | (added in 0.9.0, #31) in `.options` only (in `.modulations` 0x0020 is `V90M_MOD_V92`), off by default, answering V.92 only: its PCM upstream raised again after a drop of ours, once the line is back to the noise its start-up trained on; see "The V.92 rate-up" |
| `V90M_OPT_V92_UP_LC` | 0x0004 | (added in 0.8.12, #88) in `.options` only (in `.modulations` 0x0004 is `V90M_MOD_V32BIS`), off by default, answering V.92 only: the PCM upstream design's moduli at most LC, as up to 0.8.11; see "The V.92 upstream design" |
| `V90M_OPT_V90_SLIP_REPAIR` | 0x0200 | (added in 0.9.0, #61) in `.options` only (in `.modulations` 0x0200 is `V90M_MOD_K56`), off by default, calling, V.90 and V.92 (their PCM downstream; not x2 or K56flex): the downstream's slip watch, a sample dropped or repeated on a packet bearer repaired in place; answering: ignored; see "The slip watch" |
| `V90M_OPT_UP_SLIP_REPAIR` | 0x0100 | (added in 0.9.0, #68) in `.options` only (in `.modulations` 0x0100 is `V90M_MOD_X2`), off by default, answering V.90 and V.92, and V.34 in either role (not x2 or K56flex): the slip watch of our V.34 receiver and of V.92's PCM upstream, a sample dropped or repeated on a packet bearer repaired in place, V.90's V.34 upstream and V.34's receiver in data mode and in Phases 3 and 4, V.92's PCM upstream in data mode; calling V.90 or V.92: ignored; see "The slip watch" |
| `V90M_OPT_HST_ADAPT` | 0x0080 | (added in 0.9.0, #51) in `.options` only (in `.modulations` 0x0080 is `V90M_MOD_BELL212A`), off by default, HST in either role (calling since #66), holding the forward channel: our forward ceiling the supervisor's, lifted from 9600 to 14400 and put back by the share of our frames sent again, in place of the fixed 9600 (`V90M_OPT_HST_FWD_FULL`, when also set, wins: no ceiling), and our level, 3 to 9 dB under the configured one by the same share (`V90M_OPT_HST_FULL_LEVEL`, when also set, wins: the configured level); see "HST's forward ceiling and level" |
| `V90M_OPT_CLICK_RENEG` | 0x0008 | (added in 0.9.0, #29) in `.options` only (in `.modulations` 0x0008 is `V90M_MOD_V34`), off by default, calling, V.90 and V.92 (not x2 or K56flex): a receiver lost to a click (its decision feedback running away) comes back by a renegotiation at the same rates instead of a retrain; answering: ignored; see "The click renegotiation" |
| `V90M_OPT_NO_VFC_WEBTV_T1` | 0x0001 | (added in 0.8.11) in `.options` only (in `.modulations` 0x0001 is `V90M_MOD_V21`), answering V.FC: our training 1 as a Courier's (its switch at the caller's receiver's symbol 8191) whatever the caller. Without it (the default) a caller whose frames carry a WebTV box's mark (after its C3, a frame with C0's step code, two copies alike; a Courier never sends one) gets our switch at 7936, where a WebTV's own training 1 switches: the test of the hypothesis (H3) that its receiver assumes ours there. (0.8.12) The one bit for every WebTV adaptation: to a caller with the mark we also wait for its training 1 after ours (its S heard 6 dB over our echo's residue and over -43 dBm0, for 3 s after our training 1, its S-bar timed from its S) and for its E (30000 symbols, 8.75 s, after its switch; a Courier's 3700), as two field calls on 0.8.11 showed a WebTV train after us and send its E late. (0.8.13) Also a caller that trains after us without the mark (its S heard in our silence: D-Modem does) gets those waits, a lock on its training that failed (its absolute segment's decisions off more than 170 of 679 times) is dropped and its S listened for again, and its message's records are read for the start-up's diagnosis; a Courier, which trains over our zeros and locks, gets the same call. With the bit set, every caller gets 0.8.10's start-up. Nothing else changes, and a caller without the mark gets the same call as before, sample for sample. The mark is heard and logged either way; see "V.FC's start-up diagnosis"; calling: ignored |
| `V90M_OPT_V23_EARLY` | 0x0010 | (added in 0.9.0) in `.options` only (in `.modulations` 0x0010 is `V90M_MOD_V90`), off by default, answering a caller without V.8 with `V90M_MOD_V23` offered full duplex the usual way round: V.23 tried 8 s into V.22bis's wait in place of last (a 3 s trial before V.21 when V.21 is offered too; with neither V.21 nor Bell 103 offered, V.23 itself from there). Without it every call goes as before, sample for sample; see "V.23 early"; calling: ignored |
| `V90M_OPT_K56_REAL` | 0x800000 | an option (added in 0.8.0), off by default, **experimental**. Answering, with `V90M_MOD_K56`: K56flex's training with a real server's lengths (Gough Lui's server, measured: TRN1C 16416, Js until the client's S is heard and 0.3 s more, TRN2A 8320, TRN2B at least 4080) instead of SM56's; no S within 11 s of Js: `V90M_END_K56_FAILED`. `v90m_k56.profile` says which ran; calling: ignored |
| `V90M_OPT_K56_V1_NO_TRN1B` | 0x1000000 | an option (added in 0.8.0), off by default, **experimental**. Answering, with `V90M_OPT_K56_V1`: a client whose MS selected version 1 gets the training without TRN1B, the grid of 24 then counted from TRN1C (our choice). Alone it changes nothing; for a live WebTV test. `v90m_k56.trn1b` says whether TRN1B went out; calling: ignored |
| `V90M_OPT_K56_ALAW` | 0x4000000 | an option (added in 0.8.0), off by default, **experimental**. Answering, with `V90M_MOD_K56` on an A-law line: K56flex offered there too (V.8bis with the CL's law octet 0xc0, INFO1c 0x009 taken, INFO1a 0x005, the training on A-law codes, data on the A-law tables at 0 dB; a 3 or 6 dB pad ends the call at the client's J24); see [limits.md](limits.md). Without it an A-law line offers no K56flex. Calling (0.8.0): our K56flex client on an A-law line (our MS's law octet A-law, INFO1c 0x009, MICA's data sign); without it an A-law line calls without K56flex |
| `V90M_OPT_X2_SERVER_RETRAIN` | 0x400000 | an option (added in 0.8.0), off by default. Answering, with `V90M_MOD_X2`: our upstream lost in data mode starts our retrain (spec X1). Calling: ignored (our client answers the server's Tone B in any case) |
| `V90M_OPT_X2_ALAW` | 0x2000000 | an option (added in 0.8.0), off by default. Answering, with `V90M_MOD_X2` on an A-law line: x2 offered there (INFO0a bit 21, the script XOR 0x2A). Calling: our x2 client on an A-law line, taking a server whose INFO0a has bit 21 |
| `V90M_OPT_X2_UP31200` | 0x8000000 | an option (added in 0.8.0), off by default. Answering, with `V90M_MOD_X2`: our record allows the client 31200 upstream (F37C). Calling: our MP offers 31200 when the server's record allows N 13 and our measure of the line (the downstream TRN) gives it |
| `V90M_OPT_K56_58_60` | 0x10000000 | an option (added in 0.8.0), off by default, **experimental**, either role, with `V90M_MOD_K56`: 58000 and 60000 (rate codes 14, 15) between two modems of this library only, on tables of our own construction (mu-law; 60000 not behind a 3 dB pad). Answering: served when the client's MP asks (without it, 56000 as before). Calling: our MP asks up to 60000 where the line allows. **Never set it on a line real clients call**: it serves private tables no other modem has |
| `V90M_OPT_V23_HALF` | 0x20000000 | an option (added in 0.8.0), off by default, either role, only with `V90M_MOD_V23` (without it, nothing): V.23 half duplex, the forward channel both ways one end at a time, offered in V.8 as V.23 half duplex in place of V.23 duplex; turned round with `v90m_v23_rts`, see "V.23" below |
| `V90M_OPT_V23_CALLER_FWD` | 0x40000000 | an option (added in 0.8.0), off by default, either role, only with `V90M_MOD_V23`: the calling end sends the 1200 bit/s forward channel and the answering end the 75 bit/s backward one; V.8 cannot say which end sends forward, so both ends must be set alike |
| `V90M_OPT_NO_V8` | 0x8000 | an option (added in 0.9.0), off by default, **in `options` only** (every bit from 16 up is taken: this is bit 15 of that field, the last of the 16 low bits, which no modulation uses; in `modulations` it is `V90M_EINVAL`). Answering with none of `V90M_MOD_V21`, `V22`, `V32BIS`, `BELL103`, `V23` or `HST`: `V90M_EINVAL`. Answering: no V.8. Our answer tone is plain ANS (2100 Hz with phase reversals, no 15 Hz modulation), the caller's CI and CM are not listened for, no JM is sent, and the call goes on as for a caller without V.8: HST's back channel (with `V90M_MOD_HST` and a linked endpoint), V.32bis AA, V.22bis, V.21, Bell 103, V.23, by what the caller starts. V.34, V.90, V.92 (and Quick Connect), x2 and K56flex, which need V.8, are not offered. For a host whose caller sends CM but wants HST (a USR Courier), or a per-port "V.8" switch; see [answering.md](answering.md), "No V.8"; calling: ignored |
| `V90M_OPT_V34_NO_3429` | 0x80000000 | an option (added in 0.8.0), off by default, either role, V.34: no 3429 symbols a second, the call as 0.7.x made it, sample for sample. From 0.8.0 V.34 offers 3429 (33600 bit/s) besides 2400, 3000 and 3200 by default: our INFO0 says it supports 3429 and may send it (V.34 Table 14 bits 14 and 19), and Phase 2 takes it where the far modem says the same and the probing favours it. For a host whose line or far modem misbehaves at 3429. From 0.9.0 it covers V.90's and V.92's V.34 upstream too, either role: answering, our INFO0d says the upstream may be at 3429 (V.90 Table 7 bit 40, with bits 14 and 19) and INFO1d projects a rate for 3429 to a caller whose INFO0a has bits 14 and 19; calling, our INFO0a has those bits and INFO1a takes 3429 when INFO1d projects it the most (the higher symbol rate on a tie); with the bit, 3000 and 3200 as 0.8.0 had them, but that the answerer's INFO0d says 1664 points (bit 25) either way from 0.9.0 and its INFO1d is the band model's (V.92's PCM upstream has no such symbol rate). x2's and K56flex's upstream (3200 baud, as their clients are built) and a calling K56flex agreement are without 3429 whatever it says; answering with x2 offered (from 0.8.2) or K56flex agreed, our INFO0a offers 3429 without the bit: an x2 client goes x2 as before, only a client that takes K56flex up is held to 3200, and a caller that goes on as V.34 may get 3429 |

What each does in each role: [answering.md](answering.md),
[calling.md](calling.md), and the header's comments above `v90m_role` and
`V90M_MOD_BELL103`.

## Sample I/O

```c
int v90m_process_g711(v90m_t *m, const uint8_t *rx, uint8_t *tx, size_t n);
int v90m_process_lin_rx(v90m_t *m, const int16_t *rx, uint8_t *tx, size_t n);
int v90m_process_linear(v90m_t *m, const int16_t *rx, int16_t *tx, size_t n);
```

`n` received samples in, `n` samples to send out. Any `n`, 1 included: the
result does not depend on how the samples are cut into blocks. Use one of
the three for a call: `_g711` codewords both ways (the interface for a
codec, and the one V.90 / V.92 need); `_lin_rx` a receive side in 16-bit
linear (Table 1 scale: what `v90m_g711_decode` gives), codewords out;
`_linear` linear both ways (a PCM modulation then sends the linear value of
its codewords). Return `V90M_OK`, `V90M_EINVAL` (m NULL, or rx or tx
NULL with n > 0), or `V90M_ESTATE` from a callback of m's own (nothing
taken, tx not written). A `v90m_destroy` from a callback ends the block early
(above). See [line-interface.md](line-interface.md).

### G.711

| | |
|---|---|
| `uint8_t v90m_g711_encode(int alaw, int16_t linear)` | the nearest codeword |
| `int16_t v90m_g711_decode(int alaw, uint8_t codeword)` | its linear value |

On the scale of V.90 Table 1 (16-bit, the scale the modem works in);
`alaw` 0 = mu-law, 1 = A-law.

## Events and state

`v90m_event`, reported to `on_event` from inside `v90m_process_*()` right
after the sample at which the change happened, before the next one is
processed. The list may grow in a later version, so a `switch` over
`v90m_event` wants a `default:`.

| | |
|---|---|
| `V90M_EV_CONNECTED` (1) | data mode reached: `v90m_state` has the modulation and rates |
| `V90M_EV_RATES` | the rates or the modulation changed (renegotiation, retrain) |
| `V90M_EV_DATA_STOPPED` | data stopped moving (retrain, rate renegotiation) |
| `V90M_EV_DATA_MOVING` | data moves again both ways (error control: say so to V.42) |
| `V90M_EV_ENDED` | the modem stopped: see `v90m_state.end` |
| `V90M_EV_NEGOTIATION` | (added in 0.8.0; only with `V90M_OPT_NEG_EVENTS`) before data mode is reached, something changed of what `v90m_get_negotiation` tells, of `v90m_diag`'s `phase` or `selected`, or `v90m_state.used_v8`. The last one shares its sample with, and comes before, `V90M_EV_CONNECTED`; `v90m_diag.data_reached` already reads 1 in it |
| `V90M_EV_DECISION` | (added in 0.9.0; only with `V90M_OPT_DECISION_EVENTS`) the modem decided something about the line: a renegotiation, a retrain, a rate, giving up, or not to act; `v90m_get_decision` has the record (see "The link supervisor's decision records"). Raised at the end of the `v90m_process_*` block the decision came in, one event a record, after that block's other events |

`void v90m_get_state(const v90m_t *m, v90m_state *st)`: cheap, fine to read
after every sample, and after the end (`end` says why).

| `v90m_state` | |
|---|---|
| `connected` | data mode reached, and kept through retrains |
| `moving` | user data moves both ways now |
| `retraining` | a retrain is under way (connected, no data moves); 0 in a rate renegotiation |
| `modulation` | `v90m_conn` in force (during a retrain: the one before) |
| `tx_bps`, `rx_bps` | our transmit / receive rate (rx = tx where symmetric) |
| `used_v8` | the far modem spoke V.8 |
| `odp_bypass` | answering, V.92 9.3.1: the caller skips V.42's ODP / ADP (start the V.42 endpoint without detection); calling: 0 |
| `end` | `v90m_end` |

### `v90m_conn` (the modulation of a connection)

`V90M_CONN_NONE` 0, `V90M_CONN_V21` 1, `V90M_CONN_V22` 2,
`V90M_CONN_V22BIS` 3, `V90M_CONN_V90` 4, `V90M_CONN_V34` 5,
`V90M_CONN_V32BIS` 6, `V90M_CONN_V92` 7, `V90M_CONN_BELL103` 8,
`V90M_CONN_BELL212A` 9 (V.22 at 1200 bit/s begun on the 2225 Hz Bell answer
tone), `V90M_CONN_X2` 10 (x2: PCM downstream, `tx_bps` 32000 to 56000;
V.34 upstream; as a caller, 0.8.0, the same call from the other end:
`rx_bps` the PCM downstream, `tx_bps` our V.34 upstream),
`V90M_CONN_K56FLEX` 11 (K56flex: PCM downstream, `tx_bps`
32000 to 56000 in steps of 2000, the figure a Rockwell modem prints, or
58000 / 60000 with `V90M_OPT_K56_58_60`; V.34
upstream in `rx_bps`; as a caller, 0.8.0, `rx_bps` the PCM downstream and
`tx_bps` our upstream), `V90M_CONN_HST` 12 (HST: `tx_bps` the channel we
send on, `rx_bps` the one we receive; they swap at a channel reversal;
`tx_bps` 9600 at `CONNECTED`, the opening rate, then the best agreed rate
after the retrain that follows MNP's LRs), `V90M_CONN_V23` 13 (V.23: `tx_bps` 1200
and `rx_bps` 75 answering, the other way round calling), `V90M_CONN_VFC` 14
(V.FC, either role: `tx_bps` and `rx_bps` equal, 14400 to 28800), and
`V90M_CONN_V32` 15 and `V90M_CONN_V32TERBO` 16. The last nine were
appended;
the values above them stay as they were.

`V90M_CONN_V32BIS` is the connection of V.32, V.32bis and V.32terbo alike
in `v90m_state.modulation`, `v90m_diag.selected` and
`v90m_decision.modulation`, as it always was. The two values after
`V90M_CONN_VFC` name the family exactly, and only `v90m_get_conn` and
`v90m_decision.conn` give them:

`v90m_conn v90m_get_conn(const v90m_t *m)` (0.8.14): the connection in
force (during a retrain the one before, after the end the last), as
`v90m_state.modulation` but for `V90M_CONN_V32` where the far end's rate
signal (R2 answering, R1 calling) had B4 or B8 clear (V.32bis
Table 5 Note 1: a V.32 modem, 4800 or 9600 bit/s), and `V90M_CONN_V32TERBO`
where the rate in force is 16800 or 19200 bit/s (a renegotiation to 14400
or below reads `V90M_CONN_V32BIS` again).
`V90M_CONN_NONE` for NULL. Cheap; safe from a callback. For a host's
CONNECT line and banner, through `v90m_conn_name` (`V.32`, `V.32terbo`).

Bell 212A is told apart already: `V90M_CONN_BELL212A` is a 1200 bit/s
call whose caller started on our 2225 Hz Bell answer tone (with
`V90M_MOD_BELL212A`, 4 s into the V.22 wait); a caller that starts on
our V.22 unscrambled ones before that tone gets the V.22 handshake and is
`V90M_CONN_V22`, whatever the modem calls itself (no Bell 212A
specification was to hand to tell its caller from V.22's: docs/limits.md).

### `v90m_end`

| | |
|---|---|
| `V90M_END_NONE` (0) | |
| `V90M_END_FAILED` | no connection was made (start-up failed) |
| `V90M_END_LOST` | the connection was lost (any loss once connected but those below) |
| `V90M_END_CLEARDOWN_FAR` | the far modem cleared down |
| `V90M_END_CLEARDOWN_OURS` | after `v90m_cleardown()` |
| `V90M_END_NO_ANSWER_TONE` | calling only: no answer tone came |
| `V90M_END_NO_JM` | calling only: ANSam came, but no JM in answer to CM (V.8) |
| `V90M_END_NO_COMMON` | V.8 found no modulation in common with the far modem |
| `V90M_END_RETRAIN_FAILED` | V.90 / V.92, V.34 (either role) (appended): a retrain failed (in its Phase 2, 3 or 4), or one more was due past the limit (see `v90m_retrain`; after data mode only: a start-up that never reached it ends `V90M_END_FAILED`, answering from 0.8.0, calling from 0.9.8); answering x2 (which retrains from 0.8.0, spec X1): one more retrain due past the two a call, the client's or ours, the deaf watchdog's among them; answering HST, holding the back channel at the lowest agreed rate: 3 failed retrains within 10 s, or the 4th loss of data mode within 30 s |
| `V90M_END_X2_FAILED` | answering (appended): the client took up x2 (its marker came) and the x2 start-up, or a rate change of the client's, did not complete |
| `V90M_END_K56_FAILED` | answering (appended): K56flex was agreed and went past the point of no return (our INFO1a flagged), and the start-up, a rate renegotiation or a retrain of the client's did not complete, or the client retrained a third time in a row |
| `V90M_END_HST_FAILED` | (appended) calling (0.9.0): our switch to HST after our DM not in data within 5 s (`ORIG_ERR_HST_LINK`); answering: an HST call had no MNP link within its limit, 15 s after HST began (a host that did not clear down when the endpoint gave up, `V90M_EC_R_NO_EC`) |
| `V90M_END_FAX` | (appended) answering, after `v90m_set_fax_answer`: V.8 is done and the caller sends a fax ([below](#a-caller-that-sends-a-fax)). The line stays up, for T.30 |

On an HST call in data mode no call stays up without the far modem's
signal for more than 12 s (`V90M_END_LOST`); the far modem's MNP LD ends
it with `V90M_END_CLEARDOWN_FAR` once its carrier goes (2 s at most).

## Stats

`void v90m_get_stats(const v90m_t *m, v90m_stats *st)`:

| `v90m_stats` | |
|---|---|
| `modulation`, `tx_bps`, `rx_bps` | as in the state |
| `snr_db10` | receiver signal to error, 0.1 dB, 0..600; -1 = none. While connected, the engine's figure, in a retrain too; where it has none, the last measured while data moved. After the end of the call, that last value, or with `V90M_END_LOST` the one of about 3 s before (0.9.10: the silence itself measures as noise) (-1 only if none was measured this call), until `v90m_reset` |
| `rtd` | round-trip delay measured in the handshake, samples; -1 = none (answering: V.34, V.90, V.92, x2, K56flex; calling: V.32bis, V.34, V.90, V.92); live or kept as `snr_db10` is |
| `echo_delay` | answering V.90 / V.92 / x2 / K56flex: in use (configured or measured) by the engine running now, during a retrain or after the end the call's; samples; -1 = none, and always -1 calling |
| `retrains` | begun, this call |
| `renegotiations` | rate renegotiations that stopped the data, this call: counted when data moves again, when it becomes a retrain, or when the call ends in it; a cleardown's stop, ours or the far end's, is not one (answering: V.34, V.90, V.92, x2, K56flex, V.32bis from 0.9.0; calling: V.32bis, V.34, V.90, V.92) |
| `reversals` | (appended in 0.7.0) HST: channel reversals, this call; 0 otherwise |

`v90m_stats` grew in 0.7.0 (`reversals`, appended): rebuild against the
new header. The V.34 transmit cap's status is `v90m_get_v34_cap` (below).

`int v90m_get_mp_snr(const v90m_t *m)` (added in 0.8.0): our receiver's
signal to error as the start-up made our MP, the figure our receive rate was
first chosen from; 0.1 dB, 0..600; -1 = none (modulations other than answering
V.34 and V.90 and calling V.34; before the first MP; `m` NULL). Start-up only:
a renegotiation does not change it; through a retrain's Phase 2 the last
start-up's, from its Phase 3 -1 until that start-up's MP. `snr_db10`
above is what the receiver measures now, in data mode: after a retrain or
renegotiation, or on a line gone bad, it can read far lower than what the
rate was built on (a call read 5.7 dB where its MP was built on 36.6 dB).
Kept until `v90m_reset`; a function of its own, so that `v90m_stats` keeps
its size. From 0.8.0 `rtd` keeps the last measured round trip through a
retrain's Phase 2 that has not measured one (it read 0).

## Start-up diagnostics

Added in 0.6.1. `void v90m_get_diag(const v90m_t *m, v90m_diag *d)`: how
far the call got, what it chose and why it ended, either role, in one
place, for a log line such as `start-up failed (P2D_ERR_INFO1A, phase2,
V.92)`. Cheap, fine after every sample, and kept after the end until
`v90m_reset`. A struct and a function of their own: `v90m_state` and
`v90m_stats` keep their size within 0.6 (a program built against 0.6.0
runs on 0.6.1's shared library). `v90m_diag` kept its size from 0.6.1 to
0.7.6; 0.8.0 appends `sd_phase48` (16 -> 20 octets): rebuild against the
new header.

**The start-up failed if, and only if, the call ended and data mode was
never reached**: `v90m_state.end != V90M_END_NONE && !d.data_reached`. A
retrain that fails after data mode (`V90M_END_RETRAIN_FAILED` in the
retrain's Phase 2, 3 or 4) is not a start-up failure: `data_reached` is 1
(and `phase`, the furthest reached, `data`). So in C:

```c
v90m_state st; v90m_diag d;
v90m_get_state(m, &st); v90m_get_diag(m, &d);
if (st.end != V90M_END_NONE && !d.data_reached)
    log("start-up failed (%s, %s, %s)", v90m_err_name(d.error),
        v90m_phase_name(d.phase), v90m_conn_name(d.selected));
```

| `v90m_diag` | |
|---|---|
| `error` | why the call ended, as the modem's engines say it: `v90m_err_name(error)`. 0 while the call goes on, and after an orderly cleardown (ours or the far end's, `V90M_END_CLEARDOWN_OURS` / `_FAR`) once data mode was reached. A start-up that failed: the deepest cause with a name (an engine's own, such as `P2D_ERR_INFO1A`, or the modem's own limit, such as `ANS_ERR_TIMEOUT`). After data mode: how the call was lost (`P34_ERR_CARRIER`, `ANS_ERR_RETRAINS`, ...) |
| `phase` | `v90m_phase`: the furthest phase the call reached, in the order of the enum; it never goes back (a retrain's Phase 2 leaves it as it was) and is kept after the end. V.92's and V.34's failed trainings are retrains: a V.92 call whose training failed in Phase 3 and which died in the retrain's Phase 2 reads `phase3`, its `error` the final cause (`P2D_ERR_REV`, say) |
| `selected` | `v90m_conn`: the modulation chosen, from V.8's JM or, for a modem without V.8, once its signal is heard, whether or not its training finishes; `V90M_CONN_NONE` before. It then follows the call to the modulation in force: V.92 once Phase 2 agrees PCM upstream, V.34 once a V.90 caller's INFO1a selects it, x2 or K56flex at their point of no return, the connection's once connected. V.8's V.22 item (V.22 or V.22bis): `V90M_CONN_V22BIS` until the connection says which |
| `data_reached` | 1 once data mode was reached this call (user data moved both ways: `v90m_state.moving`), kept after the end |
| `sd_phase48` | (0.8.0) answering V.90: where our first Sd left our port against the start of the caller's Ja at our port, modulo 48 samples (an Agere's verdict on our TRN1d is a function of it); Ja's start as timed from the first Ja frame our receiver decodes (Ja's own, or a whole DIL descriptor after it). 0..47 from Phase 3's Sd on (the last Phase 3's after a retrain); -1 before, calling, and in every other modulation. For the host's log of a FRITZ!Box / Agere call |

`v90m_phase` (its `v90m_phase_name` in brackets):

| | |
|---|---|
| `V90M_PHASE_NONE` (0, `none`) | before the first sample |
| `V90M_PHASE_TONE` (`tone`) | answering: the silence and our answer tone (with K56flex, V.8bis before them); calling: listening for the answer tone |
| `V90M_PHASE_V8` (`v8`) | V.8: CM, JM, CJ |
| `V90M_PHASE_PHASE2` (`phase2`) | V.34, V.90, V.92, x2, K56flex: Phase 2, a retrain's too |
| `V90M_PHASE_PHASE3` (`phase3`) | ... Phase 3 |
| `V90M_PHASE_PHASE4` (`phase4`) | ... Phase 4 |
| `V90M_PHASE_TRAIN` (`train`) | V.21, V.22, V.22bis, V.32bis, Bell, which have no phases: their start-up; also a caller without V.8 being waited for, and calling, the wait for a pre-V.8 or Bell answerer's signal |
| `V90M_PHASE_DATA` (`data`) | data mode, rate renegotiations included (and V.22bis's and V.32bis's retrains) |

`const char *v90m_phase_name(v90m_phase p)` and `const char
*v90m_conn_name(v90m_conn c)`: short names for a log line, never NULL,
`"?"` outside the enum, the same within 0.7.x. Modulations: `none`,
`V.21`, `V.22`, `V.22bis`, `V.90`, `V.34`, `V.32bis`, `V.92`, `Bell 103`,
`Bell 212A`, `x2`, `K56flex`, `HST`, `V.23`, `V.FC`, and (0.8.14) `V.32`,
`V.32terbo`.

`const char *v90m_err_name(int code)`: the name of an `error`, `"none"`
for 0, `"?"` for a number that is no error; never NULL. The names are
diagnostic text, not an enum: the numbers behind them may change in any
version, the names do not within 0.7.x. Most are the engines' own (the
header named in brackets, for the detail); `make check` fails when an
engine's header has an error without its name here
(`tools/check-diag-names.sh`):

| prefix | where | names |
|---|---|---|
| `V8_ERR_` | V.8, either role | `NO_TONE` (calling: no answer tone), `NO_JM` (calling: ANSam, no JM in answer to CM), `NO_COMMON` (nothing in common), `NO_CM` (answering: a caller without V.8, and neither V.22 nor V.21 offered) |
| `V21_ERR_` | V.21, Bell 103 | `NO_CARRIER` (the far carrier never held), `CARRIER` (lost in data mode) |
| `V22_ERR_` | V.22bis, V.22, Bell 212A | `NO_ANSWER` (the start-up did not complete in time), `HANDSHAKE` (it failed), `RETRAIN` (a retrain in data mode never completed), `CARRIER` (lost in data mode) |
| `V32_ERR_` | V.32bis, either role (v32/v32.h) | `NO_TONE`, `TRAIN`, `NO_RATE`, `CARRIER` |
| `P2D_ERR_` | answering V.90 / V.92 Phase 2 (modem/p2d.h) | `INFO0`, `REV`, `TONE_A`, `INFO1A`, `PCM_UP`, `TIME` |
| `P34_ERR_` | answering V.90 Phases 3, 4, data (modem/p34d.h) | `NO_S`, `JA`, `UINFO`, `NO_S2`, `DIL_END`, `CPT`, `CP`, `RATE`, `B1`, `CLEARDOWN`, `CARRIER`, `HANGUP` |
| `V92D_ERR_` | answering V.92 with PCM upstream (v92/v92_p34d.h) | `NO_RU`, `JA`, `UINFO`, `NO_SU`, `CPT`, `DESIGN`, `CPU`, `B1`, `CLEARDOWN`, `HANGUP`, `CARRIER`, `B1_FIT` (a start-up's B1u off the points; V.90 follows) |
| `P2N_ERR_` | answering V.34 Phase 2 (modem/p2ans.h) | `INFO0`, `REV`, `INFO1C`, `NO_RATE`, `TIME` |
| `DX_ERR_` | V.34 Phases 3, 4, data, either role (modem/v34dx.h) | `CFG`, `NO_S`, `RATE`, `B1`, `CLEARDOWN`, `CARRIER`, `HANGUP` |
| `V34A_ERR_` | answering V.34 (modem/v34ans.h) | `PHASE2`, `TRAINING` (only where Phase 2's or the training's own cause is missing), `RETRAINS`, `CLEARDOWN`, `CARRIER`, `HANGUP` |
| `X2D_ERR_` | answering x2 (modem/x2d.h) | `CFG`, `NO_J`, `NO_S4`, `NO_MP`, `RATE`, `PAD`, `UP`, `NO_E`, `B1`, `CARRIER`, `RENEG`, `HANGUP`, `RETRAIN` |
| `K56D_ERR_` | answering K56flex (modem/k56d.h) | `CFG`, `NO_S`, `NO_J`, `J`, `NO_MP`, `RATE`, `NO_E`, `B1`, `CARRIER`, `RENEG`, `CLEARDOWN`, `HANGUP` |
| `P2L_ERR_` | calling V.34 / V.90 / V.92 Phase 2 (modem/p2call.h) | `INFO0`, `REV`, `INFO1A`, `NO_RATE` |
| `V34O_ERR_` | calling V.34 (modem/v34orig.h) | `PHASE2`, `TRAINING` (as V.34 answering's), `RETRAINS`, `CLEARDOWN`, `CARRIER`, `HANGUP` |
| `V90A_ERR_` | calling V.90 / V.92 (modem/v90a.h) | `PHASE2` (as above), `SD`, `TRAIN`, `JD`, `JDP`, `DIL`, `RI`, `PHASE4`, `B1D`, `RATE`, `CLEARDOWN`, `HANGUP`, `CARRIER`, `JP`, `CPD`, `RETRAINS` |
| `ANS_ERR_` | the answering modem's own | `TIMEOUT` (a phase ran past its limit: the backstop of Phases 2, 3 and 4, a K56flex retrain's time), `RETRAINS` (one more retrain was due past the limit; HST: the retrains at the lowest agreed rate failed), `START` (the next engine could not start with what was agreed), `K56_RETRAIN` (the K56flex client's retrain did not take K56flex up again), `HST_LINK` (HST: no MNP link within 15 s, `V90M_END_HST_FAILED`), `HST_CARRIER` (HST: the far modem's carrier went, the watchdogs' `V90M_END_LOST`) |
| `ORIG_ERR_` | the calling modem's own | `TIMEOUT` (the start-up ran past the calling modem's limit for its phase: no modulation after ANS, no Bell answerer, V.32bis, V.34, V.90), (0.9.0) `HST_LINK` (HST: the switch after our DM not in data within 5 s, `V90M_END_HST_FAILED`), `HST_CARRIER` (HST: the far modem's carrier went, the watchdogs' `V90M_END_LOST`) |

## The V.34 transmit cap

Added in 0.6.2. `void v90m_get_v34_cap(const v90m_t *m, v90m_v34_cap *c)`:
answering, V.34 (and V.34 selected by a V.90 caller's INFO1a), what the
caller said of our transmit direction and whether `V90M_OPT_V34_TX_CAP`
acted on it, for the host's count in [answering.md](answering.md), "The
V.34 transmit cap". From the last Phase 2 and Phase 4 of the call, kept
after the end until `v90m_reset`; cheap, fine after every sample. All
three are 0 when calling, on any other call (x2 and K56flex included) and
before V.34 training began. A struct and a function of their own, as
`v90m_get_diag`: `v90m_stats` keeps its size within 0.6, and so does
`v90m_v34_cap` from 0.6.2 on.

| `v90m_v34_cap` | |
|---|---|
| `proj_bps` | the caller's own projection for our transmit direction at the symbol rate in use, bit/s (2400 x INFO1c bits 30:33, or INFO1a bits 30:33 of Table 11/V.90 when a V.90 caller selected V.34), from the last Phase 2; 0 = none |
| `ask_bps` | the maximum the caller's MP asks of our transmit direction, bit/s, from the last Phase 4; 0 until its MP came; after a cleardown (ours or the caller's, whose MPs carry no rate), and in a renegotiation until the new MP comes, the one data mode last began with |
| `capped` | 1 when `V90M_OPT_V34_TX_CAP` lowered our MP's offer below what it would have been without it (`proj_bps` below our ceiling); 0 otherwise, and always without the option |

A caller that "asked above its own projection" is `c.ask_bps > c.proj_bps
&& c.proj_bps > 0`.

## Who began a renegotiation or retrain

Added in 0.7.1. `void v90m_get_restarts(const v90m_t *m, v90m_restarts
*r)`: of `v90m_stats.renegotiations` and `retrains`, those the far modem
began and ours, with the cause of the last one and where it began; either
role, every modulation that has them. Cheap, fine after every sample, kept
after the end until `v90m_reset`. A struct and a function of their own, as
`v90m_get_v34_cap`: `v90m_stats` keeps its size within 0.7, and so does
`v90m_restarts` from 0.7.1 on. For a host that logs, say, "renegotiation
(far) at 22.4 s": a WebTV box's own modem renegotiating every 22 s reads
`reneg_far` rising, with the rates unchanged.

| `v90m_restarts` | |
|---|---|
| `reneg_ours`, `reneg_far` | rate renegotiations, counted as `v90m_stats.renegotiations` is (they add up to it): the far end's when its signal stopped the data (its S, its Rd or Ru, V.32bis's preamble; x2's and K56flex's clients, which alone begin them, always), else ours |
| `retrain_ours`, `retrain_far` | retrains begun (V.22bis's counted when they complete: one that never does is in neither; they add up to `v90m_stats.retrains`; calling, after a V.22bis or V.32bis call has ended, where that reads 0, these still read the call's): the far end's when its signal began it (Tone A or Tone B, V.32bis's 1800 Hz or AC, V.22bis's S1, K56flex's tone B, an x2 client's Tone A, which ends the call (from 0.8.0); HST: its 0x2R or 0x3R carried out with a training, our grant of its request or the training it holds forward for ours), else ours |
| `retrain_host` | of `retrain_ours`, those `v90m_retrain` asked for |
| `last` | `v90m_cause` of the one begun last (a renegotiation once it counts); `V90M_CAUSE_NONE` before the first |
| `last_retrain` | 1: that one is a retrain; 0: a renegotiation |
| `last_ms` | where it began (a renegotiation: where the data stopped), ms from the first sample since `v90m_create`, `v90m_init` or `v90m_reset` (it wraps after 2^32 samples, 6.2 days); 0 with `V90M_CAUSE_NONE` |

`v90m_cause` (its `v90m_cause_name` in brackets):

| | |
|---|---|
| `V90M_CAUSE_NONE` (0, `none`) | none yet |
| `V90M_CAUSE_FAR` (`far`) | the far modem began it |
| `V90M_CAUSE_OURS` (`ours`) | ours: a step of a start-up, retrain or renegotiation failed or ran out of time (Phase 2's own retrains, a time limit of Phases 3 and 4 or of a renegotiation, a failed V.92 start-up, (0.9.0) a wrong B1 in answering V.90's start-up, a calling V.90's failed Phase 3, 4 or renegotiation), HST's training after MNP's agreement and its upshifts, the calling V.90 / V.92 receiver's watch and (0.9.0) V.32bis's policy taking the rate back up once the line is good again, V.32bis's renegotiation asked for (`orig_renegotiate`) or one the far end never answered (then a retrain, also ours), or an engine that says no more |
| `V90M_CAUSE_RX_ERRORS` (`rx_errors`) | ours: our receiver's errors too many for the rate. V.34 and answering V.90: the rate drop (a renegotiation, or a retrain with no lower rate), and from 0.8.0 the error watch's first answer to a possible slip, a renegotiation at the same rates before any drop; V.92's upstream drop; the calling V.90 / V.92 receiver's watch (a renegotiation down, or a retrain); answering x2: a rate change's B1 more than 1 in 8 wrong (from 0.8.16 see `V90M_STOP_B1` for a B1 cut short), and from 0.8.0 a deaf upstream (its error over the rate's limit for 5 s in data mode; past two retrains `V90M_END_RETRAIN_FAILED`); V.32bis's (from 0.9.0 a renegotiation down to the rate the error allows, or at the lowest rate a retrain); HST's frame errors (our 0x2R one rate lower) |
| `V90M_CAUSE_RX_LOST` (`rx_lost`) | ours: our receiver lost the far end's data or signal (V.34's and answering V.90's dead receiver; HST holding back: the receiver out of data, or the forward carrier gone) |
| `V90M_CAUSE_HOST` (`host`) | ours: `v90m_retrain`, or (0.9.0) `v90m_renegotiate` |
| `V90M_CAUSE_EC_SILENT` (`ec_silent`; 0.9.7) | ours: the far end answered none of LAPM's polls with data mode up, or frames got lost all the time (LAPM, MNP), and the endpoint had the modem retrain (`v90m_ec_tick_modem`); in `retrain_ours`, not in `retrain_host` |
| `V90M_CAUSE_RX_FRAMES` (`rx_frames`; added in 0.7.7) | ours: our V.34 receiver found itself out of step with the far end's data frames (V.34 in either role, and answering V.90's V.34 upstream): 0.7.7 retrained; from 0.8.0 a renegotiation at the same rates (`last_retrain` 0), whose B1 puts the frames back in about a second; x2 retrains on it and K56flex ends the call (0.8.0). The stream moved by whole symbols: on a packet bearer, a late packet played after the fill that took its place, or a clock jerk (Grandstream HT802v2's hourly SNTP sync). Before 0.7.7 such a call went on with 5 to 40 % of its bits wrong. The evidence that it does not fire otherwise is simulation (v34/README.md, "Resynchronisation"): a host should log it. The slip watches' repairs (`v32_slip`, `v90a_slip`, `v90d_slip`, `v92d_slip`, `v34_slip`, 0.9.0) give it too. The name has nothing to do with V.42's frame counter `v90m_ec_status.rx_frames` |

V.22bis's retrains are counted calling only (answering, `v90m_stats.retrains`
has none either). The far end's and the host's counts stop at 65535 (where
the far end's would, the ours, the totals less them, read too high). An
accepted `v90m_retrain` makes the next retrain counted the host's when it is
ours; any retrain counted after it settles the request (a far end's that came
first took its place). V.22bis (calling) counts a retrain once it is done;
`last_ms` is still where it began.

`const char *v90m_cause_name(v90m_cause c)`: never NULL, `"?"` outside the
enum, the same within 0.7.x.


## K56flex's version exchange

Added in 0.7.2. `void v90m_get_k56(const v90m_t *m, v90m_k56 *k)`:
answering with `V90M_MOD_K56`, what our V.8bis CL offered and what the
client's MS chose (see [answering.md](answering.md), "K56flex versions").
Settled when V.8bis ends (2 to 4 s into the call), kept after the end until
`v90m_reset`; cheap, fine after every sample. All 0 without
`V90M_MOD_K56`, on an A-law line without `V90M_OPT_K56_ALAW` (no V.8bis
there) and before V.8bis ended. Calling (0.8.0), the same fields from our
side: `offered` the versions our MS could select (2, or 3 with
`V90M_OPT_K56_V1`), `exchanged` our MS went out, `chosen` the version it
selected, `declined` the server's NAK, `agreed` its ACK(1); `profile`,
`law`, `trn1b` and `js_words` the training as we received it (`profile` 1
when TRN1C ran 12000 symbols or more, a real server's). A struct and a function of their own, as
`v90m_get_restarts`: `v90m_stats` keeps its size within 0.7. `v90m_k56`
kept its size from 0.7.2 to 0.7.6; 0.8.0 appends four fields (20 -> 36
octets): rebuild against the new header.

| `v90m_k56` | |
|---|---|
| `offered` | the versions our CL offered, a mask (bit 0 version 1, bit 1 version 2): 3 by default, 2 with `V90M_OPT_K56_V2_ONLY`; 0 when no CL went out (the caller sent no CRd) |
| `exchanged` | 1: the client's MS selected K56flex (it carried the K56flex block) |
| `chosen` | the version that MS selected: the highest version bit of its version octet (the octet's low five bits; 0x20 and 0x40 are not versions), 1 or 2 (3 to 5 for bits not yet defined); 0 with no such MS, or no version bit in it |
| `declined` | 1: we declined it (version 1 without `V90M_OPT_K56_V1`: V.8bis NAK(3)); V.8 followed as without K56flex |
| `agreed` | 1: we acknowledged it (ACK(1)); K56flex's Phase 2 follows, and the call is `V90M_CONN_K56FLEX` once the client's INFO1c takes it up |
| `profile` | (0.8.0; this and the next three are 0 until K56flex's start-up, after our flagged INFO1a, has run in the call) its training: 0 SM56's lengths, 1 a real server's (`V90M_OPT_K56_REAL`) |
| `law` | its downstream: 0 mu-law, 1 A-law (`V90M_OPT_K56_ALAW`) |
| `trn1b` | 1: TRN1B was sent (0 with `V90M_OPT_K56_V1_NO_TRN1B` and a version-1 MS) |
| `js_words` | J words (32 symbols each) our Js carried: 4 with SM56's profile; with the real one, until the client's S was heard and 0.3 s more |

A WebTV Plus of early flash (version 1 alone) is expected to read `offered
3, exchanged 1, chosen 1, declined 1, agreed 0` and connect in V.34 (from
the disassembly of its controller, V1.101, and the simulator; not yet seen
on a live call); a version-2 client
`3, 1, 2, 0, 1`; before 0.7.2 (or with `V90M_OPT_K56_V2_ONLY`) the WebTV
read `2, 0, 0, 0, 0`: it dropped our CL without a word.

## x2's figures

Added in 0.8.0. `void v90m_get_x2(const v90m_t *m, v90m_x2 *x)`: with
`V90M_MOD_X2`, what the x2 start-up took up, kept after the end until
`v90m_reset`; cheap. All 0 without x2 (`marker` -1). The header's
comments give each field; when calling (our x2 client, 0.8.0) the same
fields read from our side:

| `v90m_x2` | answering | calling |
|---|---|---|
| `offered` | x2 offered in this call | x2 offered (on an A-law line only with `V90M_OPT_X2_ALAW`) |
| `law` | 1: A-law x2 | 1: A-law x2 |
| `marker` | the client's start-up marker (0x4d from a Courier) | the marker we sent, 0x4d |
| `retrains_far`, `retrains_ours` | the client's Tone A / ours | the server's Tone B / ours |
| `rec_w0`, `rec_w1` | our record's words 0 and 1 | the server's record as we received it |
| `asked_index` | the index of the client's latest MP | the index of our latest MP |
| `cap_ignored` | MPs asking more than `max_down_bps`, served | 0 |
| `up_bps` | the client's upstream | our upstream |

Added after 0.10.7. `int v90m_get_x2_refused(const v90m_t *m,
v90m_x2_refused *r, size_t size)`: answering, what the client's MP asked
for when we could not serve it and ended the x2 call for that
(`V90M_STOP_RATE` in `v90m_get_data_end` says only that it was so).
`why`: 0 nothing refused, 1 the rate index, 2 the MD field, 3 the pad mode,
4 no upstream rate that we receive; `index`, `md`, `pad_mode` are the MP's
fields and `mp` its four words as received. Give
`sizeof(v90m_x2_refused)`; the return is the library's own, or
`V90M_EINVAL`. All 0 when calling. For a log line at the end of a call.

## Quick Connect

Added in 0.7.4. `void v90m_get_qc(const v90m_t *m, v90m_qc *q)`:
answering, what V.92's Quick Connect did in the call (see
[answering.md](answering.md), "V.92 Quick Connect"). Settled field by
field as the call goes, kept after the end until `v90m_reset`; cheap, fine
after every sample, also from a callback. All 0 when calling and, but for
`v8bis_ack` (V.8bis comes first), before a QC1a has been heard. A struct
and a function of their own, as `v90m_get_k56`: `v90m_stats` keeps its
size within 0.7, and so does `v90m_qc` (ten ints). Quick Connect is part
of `V90M_MOD_V92`; `V90M_OPT_NO_QC` turns it off. The QC1a reported is the
first heard in the call, the one acted on: a QC1a sent again after a
fallback is not taken.

| `v90m_qc` | |
|---|---|
| `heard` | 1: a QC1a (two equal copies) during our answer tone, whether or not we acted on it (with `V90M_OPT_NO_QC` or after K56flex was agreed it is heard and ignored) |
| `uqts` | its UQTS (WXYZ) as the Ucode QTS uses, 61 to 87; -1 for WXYZ 1111 (a call coming off modem-on-hold) or an octet that is not an analogue modem's QC1a: ignored, and V.8 goes on; 0 when not heard |
| `lapm` | its P bit (LAPM asked for); 0 when not heard |
| `accepted` | 1: we answered it with QCA1d, QTS and ANSpcm |
| `level_db10` | the ANSpcm level our QCA1d named (LM), in 0.1 dBm0: -95, -120, -150 or -180; 0 when not accepted |
| `toneq_ms` | milliseconds from the end of our QCA1d to the start of the caller's TONEq (a run that began within the 2 s, so 1 to 2000; it may be taken up to about 2.1 s); 0 for none |
| `fallback` | 1: no TONEq within 2 s: our answer tone again and V.8 (9.2.4.3) |
| `bypass` | `v90m_state.odp_bypass` once a QC1a is heard: V.42's ODP / ADP skipped. For an accepted call without a fallback that is both P bits set (9.2.5); otherwise V.8's rule (V.92 at both ends, LAPM in CM and JM, 9.3.1), so after a fallback it can be 1. 0 when no QC1a was heard, even where `odp_bypass` is 1 (a V.92 call that sent none) |
| `short_p2` | 0: short Phase 2 not run; 1: completed (9.4.1); 2: begun, then the full Phase 2 took over |
| `v8bis_ack` | 1: with `V90M_MOD_K56`, the client's V.8bis MS left the modulation to V.8 (no K56flex block) and got our ACK(1) (V.8bis 9.7, 9.9.1), with or without a QC1a after it. `v90m_k56.exchanged` still means the MS carried the K56flex block |

`odp_bypass` under Quick Connect: set when both P bits are (the caller's in
its QC1a, ours mirroring it in QCA1d), before Phase 2 is over; the V.42
endpoint should then start without ODP / ADP detection
([error-control.md](error-control.md)). Without a QC1a it is 0.7.3's rule.

A typical Quick Connect call reads `heard 1, uqts 70, lapm 1, accepted 1,
level_db10 -150, toneq_ms` between 1 and 2000, `fallback 0, bypass 1, short_p2
1`; one whose caller never sent TONEq, `heard 1, accepted 1, fallback 1,
toneq_ms 0, short_p2 0`.

## How a call ended after data mode

Added in 0.7.5. `void v90m_get_data_end(const v90m_t *m, v90m_data_end
*e)`: which of the modem's checks ended a call that had reached data mode,
and where it fired: in data mode, in a rate renegotiation (and which part of
it, who began it, how far it had come) or in a retrain. Answering V.34
(also when a V.90 caller's INFO1a selected it) and V.90; calling V.34.
Settled when the call ends (`v90m_state.end`), kept until `v90m_reset`;
cheap, fine after every sample, also from a callback. Nothing in it (`check`
`V90M_STOP_NONE`, `stage` `V90M_STAGE_NONE`, `reneg_far`, `reneg_ms` and
`snr_db10` -1, the rest 0) while the call goes on, after a start-up that
failed (`v90m_diag` says why), and for every other modulation (V.92, x2,
K56flex, HST, the calling V.90 modem and the older ones). A struct and a
function of their own, as `v90m_get_qc`: `v90m_stats` keeps its size within
0.7, and so does `v90m_data_end` from 0.7.5 on.

For the line a host logs when the call is over, "lost" can now say which
check and where:

```c
v90m_data_end x;
v90m_get_data_end(m, &x);
if (x.check != V90M_STOP_NONE)
    log("ended: %s in %s%s (renegotiation %s, %d ms in; asked %d, offered %d;"
        " SNR %.1f dB, level %.1f dB, quiet %d ms)",
        v90m_stop_name(x.check), v90m_stage_name(x.stage),
        x.stage == V90M_STAGE_RETRAIN ? v90m_phase_name(x.retrain_phase) : "",
        x.reneg_far < 0 ? "-" : x.reneg_far ? "far" : "ours", x.reneg_ms,
        x.far_ask_bps, x.our_rx_bps, x.snr_db10 / 10.0, x.level_db10 / 10.0,
        x.quiet_ms);
```

| `v90m_data_end` | |
|---|---|
| `check` | `v90m_stop`: which check ended the call (below) |
| `stage` | `v90m_stage`: where it fired (below) |
| `retrain_phase` | `V90M_STAGE_RETRAIN`: the retrain's phase, `V90M_PHASE_PHASE2`, `_PHASE3` or `_PHASE4`; otherwise `V90M_PHASE_NONE` |
| `reneg_far` | a renegotiation's stage: 1 the far end began it (its S), 0 we did (our rate drop, `v90m_cleardown`); otherwise -1 |
| `reneg_ms` | ... milliseconds from our first signal of it (V.34: our S; V.90: our Rd) to the end; 0 in `V90M_STAGE_RENEG_S`, before it; otherwise -1 |
| `tx_again`, `rx_again` | `V90M_STAGE_RENEG_B1`: 1 our transmitter was sending data again (our B1 out), 1 our receiver was (the far end's B1 had passed); otherwise 0 |
| `far_ask_bps` | a renegotiation's stage: the most the far end's MP (V.34) or CP (V.90) of it asked for our transmit, bit/s; 0 before one came (and in a cleardown's) |
| `our_rx_bps` | ... the most our MP of it offered for our receive (V.90: the upstream), bit/s; 0 before it went out (`_RENEG_S`, `_RENEG_TRAIN`) and in a cleardown's |
| `snr_db10` | our receiver's signal to error as the check fired, 0.1 dB, 0 to 600; -1 in `V90M_STAGE_RETRAIN` |
| `level_db10` | the far signal out of our receiver's equaliser against a 4-point symbol's, 0.1 dB, as the check fired; the signal watch counts below -120; 0 in `V90M_STAGE_RETRAIN` |
| `quiet_ms` | how long the signal watch had found the level below that, ms (it fires at 2500, at about 500 until 0.9.9) |

`v90m_stop` (its `v90m_stop_name` in brackets):

| | |
|---|---|
| `V90M_STOP_NONE` (0, `none`) | no report |
| `V90M_STOP_SIGNAL` (`signal`) | our receiver's signal watch: the far signal 12 dB or more under its nominal for 2.5 s (half a second until 0.9.9; `P34_ERR_CARRIER`, `DX_ERR_CARRIER`: `V90M_END_LOST`). Answering V.90, from 0.8.0, also a renegotiation of ours whose Rd no S answered in V.90 9.6.1's time, and the one retrain that follows it (cause `rx_lost`) failing in its Phase 2 (`V90M_STAGE_RENEG_MP`, `level_db10` not low; `v90m_diag` names the Phase 2 failure, or `P34_ERR_CARRIER` for a second such Rd in the call): the caller has gone and the line brings noise or a tone in its place (docs/answering.md, "When the caller hangs up") |
| `V90M_STOP_B1` (`b1`) | the far end's B1 more than one bit in eight wrong, in a V.34 start-up's Phase 4. V.34 and answering V.90 train again there instead (a retrain of ours, cause `rx_errors` in V.34, one step lower) and do not report it: too many such retrains end the call as `retrains`' limit says, before data mode as a failed start-up. The test itself: from 0.8.16 (V.34 either role, answering V.90's V.34 upstream, answering x2) B1 passes if the whole frame is at most one bit in eight wrong, or if, at some mapping-frame boundary from half its data frame on, the frames before it are and our receiver's error at B1's end is within the rate's limit (the error watch's: the line clean, so the wrong bits after are the sender's data); up to 0.8.15 only the whole frame counted. V.34 makes B1 a whole data frame of ones but asks no receiver to reject it, and a sender may cut it short and send data (a D-Modem build of 2026-11: ones for 10 of 15 frames, 144 of 1092 bits wrong over the frame). A wrong rate, polynomial or frame phase still fails (a U.S. Robotics Courier's B1 under the wrong polynomial: 30 % or more wrong at every boundary). A B1 good for its first half and garbled after it by the line fails as before (the error over the limit). Answering K56flex keeps the whole-frame count (it tells its two upstream hypotheses apart with it). In a renegotiation that is a retrain of ours from 0.7.5 on (0.7.4 ended the call there, as lost), and in answering V.90's start-up from 0.9.0 (cause `ours`; 0.8.2 ended the call there) |
| `V90M_STOP_RATE` (`rate`) | no data signalling rate in common, or one that cannot be set up |
| `V90M_STOP_CLEARDOWN_FAR` (`cleardown_far`) | the far modem cleared down (a renegotiation's MP exchange whose MP carries no rate) |
| `V90M_STOP_CLEARDOWN_OURS` (`cleardown_ours`) | `v90m_cleardown` (the same, ours) |
| `V90M_STOP_RETRAINS` (`retrains`) | one more retrain was due past the limit (`V90M_END_RETRAIN_FAILED`); why it was due: `v90m_restarts.last`. V.34: from the third retrain within 30 s on, each one takes both directions one rate lower, and at the lowest rates the next one ends the call; each minute of data without a break allows one rate more again |
| `V90M_STOP_RETRAIN_FAILED` (`retrain_failed`) | a retrain's start-up failed (`V90M_END_RETRAIN_FAILED`); how: `v90m_diag.error` |
| `V90M_STOP_OTHER` (`other`) | another cause: `v90m_diag.error` |

`v90m_stage` (its `v90m_stage_name` in brackets):

| | |
|---|---|
| `V90M_STAGE_NONE` (0, `none`) | no report |
| `V90M_STAGE_DATA` (`data`) | data mode, no renegotiation under way |
| `V90M_STAGE_RENEG_S` (`reneg_s`) | a rate renegotiation: the far end's S heard, its S-bar not yet, nothing of ours sent |
| `V90M_STAGE_RENEG_TRAIN` (`reneg_train`) | ... our S, S-bar and TRN (V.34) or Rd, Rd-bar and TRN2d (V.90): before our MP |
| `V90M_STAGE_RENEG_MP` (`reneg_mp`) | ... the exchange of MP and MP' (V.90: of MP and CP, and the silence and Rt that a CPs asks for) |
| `V90M_STAGE_RENEG_B1` (`reneg_b1`) | ... E and B1: data had begun again in one direction or in none (`tx_again`, `rx_again`) |
| `V90M_STAGE_RETRAIN` (`retrain`) | a retrain (`retrain_phase`). A retrain due past the limit reads the stage it was due in instead |

`const char *v90m_stop_name(v90m_stop s)`, `const char
*v90m_stage_name(v90m_stage s)`: never NULL, `"?"` outside the enum, the
same within 0.7.x.

## The negotiation

Added in 0.8.0. `void v90m_get_negotiation(const v90m_t *m,
v90m_negotiation *n)`: what V.8 said, and which modulation the start-up is
on and why, either role, for a host that shows its owner why a modem does
not connect. `v90m_diag.selected` names a modulation only once it is
chosen; this also tells the fallbacks an answering modem tries on a caller
without V.8, before anything of the caller is heard. Cheap, fine after
every sample; a host that wants only the changes sets
`V90M_OPT_NEG_EVENTS` and reads it (and `v90m_get_diag`) at each
`V90M_EV_NEGOTIATION`. With m or n NULL it does nothing.

| `v90m_negotiation` | |
|---|---|
| `far_menu` | 1 once the far modem's V.8 menu was received: answering, its CM; calling, its JM. 0: the next four are 0. A menu that was sent but not understood is not told apart from none |
| `cm_modes`, `jm_modes` | `V90M_V8_*`, bit n for item n of Table 4/V.8: what the calling modem offered in CM, and what the answering modem's JM kept of it. Modulations the library does not have (V.23, V.17, ...) show in the CM |
| `cm_pcm`, `jm_pcm` | `V90M_V8_PCM_*`: PCM modem availability in CM and JM |
| `trying` | `v90m_conn`: the modulation the start-up is on. `V90M_CONN_V22BIS` for V.22 and V.22bis until the connection says which |
| `basis` | `v90m_basis`: `V90M_BASIS_V8` JM chose it; `V90M_BASIS_QC` answering, V.92 Quick Connect taken in V.8's place; `V90M_BASIS_HEARD` the far modem's signal for it was heard (x2 and K56flex too, which the client's own signals choose); `V90M_BASIS_TRYING` answering a caller without V.8, our fallback with nothing of the caller heard on it; `V90M_BASIS_NONE` with `V90M_CONN_NONE`, nothing yet |

An answering modem whose caller sends nothing, with V.22, V.21 and Bell
212A offered, reads `V.22bis` trying once V.8 has given up, `Bell 212A`
trying 4 s later (its answer tone; the V.22bis receiver goes on listening,
so both are on offer), and `V.21` trying 4 s after that. A V.21 caller that
first speaks after that silent wait reads `heard` only once connected.
`trying` and `basis` follow the call as `v90m_diag.selected` does and are
kept after the end, until `v90m_reset`.

`V90M_BASIS_V8` is told from the moment our JM names the modulation, which
can be before `v90m_state.used_v8` reads 1. Calling, `far_menu` turns 1
when JM is decoded, about 0.1 s before `trying` and `basis` name its choice. Not every event changes what
this function tells: most during training are changes of
`v90m_diag.phase`.

A V.92 Quick Connect that is taken ("Quick Connect" above) stands in V.8's
place with no CM or JM: `far_menu` stays 0 although `v90m_state.used_v8` is
1, and `trying` reads `V.90`, and `V.92` once a Phase 3 with PCM upstream
has begun (without PCM upstream it stays `V.90`), with `V90M_BASIS_QC`. One
that falls back goes on to V.8, whose menus are told as for any caller;
`used_v8` reads 0 again until its CM, so a caller that then sends none is
told as one without V.8 (`V90M_BASIS_TRYING`).

## The answerer's steps: `v90m_get_step`

Added in 0.9.0. `int v90m_get_step(const v90m_t *m, v90m_step *s, size_t
size)`: answering a caller without V.8, the start-up the modem began last
and when, in ms after our answer tone began, for a log line at each step.
A step is each start-up begun on our own timing once the answer tone has
gone by with no CM (HST's wait for its back channel, V.22bis's wait,
Bell 212A's 2225 Hz 4 s into it, V.21, V.23, V.23 early's trial) or on
what was heard (V.32bis on AA, V.21 on a 980 Hz mark, Bell 103 on 1270 Hz,
V.FC on its 800 Hz). Each one changes `v90m_negotiation.trying` or the
phase, so with `V90M_OPT_NEG_EVENTS` each raises `V90M_EV_NEGOTIATION`:
read this there. Versioned by size as `v90m_get_echo` is; safe from a
callback.

| `v90m_step` | |
|---|---|
| `size` | octets filled |
| `step` | `v90m_conn`: `V90M_CONN_HST`, `V90M_CONN_V22BIS` (V.22bis's wait; V.22 and Bell 212A when the caller starts on it), `V90M_CONN_BELL212A` (our 2225 Hz), `V90M_CONN_V21`, `V90M_CONN_BELL103`, `V90M_CONN_V23`, `V90M_CONN_V32BIS`, `V90M_CONN_VFC`; `V90M_CONN_NONE` before the first, after V.8, and calling |
| `step_ms` | when it began (its first sample), ms after our answer tone's first sample, 65535 at most; -1 with `V90M_CONN_NONE` |
| `ans_ms` | our answer tone's first sample, ms into the call (`v90m_get_restarts`' clock): 200, or later after K56flex's V.8bis; -1 before it, and calling |

A caller that sends nothing, on the ISP's mask (0x5fff, K56flex's V.8bis
first: the tone at 1990 ms): `V.22bis` at 5075, `Bell 212A` at 9075,
`V.21` at 13075 and `V.23` at 33075; with `V90M_OPT_V23_EARLY`, `V.23` at
13075, `V.21` at 16075 and `V.23` at 36075 (tested; "V.23 early").

## All of it at once: `v90m_get_status`

Added in 0.8.0 (API-I1). `int v90m_get_status(const v90m_t *m,
v90m_status *s, size_t size)` fills one versioned struct with every status
the separate getters give: `state`, `stats`, `diag`, `v34_cap`,
`restarts`, `k56`, `x2`, `qc`, `data_end` and `negotiation`, each the very
struct its getter fills, with the same values at the same moment, and
`line`, the host's line events taken (below; it has no getter of its own)
(`test/api/test_getters_compat.c` checks it field for field through V.90,
V.92, x2 and K56flex calls, and `test_answer_hst` through HST's).

- Pass `sizeof(v90m_status)` as your program knows it. The library fills
  `min(size, its own sizeof)` octets: a program built against an older,
  smaller `v90m_status` gets exactly the prefix it knows, and the octets
  past it are not touched. A larger `size` (a program built against a
  later release) gets the rest zeroed, so members this library does not
  know read 0. `s->size` is set to the octets filled from the library's
  own struct.
- It returns the library's own `sizeof(v90m_status)` (so a program can
  tell a newer library), or `V90M_EINVAL` for a NULL `m` or `s` or a
  `size` under `sizeof(size_t)`, with nothing written.
- Members are only ever appended. A member struct that grows in a later
  release is appended again whole at the end, never grown in place, so
  the offsets a program was built with stay right.
- It costs the ten getters together: read it once a block (as
  `v90m_process_*` returns), not once a sample. Safe from a callback.

### The symbol rates (0.8.1)

Appended in 0.8.1, after `line` (the first members appended after 0.8.0;
0.9.0's `v90m_echo`, the link supervisor's, comes after them):

| member | |
|---|---|
| `int pad_080` | always 0. 0.8.0's struct ends with `line`, at 348 octets on a 64-bit host, padded to its `sizeof` 352 (344 with no padding on 32-bit): this member takes that padding, so that the members after it start at or past every 0.8.0 library's `sizeof` |
| `int tx_sym_rate` | the symbols a second of what we send |
| `int rx_sym_rate` | ... of what we receive |

Each is the data mode's, in force or last reached, like `state.tx_bps`:
0 before data mode, set when it is reached, held through a retrain or a
rate renegotiation and after the end, cleared by `v90m_reset`. A V.34
direction reads 2400, 2743, 2800, 3000, 3200 or 3429 (V.34 Table 1). A PCM
direction reads 8000 (its symbols are the network's samples), so that 0 keeps meaning "no V.34-family
data mode": V.32bis, V.22bis, V.22, V.21, Bell, V.23 and HST read 0 both
ways.

| data mode | answering tx / rx | calling tx / rx |
|---|---|---|
| V.34 | the symbol rate / the same (this modem uses one rate both ways) | the same |
| V.90 (V.92 with V.34 upstream too) | 8000 / the caller's upstream, 3000, 3200 or (0.9.0) 3429 | upstream / 8000 |
| V.92 with PCM upstream | 8000 / 8000 | 8000 / 8000 |
| x2, K56flex | 8000 / the client's upstream, 3200 | 3200 / 8000 |

A V.90 caller whose INFO1a selects V.34 is a V.34 call (`V90M_CONN_V34`):
its rate both ways. With `V90M_OPT_V34_NO_3429`, or a far modem that does
not allow 3429, V.34 and V.90's upstream read 3200 at most.

Through a retrain the engine's figure stays until the retrain's Phase 3
begins; a retrain that settles on another symbol rate shows it from there,
a moment before its data mode (and before `tx_bps` changes). Read the
pair together with `state.modulation`.

A program that must tell whether the library it runs against knows these
members compares `v90m_get_status`'s return (the library's own `sizeof`)
with `offsetof(v90m_status, rx_sym_rate) + sizeof(int)`: a 0.8 library
returns less, and the two read 0 there (past its `sizeof`, zeroed).
`test/api/test_getters_compat.c` shows 3429 both ways at 33600 in a V.34
call, 3200 with `V90M_OPT_V34_NO_3429`, a V.90 call's upstream (3429, and
3200 with the option at both ends), V.92's,
x2's and K56flex's, and 0.8.0's size getting its prefix alone.

### The echo cancellers (0.9.0)

Appended in 0.9.0 after `rx_sym_rate`: `v90m_echo echo`, which
`int v90m_get_echo(const v90m_t *m, v90m_echo *e, size_t size)` also fills
(the link supervisor's stage 1, issue #23). It is versioned by size as
`v90m_get_phase2` is: pass `sizeof(v90m_echo)` as your program knows it;
the library fills `min(size, its own sizeof)` octets, zeroes the rest of a
larger size, sets `e->size` to the octets filled and returns its own
`sizeof(v90m_echo)`; `V90M_EINVAL` for a NULL `m` or `e` or a `size` under
`sizeof(size_t)`. It says where each echo canceller has put
the echo of what we send, and how much of it it takes away. A VoIP jitter
buffer that grows or shrinks moves that echo; once it leaves its canceller's
window it is no longer cancelled, the model fades (the loss rises) and the
SNR falls, and no lower rate mends it.

| member | |
|---|---|
| `size_t size` | the octets filled |
| `int valid` | 1: the figures are live: V.34 (either role), or the answering V.90 / V.92 modem's V.34 upstream, in data mode or a rate renegotiation. 0 otherwise (before data mode, in a retrain, after the end, every other modulation and the V.90 / V.92 caller), and every figure below -1 |
| `int in_db10, res_db10` | the received power into the cancellers and left after them, 0.1 dB below full scale (32767 squared); -1 for V.90, whose upstream does not measure them |
| `int near_delay` | samples from our sending to the start of the near canceller's 12 ms window |
| `int near_peak` | its strongest tap within that window; -1 while the model is empty |
| `int near_loss_db10` | the echo path's loss as modelled, 0.1 dB; -1 while the model is empty (a line with no echo) |
| `int far_delay, far_peak, far_loss_db10` | the same for the far canceller, the echo a round trip later (V.34 only, when the round trip is long enough for one); -1 when there is none |
| `int reserved0` | always 0: the struct ends on its alignment, so that a member appended later is never in padding a smaller build did not read (as `v90m_phase2_t`'s, #40) |

Cheap: fine to read after every sample, and safe from a callback.
`test/api/test_getters_compat.c` shows it at both ends of V.34 and V.90
calls, with a hybrid behind the caller and without.

### V.FC's frames

Appended after `echo`: `v90m_vfc vfc`, which
`int v90m_get_vfc(const v90m_t *m, v90m_vfc *f, size_t size)` also fills
(issue #43), versioned by size as `v90m_get_echo` is. It holds V.FC's
800-baud exchange, for a host's call log: the caller's 40-bit frames C0-C4
as our receiver decoded them (logged only: they change nothing), and our
A0-A6. A Courier set up otherwise
(its S54, 3429 off) sends other frames; the log shows which. A frame is
its bits 15-39 in a `uint32_t`: bit i is frame bit 15 + i, so printing
bits 0 to 24 in that order gives them as sent; bits 15-17 are the step
code (C0 000, C1 101, C2 010, C3 110, C4 111).

| member | |
|---|---|
| `size_t size` | the octets filled |
| `int valid` | 1 once the caller's 800 Hz was heard (V.FC's start-up runs), kept after the end until `v90m_reset`; 0 in any other call, and every member below 0 (`idle_bits`, `onset_ms` -1) |
| `uint32_t c[5]` | C0-C4 as last decoded; 0 none |
| `int c_copies[5]` | copies of that value heard in a row (255 at most) |
| `int c_other` | frames heard with another step code (255 at most) |
| `uint32_t a[7]` | A0-A6 as we send them: the spec's fixed bits, whatever the caller's frames say (no capture shows a Courier answerer change one) |
| `int idle_bits` | our idle before A0 (the spec's n_idle, even), set by the caller's onset; -1 until fixed |
| `int onset_ms` | the caller's 1025 Hz onset, ms after our start-up began (after the answer tone); -1 none heard |
| `int reserved0` | always 0, as `v90m_echo`'s |

Calling, the same members from our 800 Hz on: `c` our C0-C4 (fixed:
spec 10's, the answerer's A0, A1, A3, A4 and A6) and `c_copies` how many
of each we have sent; `a` the answerer's A0-A6 as last decoded (0 none;
the Courier's A2 is not 4.2's); `c_other` its frames with another step
code; `idle_bits` -1; `onset_ms` its alternation heard, ms after our 800
Hz began.

Cheap: fine to read after every sample, and safe from a callback.
`v90m-replay -C` prints it. `test/api/test_vfc_api.c` checks it against
the simulated caller's frames, through `v90m_status` too.

The 0.7 getters (`v90m_get_state`, `v90m_get_stats`, `v90m_get_diag`,
`v90m_get_v34_cap`, `v90m_get_restarts`, `v90m_get_k56`, `v90m_get_x2`,
`v90m_get_qc`, `v90m_get_data_end`, `v90m_get_negotiation`) stay, as the
parts `v90m_get_status` is made of (owner's ruling D-F3): nsdiald, v90d
and every 0.7 program build unchanged. They are deprecated for new code
in favour of `v90m_get_status`; none is dropped in 0.8.

## V.FC's start-up diagnosis: `v90m_get_vfc_start`

Added in 0.8.11. `int v90m_get_vfc_start(const v90m_t *m, v90m_vfc_start *s, size_t size)`
tells what the answering modem's V.FC receiver made of the caller's
training 1 and sequence 2, and whether the caller's frames carried a WebTV
box's mark, for a host's log of a start-up that failed (`VFCA_ERR_NO_E`,
`VFCA_ERR_NO_SWITCH`) or went through. Answering only: frozen where the
engine stopped (nothing runs after a failure), kept after the end until
`v90m_reset`; `valid` 0, and every member 0 but those that say -1 below,
in any other call (calling too) and before the caller's 800 Hz. A struct
of its own (not appended to `v90m_vfc`, which `v90m_status` holds whole),
versioned by size as `v90m_get_echo` is: the library fills min(`size`,
its own sizeof) octets, zeroes the rest of a larger `size`, sets `size` to
the octets filled and returns its own sizeof; `V90M_EINVAL` for NULL `m`
or `s` or a `size` under `sizeof(size_t)`. Symbols are our receiver's, 0
the caller's first 2-point symbol (a Courier's switch is 8191, a
WebTV's 7936).

| member | |
|---|---|
| `size_t size` | the octets filled |
| `int valid` | 1 once the caller's 800 Hz was heard (as `v90m_vfc.valid`) |
| `int error` | the start-up's failure as `v90m_diag.error` codes it (`v90m_err_name` gives "VFCA_ERR_NO_E" ...); 0 none, or not yet. (0.8.12) 0 too once data mode was reached (the caller's E heard): how a connected call ended (the far end's cleardown, the carrier lost) is the end reason's, not this |
| `int rx_sw` | the caller's ones -> zeros switch, heard in its bits; -1 none |
| `int r_far` | the caller's R as heard (16 bits); 0 none |
| `int r_ours` | our R as sent; 0 before our sequence 2 |
| `int line_db10` | the start-up's estimate of the line, 0.1 dB (our R's rates come from it); -1 before our sequence 2 |
| `int known_bad` | the caller's absolute segment from its symbol 600: 4-point decisions that were not its known symbols (a lock check; 0 on a good line) |
| `int t1_sw` | our training 1's switch at the caller's receiver's symbol: 8191, or 7936 to a caller with the mark (not with `V90M_OPT_NO_VFC_WEBTV_T1`); fixed as our training 1 begins, 0 before |
| `int webtv` | 1: the caller's frames carried the mark (two copies alike), the option set or not |
| `int c0_webtv` | 1: its C0 is the WebTV's (frame bits 20 and 36 differ from the Courier's); logged only |
| `uint32_t c0` | its C0 (bits 15-39 as in `v90m_vfc`; the mark never overwrites it); 0 none |
| `uint32_t cx` | the mark as last decoded, bits 15-39; 0 none |
| `uint64_t win` | the last 64 bits our receiver decoded, from the caller's training 1's differential segment on, the newest in bit 63 |
| `int win_bits` | bits decoded so far, 64 at most: the newest `win_bits` of `win` are valid |
| `int reserved0` | always 0, as `v90m_echo`'s |
| `int s_ms` | (0.8.12) the caller's S heard by our S watch, ms from our training 1's first sample; -1 none. Our switch goes out at 2442 ms (2516 without the WebTV layout) and our zeros end 79 ms later: a Courier's S comes over them, a WebTV's after them |
| `int s_dbm10` | (0.8.12) the loudest 5 ms block our S watch measured after our switch, to the S heard or the start-up's end, dBm0 x 10 of what our echo canceller leaves (with no S heard: how loud the caller got); -999 none |
| `int res_dbm10` | (0.8.12) our echo's residue late in our training 1, dBm0 x 10: a WebTV's S is heard 6 dB over it and over -43 dBm0; -999 none |
| `int e_after_sw` | (0.8.12) the caller's E heard, symbols after its switch (`rx_sw`): a Courier's some 2700, a WebTV's waited for up to 30000; -1 none |
| `int s_late` | (0.8.13) 1: the caller's S heard 40 ms or more after our zeros ended, in our silence (a WebTV's and D-Modem's way; a Courier's comes over our zeros). Such a caller gets the WebTV's waits with or without the mark (not with `V90M_OPT_NO_VFC_WEBTV_T1`) |
| `int s_drops` | (0.8.13) locks dropped: the receiver's decisions on the caller's absolute segment off more than 170 of 679 times, and the S watch run again (not with `V90M_OPT_NO_VFC_WEBTV_T1`); `known_bad` counts again from the next S |
| `int drop_bad` | (0.8.13) the last dropped lock's `known_bad`; 0 none |
| `int n_rec`, `uint32_t rec[6]` | (0.8.13) the caller's sequence 2 message: records read (6 at most), each its tag << 20 \| value as sent, the first bit high. The values are the coefficients of the precoder it asks of our signal, 0 for none |
| `int clock_ppm` | the caller's symbol clock against ours, ppm (positive: its symbols longer), as our receiver held it when our sequence 2 began; 0 before. A Courier's within some 100 of 0; a Rockwell V.FC modem's (3422.22 baud, D-Modem's) about +1855 (vfc/README.md, "A Rockwell caller's clock") |
| `int rockwell` | 1: `clock_ppm` from 1000 to 2700, taken for a Rockwell's, and our sequence 2 and data sent at its clock (3422.22 baud on 1955.56 Hz, a pulse of its own). Never with `V90M_OPT_NO_VFC_WEBTV_T1` |
| `int post_ones` | Consecutive ones immediately after the sixth WebTV record, capped at 4096. The first zero freezes the count. |
| `int r_repeated` | Set when the answerer sends a second rate delimiter for a stalled WebTV. |

Headers with the two preceding fields define `V90M_HAS_VFC_R_REPEATED`. Check the
returned size when running against an older library. The retry requires
the WebTV mark and C0, all six records and 4096 uninterrupted ones.
At 8192 uninterrupted ones the answerer repeats the complete message
once. The public count stays at 4096 and the flag stays set.
`V90M_OPT_NO_VFC_WEBTV_T1` disables both attempts. The answerer still requires
a valid E before entering data mode.

Headers defining `V90M_HAS_VFC_RETRAIN` also expose the most recent
caller-initiated retrain through this getter. Check the filled size before
reading appended fields. The startup error remains zero for calls that
reached data. Read `v90m_diag.error` for any subsequent failure.

| Field | Meaning |
|---|---|
| `retrain_requests` | Detected requests, including one refused at the retrain limit. Zero means there is no retrain to inspect. |
| `retrain_retries` | Extra answer preambles started for the latest request, from zero to two. |
| `retrain_symbols` | Total answer symbols generated for this request, including retries. |
| `retrain_rx` | Current or final receiver state. Zero waits for a reversal, one reads rate words, two indicates the data receiver restarted. The receiver can return to zero if the caller resumes the request. |
| `retrain_r`, `retrain_e` | Rate words decoded during the latest retrain. Zero means unseen. |

On two [WebTV startup profiles](../vfc/README.md#webtv-short-rate-renegotiation)
the answerer uses a −10 dBm0 reference (4988 RMS units) for training
and data, even when the host selected a different nonzero transmit level.
The answer tone, ID and 800-baud exchange use the configured level.
The answerer adjusts its receive constellation after short exchanges to
16800 and 19200 bit/s and increases transmit data amplitude by 0.63 dB
at 19200. The configured rate limits and mute still apply.
`V90M_OPT_NO_VFC_WEBTV_T1` disables all WebTV adaptations, including these
adjustments. A completed short exchange counts in retrain statistics and
releases its slot in the three-request limit. A full restart keeps its slot.

When the caller restarts the 1025 Hz channel during a retrain, the
startup fields describe the new training. The new rate offer is in `r_far`.
The short exchange's rate words remain zero. The request count and
retry count survive this transition.

The next request replaces the exchange details. The last values survive
disconnect until reset. Use `VFC_START=1` with `v90m-replay -C` to display
them on continuous captures. A separate retrain excerpt lacks the receiver
state from data mode and cannot be appended directly to startup audio.

Cheap; safe from a callback. `test/api/test_vfc_api.c` reads it after a
caller with no E (`VFCA_ERR_NO_E`) and with the mark, the option on and
off; (0.8.12) after a WebTV that trains after us and sends its E 6 s
after its switch, and after a connected call's end (the caller's carrier
lost, a cleardown either way: `error` 0); (0.9.0) `clock_ppm` and
`rockwell` after each of those callers (at our clock: `rockwell` 0).

## V.90 / V.92 Phase 2: `v90m_get_phase2`

Added in 0.9.0. `int v90m_get_phase2(const v90m_t *m, v90m_phase2_t *p,
size_t size)` tells what the answering modem's V.90 / V.92 Phase 2 came
to: what each end said of itself (INFO0), what we projected for the
caller's upstream symbol rates (INFO1d), what the caller chose (INFO1a),
how far the line falls off at the top of the probing, and the rates the
call reached. It is there to see, on a bench or a live line, why a caller
took the upstream it took.

- Answering only. It is filled once a V.90 / V.92 Phase 2 has ended in
  this call, and stays until the next one begins: `V90M_ESTATE` before
  the first, and while a retrain's Phase 2 runs (its own result after);
  `V90M_ESTATE` for a call that never ran it (V.8 chose V.34, x2,
  K56flex, V.32bis ...). The calling side: `V90M_ENOTSUP`.
- Versioned by size, as `v90m_get_status`: pass `sizeof(v90m_phase2_t)`
  as your program knows it; the library fills `min(size, its own sizeof)`
  octets, zeroes the rest of a larger `size`, sets `p->size` to the octets
  filled, and returns its own `sizeof`. Members are only ever appended.
  `V90M_EINVAL` for a NULL `m` or `p` or a `size` under `sizeof(size_t)`.
  Nothing is written on any error. Safe from a callback.

| member | |
|---|---|
| `mode` | what INFO1a selected: `V90M_P2_V90` (Table 10: PCM down, V.34 up), `V90M_P2_V92` (Table 18/V.92: PCM both ways), `V90M_P2_V34` (Table 11: V.34 both ways) |
| `short_p2` | 1: V.92's short Phase 2 ran (no probing, no INFO1d: those members 0) |
| `info0_exchanged` | 1: this Phase 2 began with the INFO0 exchange. 0: a retrain's, which has none: `ours` is what we would have sent, `peer` holds only what the first one kept (`sr3429`, `allow3429`, `c1664`, `v92`), the rest 0 |
| `ours`, `peer` | our INFO0d and the caller's INFO0a (`v90m_info0`, below). `ours` is made again at the call from what the modem has now (its configuration and V.92 state), which is what this Phase 2's INFO0d said; it is not a copy kept from it |
| `info1d[6]` | INFO1d as we sent it, for 2400, 2743, 2800, 3000, 3200, 3429: `max_rate` (x 2400 bit/s, 0 "cannot be used"), `hi_carrier`, `preemph` |
| `info1d_min_pwr_red`, `info1d_add_pwr_red`, `info1d_freq_off` | INFO1d bits 12:14, 15:17 (dB) and 79:88 (0.02 Hz) |
| `info1d_table17`, `info1d_pcm_up` | 1: INFO1d went in Table 17/V.92's form (both INFO0s said V.92), whose bit 70 says PCM upstream is on offer (`info1d_pcm_up`) instead of carrying 3429's carrier |
| `up_sr`, `up_sym_rate` | INFO1a bits 34:36, the caller's upstream: 0..5 (2400 ... 3429) or 6 (PCM), and the same in symbols a second |
| `up_hi_carrier`, `up_preemph`, `up_max_rate` | INFO1d's entry for that rate, which the upstream takes (Table 10 bits 34:36); 0 for PCM |
| `down_sr`, `info1a_hi_carrier`, `info1a_preemph`, `info1a_max_rate` | Table 11's (V.34 mode): our transmitter's rate, carrier, filter and projection; `down_sr` 6 and the rest 0 in V.90 / V.92 |
| `info1a_md_len`, `info1a_uinfo`, `info1a_freq_off` | INFO1a bits 18:24 (x 35 ms), Table 10's 25:31 (the 2-point train's Ucode), bits 40:49 (0.02 Hz) |
| `probed`, `tilt_valid`, `tilt_db10` | the probing we received: its 3750 Hz tone against the tones' mean level from 600 to 3300 Hz, 0.1 dB (valid when both are above 0), what INFO1d's 3429 gate reads |
| `build_tilt_db10`, `build_force3429` | this library's build: the gate's threshold (`P2D_3429_TILT_DB10`, default -30: 3429 is projected under 3000 / 3200 when `tilt_db10` is below it) and the bench's `P2D_3429_FORCE` (1: 3429 projected strictly over every other rate whenever the caller allows it) |
| `up_bps`, `down_bps` | the data mode's rates (`v90m_state`'s `rx_bps`, `tx_bps`) |
| `mp_up_max_bps`, `mp_up_rates` | V.90 mode: our last MP's upstream ceiling (bits 24:27 x 2400) and rates (bits 36:48, bit 0 = 4800) |
| `cp_up_rates`, `cp_down_bps` | V.90 mode: the caller's last CP, its upstream rates (bits 36:48) and the downstream rate it asked |
| `reserved0` | always 0. The members before it end 4 octets short of an 8-octet boundary; it fills them, so that a member appended later changes `sizeof` on 64-bit hosts too (276 octets with a 32-bit `size_t`, 280 with a 64-bit one) |
| `b1u_fit` | (0.9.4, appended) V.92's B1u gate on this start-up: of the first 144 symbols of the caller's B1u, how many sat within a quarter spacing of their point (at scale 1 or the gain measurement's best); with linear receive, how many were read as the symbol sent once a small offset and time error are taken out, if at least 126 were. Under `build_b1u_min` the start-up failed there, before data mode, and the retrain offered no PCM upstream (the call went on as V.90). -1: not measured (mode not `V90M_P2_V92`, B1u not yet in, or the equalised A-law 24000 start, which is not gated). The record is replaced at the retrain's Phase 2, and a rejected start-up retrains in the very sample it is measured: a host that logs every V.92 start-up reads it once it leaves -1 |
| `build_b1u_min` | (0.9.4, appended) this library's build: the gate's threshold (`V92D_B1U_MIN`, default 100; 145 when built with the bench's `V92D_B1U_REJECT`, which fails every start-up). The struct is 284 octets with a 32-bit `size_t`, 288 with a 64-bit one, and ends on its alignment |

The rates (`up_bps` to `cp_down_bps`) are live: what they are at the call,
not what Phase 2 left (a rate renegotiation moves them).

`v90m_info0`: `bits`, the sequence from bit 12 on with bit n at bit n - 12
(INFO0d's 12..41, INFO0a's 12..28, the caller's parsed and coded again);
then decoded: `sr2743`, `sr2800`, `sr3429` (bits 12, 13, 14: supported in
V.34 mode), `allow3429` (bit 19: 0 says transmission at 3429 is
disallowed), `max_sr_diff` (bits 21:23), `c1664` (bit 25), `v92` (INFO0d
bit 27, INFO0a bit 26), `up3429` (INFO0d bit 40: V.90 with an upstream at
3429; 0 for INFO0a, which has no such bit).

V.90 leaves the choice of the upstream symbol rate to the caller (Table 10
bits 34:36: "consistent with information in INFO1d"); nothing obliges it
to take the one INFO1d projects highest. `test/api/test_phase2.c` reads it
after a V.90 and a V.92 call between two of the library's modems, checks
INFO1d against the projection made again from the probing, and, built
with `-DP2D_3429_TILT_DB10=-1000 -DP2D_3429_FORCE=1` (make check builds
it so as well, in `BUILD/force`), that 3429 is the one highest and that
our caller takes it.

## The line and the coding: `v90m_get_line`

`int v90m_get_line(const v90m_t *m, v90m_line *l, size_t size)`: the V.34
coding of both directions, how far the far end's clock and carrier are off,
and the line's response from the probing. Versioned by size as
`v90m_get_phase2` is; `V90M_EINVAL` for a NULL `m` or `l` or a `size` under
`sizeof(size_t)`. Safe from a callback, and cheap. A member with nothing to
say is `V90M_NA`.

| member | |
|---|---|
| `rx`, `tx` | the coding of the far end's transmitter as our receiver runs, and of ours, while data moves. `rx`: V.34 in either role and the V.34 upstream of an answered V.90, x2 or K56flex call. `tx`: V.34 only |
| `.carrier_hz10` | carrier frequency, 0.1 Hz (V.34 Table 2) |
| `.trellis` | states of the trellis code: 16, 32, 64 |
| `.nonlinear`, `.shaping`, `.precoding` | 1: the non-linear encoder on; expanded shaping (0 is minimum shaping); precoder coefficients other than zero |
| `.preemph` | pre-emphasis filter 0 to 10 (V.34 Tables 3 and 4). `rx`: what we asked of the caller, answering V.34, V.90 and K56flex; `tx`: what the far end asked of us |
| `tx_pwr_red` | V.34: the power reduction the far end asked of us, dB |
| `clock_ppm10` | the far end's symbol clock against ours, 0.1 ppm, positive: faster |
| `carrier_hz100` | the carrier's offset from nominal, 0.01 Hz, counted in the far end's own clock: a difference of the two clocks alone gives 0. It is what the line shifted the signal by |
| `probed` | 1: the next two are a probing's result |
| `probe_dbm10[25]` | the level of each tone of the caller's line probing signal as we received it, 0.1 dBm0. Tone k is at 150 (k + 1) Hz; 900, 1200, 1800 and 2400 Hz have none and are `V90M_NA` |
| `probe_snr10[25]` | signal to noise there, 0.1 dB, 0 to 600 |

The caller sends the tones at one level each, so the levels against each
other are the response of its transmitter, the line and our codec together.
They are of the last Phase 2 that had a probing: answering V.34, V.90,
V.92, x2 and K56flex; V.92's short Phase 2 has none, nor have the
modulations without V.34's Phase 2, nor the calling side here.
`test/api/test_line.c` checks each end's `rx` against the other's `tx`, and
the clock against a simulated one 100 ppm fast and slow.

## The host's line events

Added in 0.8.0 (the jitter gap/slip API; its shape agreed with nsdiald's
owner, D-F5). A host with a jitter buffer tells the modem where it played
fill and where it inserted or dropped a frame. What the receivers do with
it, and why a wrong report costs nothing, is in
[line-interface.md](line-interface.md#the-hosts-line-events).

A position is a sample of the modem's own count of received samples:
every sample given to `v90m_process_*` since `v90m_create`, `v90m_init` or
`v90m_reset` counts one, the first is 0. It is 32 bits and wraps after 6.2
days; positions are taken modulo 2^32.

| | |
|---|---|
| `int v90m_line_gap(v90m_t *m, uint32_t first_sample, uint32_t n)` | samples `first_sample` to `first_sample + n - 1` are the host's fill (a lost or late frame played as zeros or comfort noise in its own slot: the count does not move). `n` 1 to `V90M_LINE_GAP_MAX` (8000); `first_sample` within 8000 samples of the count now, either way. Call it before giving the fill |
| `int v90m_line_slip(v90m_t *m, int32_t delta, uint32_t at_sample)` | the host's own whole slip: `delta > 0` samples inserted (the stream later from there), `< 0` dropped (they never reach the modem). `at_sample`: for an insertion the first sample inserted, for a drop the first sample given after the dropped ones; the call may come before or after them. `1 <= abs(delta) <= V90M_LINE_SLIP_MAX` (480, a 60 ms frame); `at_sample` within 8000 samples of the count now, either way |
| `int v90m_line_hint(v90m_t *m, int32_t approx_delta, uint32_t at_sample)` | advice from a host that cannot tell exactly (an ATA's report, seconds late): a step of about `approx_delta` samples, signed as `delta`, near `at_sample`; `approx_delta` 0: the alignment was lost there by an unknown amount (a jitter buffer's resync). `abs(approx_delta) <= 480`; `at_sample` from 40000 samples (5 s) before the count now to 8000 after |

Each returns `V90M_OK` (taken, and counted), `V90M_EINVAL` (`m` NULL, or a
value out of range; checked first), or `V90M_ESTATE` (no user data
moving: before data mode, in a training, retrain or rate renegotiation,
after the end; nothing done, nothing counted). A slip reported after the
fact may meet the receiver already retraining for it: `V90M_ESTATE`, which
is fine. Safe from a callback: they only record. `V90M_OK` is the report
taken, not acted on: since 0.9.0 the V.90 / V.92 calling PCM downstream
acts on a slip report, but not with its budget of reports spent, with one
ahead still waiting, out of decision directed operation, or past 960
samples of shift not yet confirmed (two of the largest in one hold), and a shift it
acts on may be undone by its own check; none of this is returned or
counted (a new return code would turn reports hosts take as `V90M_OK`
into errors, and `v90m_status`'s next members are the link supervisor's).
See [line-interface.md](line-interface.md#the-hosts-line-events).

`v90m_status.line` (`v90m_line_events`) counts the reports taken since
the modem was made or reset: `gaps_host`, `slips_host`, `hints`.

What 0.8.0 does with them:

- **Gap**: the V.90 and V.92 calling receiver (the PCM downstream) takes
  the span as fill where its signal is at least 15 dB under the data's
  level (alone, its fill watch needs 18 dB) and holds across it, as for a
  hole it finds itself. Answering, and in the other calling modulations,
  the receivers ride a fill out by themselves
  ([limits.md](limits.md), "A packet bearer's faults"): the report is
  counted.
- **Slip, hint**: counted. The receivers come back in step by their own
  watches, as without the call; re-alignment in place at the host's figure
  waits for the receivers' slip hooks (line E9 to E11, not in 0.8.0).

`test/api/test_line_events.c` checks every bound and state, the gap held
with the receiver's own fill watch at work and forced off, and that a call
with false and true slip and hint reports is the same call, sample for
sample, as one without them.

## The link supervisor's decision records

Added in 0.9.0, stage 1 of the link supervisor (issue #23, #24). Every
decision the modem takes about the line is recorded: which rule fired,
what it did and why, and the line as measured then (the last 10 ms
measurement). The decisions are the modem's own, as before; nothing here
changes them. Stage 2 (#25) adds the supervisor's own judgement alongside,
as records with `shadow` 1: what it would have done, nothing done (see
"The supervisor in shadow" below).

`int v90m_get_decision(v90m_t *m, v90m_decision *d, size_t size)` takes
the oldest record not yet read. It returns the library's
`sizeof(v90m_decision)`, versioned by size as `v90m_get_status` is (pass
`sizeof(v90m_decision)` as your program knows it); `V90M_ESTATE` when none
is waiting; `V90M_EINVAL` for a NULL `m` or `d` or a `size` under
`sizeof(size_t)`. Four are kept: read them after each block, or at each
`V90M_EV_DECISION` (with `V90M_OPT_DECISION_EVENTS`, as for
`V90M_EV_NEGOTIATION`: a host that does not ask never meets the event). When a fifth comes the oldest is dropped, and `seq`
(which counts every decision of the call from 1, the shadow records on
their own) shows the gap.
`v90m_reset` clears them. Safe from a callback.

| member | |
|---|---|
| `seq` | the decision's number this call, from 1 (the shadow records numbered on their own, from 1) |
| `ms` | data mode this call, ms, at the end of the block it came in (it stands still in a renegotiation or retrain). (0.8.14) A record made in a start-up, before the call's first data mode (`v92_no_rate`): the call's time, ms from its first sample |
| `modulation` | the connection's |
| `rule` | `v90m_rule`, the branch taken (`V90M_RULE_*`, only ever appended to): `v90m_rule_name` (below) |
| `action` | `v90m_action`: `V90M_ACT_NONE` (nothing: a request refused, an up-step our own measure turned down), `_RENEG_SAME`, `_RATE_DOWN`, `_RETRAIN`, `_RATE_UP`, `_GIVE_UP`; `_COAST` (an alarm waits for the echo search) and `_REPAIR` (the canceller moved, the receiver put back) with the echo search (on unless `V90M_OPT_NO_ECHO_SEARCH`); `_REPAIR` also with `V90M_OPT_V32_SLIP_REPAIR` (the V.32 receiver moved back in step after a slip), `V90M_OPT_V90_SLIP_REPAIR` (the V.90 downstream's symbols numbered again) and `V90M_OPT_UP_SLIP_REPAIR` (the V.90 upstream's or V.34's receiver, or the V.92 PCM upstream's decoder, moved back in step) |
| `cause` | `v90m_cause`, with 0.9.0's `V90M_CAUSE_B1` (a B1 undecodable), `V90M_CAUSE_RATE_UP` (room for a higher rate) and `V90M_CAUSE_TX_AGAIN` (#51: too many of our frames sent again), which only records carry (`V90M_CAUSE_EC_SILENT`, 0.9.7, no record carries): `v90m_get_restarts` reports what it did |
| `shadow` | 0: the modem acted; 1 (0.9.0, stage 2): the supervisor's own judgement, what it would have done, nothing done (`rule` one of `V90M_RULE_SUP_*`) |
| `rx_bps`, `tx_bps` | the rates in force as it was taken |
| `rx_bps_to` | the receive rate (or ceiling) asked for; 0 the same, or none; `hst_cap`: our transmit ceiling |
| `snr_db10`, `avg_db10` | our receiver's signal to error now, and its mean (what the rate drop reads), 0.1 dB |
| `margin_db10` | the mean over where the rate in force is given up: below 0 the rate is failing. The V.92 answerer's PCM upstream (0.9.0, #71): the noise the rate was designed for over the noise data mode measures (the last half second), each taken as RMS 16 at least: below 0 the line is worse than designed for, and its watches drop some 5 dB under |
| `fit_bps` | the rate the mean supports, with 3 dB in hand |
| `step_db10` | the mean a second before less now (6 dB or more: `V90M_EVID_STEP`) |
| `best_db10` | the call's best mean, from 20 s into each data mode |
| `level_db10` | the signal out of the equaliser against its nominal |
| `below_best_s` | seconds in a row 6 dB or more under the best, the rate failing |
| `since_hole_ms` | since the signal was last gone (a bearer's fill); -1 none |
| `evid` | `V90M_EVID_*`: `STEP`, `LEVEL` (3 dB from the data mode's own), `COLLAPSE` (the error 12 dB over the limit), `DEAD`, `LOST`, `HOLE` (within a second), `HOST_GAP`, `HOST_SLIP` (the host's reports within a second), `FRAMES` (the frame watch's suspicion), `B1_BAD` (since 0.10.1 `V90M_EVID_B1_WRONG(evid)`, bits 16 to 23, is the share of that B1's bits that were wrong, %: near 50, nothing of it was read; 0, not counted: only V.34's receiver counts them); with the echo search (within a second): `ECHO_MOVED` (it moved a canceller), `TX_SLIP` (it read a slip on the path to the far end) |
| `echo_move` | with `V90M_EVID_ECHO_MOVED`, what the echo search last moved a canceller by, samples; 0 none |
| `link` | the host's last `v90m_link_report`; `link.size` 0: none yet (`v90m_link_counts` ends with a `reserved0`, as `v90m_echo` does) |
| `conn` | (appended, 0.8.14) `modulation` named exactly, as `v90m_get_conn` names it, by the record's rates: `V90M_CONN_V32` or `V90M_CONN_V32TERBO` where `modulation` is `V90M_CONN_V32BIS`; else `modulation` itself |

A figure the modulation in force does not measure reads `V90M_NA`
(-32768): the V.90 / V.92 caller has its watch's margin and the SNR only,
the V.92 answerer's PCM upstream its margin as above,
V.32bis no fit or level, V.FC (#52) the SNR, mean and margin and
the evidence `DEAD`, `LOST` and `HOLE` (no fit: 14400 is its one rate;
`vfc/README.md`, "The link supervisor"), the others (V.22bis, HST) none.
Records come from V.34 (either role), the answering V.90 / V.92 modem's
V.34 upstream, the V.92 answerer's PCM upstream, the V.90 / V.92 caller's downstream, V.32bis, x2's server,
V.22bis (calling), HST and V.FC (either role). A decision taken before the connection's modulation is known (a
first start-up's) is not recorded.

The rules (`V90M_RULE_*`, appended to only; `v90m_rule_name`):

| rule | where | |
|---|---|---|
| `resync` | V.34's error watch | our renegotiation at the same rates first |
| `resync_bypass`, `resync_f19` | ... | again, where the rules drop: a slip's run, an unbroken run |
| `slow_frames`, `frames` | ... the frame watch | the same rates: the frames out of step |
| `drop` | ... | the resyncs spent: a lower rate (a retrain with none) |
| `b1_ours_step`, `b1_far_retrain`, `b1_fail` | ... B1 undecodable | in our renegotiation a step under it; in the far end's or an up-step's a retrain; at a start-up a retrain, the start-up again. V.34's own: a step lower, and up-steps may bring the rate back in data mode; but the retrain of an up-step that failed trains at the rate the line measures, as before; when its B1 fails too, the next goes back to the rate before the up-step, and no up-step goes above that again; any other a step lower. Since 0.10.1, a `b1_ours_step` taken before the connection was told (the renegotiation of `precode_cap`) has its record too, at `ms` 0 |
| `dead`, `lost` | ... | nothing received: retrain; the signal gone: the end |
| `host_slip`, `host_slip_bypass`, `host_slip_refused` | ... the host's slip report | the resync it brings sooner; refused (a relapse, the budget) |
| `up_step`, `far_restore`, `up_refused` | ... | a higher rate; the far end's renegotiation after our drop restores the ceiling; an up-step our measure turned down |
| `v90a_level`, `v90a_collapse`, `v90a_regrace`, `v90a_spent`, `v90a_noise`, `v90a_up` | the V.90 / V.92 caller's watch | retrain (level moved, collapse, soon again), the retrains spent, a renegotiation down (noise), up again; with `V90M_OPT_CLICK_RENEG` a collapse renegotiates at the same rates (`v90a_collapse`, `reneg_same`), and retrains (`v90a_collapse`, `retrain`) if that fails |
| `v32_drop`, `v32_up`, `v32_retrain`, `v32_give_up` | V.32bis's and V.32terbo's rules (the supervisor's, `modem/sup32.c`, from stage 5; or a host's `v32_set_policy`) | a lower rate, a higher one, a retrain, the end |
| `x2_b1`, `x2_frames`, `x2_lost`, `x2_deaf` | x2's server | its retrains, or the end |
| `v22_no_sync`, `v22_no_answer`, `v22_lost` | V.22bis, calling | its retrains |
| `hst_ask` | HST's rules (the supervisor's, `modem/suphst.c`, from stage 6) | a rate change or retrain asked of the far end |
| `echo_wait`, `echo_b1_wait` | V.34's echo search (on unless `V90M_OPT_NO_ECHO_SEARCH`) | an alarm, or a renegotiation's B1 undecodable, while it searches: it waits (coast); if it finds the echo stayed, the rule above answers |
| `echo_moved`, `echo_b1_resume` | ... | the echo found moved: the canceller moved there and the receiver put back (repair), in data mode or where the B1 failed |
| `echo_tx_slip`, `echo_reneg` | ... | the move was on the path to the far end (its frames out of step with ours), or the data not good again after the move: the same rates |
| `v32_slip` | V.32bis's and V.32terbo's slip watch (`V90M_OPT_V32_SLIP_REPAIR`) | a sample dropped or repeated on the way: the receiver moved back in step (repair; cause `rx_frames`) |
| `noisy_training` | the training watch (`V90M_OPT_RETRAIN_CLEAN`), V.34 and the V.90 / V.92 answerer's V.34 upstream | a start-up that trained in noise, the noise gone and the rate still short of the call's best: a retrain (cause `rate_up`) |
| `v92_off`, `v92_mild`, `v92_frames` | the V.92 answerer's PCM upstream (0.8.0's watches; the supervisor's rules in `modem/sup92d.c` from #71, recorded with or without the rate-up) | its drops: decisions off their points (5 of the last 16 windows of 64 ms), fewer near them than the rate was designed for (8 of 16 under 13/16; not at the lowest rate), the decoder's frames wrong 4 times a second two seconds running; a step of 4000 down (at the lowest rate, 24000, a retrain, after which the caller keeps V.34 upstream; cause `rx_errors`). Its signal gone is `lost` (the end). With `V90M_OPT_V92_RATE_UP` its raise after them is `up_step` (a higher rate, its ceiling the rate before the drops), and `up_refused` when the raise's design gave no more |
| `v92_garbled` | the V.92 answerer's PCM upstream bits watch (#150; always on, the supervisor's rule in `modem/sup92d.c`) | the bits received, once a second of them carried HDLC's flag fill (V.42's LAPM) and no run of 7 to 14 ones, garbled four seconds running (no fill, no marking idle, one such run or more in every 1024 bits): the decoder out of step with the data frames where its error and frame checks cannot see it (44000 bit/s, a slip of a sample or a hole of 160): a retrain (cause `rx_frames`), PCM upstream offered again. Never on a link that sent no fill (start-stop characters, no V.42). With `V90M_OPT_UP_SLIP_REPAIR` its first three garbled seconds each try a move of the decoder by 4 symbols first (`v92d_slip`); see "The slip watch" |
| `v90a_slip` | V.90's and V.92's downstream slip watch (`V90M_OPT_V90_SLIP_REPAIR`), calling | a sample dropped or repeated on the way: the downstream's symbols numbered again (repair; cause `rx_frames`) |
| `v90d_slip` | the V.90 upstream's slip watch (`V90M_OPT_UP_SLIP_REPAIR`), answering | a sample dropped or repeated on the way: the answerer's V.34 receiver moved back in step, in data mode or Phases 3 and 4 (repair; cause `rx_frames`) |
| `v92d_slip` | the V.92 PCM upstream's slip watch (`V90M_OPT_UP_SLIP_REPAIR`), answering | a sample dropped or repeated on the way: the answerer's decoder moved back in step with the data frames, in data mode (repair; cause `rx_frames`) |
| `v34_slip` | V.34's slip watch (`V90M_OPT_UP_SLIP_REPAIR`), either role | a sample dropped or repeated on the way: our V.34 receiver moved back in step, in data mode or Phases 3 and 4 (repair; cause `rx_frames`) |
| `hst_cap` | HST's forward ceiling (`V90M_OPT_HST_ADAPT`) | holding forward: lifted to 14400 (rate_up, cause `rate_up`) or put back at 9600 (rate_down, cause `tx_again`); nothing changes until the far end asks a rate |
| `hst_quieter` | HST's level (`V90M_OPT_HST_ADAPT`) | holding forward: our level a step (3 dB) quieter (repair, cause `tx_again`), carried by our training at the rate in force |
| `hst_louder` | HST's level (`V90M_OPT_HST_ADAPT`) | ... a step louder |
| `vfc_lost` | V.FC, either role (#52) | the far carrier gone 1 s in data mode: the end (give up, cause `rx_lost`; the call ends `V90M_END_LOST`) |
| `echo_armed` | V.34's echo search (0.9.0, #69) | a start-up reached data mode with the search on: it runs from here (none; once a start-up), so a call's log shows it on a line where it never finds anything. Made as data mode begins: its `ms` is 0 and its measurements are not yet taken (`V90M_NA`) |
| `v92_no_rate` | the V.92 answerer's design of the PCM upstream (0.8.12, #88) | the design carries none of the upstream rates the caller's Ja enables (V.92 Table 30: CPd names an enabled rate or none): PCM upstream given up for the call, a retrain to V.90 with V.34 upstream (`V90M_ACT_RETRAIN`, cause `ours`). Made when the start-up or renegotiation ends; see "The V.92 upstream design". Since 0.8.14, made in the call's first start-up, before any data mode, it carries the call's time in `ms`, `modulation` V.92, `tx_bps` the downstream rate the caller's CPu chose (0 when the design ended before CPu), `rx_bps` 0 (no upstream rate was designed), and `snr_db10` the PCM upstream training receiver's signal to error; the other figures are data mode's, `V90M_NA` (up to 0.8.13 it carried 0 ms, modulation none, rates 0 and every figure `V90M_NA`). A renegotiation's carries data mode's, as every other record |
| `precode_cap` | V.34's answerer with `V90M_V34_PRECODING_28800` (#133; since 0.10.1) | a caller at 3429 baud whose MP has us precode: we send 28800 at most (`rx_bps_to`; none, cause `far`; once a call, with the connection) |
| `sup_dead`, `sup_lost`, `sup_slip`, `sup_hole`, `sup_step`, `sup_long`, `sup_unknown`, `sup_noise`, `sup_room` | the supervisor, in shadow (0.9.0, stage 2; `shadow` 1 only) | the cause it named: below |

`int v90m_link_report(v90m_t *m, const v90m_link_counts *c)`: the host's
error-control counters, for the records (and later the supervisor's
judgement), from V.42 or MNP, the library's own `v90m_ec` or another:
`peer_busy` (the far end cannot take our data now), I frames sent and
sent again, REJs sent and received, frames with a bad FCS, T401 expiries;
totals since the link came up. Versioned by `c->size` as above (members
past it read 0). Report once a block, or on a change; the modem keeps the
last, and acts on none of it. `V90M_OK`, or `V90M_EINVAL`. Safe from a
callback. `v90m-replay` reports its own endpoint's every 10 ms and prints
each record (a "decision" line).

`test/api/test_decision.c` shows them: a V.34 call whose noise rises 20 dB
(the resync, the step its B1 brings, the up-step when the noise falls
again), a V.32bis call (its policy's drop and raise), the link counts, the
four kept and the gap after them, a smaller size's prefix.

### The supervisor in shadow

Added in 0.9.0, stage 2 of the link supervisor (#25). Every 10 ms of a
connection the supervisor (`modem/sup.c`) reads its measurements, names a
cause, and picks the cheapest action the modulation in force has for it.
It does nothing: when it would act, it writes a record with `shadow` 1,
numbered on its own `seq`, with the same members as the modem's records
(the action, `cause`, the rates, the line as measured), and
`V90M_EV_DECISION` with the option. The modem's own decisions are made as
before; a record of each still comes. Its purpose is to compare the two
on real traffic and on the bearer harness before a supervisor that acts
replaces the pumps' own rules (stages 3 to 7). It runs where the
measurements do: not HST, and not where the modulation has no action it
could pick (K56flex, V.22bis). Nor, from stage 3 (#26), V.34, from stage
4 (#27), V.90 and V.92 (the answerer's V.34 upstream, the caller's PCM
downstream), from stage 5 (#28), V.32bis and V.32terbo, and from stage 6
(#51), HST, and from #71, the V.92 answerer's PCM upstream: their rules
are the supervisor's own there (`modem/sup34.c`, `modem/sup90d.c`,
`modem/sup90a.c`, `modem/sup32.c`, `modem/suphst.c`, `modem/sup92d.c`),
their records `shadow` 0, and nothing is shadowed.
For V.FC in either role, distinguish shadow recommendations from the
engine’s `vfc_lost` decision. A paired answerer also records
`vfc_tx_trial` and `vfc_tx_restore` for the 19200 WebTV gain trial.
[Automatic link supervision](error-control.md#automatic-link-supervision)
describes the independent LAPM and MNP frame policy, its status getter
and the paired tick. The negotiated data rate can be any of the
seven rates from 14400 to 28800 bit/s.

The causes (`rule`), in the order it names them when more than one shows,
and the action each starts at; trouble is the margin under 0 (or a
collapse) unless the cause says otherwise:

| `rule` | when | first action |
|---|---|---|
| `sup_dead` | nothing received | retrain |
| `sup_lost` | the signal 12 dB under its nominal | retrain |
| `sup_slip` | the frame watch's suspicion, or the host's slip report with the rate failing | repair in place (none has it before stage 3: the same rates) |
| `sup_hole` | the rate failing within a second of a hole or the host's fill | coast (none has it before stage 3: the next rung) |
| `sup_step` | ... after a step of 6 dB in a second (echo moved or noise: unknown) | the same rates |
| `sup_long` | ... 30 s and more 6 dB under the call's best (voip-fixes b0118df) | retrain |
| `sup_unknown` | ... a collapse with no other evidence | coast (as `sup_hole`) |
| `sup_noise` | ... the mean fallen with no step | a lower rate (`rx_bps_to`: the fit, when lower) |
| `sup_room` | none of those, the fit over the rate in force, which is under the call's highest, for 10 s | a higher rate (`rx_bps_to`: the fit, at most the call's highest) |

A cause the evidence does not name, and a step, never start at a lower
rate: a slip read as a bad line is what 0.8.0 had to fix. The action is the
first the modulation has at or above the one wanted (rungs it lacks are
passed over upward). Trouble is judged once it has lasted 200 ms, or at
once when the modem stops data first (its own decision or the far end's),
then again each 5 s it stays with data unbroken (a rung up: that answer
did not hold). Per cause it remembers its last answer: the same cause
again within 30 s climbs a rung (coast, repair, the same rates, a lower
rate, retrain, give up); within 5 min it takes the same rung; later it
starts afresh. A retrain for a cause has a hold-off of 1 min (the rung
under it is taken instead while it runs), doubled by each retrain that
does not hold, to 16 min; a retrain that fails at 16 min gives up (`dead`
and `lost` give up at the first retrain that fails). A raise is not taken
again within its own hold-off of 1 min, doubled when trouble comes within
30 s of it (to 16 min), back to 1 min when one holds. Every time constant
is a named constant in `modem/sup.h` (`SUP_PERSIST_MS`, `SUP_SETTLE_MS`,
`SUP_GRACE_MS`, `SUP_CLEAR_MS`, `SUP_JUDGE_S`, `SUP_REPEAT_S`,
`SUP_HOLD_MIN_S`, `SUP_HOLD_DOUBLINGS`, `SUP_UP_S`, `SUP_UP_HOLD_S`,
`SUP_LONG_S`), to be tuned on real traffic before any becomes the default
of a supervisor that acts.
The echo search's evidence (`ECHO_MOVED`, `TX_SLIP`, `echo_move`) comes only
with V.34's rules, which are not shadowed: no shadow record carries it.

`v90m-replay` prints them as "decision N (shadow)" lines.
`test/api/test_sup_shadow.c` drives the policy with scripted measurements
(the ladder, the judge, the repeat, the back-offs and hold-offs, every
cause), and checks that a V.32bis call (its noise raised 30 dB), a V.34
call and a V.90 call (20 dB) have none: no pump that a call between two
of ours reaches is shadowed any more (x2's shadow is checked with
scripted measurements only).

### The echo search

Added in 0.9.0 (#26), Will Sowerbutts's (voip-fixes); on by default since
#69 (live bench calls both ways, V.34 and V.90, with it on: no BLER, retrain
or resend, no search loop), `V90M_OPT_NO_ECHO_SEARCH` (0x0002) turns it
off, whatever `V90M_OPT_ECHO_SEARCH` (0x0400, which turned it on before)
says. Each start-up that reaches data mode with it records one decision,
`echo_armed` (`V90M_ACT_NONE`), so a call's log shows it ran. On a line whose
clock drifts steadily, where no echo is ever loud enough to be the error,
it now leaves every decision to the rules (0.9.0, #59: the 900 s soak's
`drift+100` at 75.4 % delivered with it on as off, where it was 12.0 %).
Behind a VoIP adapter a jitter
buffer that grows or shrinks moves our echo, and a packet lost on its way
to us brings the echo forward and the far end's data with it. The
cancellers in data mode no longer cancel it; without the search the error
watch's alarm brings a renegotiation, then a lower rate, then a retrain.

With it, V.34 (either role, when V.8 chose it) keeps a copy of its receiver
every so often while data is good, and when the receiver's error rises it
looks, in what it received, for where the echo went (the far canceller's
echo first, when it is loud enough to be the error; then the near one's).
An alarm of the error watch or the frame watch while it looks waits for it
(`echo_wait`, `V90M_ACT_COAST`), as does a renegotiation's undecodable B1
(`echo_b1_wait`). What it finds:

- the echo moved: the canceller moves there and the receiver is put back
  as it was before the move, its clock and carrier carried on to now, and
  its carrier phase looked for again (`echo_moved` or, where a
  renegotiation's B1 failed, `echo_b1_resume`; `V90M_ACT_REPAIR`). A move
  that the far end's data shares (a packet lost towards us, whole symbols)
  costs no renegotiation; one on the path to the far end leaves the far
  end's receiver out of step with our frames, and we renegotiate at the
  same rates (`echo_tx_slip`), as we do when the data is not good again
  after the move (`echo_reneg`). At 3429 and 2743 symbols a second no lost packet
  is whole symbols: every move renegotiates.
- the echo moved by one or two samples (a bearer's slip; since the version
  after 0.10.7, before it counted as stayed): the canceller moves there
  (`echo_moved`), the receiver is not put back, and the rules' resync
  trains it at the same rate. Left where it was, that echo is an error no
  training takes off: the resync's B1 failed, and the rate fell to
  half or less, or a retrain took 11 s (simulation).
- the echo stayed, or nothing in time: what waited gets the answer V.34's
  rules give without the search (the resync, the frames, a B1's rule).
  That wait is what the search costs where nothing moved: a late packet
  of 60 ms resyncs some 0.14 s later than without it, and a far signal
  replaced by noise for 3 s 1.2 s later (`test_v34align`, #69).

While a search our receiver's trouble began is running, a renegotiation
does not lower our receive ceiling from the receiver's error (the move's,
not the line's); one the far end's S began, and trouble that outlasted a
resync of ours, are measured as without the search. So is one where the
search has already found the echo stayed and no echo was loud enough to
be the error at any of its verdicts: the error is none of an echo's, and
the rules measure, and restore a drop of ours, as they would without it.

A host's slip report (`v90m_line_slip`) outranks a search that has moved
nothing yet (0.9.0, #69): when the run of errors the report names comes,
the search stops and the report's resync goes ahead, as it would without
the search. Until #69 a search held the report off, and with it on a
reported slip cost as much as an unreported one (`test_line_events`'
slips, V.34 at 3429: some 29000 bits wrong each, against 12400 reported).

The decision records carry `V90M_EVID_ECHO_MOVED` and `echo_move` (what
it moved a canceller by, samples) and `V90M_EVID_TX_SLIP`, within a second.
The search holds some 10 KB of the call's memory, within `v90m_mem_size()`
(it shares the answering side's memory with x2's and K56flex's, which
never return to V.34). Off, the modem is sample for sample as without it.
`v90m-replay` runs it by default and `-E0` turns it off
(`RP_EXTRA=-E0 tools/replay-proof.sh diff REF` over every recording).
`test/test_echo_search.c` moves the echo and loses
packets the ways an HT802V2 does, at 3200 baud and at 3429, with an A/B
against the rules alone (a jump of 160 samples: one renegotiation, under a
second, against a retrain and 11 s without data).

Its memory on the answering side is `answer_t`'s union, which the other
engines share. Only the V.34 engine reads it, and that engine runs only
in V.34 entered from V.8 (a fresh engine, the search cleared at each
Phase 3) and is left for good: x2's marker or K56flex's flagged INFO1a
(both from Phase 2), or the call's end. `test/test_echo_union.c` checks
this on every sample of whole calls, both ends with the search on: a V.34
call through a retrain of each end's, a renegotiation of each's and a
cleardown (no other engine's phase between or after; nothing writes the
union or the caller's search after the end; the V.34 engine does not
run), and an x2 client sent from V.34's Phase 2 to x2 (the V.34 engine
never ran a sample of Phase 3 or data). `make check-asan-echo` runs it and
`test_echo_search` under ASan; `make check-ubsan` covers both.

Cost (ARMv5, `make cost-v34`, data mode, second 10 to 11 of the call;
issue #32): off, a test a sample (32.43 million instructions a second of
line). On, with nothing to search, 0.8 % more (32.68 million;
3.0 % before #32): after 320 good symbols in a row (0.1 s at 3200
baud) it keeps no
history to correlate, only the gap counter and the receiver kept every
1024 symbols, and the first symbol that is not good begins the history
again. A search begun with less than the 704 samples its first block
reads makes do: the lags whose first blocks would reach back past the
history leave those blocks out, and a search begun on the far end's S
heard while quiet waits for 384 samples of what was received (48 ms)
before its first block. All of it 2.3 % under 0.7.4's V.34 (33.44
million). While it searches, much more: the second in which our echo
moved 160 samples (`rec_v34 -s -m 160`; the search ran 0.65 s of it,
one renegotiation) costs 43.47 million, 33 % over nothing to search;
its correlation some 80 %, its worst 10 ms block (the phase search after
the put-back) 104 %. A search gives up after 6 s
(`FIND_TOTAL`). cost-check keeps all three (`v34`, `v34.srch`,
`v34.find`).

V.90 and V.92 have no search yet (0.9.0, #27): the option does nothing
there. The digital modem's near canceller would be its case only for a
move of the upstream alone (late or repeated packets on their way to us);
a move at the caller's ATA slips the PCM downstream as well, and the
caller retrains on that within 250 ms whatever we do. A host whose
jitter buffer keeps the stream's timing (fill for a late packet, the late
one dropped) moves nothing.

What to look for with it on (`V90M_OPT_DECISION_EVENTS`, or
`v90m_get_decision` after each block): `echo_moved` / `echo_b1_resume`
(`repair`) with `echo_move` the samples it moved, then nothing more for a
lost packet, or `echo_tx_slip` (`reneg_same`) for a move towards the far
end; `echo_wait` before a rule's own answer while the search has yet to
say. Where it has already found the echo stayed, the rule's answer comes
at once, with no `echo_wait`, as with the search off. A regression shows
as an `echo_wait`, then `resync` (or `frames`), then a retrain some 2.5 s
later with no record of its own: a renegotiation that timed out. In
simulation that happened on a bearer whose clock drifts 100 ppm
(sim/impair `drift-100`) until the search stopped waiting where it had
nothing to move: the wait put the renegotiation's E onto the next slip.
There it now goes as without the search: a search that moved nothing
leaves the rest to the rules and the frame watch, and one that found no
echo loud enough to be the error leaves the renegotiation's measure in
(#59). Bearer A/B, 10 seeds of 60 s, V.34, search off against on: `loss`,
`late`, `dup`, `ht802v2`, `audiocodes`, `drift+100` and `drift-100` all
70 trials decision for decision as with it off (`audiocodes` 983 per
mille both ways, where it was 963 on). The 900 s soak: `drift+100` 75.4 %,
`drift-100` 91.3 %, both as off. Over seven slip phases of 900 s at each
drift, 13 of 14 calls go exactly as with it off; the fourteenth (the
soak's own `drift+100`) waits once for the search at a frame watch's
alarm and ends at the same rates, 75.4 % both ways.

### The slip watch

Added in 0.9.0 (#58, with the supervisor's stage 5),
`V90M_OPT_V32_SLIP_REPAIR` (0x1000 in `v90m_cfg.options`); off by
default. V.32bis and V.32terbo, either role. A packet bearer whose clock
runs apart from ours drops or repeats a sample now and then (a jitter
buffer's slip: at 100 ppm, every 1.25 s). What arrives moves by a third of
a symbol at once; the receiver's timing loop pulls that in over most of a
second, its integrator overshooting, and the errors meanwhile bring the
rules' drop to a lower rate.

With it, in data mode, the receiver averages its timing error over each
10 ms. Two windows in a row beyond the threshold, the same way, are read
as a slip: its sampling instants move a whole sample back the other way,
its carrier phase with them, and the loop's integrator goes back to where
it stood 40 ms before (`v32_slip`, `V90M_ACT_REPAIR`, cause
`V90M_CAUSE_RX_FRAMES`). It does not judge again for 100 ms, nor in the
first 100 ms of each data mode (a start-up's or a renegotiation's own
pull-in). The rules (`modem/sup32.c`) are unchanged: a repair that does
not bring the error down still ends in their drop.

On the bearer harness (`tools/ab-run.sh -m V.32bis,V.32terbo`, 10 seeds,
`build/bearer-trial -o 4096` against the rules alone), `drift+100` and
`drift-100` go from 0 of 10 to 10 of 10 on both (per mille delivered
right: V.32bis 838 to 919 and 914, V.32terbo 837 to 919 and 817 to 914);
`late` gains (V.32terbo 984 to 993, V.32bis 994 to 996); clean, loss,
dup, ht802v2, ht802v2-sntp, ht802v2-wrap and audiocodes are the same,
trial for trial. `test/api/test_v32_slip.c` checks both drifts at both
rates with it off and on (every slip repaired at both ends, 48 or 49 in
60 s), and that clean and loss calls, and V.34, give the same bits with
it as without. `v90m-replay -T` runs it on a recording
(`RP_EXTRA=-T tools/replay-proof.sh diff REF` over every one).

Cost: on, V.32bis data mode at 14400 costs 3984 ARMv5 instructions a
sample against 3974 before stage 5 (+0.25 %; `V32_BENCH_SLIP=1 make -C v32
cost-arm`); off, 3981 (a test a symbol). `v90m_mem_size()` unchanged.

#### V.90's and V.92's downstream

Added in 0.9.0 (#61), `V90M_OPT_V90_SLIP_REPAIR` (0x0200 in
`v90m_cfg.options`; in `.modulations` 0x0200 is `V90M_MOD_K56`); off by
default. Calling, V.90 and V.92 (not x2 or K56flex); answering, ignored.
The PCM downstream's symbol is the network's sample, so a slip moves no
timing: it moves every later symbol into the next or the last of the six
data frame intervals. Each is then sliced on another interval's
constellation (or, in the DIL, compared with another symbol's known
level), and the decisions fed back take the equaliser away within some
20 ms. Without the option a slip in data mode retrains, and one in Phase
3 or 4 fails the start-up: at 60 and 100 ppm no call reaches data mode.

With it, once the receiver is decision directed (from Phase 3's training
on), a decision beyond 4 sigma of its point begins a run, outside a fill
and unless that gate stands 12 dB over its floor (an equaliser already
going, after a late packet's hole or in a burst, is the owner's to
retrain: a repair there is undone, and only puts the retrain off); 24
decisions on, three or more of them far off bring a search (at 56000
bit/s neighbouring intervals have nearly the same constellation, and a
slip puts only one to five of the 24 far off). Each split of
the run (the older part as numbered, the newer under a shift of the
numbers by +1 or -1, then +2, -2 or 3 only if neither fits) is decided
again; a split whose decisions come out at most one in eight far off, or,
all of them the DIL's known symbols, with a sixteenth of the error
energy, is a slip found. The symbols are numbered
again from it, the run decided again, the DIL's level sums mended, and a
hold follows whose decisions confirm it or undo it (`v90a_slip`,
`V90M_ACT_REPAIR`, cause `V90M_CAUSE_RX_FRAMES`, for the repair and for
an undo alike). A run no shift explains is left to the rules as before.
Jd and Jd' look alike in every interval, so a slip there shows no error:
the DIL starts on a frame boundary, and the number its first symbol gets
puts such a slip right before the DIL is counted.

It mends the downstream only. The upstream's slips land in the
answerer's receiver (V.34's in V.90, which renegotiates and retrains on
them; V.92's PCM decoder, which drops its rate or falls back to the V.34
upstream): without `V90M_OPT_UP_SLIP_REPAIR` (below) at our own
answerer, a V.90 call slipping both ways at 100 ppm does not start.

On the bearer harness (`tools/ab-run.sh -m V.90`, every profile, 10
seeds, `build/bearer-trial -o 512` against origin/main at f06c27e): 29
of 140 trials pass before, 77 with it, none the other way (McNemar p =
7.1e-15). Per mille delivered right, before and with it: `drift+60` 0 to
992 (all ten pass), `drift-60` 0 to 572, `drift+20` 254 to 865; `dup` 500
to 941 (all ten pass); `ht802v2-sntp` and `ht802v2-step` 873 to 982 (all
ten pass; the clock step is a slip of 40 samples), `ht802v2` 873 to 956
(eight of ten pass); `late` 477 to 553 on every seed. Clean, `loss`,
`ht802v2-wrap` and `audiocodes` give the same bits, trial for trial;
`drift+100` and `drift-100` still reach no data mode. Two `ht802v2`
seeds deliver less (858 and 843 against 873), and the watch is not why:
its one act there is the clock step's repair, kept, and the packet lost
10 s later then collapses the unretrained call through the fill watch,
the watch finding nothing to repair. The base does the same for a single
lost packet at other moments (`ht802v2-wrap -f 22`, seeds 1 and 2;
`-f 25`, seeds 5 and 7; `-f 26`, seed 7: 878), with it on alike.
`test/api/test_v90_slip.c` checks each drift on the
downstream alone (every slip repaired, 996 to 999 per mille, no retrain;
without it no data at 60 and 100 ppm), `drift+60` both ways (992), and
that clean, loss and `ht802v2-wrap` calls, and V.34, give the same bits
with it as without.

Through `make bearer-soak`'s 900 s with it on at both ends (a scratch
build of test/api/test_bearer.c), V.90 holds as long or longer on every
profile: `ht802v2-sntp` 97.1 to 99.9 % (no retrain), `audiocodes` lost
after 310 s instead of 225 (88.2 % against 75.2), `dup` after 90 s
instead of 50, `late` after 65 s instead of 51; the rest the same.

Off, nothing changes: the replay proof against main, the bench hashes,
`make bearer-soak`, the 140 bearer trials and every golden output but
test_sup_shadow's count of checks are as before. The equaliser has one
test of the watch, at its tail; on, the watch runs out of line. Its cost
(ARMv5, cost-check's counts side by side with f06c27e's, instructions a
second of data mode): off, v90a 36893123 to 36903180 at 0 ppm
(+0.027 %) and +0.026 % at 100, v90c +0.015 % and +0.014 %, v92c
+0.043 % and +0.040 %, v92a the same; on (the benches with it turned
on), v90a +1.95 % and +1.73 %, v90c +1.90 % and +1.75 %, v92c +1.53 %
and +1.43 %. The caller's state is 10 KB larger either way (`orig_t`
83432 to 93728 bytes on x86-64 at f06c27e), within `v90m_mem_size()`,
which is unchanged.

#### V.90's upstream

Added in 0.9.0 (#68), `V90M_OPT_UP_SLIP_REPAIR` (0x0100 in
`v90m_cfg.options`; in `.modulations` 0x0100 is `V90M_MOD_X2`); off by
default. Answering, V.90 (calling, ignored). The upstream is V.34's, and
the answerer's receiver takes its slips as a V.34 receiver does: the
symbol instants move by a sample (0.4 of a symbol at 3200 baud) and the
carrier's phase with them, every decision within the equaliser's span
is wrong, and the loops, steered by those decisions, never pull it back.
The error stays at the level of decisions uniform in their cells (some 25
times the calm level at 31200) until the error watch renegotiates, about
1.2 s later; at 100 ppm a slip lands in Phase 3 or 4 as well, where the
caller's next sequence (CP, E) is never heard and the start-up fails.
Moving the instants back by the sample within 100 samples (40 symbols)
of the slip mends it entirely; 200 samples on, no longer.

With it the receiver (`modem/v34up.c`, `v34slip_*`) keeps a copy of
itself every 32 calm symbols. A step in its error (the mean over twice
its calm mean and over the rate's limit; in the 4-point sequences of
Phases 3 and 4, TRN, Ja, CPt, CP and E, over -18 dB) starts two more
receivers from the copy before the last, their loops carried forward to
now at the measured timing rate, their instants a sample earlier and a
sample later. Both run beside the receiver on the same samples: 24
symbols with their loops held (the equaliser's line filled again), then
32 adapting, each deciding on its own. One whose error over those 32 is
under a quarter of the receiver's and under the limit takes the
receiver's place on the symbol both have just decided, so the trellis
decoder and the frames never lose their step (`v90d_slip`,
`V90M_ACT_REPAIR`, cause `V90M_CAUSE_RX_FRAMES`). Otherwise nothing
changes, and no trial again for 256 symbols, doubled after each such
trial in a row (up to 8192). In the sequences the symbols before the
repair are lost bits, which the descrambler and the repeats of CP ride
out. The trials' storage is the answering engine's union (`answer_t.u`,
free in V.90's phases), so `v90m_mem_size()` does not move; it does not
run in the retrain of a call that connected as V.92 or V.34.

On the bearer harness (`tools/ab-run.sh -m V.90`, every profile, 10
seeds; `build/bearer-trial -o 768`, both watches, against origin/main at
830f791 with `-o 512`, the downstream's alone): 77 of 140 trials pass
before, 107 with it, none the other way (McNemar p = 1.9e-9). Per mille
delivered right, before and with it: `drift+20` 865 to 997, `drift-60`
572 to 992, `drift-100` 0 to 987 (all ten pass in each), `drift+100` 0
to 839 (data mode, then lost: below); `drift+60` passes in both at 992,
with the upstream at 31200 instead of falling to 4800 over 12
renegotiations (46 % more bits). The other nine profiles give the same
result, trial for trial. At `drift+100` both ways the call is lost
through the downstream: its watch (above) loses its step once at
54666 bit/s, and the retrain's DIL then finds no downstream rate; the
upstream alone at 100 ppm holds (990 per mille).
`test/api/test_v90_upslip.c` checks each drift on the upstream alone
(every slip repaired, no renegotiation or retrain, 990 to 998 per mille)
and both ways (987 to 997, `drift+100` reaching data mode), that clean,
loss and `ht802v2-wrap` calls give the same bits with it as without,
that a V.34 call over `drift+60` (V.34's own watch, below) has no V.90
repair, and that a V.92 call over `drift+60`, its PCM upstream held
(below), has no V.90 repair and is no worse.

Off, nothing changes: the replay proof against main and every golden
output but test_sup_shadow's count of checks (the new rule's name) are
as before. Its cost off (ARMv5, cost-check's counts side by
side with 830f791's): within 0.001 % on v90a, v90c, v92a and v92c (v90a
36903249 to 36903171 at 0 ppm, 41337160 to 41337378 at 100). On, the
trials run only after a step in the error, for 56 symbols, two receivers
more than the one. `v90m_mem_size()` is unchanged (the trials' 3.6 KB in
the engine's union, 45 KB).

#### V.92's PCM upstream

The same option, `V90M_OPT_UP_SLIP_REPAIR`, answering V.92 (added in
0.9.0, #68, after V.90's). V.92's upstream is PCM: the caller's symbols
are the samples themselves, 8000 a second, each in one of the twelve
intervals of a data frame with its own constellation, four to a trellis
frame. A slip puts every later symbol in the next interval (a sample
dropped) or the last (one repeated). The points are hardly further off
(the intervals' constellations are much alike), but the trellis frames
and the moduli are decoded out of step, every data frame after it wrong,
until the watches drop the rate (`v92_frames`, two seconds on) and the
call falls back to the V.34 upstream, which renegotiates at each later
slip (on the bearer harness at 60 ppm: 4800 bit/s, or 12000 after 24
renegotiations).

With it, in data mode (`v92/v92_p34d.c`, `slip_*`), the best path's gain
a trellis frame is averaged over windows of 64 frames (256 symbols, 32
ms). A window's mean over 1.5 times the calm level (the mean of the
windows so far, over the last 64 or so, 2 s) and 32 more, or a frame the
decoder flagged bad in it, starts a test: the last 192 symbols,
as the decoder took them (the samples and the baseline each was taken
against are still held), fitted to the code (`v92_dec_fit`, a Viterbi
from any state, no traceback) numbered as they were and (#150) every
other numbering of the data frame's 12, -5 to +6 symbols away (up to
0.9.3 a symbol later and a symbol earlier only): a hole of many samples
is the same slip as its length modulo 12, so a lost packet of 20 ms
without fill (160 samples) moves the numbering by 4, one of 10 ms by 8 (-4).
Numberings the fit cannot tell apart (4 or 8 symbols apart with the
same constellations in the intervals they swap) are fitted once. A
numbering that fits with under 7/8 of the error of every numbering it
can be told from is the slip's; of those it cannot be told from, the one
nearest the numbering in use. For each dropped sample an erasure takes
its place in the decoder (`v92_dec_erase`, every class with a point as
likely as any), each repeated one is left out (`v92d_slip`,
`V90M_ACT_REPAIR`, cause `V90M_CAUSE_RX_FRAMES`).

(#150) Where every interval of the same parity uses one constellation
(44000 bit/s: LC 56, M0 54, one constellation in all twelve), a move of
4 symbols leaves the trellis in step and the points where they were: the
fit, the error and the moduli (a frame flagged a second) cannot see it,
and only the bits are wrong. On a D-Modem caller every LAPM frame was
damaged from such a slip on and no watch acted. The bits watch (always
on, `v92_garbled` above) sees it in the bits; with this option its first
three garbled seconds each move the decoder 4 symbols on (4, 8, then
back to the numbering it had: a repair each, `v92d_slip`), ahead of the
frame watch's drop (a lower rate mends no slip), and it asks for its
retrain only at the fourth. The bits watch takes each data frame's bits
from the decoder at once and scans them 32 at a time: 0.67 % of
cost-v92a (ARMv5), with the decoder's descrambler now a frame at a time
beside it saving 0.70 %, so cost-v92a ends 0.04 % under main's at
3c5d9c52 (29478774 to 29467736). Replays of the two recordings in
`test/fixtures/replay-v92-upstall.sh` (a slip of a sample, a hole of 160,
both at 44000): the repair 1.5 s after the slip and nothing more, where
without the option the retrain comes 4.6 to 5.6 s after it.
`test/api/test_v92_upstall.c` (simulation, 38666 and 28000 bit/s, holes
of 1, 80 and 160): with the option LAPM's frames good again 0.1 to 3.3 s
after the slip, no retrain. The frames from the slip to the repair are lost
(some 100 to 600 symbols): V.42 sends them again. No test for 192
symbols after a repair. A rise no numbering explains four windows in a
row is the line's new calm level. In simulation, with
no slip (a test forced at every window, 20 s on each of seven profiles)
the better shifted numbering's error was 0.95 of the one in use at the
least (`late`), 1.16 elsewhere; after one (four drifts, the upstream
alone, 60 s each), 0.26 to 0.94 of it, and the three over 7/8 had the
slip half a window back and were taken a window later. Its state (24
bytes, and the bits watch's 16 beside it) lives in the engine's scratch
for its sequences, which data mode does not build: `v90m_mem_size()`
does not move. It watches data mode only: a slip in B1u still fails it,
and a slip in Phases 3 and 4 is left to the start-up as before.

On the bearer harness (`tools/ab-run.sh -m V.92`, every profile, 10
seeds; `build/bearer-trial -o 768`, both slip watches at both ends,
against main at 39efcb2, V.90's upstream watch in, with `-o 512`, the
downstream's alone): 30 of 140 trials pass before, 50 with it, none the
other way (McNemar p = 1.9e-6). Per mille delivered right, before and
with it: `drift+60` 884 to 981 (its upstream 41333 instead of 4800) and
`drift-60` 762 to 989 (38666 instead of 12000 after 24 renegotiations),
all ten passing with it and none before; `drift-100` 553 to 873 and
`drift+20` 743 to 834, both failing in each arm on a retrain that the
downstream brings (in the simulator's runs a `v90a_collapse` at the
caller; at 20 ppm the upstream holds 41333 instead of 31200 with no
renegotiation, 25 % more bits right); `late` gains on three seeds (417
to 476 and 422 to 434). The other nine profiles give the same result,
trial for trial; no trial delivered fewer bits right with it. `drift+100`
reaches no data mode in either arm (the downstream, #61's). Against the
same base with `-o 768` (V.90's upstream watch alone, which acts when a
V.92 call falls back to V.90's engine): the same 30 to 50, none the
other way; per mille `drift-60` 848 to 989, `drift-100` 841 to 873,
`drift+20` 849 to 834 (9 % more bits right, but at a higher upstream
rate, which the per mille is reckoned on).
`test/api/test_v92_upslip.c` checks each drift
on the upstream alone (every repair at the answerer, no renegotiation or
retrain, at least 950 per mille; `drift+100` no fewer bits right) and
both ways (no fewer bits right; `drift+60` and `drift-60` at least 950
per mille, no renegotiation or retrain), and that clean, loss, dup and
`ht802v2-wrap` calls give the same bits with it as without;
`v92/test/test_dec.c` the fit and the erasure on their own.

Off, nothing changes: the replay proof against main and every golden
output but the new test's, test_sup_shadow's (the new rule's name),
test_v90_upslip's (its V.92 call no longer runs V.90's engine) and
test_dec's (its count of checks) are as before. Its cost off (ARMv5,
cost-check's counts side by side with 39efcb2's): v92a 29397518 to
29179318, 0.74 % less (the one change on that path when off: the
Viterbi step's branch metrics moved into a function of their own, which
the fit shares; why that counts fewer was not looked into); v90a, v90c
and v92c within 0.001 %. On, a test costs three Viterbi passes over 192
symbols, run only on a rise or a bad frame.

#### V.34's own

The same option, `V90M_OPT_UP_SLIP_REPAIR`, in V.34 itself, either role
(added in 0.9.0, #68, after V.90's upstream): the watch of V.90's
upstream above, on our own V.34 receiver (`modem/v34dx.c`,
`v34dx_tick_slip`), in data mode and in the 4-point sequences of Phases
3 and 4 (TRN, J, J', and MP and E when 4-point), each end watching what
it receives. It covers V.34 chosen by V.8 at either end, and the
answerer's V.34 after V.90's Phase 2 chose it. Each repair is a
decision record `v34_slip` (`V90M_ACT_REPAIR`, cause
`V90M_CAUSE_RX_FRAMES`). Without it the slips of a drifting bearer cost
V.34 what they cost V.90's upstream: in the new test's calls, both ways,
18 renegotiations in 75 s at 20 ppm, both directions parked at 4800
bit/s at 60 ppm, 8 retrains and 20 renegotiations at +100 ppm.
With the echo search as well (on by default since #69), the watch stands
aside while the search has the receiver (put back after a move, or
coasting to find its carrier's phase) and begins again after.

Its storage (3.6 KB) is where nothing else is in use from Phase 3 on:
answering, the engine's union beside the echo search's state (now
`u.v34w`, the search at `u.v34w.srch`), which may run with it; calling,
the engine's union beside V.34's engine (`e.v34w`), within what the V.90
engine takes there. The engine holds no pointer to it: the owner hands it
to each sample (`v34dx_tick_slip`, and `v34ans_tick_slip`,
`v34orig_tick_slip` above it), and the mode it watches in is a byte in
`v34dx_t`'s tail padding. `v90m_mem_size()` and every engine's size
are unchanged (x86-64 and -m32 checked). It does not run in the retrain
of a call that connected as V.92 (the V.92 engine's figures are read
until V.34 connects).

On the bearer harness (`tools/ab-run.sh -m V.34`, every profile, 10
seeds; `build/bearer-trial -o 768`, both ends, against main at 39efcb2
with `-o 512`, which does nothing in V.34): 91 of 140 trials pass
before, 121 with it, none the other way (McNemar p = 1.9e-9). Per mille
delivered right, before and with it: `drift+20` 807 to 995 (18
renegotiations to none), `drift+100` 227 to 976 and `drift-100` 795 to
977, all ten failing before and passing with it; `drift+60` and
`drift-60` pass in both, 966 to 986, but at 31200 bit/s instead of 4800
both ways (6.4 and 6.6 times the bits right). The other nine profiles
give the same result, trial for trial; no trial delivered fewer bits
right with it. On the same commit V.90's A/B and V.92's are as before
(77 to 107 and 30 to 50 of 140, the same trials).
`test/api/test_v34_upslip.c` checks each drift towards the answerer
alone, towards the caller alone and both ways (the repairs at the end
that receives the slips and nowhere else, no renegotiation or retrain,
976 to 997 per mille, more bits right than without), that clean, loss,
dup and `ht802v2-wrap` calls give the same bits with it as without, and
that the echo search beside it changes nothing at `drift+60`;
`test/test_answer_v90_v34.c` that it watches the answerer's V.34 after
V.90's Phase 2 chose it.

Off, nothing changes: the replay proof against main and every golden
output but the new test's, test_sup_shadow's (the new rule's name),
test_v90_upslip's (its V.34 call now holds) and test_answer_v90_v34's
(its new case) are as before. Its cost off (ARMv5, cost-check's counts
side by side with 39efcb2's): v34 (V.34 data mode) 32433777 to
32430760, v90a, v90c and v92c within 0.001 %, v92a as for V.92's above.
To keep it there the engines' ticks (`v34dx_tick`, `v34ans_tick`,
`v34orig_tick`) are each one body inlined into two entry points, the one
without the watch folding its tests away: 5.7 KB more ARMv5 code in the
three (a single body with the watch's tests counted 0.27 % more). On,
the trials run only after a step in the error, for 56 symbols, two
receivers more than the one.

### HST at 16800 bit/s

Experimental, off by default. With `V90M_HAS_HST_16800`,
`v90m_set_hst_16800(m, 1)` after creation or each reset, before processing
samples, offers 16800 bit/s for either direction, calling and answering. The
far end sends at it on a line of about 30 dB of SNR or better. We send at it,
holding the forward channel, only with `V90M_OPT_HST_FWD_FULL` as well, which
alone lifts our forward channel to 14400. The points were not yet tried with a
real modem.

### HST's forward ceiling and level

Added in 0.9.0 (#51, with the supervisor's stage 6),
`V90M_OPT_HST_ADAPT` (0x0080 in `v90m_cfg.options`); off by default.
HST in either role (calling since #66: once a reversal gives our caller
the forward channel; `V90M_OPT_HST_FWD_FULL` and `V90M_OPT_HST_FULL_LEVEL`
as answering), while we hold the forward channel. Without it our forward
channel goes no higher than 9600 from the first rate change on (a U.S.
Robotics Courier V.Everything lost some 80 % of our frames at 12000 and
14400 on the bench while asking for them); `V90M_OPT_HST_FWD_FULL` lifts
that for good. A far end that asks a retrain above it (LN 0x2R) is told the
ceiling, by our own 0x2R, before we train there; one that takes no notice
and asks again gets the rate it asks, which is the ceiling from then on
(simulation; before, both ends could wait at different rates).

With it the ceiling (and, below, our level) follows how the far end
takes our frames: the share of
our LTs sent again (the far end asked for them again) over each window,
which a rate change or a reversal starts afresh (`modem/suphst.c`
`suphst_fwd`, `modem/hst.h` `HST_AD_*`):

- at 9600 or under, a window of 30 s and at least 50 LTs sent (new and
  again) with under 2 % of them resends lifts the ceiling to 14400
  (`hst_cap`, `V90M_ACT_RATE_UP`,
  cause `rate_up`, `rx_bps_to` 14400). Nothing changes on the line: the far
  end's next 0x3R is carried out at its rate, not at 9600;
- above 9600, a window of 10 s and at least 20 LTs sent with 10 % or more
  sent again puts it back at 9600 (`hst_cap`, `V90M_ACT_RATE_DOWN`, cause
  `tx_again`, `rx_bps_to` 9600), and no lift comes for a minute, doubled
  at each such fall up to 16 minutes and halved (not under a minute) at
  each window above 9600 with under 2 % sent again. We then change rate
  ourselves, as holder: our LN 0x2R at 9600 (the endpoint holds our LTs
  from it), and once it is out our training there, the far end's
  receiver following it as it follows a retrain of ours (a retrain counted
  ours, `v90m_get_restarts`). In simulation only: whether a Courier
  V.Everything follows a holder's 0x2R is for the bench to show.

Our level follows the same share, holding forward, unless
`V90M_OPT_HST_FULL_LEVEL` is also set (`suphst_lvl`, `HST_LV_*`). Without
the option it is 6 dB under the configured one; on the bench a Courier
V.Everything took none of ours again at one level and a third at another
6 dB away, and no level suits every line. With it the level starts 6 dB
under and moves between 3 and 9 dB under in 3 dB steps: a window of 20 s
and at least 20 LTs sent with 2 % or more of them resends tries a step,
the way the last one went, back the other way when that step left more
resent than the window before it, and the other way at a bound. A step
that did not help doubles the next window, up to 320 s, so that a line
no level cures is not trained again every 20 s; one that helped, or a
clean window, puts it back at 20 s. Each
step is a decision (`hst_quieter` or `hst_louder`, `V90M_ACT_REPAIR`,
cause `tx_again`) and is carried by our training at the rate in
force (a retrain counted ours): a receiver that set its gain on our
training takes a step in mid-data for noise, and in simulation one
stopped taking our frames at all. The rule waits while a rate change of
ours or the far end's is under way. Holding back it does not run.

The counts are the endpoint's own (`v90m_ec_status.tx_i`, `tx_i_retx`),
which it gives the modem through the HST mailbox: no host report is
needed. Off, every call goes exactly as before, at no cost: the rules
run in a tick of their own (`modem/ans_hst.c` `tick_ad`), which only the
option selects, and the endpoint gives its counts once per frame it
builds; `v90m_mem_size()` unchanged.


### The training watch

Added in 0.9.0 (#30), `V90M_OPT_RETRAIN_CLEAN` (0x0040 in
`v90m_cfg.options`); off by default. V.34 in either role (when V.8 chose
it), and the V.90 / V.92 answerer's V.34 upstream.

A start-up (the call's first, or a retrain's) trains the echo cancellers
while the far end is silent, and freezes them for data mode. A start-up
in a noise burst trains them on the noise: the delay search finds a peak
that is not there, and the cancellers then add a copy of our own signal
to what the receiver hears for as long as the call lasts. When the burst
is over the rules' up-steps get back part of the rate, but not the rest:
the receiver's measure of the clean line stays under what the
call's first start-up measured (the 0.9.0 sim, line E noise at RMS 250:
V.34 28.8 dB against 37.7, 21600 bit/s against 31200; V.90's upstream
35.6 dB, 28800). A renegotiation does not train the cancellers again;
only a retrain does.

With the option on, each start-up's measure of the line (V.34's Phase 4,
the V.90 / V.92 upstream's TRN2d) is compared with the best of the call
so far. One 6 dB or more under it marks the start-up as trained in noise
(`SUP_NOISY_DB10`, `modem/suptrn.h`). In data mode after it, the watch
waits for the noise to go: the receiver's mean measure 3 dB or more over
that start-up's (`SUP_CLEAN_DB10`). If the rate is then still under what
the call's best measure supports (at most the best rate the call has
had), and stays so, with no other rule's event, for 10 s
(`SUP_CLEAN_S`), the engine retrains (`noisy_training`,
`V90M_ACT_RETRAIN`, cause `V90M_CAUSE_RATE_UP`; counted in
`v90m_get_restarts` as ours). That retrain's start-up trains the
cancellers on the clean line. Each watch retrain doubles the next wait,
and a call has at most three (`SUP_NOISY_RTS`). The line still noisy, an
up-step that has already brought back the best rate, or a renegotiation
in progress: nothing.

In the sim (`test/api/test_slips.c`, retrain in a burst), V.34 and V.90
both come back to 31200, 16.4 s and 17.7 s after the burst; the caller's
V.34 side alike (28800, 37.7 dB). A burst that does not end gives no
record and no retrain. Bursts every 6.8 s give the same counts (bits
checked and wrong, retrains, renegotiations) as without the option.

Why a retrain and not the cancellers alone: the noisy start-up's delay
search leaves the window at a delay where there is no echo (V.34 d472),
and only a delay search finds the real one again. Measured at the
burst's end (RMS 250), against the watch's retrain (back 16.4 s V.34,
17.8 s V.90; data stopped 6.0 / 7.6 s; 31200 with or without an echo):
the cancellers zeroed came back in 11.7 / 10.6 s on a line with no echo,
but with an echo (gain 0.1, 40 or 300 samples) fell to 12000 / 14400 for
good; zeroed and adapted in data mode (NLMS at 2^-6 to 2^-12, the far end
talking) ended at 12000 to 24000 with an echo.

`v90m_mem_size()` unchanged: the state lives in the bytes of ints
narrowed for it.

### The V.92 rate-up

Added in 0.9.0 (#31), `V90M_OPT_V92_RATE_UP` (0x0020 in
`v90m_cfg.options`); off by default. The answering V.92 modem's PCM
upstream (`v92/v92_p34d.c`, its rules in `modem/sup92d.c`).

0.8.0's drops (T21.10, F5) take the upstream down a step of 4000 bit/s
within half a second of the line getting worse: decisions off their
points, fewer near them than the rate was designed for, or the decoder's
frames wrong two seconds running. The drop's design takes the noise of
the last half second of data mode, so a burst can cost more than a step.
Nothing brought the rate back: in the sim a burst of 0.8 s, 5 dB over
the line's noise, cost 4000 to 5333 bit/s for the rest of the call (RMS
60: 32000 to 28000; RMS 80: 32000 to 26666; RMS 100: 29333 to 25333).

With the option on, a drop of ours keeps the rate before it (the highest
since the last time the rate was back there) and the drop's cause. Each
second (1.024 s) of data mode measures the decisions' error of the last
half second on the line's scale, against the noise the start-up's TRN1d
measured; on a steady line the two agree within 0.4 dB, and a burst of
+5 dB reads 3 dB over within half a second. Room is that measure within
1 dB (5/4) of the start-up's, taken as RMS 16 at least (`SUP92_ROOM_FLOOR`:
on a clean line TRN1d measures nothing, and data mode the codec's own
steps, RMS 5 or 6). Once there has been room at every check for
10 s since our last move of the rate (a drop or a raise): a
renegotiation of ours (`up_step`, `V90M_ACT_RATE_UP`, the rate before
the drops as its ceiling), whose design, on the start-up's noise as the
caller's own renegotiations have, decides how far up. A line that has
really got worse reads over the start-up's noise and is never raised.

Back-off, per drop cause: a drop within 30 s of a raise doubles that
cause's wait, as does a raise whose design comes back 4000 or more short
of the ceiling (tried again after the doubled wait) and one it turns
down altogether (`up_refused`, and no more tries until the next drop of
ours); at most 16 min. A raise that holds 30 s halves it again. One that
comes back short by less is left there: a renegotiation's design on the
same line comes out a step either side (RMS 80 gives 30666 or 32000), and
a second renegotiation for 1333 bit/s cost more than it gave (7 % of the
bits of 50 s at RMS 80; over the bearer's audiocodes profile one met a
jitter spike and the data stalled 20 s). A retrain starts the engine
afresh, its memory with it.

In the sim (`test_answer_v92`, the rate-up after a burst): RMS 60 back
to 32000 12.8 s after the burst, RMS 100 to 29333 13.1 s after, RMS 80
to 30666 (5 % more bits over 50 s than without it); the noise up 5 dB for
good: no raise. Bursts every 7 s: the room never holds for 10 s, and the
counts are those without it. Bursts every 20 s: one raise, which the
next burst takes down, then the doubled wait outlasts them. Each raise
costs a renegotiation, about 2 s without data (a drop's took 2.0 s).
Through the API over the packet bearer's clean line (`test_slips`, the
V.92 rate-up): a burst of 0.8 s at RMS 100 takes 37333 to 26666, back to
37333 12.5 s after it (one `up_step`); at RMS 150 to 24000, then 36000.
Without the option both stay down, with the drop's record alone (#71).

The drops are recorded too (`v92_off`, `v92_mild`, `v92_frames`,
`V90M_ACT_RATE_DOWN` or at the lowest rate `V90M_ACT_RETRAIN`, cause
`rx_errors`), with or without the option since #71 (before it, only with). The raise's
renegotiation is counted in `v90m_get_restarts` as ours, as V.90's
up-steps are. `v90m_mem_size()` unchanged (narrowed ints).

### The V.92 upstream design

Added in 0.8.12 (#88). The answering V.92 modem designs the caller's PCM
upstream (`v92/v92_design.c`, its method in `v92_design.h`): a
constellation of LC points, and moduli Mi from them. Up to 0.8.11 every
modulus was at most LC, so a line with some 40 points topped out at
42666 bit/s; a caller whose Ja enabled only rates above that (a modem
pinned to 45333) got no design at all, and the call went on as V.90
with V.34 upstream, with nothing said.

V.92 6.4.2 lets a modulus go up to 2 LC (M3 up to LC): some equivalence
classes then have a single member, and the precoder's output grows,
most at low frequencies. The design now goes above LC only where Ja
enables no rate that moduli of LC carry, and keeps the margin it has on
LC: the allowance for the channel estimate's error scaled by the low
frequencies the trial measures, and the allowance counted so that the
estimate's error stands 9 deviations from the points rather than 7.
On the simulated lines a design above LC took one rate
step for 50 to 60 % more transmit power and lost the 9 dB of caller
level mismatch that a design on LC survives, so with Ja enabling a rate
LC carries the design stays on LC, the same with or without this
release.

When no design carries a rate Ja enables, the start-up (or
renegotiation) gives PCM upstream up for the call and retrains to V.90,
as before (V.92 Table 30: CPd names an enabled rate or none, so a lower
one cannot be offered), and now records it: a decision with rule
`v92_no_rate` (`V90M_RULE_V92_NO_RATE`), action `V90M_ACT_RETRAIN`,
cause `V90M_CAUSE_OURS`.

`V90M_OPT_V92_UP_LC` (0x0004 in `v90m_cfg.options`) keeps every modulus
at most LC, as 0.8.11 did; the record is made either way.
`v90m_mem_size()` unchanged.

### The click renegotiation

Added in 0.9.0 (#29), `V90M_OPT_CLICK_RENEG` (0x0008 in
`v90m_cfg.options`; in `.modulations` 0x0008 is `V90M_MOD_V34`); off by
default. Calling, V.90 and V.92 (not x2 or K56flex); answering, ignored.

On a line whose low-frequency tail sits in the calling receiver's
decision feedback, one impulse can lose the receiver for good
(docs/limits.md, T21.9): on the simulator's 2 km loop the feedback taps
sum to about 4, so the few wrong decisions a click makes feed back errors
larger than half a level step, which make more. The taps are as good as
before; only the feedback's memory of past decisions is wrong. 50 units
on one A/D sample (42 dB under the signal) is enough, and so is one of
our own A/D samples at full scale (the V.92 PCM upstream's peak in a
-10 dB hybrid echo). Without the option the receiver's watch retrains
(12 dB over the design noise for 250 ms, `v90a_collapse`): data again
some 7.2 s after the click on V.90, 8.2 to 11.6 s on V.92, often at
another rate.

With it, that collapse, when the line's level has not moved and there
was no renegotiation for the line in the last 5 s, renegotiates at the
same rates instead (`v90a_collapse`, `V90M_ACT_RENEG_SAME`, cause
`V90M_CAUSE_RX_ERRORS`). The digital modem answers with Rd, whose
symbols are its largest level of each frame interval with the signs
+++--- from the frame's start, or all of them the other way. A lost
receiver cannot find Rd as a start-up's would (tried: V.90 found it one
time in five, and on V.92 the server retrained), so it hunts for it.
Its taps, its estimate and its timing held, it runs two more feedback
lines, each fed with Rd's levels in one polarity, and compares the
output under each with that line's level. Once one leaves a squared
error under 1/64 of the largest point's and a sixteenth of the other's,
12 symbols in a row, that line becomes the feedback's memory, and the
receiver is back where it was before the click (some 90 ms into the
renegotiation). The renegotiation then goes on as the caller's own do,
except that it keeps the constellations it had: the line is the one
they were designed for, and a design from the renegotiation's short
measure came out lower (40000 bit/s from 48000). Data comes back about
1.2 s after the click on V.90 and 2.7 to 5.5 s after on V.92 (the PCM
upstream's own part of the renegotiation), at the rate it had.

It falls back to the retrain as before (`v90a_collapse`, `retrain`; the
retrains spent, `v90a_spent` and the cleardown) when the hunt finds no
Rd in 500 ms (`T_HUNT_MS`), when the receiver is lost again for 250 ms
after the hunt and before data, and for a second collapse within 5 s of
the renegotiation. A collapse with the line's level moved 3 dB retrains
as it did. Hunts run on purpose through plain V.92 data (four of 500 ms)
found nothing, and the call went on with no bit wrong.

On the simulator's 2 km loop (+30 ppm, echo -10 dB; 10 seeds, a click of
-300, 100, 1000 or 20000 units on V.90, -50, 50, 1000 or 20000 on V.92,
1 s and 5 s into data mode): on V.90 every one of the 77 collapses came
back by the renegotiation, 1223 to 1243 ms after the click, against 7210
to 7230 ms by the retrain without it, the rate the same in each (without
it 3 to 7 calls in 10 came back at another rate). On V.92, 69 of 72 came
back by it, 2743 to 5451 ms after, against 8183 to 11646 ms; the other
three retrained: one lost again by our own A/D's clip 1 s after data
came back (inside the 5 s), and in two (one seed, 5 s in, two
amplitudes) our own A/D's clip had begun a click renegotiation just
before, whose hunt had found Rd 9 ms before the click lost the receiver
again: the retrain 250 ms on, 8.9 s in all. Without the option, 3 of
the 70 V.92 collapses retrained a second time. `test/test_click_reneg.c`
checks a click on V.90 and V.92 with it and without, a second click 2.5
s after the first renegotiation, a hunt that cannot find Rd, the hunts
through plain data, and the receiver lost again after the hunt.

A slip on a packet bearer loses the receiver too, and to the watch it
looks the same; but the hunt cannot find Rd in a stream a sample out of
step, so a slip costs the 500 ms of the hunt before its retrain, and that
retrain lands 500 ms later among the bearer's next faults. Turn on
`V90M_OPT_V90_SLIP_REPAIR` with it: the slip watch mends a slip before
the receiver is lost. On the bearer harness (`tools/ab-run.sh`, all 14
profiles, 10 seeds), with the slip watch on in both arms (`-o 512`
against `-o 520`), the option delivers as many bits right or more on
every profile, V.90 and V.92 (V.92 `late` +59 %, `loss` +7 %,
`audiocodes` +2.9 %; V.90 `late` +3.5 %, `ht802v2` +1.7 %, `loss` +1.1
%), and passes V.90 77 to 81 of 140 trials, none the other way; V.92 30
and 30, `loss` 6 to 10 of 10 and `audiocodes` 4 to 0. The `audiocodes`
trials pass by the harness's measure, bits right against what the rates
at the end would carry, which a retrain to a lower rate helps: there the
base's four passing seeds deliver 4.23 Mbit, the option's every seed
4.42. Without the slip watch (origin/main 5b7dd92 against `-o 8`) the
passes are V.90 29 to 30 (`loss` 9 to 10) and V.92 30 and 30 (the same
`loss` and `audiocodes` moves); but on the profiles that slip and fail
either way the option delivers fewer bits: `dup` -55 % (V.90) and -61 %
(V.92), `late` -6 % and -10 %, V.92 `drift+20` -58 % (in `dup`, the
retrain after the hunt, 2.2 s in, meets the upstream's slip and fails
(the base's, 2.7 s in, gets through):
the answerer ends `V90M_END_RETRAIN_FAILED`).

Off, nothing changes: the replay proof against main and every golden
output are as before. The equaliser's one test at its tail now stands
for the slip watch and the hunt alike; the hunt's storage (two feedback
lines, about 1 KB) is the caller's, after every other field of
its state, and the receiver's own layout is as it was. Cost (ARMv5,
cost-check's counts side by side with 5b7dd92's, instructions a second
of data mode): v90a -0.044 % and -0.039 % (0 and 100 ppm), v90c +0.024 %
and +0.022 %, v92c -0.014 % and -0.013 %, v92a the same. On, data mode
costs the same: the option is read only when the receiver is lost, and
the hunt runs for the 90 ms or so it takes. The caller's state is 1064
bytes larger on ARM (`orig_t` 102352 to 103416; x86-64 102544 to
103616), within `v90m_mem_size()`, which is unchanged.


## The start-up spectrogram

(0.8.11) A picture of a call's start-up, for a host to show next to the
call's log: the level of 64 bands from 0 to 4000 Hz, 50 times a second,
for the first 20 s of what one direction of the line carried, one byte
per band per slice. For firmware on a small target (the HT802) and an ISP
server alike: fixed size, integer only, no allocation.

| | |
|---|---|
| `V90M_SPEC_BANDS` | 64: 62.5 Hz each |
| `V90M_SPEC_RATE` | 50 slices a second (a 160-sample hop at 8 kHz) |
| `V90M_SPEC_SECS`, `V90M_SPEC_SLICES` | 20 s, 1000 slices |
| `v90m_spec_t` | `start_ms`, `n` (slices filled), `frozen`; the window's state (the library's); `lvl[1000][64]`. 65552 octets on every target, no pointers: a static, or a member of the host's own call struct |
| `void v90m_spec_init(v90m_spec_t *s)` | empty, not frozen, `start_ms` 0 |
| `void v90m_spec_put(v90m_spec_t *s, const int16_t *pcm, unsigned n)` | n samples, 16-bit linear at 8 kHz: a slice every 160. Nothing when frozen or full. For the host's own samples (a recording, a test); an attached modem feeds its own |
| `void v90m_spec_freeze(v90m_spec_t *s)` | no more samples; the window's samples cleared, a partial hop dropped |
| `int v90m_spec_attach(v90m_t *m, v90m_spec_t *rx, v90m_spec_t *tx)` | the modem feeds `rx` (what it receives) and `tx` (what it sends), either NULL for none; both NULL detaches (and freezes them) |
| `size_t v90m_spec_write(const v90m_spec_t *s, uint8_t *buf, size_t len)` | the record below; returns its size |

All five take NULL as the rest of the API does (nothing, 0, or
`V90M_EINVAL`).

### Attached to a modem: the privacy rule

No audio from data mode on may ever be kept, and the host must not be able
to forget that. So the freeze is the library's: a modem with spectrograms
attached feeds them at the end of each `v90m_process_*` block with that
block's samples, and at the first of

- data mode reached, any modulation: the sample whose
  `V90M_EV_CONNECTED` comes;
- the end of the call: the sample of `V90M_EV_ENDED`;
- `v90m_reset`, `v90m_destroy` (from a callback too: that block is not
  fed), or a detach,

it feeds only the samples before that sample (never that one), freezes
both and lets go of them. From then on, in this call, it feeds nothing:
not into the same spectrograms made afresh with `v90m_spec_init`, not
into new ones (`v90m_spec_attach` returns `V90M_ESTATE` after data mode
or the end; retrains and renegotiations come after data mode, so they are
never in it). A frozen spectrogram holds levels only, no samples. What
the modem feeds is the line's samples as linear values: those given to
and returned by `v90m_process_linear` and `_lin_rx`, and
`v90m_process_g711`'s codewords decoded (`v90m_g711_decode`).

`start_ms` is the call's time of the first sample fed, in ms of the
modem's own sample clock (its first sample after create or reset is 0):
0 when attached before the call's first sample, which is how to see all
of a start-up. A modem's call time of slice j is then `start_ms + 20 (j +
1)` ms at the window's end (its centre 16 ms earlier).

Attach from the host's thread between blocks, not from a callback
(`V90M_ESTATE`; a detach is fine from one). A new pair replaces the old;
an old one that the new pair does not name again is frozen. `rx == tx`
(not NULL) is `V90M_EINVAL`. The host reads the levels at any time
between blocks; it keeps the spectrograms' memory until the freeze or a
detach. Off unless attached: a modem without spectrograms runs exactly as
before (the replay proof of 0.8.11 against 0.8.10: no difference).

```c
static v90m_spec_t rx, tx;              /* 2 x 65552 octets */
v90m_spec_init(&rx); v90m_spec_init(&tx);
v90m_spec_attach(m, &rx, &tx);          /* before the call's first sample */
/* ... the call: v90m_process_* as ever ... */
if (rx.frozen) {                        /* data mode or the end came */
    uint8_t buf[V90M_SPEC_HDR + V90M_SPEC_SLICES * V90M_SPEC_BANDS];
    size_t len = v90m_spec_write(&rx, buf, sizeof buf);   /* 14 + 64 n */
    /* store or send buf[0 .. len) */
}
```

### The transform and the levels

256 samples (32 ms) through a Hann window every 160 (20 ms); a
fixed-point FFT (a 128-point complex radix-2 one and the real split, Q15
twiddles from the library's sine table, each slice scaled to its own peak
first so that a quiet one keeps its precision); the power of bin pairs:
band b is FFT bins 2b and 2b + 1, centred on 62.5 b and 62.5 b + 31.25
Hz, so it reads from 62.5 b - 15.6 Hz to 62.5 b + 46.9 Hz (label a band
on an axis by 62.5 b + 15.6 Hz). Slice j covers the 256 samples ending
with sample 160 (j + 1) of those fed, zeros before the first; so 20 s of
samples fill the 1000 slices exactly.

A level is the band's share of the signal's power (Parseval over half the
spectrum, the window's mean square 3/8), so that the bands of a slice add
up to the signal's power, on the library's dBm0 scale (0 dBm0 an RMS of
15770 in 16-bit linear units: [line-interface.md](line-interface.md), `DESIGN.md` 4.3): one
byte, 0.5 dB a step, `byte = 2 (dBm0 + 100)`, 0 for -100 dBm0 or less
(silence), 200 for 0 dBm0 or more; 255 is never written. White noise at N
dBm0 reads about N - 18 dB in each band (64 of them). A pure tone reads
0.2 to 3.0 dB under its level in its strongest band: the window spreads it
over some four bins, and its strongest band holds 50 to 96 % of it (3.0
dB when it sits on the edge between two bands). The test
(`test/api/test_spec.c`): 500, 1800, 2100 and 3000 Hz at -10 and -30
dBm0 land in bands 8, 29, 33 and 48 and read 1.0, 2.5, 1.5 and 1.0 dB
under the tone; every band within 80 dB of the strongest is within 1 dB
(2 steps) of the same transform in double precision (1.1 steps at worst);
the bands next to the strongest are at least 1 dB lower (1800 Hz is near
the edge of 28 and 29: 1 dB, 2 steps), two bands away 25 dB, further 40
dB.

### The record: `v90m_spec_write`

Little-endian:

| octets | |
|---|---|
| 0..3 | `V9SP` |
| 4 | version, 1 |
| 5 | bands, 64 |
| 6 | slices a second, 50 |
| 7 | 0 (reserved) |
| 8..9 | n, the slices that follow (0..1000) |
| 10..13 | `start_ms` |
| 14 .. 14 + 64 n - 1 | the levels: slice 0's 64 bands (band 0 first), then slice 1's, ... |

`v90m_spec_write` returns the record's size, `14 + 64 n`
(`V90M_SPEC_HDR` is 14), always; it writes the record only when `buf` is
not NULL and `len` is at least that size, and otherwise writes nothing
(ask with `buf` NULL for the size). 0 only for `s` NULL. It may be called
at any time: a record of an unfrozen spectrogram is what it holds so far.

### Cost

One spectrogram: some 1.95 million ARM instructions a second of audio (ARMv5,
`make cost-spec`, in `make cost-check`), a modem with both attached
twice that until its data mode, nothing after (the V.90 answerer alone in
data mode: some 31 million). Memory: 65552 octets each,
the host's; the modem's own grows by its two pointers and the call time
of the cut (`v90m_mem_size()` 24 octets more on x86-64, 16 on 32-bit
ARM).


### The levels now: `v90m_levels_t`

The spectrograms stop at data mode, and no audio after it may be kept. For
a display of the line while a call is up there is one measurement at a time,
of the same 64 bands, that holds levels only and no history. The host asks
for it and gives it the samples itself.

| | |
|---|---|
| `void v90m_levels_start(v90m_levels_t *l, unsigned slices)` | begin: `slices` windows of 256 samples one after another, 1 to `V90M_LEVELS_MAX` (16) |
| `void v90m_levels_put(v90m_levels_t *l, const int16_t *pcm, unsigned n)` | n samples, 16-bit linear at 8 kHz. Nothing when not measuring |
| `void v90m_levels_stop(v90m_levels_t *l)` | end one under way |
| `done`, `lvl[64]` | 1: `lvl` has the mean power of the windows in each band, as `v90m_spec_t`'s level bytes |

The samples are cleared as the last window ends and at `v90m_levels_stop`.
Not measuring, it costs a test per call. The object is 2120 octets, no pointers.

## Control calls

| | |
|---|---|
| `int v90m_retrain(v90m_t *m)` | ask for a retrain. Answering: in data mode of V.92, V.90, V.34, V.32bis, HST (holding the fast channel our training; holding the back channel our MNP attention 0x2R at the rate in force, the far modem's training answering it; not during a reversal, a rate change or retrain) (x2, K56flex: `V90M_ESTATE`; a K56flex client's own retrain is followed, see [answering.md](answering.md)); answering V.92, V.90 (and V.34 after a V.90 Phase 2): `V90M_ESTATE` when three have run without a minute of data mode between them; answering V.34: when four have run without data mode between them. Calling: once connected in V.22bis at 2400 bit/s, V.32bis, V.34, V.90, V.92. `V90M_OK`, or `V90M_ESTATE` (none of those, or one under way). Calling V.90 / V.92: 70 ms of silence and Tone A, Phase 2 to data mode again (some 7 to 11 s); also during a rate renegotiation; `V90M_ESTATE` when one is under way or three have run without a minute of data mode between them. Either role: a retrain that fails, or one more due past that limit (the far end's, or one the receiver needs; never `v90m_retrain`'s), ends the call with `V90M_END_RETRAIN_FAILED` (the receiver's after a cleardown, V.90 9.7 / V.92 9.11) |
| `int v90m_renegotiate(v90m_t *m)` | (0.9.0) ask for a rate renegotiation at the limits as they are: some 0.5 s without data, where a retrain takes 8. It begins both ends' frames again, as for a far receiver that has lost its place in ours and decodes nothing right while it stays locked. V.34 (11.6) and V.32bis (8.1, up to the highest rate both ends have), either role; answering V.90 (its V.34 upstream, 9.6.1.1) and V.92 (its PCM upstream); calling V.90 and V.92 (9.6.2.1, 9.8.2.1: the downstream designed anew on the line as it is) and x2. Counted in `v90m_get_restarts` as `V90M_CAUSE_HOST`, unless the far end's renegotiation began first. `V90M_OK`, `V90M_ESTATE` (another modulation, not in data mode, or one under way), or `V90M_EINVAL` for a NULL `m`. Safe from a callback |
| `int v90m_cleardown(v90m_t *m)` | hang up, telling the far modem where the modulation has a way to (V.90 9.7, V.92 9.11, V.34 11.7, either role): `V90M_OK` when that has begun (`V90M_EV_ENDED` follows within a fraction of a second; V.92 answering: the cleardown is a rate sequence (CPd) with data rate 0, drn = 0, and a caller that does not acknowledge it is given up to 3.5 s); `V90M_ESTATE` when there is nothing to send (V.21, V.22, V.22bis, V.32bis, Bell, or not in data mode): just stop calling `v90m_process_*`. HST (answering; the host has released its endpoint, `v90m_ec_release`, and waited for `v90m_ec_tx_busy` 0 first): the host's bits 30 ms more holding the fast channel, 200 ms holding the back one, so that MNP's LD reaches the far modem, then both carriers stop and the call ends (`V90M_END_CLEARDOWN_OURS`); `V90M_OK`. x2 and K56flex (answering, in data mode or a rate change): `V90M_OK`, and the call ends at once with nothing sent |
| `int v90m_v23_rts(v90m_t *m, int on)` | V.23 half duplex (`V90M_OPT_V23_HALF`) in data mode: request to send, 1 on, 0 off (V.24's circuit 105); see "V.23". `V90M_OK`; `V90M_ESTATE` when the call is not (yet, or any more) a half-duplex V.23 one in data mode; `V90M_EINVAL` for a NULL `m` |
| `int v90m_v23_turn(const v90m_t *m)` | ... and where the turn is: `V90M_V23_QUIET` 0 (no carrier either way), `V90M_V23_SENDING` 1 (our carrier is up: its mark before or after the data, or the data), `V90M_V23_RECEIVING` 2 (the far carrier is heard and our receiver is live); `V90M_ESTATE` as for `v90m_v23_rts`, `V90M_EINVAL` for a NULL `m` |

## V.23

`V90M_MOD_V23` (not in the defaults) is V.23 of 1988: a forward channel of
1200 bit/s (mark 1300 Hz, space 2100 Hz) or, in mode 1, 600 bit/s (mark
1300 Hz, space 1700 Hz), and a backward channel of 75 bit/s (mark 390 Hz,
space 450 Hz). Characters are start-stop on the line, 8 data bits and one
stop bit; a Minitel's 7 bits with even parity cross unchanged, the parity
as the top bit. There is no error control (V.23 calls are not offered to
V.42 in the tests; V.23 half duplex cannot carry it) and
no retrain, renegotiation or cleardown signal.

Three ways to use the line, chosen alike at both ends:

| | `tx_bps` / `rx_bps` answering | calling |
|---|---|---|
| asymmetric, the default (Prestel, Minitel) | 1200 / 75 | 75 / 1200 |
| asymmetric, `V90M_OPT_V23_CALLER_FWD` | 75 / 1200 | 1200 / 75 |
| half duplex, `V90M_OPT_V23_HALF` | 1200 / 1200 | 1200 / 1200 |

Mode 1 (600 in place of 1200 above) is chosen by the rate ceiling of the
forward channel's direction at 1..1199: `max_down_bps` when we send it,
`max_up_bps` when we receive it, the lower of the two in half duplex. V.23
has no way to agree it, and a mismatch is not seen: one end in mode 1 and
the other in mode 2 connect (the marks are the same 1300 Hz) and the
forward channel's characters come out wrong. Both ends must be set alike.

**In practice.** V.23 for a caller without V.8 (a Minitel, a Prestel
terminal) is practical only on a port where V.23 is the only legacy
modulation offered (`V90M_MOD_V22` and `V90M_MOD_V21` off): with them on,
V.23 comes only after their waits, 28 to 30 s after the answer tone, and a
terminal will rarely wait that long. On Netstalgia's lines (SIP and ATAs,
round trips of 60 ms and more), V.23 half duplex should have `echo_delay`
set to the line's round trip in samples: the clamp and the answering end's
deferral then cover it, where without it two ends that ask at once
collide from a one-way delay of about 50 ms.

**The start.** The answering end raises its carrier at mark as soon as
V.23 is chosen (after JM and CJ, or after its answer tone with no CM); the
calling end stays silent until that carrier has held mark for 450 ms
(circuit 109's 300 to 700 ms during call establishment, Table 3/V.23), then
raises its own; each is in data mode once the other's mark has held 200 ms
more (`V90M_EV_CONNECTED`); an answering end that receives the forward
channel (`V90M_OPT_V23_CALLER_FWD`) waits for 750 ms of it, longer than the
1300 Hz burst of a V.25 calling tone (0.5 to 0.7 s). The answer tone
(2100 Hz) is mode 2's space, and a tone between mark and space (V.21's
1650 Hz) is not counted as mark either. A received carrier is believed
once it is above the detector's on threshold (about -46 dBm0, V.23 8.4
asking for on above -43 dBm and off below -48 dBm; in half duplex also 6
dB over the line's own level, learnt while no carrier is there) for 10 ms
and at mark for 10 ms; it is gone after 10 ms under the off threshold (3
dB lower) or 6 dB under its own loudest when it has brought no character
for 500 ms (a step down in a data carrier's level keeps it: tested at 8 dB
in continuous text, both ways of using the line). In asymmetric data mode the far
carrier gone 400 ms ends the call (`V90M_END_LOST`).

**Half duplex** is in data mode at once, but `CONNECTED` only once the far
end has been heard: at once after V.8, else once one carrier has brought
two characters (one decoded from noise or speech is not enough). To
send, set `v90m_v23_rts(m, 1)`: once the line has been quiet (nothing over
the detector's threshold for 2 ms) for the quiet wait, our carrier comes
up at mark for 30 ms (circuit 105 to 106, 20 to 40 ms, Table 3/V.23), then
getbit is called for each bit until `v90m_v23_rts(m, 0)`. Drop it once the
last stop bit has been taken (with `v90m_async_*`: when
`v90m_async_tx_pending` reads 0); bits asked for after that are not sent.
After it, 20 ms more of mark (a request in them resumes the turn), the
carrier fades out over 20 ms (V.23 has no turn-off tone), and our receiver
is held at mark for the clamp: 150 ms (V.23 8.5 i), or `echo_delay` and 40
ms when `echo_delay`, taken here as the round trip to the far end, is
longer. The quiet wait is the clamp at the calling end; the answering end
defers by `echo_delay` and 50 ms more, so that two ends that ask at once
do not both start, and a far end's first characters come after our clamp.

| measured (`test_v23call`, echo 6 dB down) | `echo_delay` not given | given |
|---|---|---|
| a round trip of 40 to 200 ms: turns whole, own echo read back | 6 of 6, none | 6 of 6, none |
| both ends asking at once, one-way delay 0 to 30 ms | the calling end first, both whole | the same |
| ... 50 and 100 ms | they collide | the calling end first, both whole |

A call without V.8 that took half duplex as a fallback (V.21's or V.22's
wait over) starts no turn of ours before the far end has been heard. A
turn that waits 10 s for a quiet line while no far carrier is believed
ends the call (`V90M_END_LOST`); the far end's own turn, however long (an
1800-octet page, tested), is waited out. Never heard, 60 s from the start
of half duplex ends the call (`V90M_END_FAILED`), whatever came and went
in them (a calling tone repeated, tested); once heard, a quiet
line never ends it (tested: 70 s).
`v90m_v23_turn` tells where the turn is. The turnaround (the waits'
roles, the preamble, the hang, the fade) follows BinModem
(`crates/datapump/src/bell202.rs` and `v23.rs`, by ArcLamp, taken with the
author's permission); the clamp, the waits' lengths, the line level and
the time limits are this library's.

### V.23 early

When this option is enabled, a caller already sending a sustained 390 Hz
backward mark can start V.23 during the V.22 or V.21 wait. Two 100 ms
windows distinguish it from a 400 Hz progress tone. The usual carrier
and mark checks still apply before data. This path excludes V.8, reverse
and half-duplex calls. Silent terminals still follow the schedule below.

In mixed V.22 and Bell 212A service, the 2225 Hz answer tone starts
after four seconds without a caller. A 1200 bit/s response already
underway then remains V.22. Those scrambled ones cannot identify the
peer's selection. Bell 103 is independent. For an immediate Bell tone
use the dedicated Bell 212A selector, with no postdial pauses.

`V90M_OPT_V23_EARLY` (0.9.0; 0x0010 in `v90m_cfg.options` only, off by
default, answering only) moves V.23 up the ladder an answerer runs for a
caller without V.8. A V.23 terminal (a Minitel) is silent until it hears
our forward channel's mark, 1300 Hz, so without the option it is answered
only at the ladder's end: on the ISP's mask (0x5fff) V.22bis's wait from
5.075 s after our answer tone began, Bell 212A's 2225 Hz 4 s into it,
V.21 8 s into it for its 20 s, then V.23 at 33.075 s, connected at about
33.8 s (tested; the ISP saw about 36.5 s). With the option:

| offered (caller without V.8) | V.23 tried | then |
|---|---|---|
| V.21 too | at 13.075 s (V.22bis's wait 8 s old), a trial of 3 s | V.21, 3 s later than before, and V.23 again last after it |
| neither V.21 nor Bell 103 | at 13.075 s in place of 35.075 s, with its whole 30 s wait | nothing, as before |
| Bell 103, not V.21 | as before (35.075 s) | |
| half duplex (`V90M_OPT_V23_HALF`) or the other way round (`V90M_OPT_V23_CALLER_FWD`) | as before | |

Why there. 8 s into V.22bis's wait is where the ladder already decides the
callers that answer our signals (V.22bis, V.22, Bell 212A after 4 s of its
2225 Hz, Bell 103 on 2250 or 2225 Hz) are not there whenever V.21 is
offered: V.21 starts at that point. A V.21 caller that answers the answer
tone with its own mark (V.25 5, V.21 7 a)) is heard in that wait already.
Earlier, inside the wait, our 1300 Hz would replace the V.22bis ones and
the Bell tone those callers are waiting for.

Why it steals no V.21 or Bell 103 caller. In the trial we send our mark
and listen on the backward channel, 390 and 450 Hz: a V.21 caller's 980 /
1180 Hz and a Bell 103 caller's 1070 / 1270 Hz are not taken for V.23
there. A Bell 103 caller listens on 2025 / 2225 Hz and does not react to
1300 Hz. A V.21 caller listens on 1650 / 1850 Hz, and its receiver may take
1300 Hz for its 1650 Hz mark (the library's own caller does, and guards it
when it offers V.23 too) and answer with its 980 Hz mark: the trial listens
for that as V.22bis's wait does and goes to V.21 at once (tested: 510 ms
into the trial). Where our own mark's echo drowns that 980 Hz (tested at
6 dB over it), the trial runs its 3 s and V.21 then finds the caller's
carrier on at once (connected 110 ms later). A V.21 caller that waits for
1650 Hz only gets V.21 3 s later than before. Bell 103's 1270 Hz is not
listened for in the trial (our 1300 Hz echo is 30 Hz from it); V.21's wait
after the trial listens for it as before. Without V.21 offered there is no
such wait after V.23, so with Bell 103 offered nothing moves.

The trial's length: a V.23 terminal answers our mark within 300 to 700 ms
(circuit 109 OFF to ON in call establishment, Table 3/V.23) with its own
mark, which we take after 200 ms of it; with a round trip on top about
1.4 s at worst, and the trial is twice that. A far carrier still being
heard at 3 s holds the trial open. The steps can be followed with
`v90m_get_step` ("The answerer's steps"). Without the option every call
goes as before, sample for sample.

## Start-stop characters (V.14 basic)

Characters (1 start, 8 data LSB first, 1 stop, mark idle) on the bit pump
of a connected modem, without error control: pass `v90m_async_getbit` and
`v90m_async_putbit` as the modem's `getbit` / `putbit` with the object as
`user`. Fixed 512-octet queues each way; a character received with the
receive queue full is dropped and not counted.

| | |
|---|---|
| `v90m_async_t *v90m_async_create(int *err)` | NULL on failure, `*err` as for `v90m_create` |
| `size_t v90m_async_mem_size(void)` | |
| `v90m_async_t *v90m_async_init(void *mem, size_t len, int *err)` | `*err` as for `v90m_init` |
| `void v90m_async_reset(v90m_async_t *a)` | |
| `void v90m_async_destroy(v90m_async_t *a)` | NULL is fine |
| `int v90m_async_getbit(void *a)`, `void v90m_async_putbit(void *a, int bit)` | the bit pump |
| `size_t v90m_async_write(v90m_async_t *a, const uint8_t *buf, size_t n)` | octets accepted |
| `size_t v90m_async_read(v90m_async_t *a, uint8_t *buf, size_t max)` | octets delivered |
| `size_t v90m_async_tx_pending(const v90m_async_t *a)` | queued or being sent |
| `unsigned long v90m_async_frame_errors(const v90m_async_t *a)` | |

## V.42 error control (LAPM, MNP)

One endpoint, on the bit pump of a connected modem: feed it the modem's
bits (`v90m_ec_tx_bit` from getbit, `v90m_ec_rx_bit` from putbit), tick it
every millisecond, and move user octets with write / read. With V.42bis or
V.44 compression when both ends agree; falls back to start-stop (no error
control) when the far end has no V.42 and fallback is on. Answering, with
`mnp.enable` 1 (added in 0.7.0), a caller's MNP LR (start-stop or HDLC)
leads to MNP (V.42 Annex A). After an ODP, LAPM remains provisional
during detection. A valid start-stop LR can still select MNP before
LAPM establishment begins. See [error-control.md](error-control.md).

### `v90m_ec_cfg`

| field | |
|---|---|
| `originator` | 1 = the calling end, 0 = the answering end |
| `detect` | run the detection phase (V.42 7.2.1), 0..1 |
| `fallback` | when detection fails: 1 = start-stop, 0 = disconnect |
| `t400_ms` | detection phase timer, >= 0; 0 = the default: 750 calling, 3000 answering (the wait for the caller's ODP) |
| `establish_ms` | answerer: give up when no SABME comes this long after detection, >= 0; 0 = never |
| `comp_policy` | `V90M_COMP_AUTO` (0) / `V90M_COMP_ALWAYS` (1) / `V90M_COMP_NEVER` (2) for our encoder |
| `lapm.use_xid` | originator: negotiate with XID before SABME, 0..1 |
| `lapm.k_tx`, `lapm.k_rx` | window, 1..32 (`k_tx`), 1..127 (`k_rx`) |
| `lapm.n401_tx`, `lapm.n401_rx` | information field, octets, 1..256 |
| `lapm.fcs32` | 0..1 |
| `lapm.v42bis_tx`, `lapm.v42bis_rx` | V.42bis wanted, our send / receive direction, 0..1 |
| `lapm.v42bis_p1`, `lapm.v42bis_p2` | codewords 512..2048, string length 6..250 |
| `lapm.v44_tx`, `lapm.v44_rx` | V.44 wanted (preferred over V.42bis), 0..1 |
| `lapm.v44_p1_tx`, `lapm.v44_p1_rx` | V.44 codewords, 256..2048 |
| `lapm.v44_p2_tx`, `lapm.v44_p2_rx` | V.44 string length, 32..255 |
| `lapm.v44_p3_tx`, `lapm.v44_p3_rx` | V.44 history, octets, 512..8192 (0.8.0; 4096 before): what we offer, 4096 by default. Answering a caller's XID, its offer is taken up to 8192 when this is 4096 or more (owner D-F4), up to this value when it is set lower |
| `lapm.t401_ms`, `lapm.t403_ms`, `lapm.n400` | `t401_ms` >= 1; `t403_ms` >= 0, 0 = off; `n400` >= 1 |
| `mnp.enable` | (appended in 0.7.0, as the whole `mnp` struct) answering: MNP on, 0..1; default 0, MNP off: the endpoint is 0.6's. An originator's endpoint has MNP off |
| `mnp.k` | window offered, LTs, 1..8; default 8 |
| `mnp.n401` | information field offered, octets, 1..256; default 64. 256 needs `mnp.opt` bit 0 (value 1) set, else `V90M_EINVAL`. With bit 0 agreed by both LRs the link runs at 256 both ways whatever `n401` says; `n401` is then only our LR's parameter 4 (V.42 A.6.4.1.8) |
| `mnp.opt` | LR parameter 8 offered (its bitmap), 0..3; default 2 (fixed-field LT and LA, no 256-octet LTs). Bit 0 (value 1) agreed by both: N401 256 both ways |
| `mnp.framing` | the highest framing mode offered or accepted, 2 (start-stop) .. 3 (HDLC); default 3 |
| `mnp.t401_min_ms` | the floor of the T401 computed from the rates (`v90m_ec_set_rates`), 500..60000; default 1500 |
| `mnp.n400` | retransmissions, 1..255; default 12 |

A value outside these ranges, or `mnp.n401` 256 without `mnp.opt` bit 0,
is `V90M_EINVAL` from create, init and reset. `v90m_ec_cfg` grew in 0.7.0
(`mnp`, appended): rebuild against the new header.

### Functions

| | |
|---|---|
| `void v90m_ec_cfg_default(v90m_ec_cfg *cfg, int originator)` | |
| `v90m_ec_t *v90m_ec_create(const v90m_ec_cfg *cfg, int *err)` | NULL on failure, `*err` as for `v90m_create` (`V90M_EINVAL` for a value outside the ranges above) |
| `size_t v90m_ec_mem_size(void)` | |
| `v90m_ec_t *v90m_ec_init(void *mem, size_t len, const v90m_ec_cfg *cfg, int *err)` | `*err` as for `v90m_init` |
| `int v90m_ec_reset(v90m_ec_t *e, const v90m_ec_cfg *cfg)` | `V90M_OK`, or `V90M_EINVAL` for e or cfg NULL or a value outside the ranges, the endpoint left as it was |
| `void v90m_ec_destroy(v90m_ec_t *e)` | NULL is fine |
| `int v90m_ec_set_mnp_call(v90m_ec_t *e, int mode)` | (`V90M_HAS_MNP_CALL`) calling: ask for MNP with a link request of our own. `V90M_MNP_CALL_AFTER` when the detection phase finds no V.42, `V90M_MNP_CALL_DIRECT` at once, `V90M_MNP_CALL_OFF` never (the default). After each create, init or reset and before the first bits. `V90M_OK`; `V90M_EINVAL` for e NULL, a bad mode, an answering endpoint or `mnp.enable` 0; `V90M_ESTATE` once bits have gone or with `detect` 0 |
| `int v90m_ec_set_mnp5(v90m_ec_t *e, int enable)` | (`V90M_HAS_MNP5`) an ordinary MNP link, answering or after `v90m_ec_set_mnp_call`, may take class 5: after each create, init or reset and before the first bits ([mnp5.md](mnp5.md)). `V90M_OK`; `V90M_EINVAL` for e NULL, `enable` not 0..1, `mnp.enable` 0, or 1 with `V90M_COMP_NEVER`; `V90M_ESTATE` once the negotiation has begun |
| `int v90m_ec_tx_bit(v90m_ec_t *e)` | from the modem's getbit |
| `void v90m_ec_rx_bit(v90m_ec_t *e, int bit)` | from the modem's putbit |
| `uint32_t v90m_ec_tx_bits(v90m_ec_t *e, int n)` | (`V90M_HAS_BIT_GROUPS`) from the getbits of `v90m_set_bit_groups`: the same as n calls of `v90m_ec_tx_bit`, 1 to 32, the first bit in bit 0 and zeros above the n. Any other n: 0, and nothing happens. Calls for one bit and for groups may be mixed |
| `void v90m_ec_rx_bits(v90m_ec_t *e, uint32_t bits, int n)` | (`V90M_HAS_BIT_GROUPS`) from its putbits: the same as n calls of `v90m_ec_rx_bit` |
| `void v90m_ec_tick(v90m_ec_t *e, unsigned ms)` | timers |
| `int v90m_ec_tick_modem(v90m_ec_t *e, v90m_t *m, unsigned ms)` | the same, with the endpoint's modem at hand, in the place of `v90m_ec_tick` (a linked endpoint's does it by itself): V.FC's gain trial, and (0.9.7) a retrain when the far end leaves 3 LAPM polls in a row unanswered (docs/error-control.md, "A far end that stops answering"). `V90M_EINVAL` for a NULL or the other role's modem, `V90M_ESTATE` from a callback of `m`'s or for another modem than the linked one |
| `void v90m_ec_line_stopped(v90m_ec_t *e)` | on `V90M_EV_DATA_STOPPED`: the falling edge of `v90m_state.moving` (1 to 0), within the sample it happens (from the event callback, or a `v90m_get_state` after each sample). Notes the frame in flight and begins no new frame until the line is back; every timer but a release's is held meanwhile (T400, the establishment's, a connected link's), so an endpoint whose modem ends while stopped (`V90M_EV_ENDED`) stays in its state: call `v90m_ec_abort` then. Optional, but without it a retrain counts against those timers |
| `void v90m_ec_line_restored(v90m_ec_t *e)` | on `V90M_EV_DATA_MOVING`: the rising edge of `moving` (0 to 1), within the sample it happens. After `v90m_ec_line_stopped`: aborts the frame the stop cut if it is still going, and opens the next frame with two whole flags; in any case LAPM polls when frames are unacknowledged |
| `int v90m_ec_link_hst(v90m_ec_t *e, v90m_t *m)` | (added in 0.7.0) HST (`V90M_MOD_HST`): tie the endpoint to the answering modem m, before m decides whether to offer HST (the end of ANSam): link before the first sample. Linked, the endpoint follows m's decision: it holds T400 until m has connected (or ended) on another path, and is then the unlinked endpoint; on an HST call it takes the caller's bits from the start of the line, so an LR sent during our training is kept. `v90m_ec_reset` keeps the link (resetting at `V90M_EV_CONNECTED` is harmless). The link is two-way, and either side ends it: `v90m_destroy` or `v90m_reset` of m; `v90m_ec_destroy`, a reset with `mnp.enable` 0, or a link to another modem of e; a second endpoint linked to m unlinks the first. So either may be destroyed first, and e may serve a new modem per call: link again after `v90m_create` or `v90m_reset`, before the first sample. Linking starts e's call afresh, as `v90m_ec_reset` with its configuration does, so linking again between calls without a reset is enough. `V90M_OK`; `V90M_EINVAL` for e or m NULL, e with `mnp.enable` 0 or an originator, or m calling; `V90M_ESTATE` once m has decided. For either in memory of the caller's: its destroy (which frees nothing) still ends the link; call it before that memory is reused |
| `int v90m_ec_set_rates(v90m_ec_t *e, int tx_bps, int rx_bps)` | the line's rates (`v90m_state.tx_bps`, `rx_bps`), each > 0: after `v90m_ec_reset` at `V90M_EV_CONNECTED` (a reset forgets them) and at each `V90M_EV_RATES`. MNP computes T401 and T404 from them (2400 bit/s until given); an answerer's detection phase asks for more flags from 14400 received up ([error-control.md](error-control.md)); LAPM's timers are the configured ones. `V90M_OK`, or `V90M_EINVAL` (e NULL, a rate <= 0), nothing changed |
| `size_t v90m_ec_write(v90m_ec_t *e, const uint8_t *data, size_t len)` | |
| `size_t v90m_ec_write_space(const v90m_ec_t *e)` | |
| `size_t v90m_ec_read(v90m_ec_t *e, uint8_t *data, size_t max)` | octets received, up to max. Goes on after `V90M_EC_DISCONNECTED` until everything the far end was told had arrived is read; not after `v90m_ec_release` (only what `read_avail` gave then), nor past a decompression error |
| `size_t v90m_ec_read_avail(const v90m_ec_t *e)` | what one read can give now. After the end there can be more behind it: read until it is 0 (and no break is due, `v90m_ec_get_break`) before a reset, a `v90m_ec_link_hst` or a destroy |
| `int v90m_ec_tx_idle(const v90m_ec_t *e)` | everything written was acknowledged |
| `int v90m_ec_tx_busy(const v90m_ec_t *e)` | a frame is still leaving the transmitter (MNP: an LD owed too, either framing) |
| `void v90m_ec_release(v90m_ec_t *e)` | orderly: DISC, wait for UA. MNP: LD 255, `V90M_EC_DISCONNECTED` at once (wait for `v90m_ec_tx_busy` 0 before stopping the line) |
| `void v90m_ec_abort(v90m_ec_t *e)` | the line is gone: stop without a word, in every state; `v90m_ec_state` is `V90M_EC_DISCONNECTED` (reason `V90M_EC_R_LOCAL`) on return |
| `int v90m_ec_send_break(v90m_ec_t *e, int opt, int len10ms)` | V.42 12.3.1; `V90M_OK` when the break is on its way; `V90M_EINVAL` for an `opt` other than the three `V90M_BRK_*`; `V90M_ESTATE` when error control is not up (`V90M_EC_CONNECTED`) or a break of ours is still pending, or on an HST call with its profile agreed |
| `int v90m_ec_get_break(v90m_ec_t *e, int *opt, int *len10ms)` | 1 with `*opt` and `*len10ms` when a break came (in its place among the octets read), else 0 |
| `int v90m_ec_state(const v90m_ec_t *e)` | `V90M_EC_DETECT` ... |
| `void v90m_ec_get_status(const v90m_ec_t *e, v90m_ec_status *st)` | |
| `int v90m_ec_get_link_status(const v90m_ec_t *e, v90m_link_status *status)` | the link supervisor's state and counts (`v90m_link_status`, below), since this connection was established and still after its end. `V90M_OK`; `V90M_EINVAL` for e or status NULL; `V90M_ESTATE` before a link was established, status all 0 |
| `int v90m_ec_get_hst_info(const v90m_ec_t *e, v90m_hst_info *info)` | (added in 0.8.0) How this call's HST was agreed: `via` `V90M_HST_VIA_NONE` (none yet, or not HST: every value -1, `trigger` `V90M_HST_BY_NONE`), `V90M_HST_VIA_LR` (the caller's LR with 0xC0) or `V90M_HST_VIA_XID` (`V90M_OPT_HST_XID`: the USR "HST" set in the V.42 XID); `their_flags`, `their_rates`, `their_f1`, the caller's 0xC0 flags and rates and 0xF1, and `our_flags`, `our_rates`, `our_f1`, ours (-1 absent; 0xF1 only on the XID path); `trigger`, on the XID path, `V90M_HST_BY_DM` (the caller's DM) or `V90M_HST_BY_CARRIER` (its carrier lost: the DM lost). Flags: bit 0 HST, bit 1 rate changes during the call, bit 2 the back channel at 450 bit/s (clear: 300); rates: bit n is 2400n bit/s. At any time. `V90M_OK`, or `V90M_EINVAL` for e or info NULL |
| `int v90m_ec_get_remote_id(const v90m_ec_t *e, uint8_t *id, size_t max)` | The manufacturer ID the far end gave of itself in its V.42 XID (Table 11c, PI 0xFF), either role: the first in a frame, of the last frame that carried one. Its octets as received, at most `max` of them, in `id`: any values, from the line, so to be escaped before they are shown. Returns its whole length (1 to `V90M_REMOTE_ID_MAX`, 255), 0 for none, `V90M_EINVAL` for e NULL or id NULL with `max` above 0. Most modems send none. Kept after the link's end, until `v90m_ec_reset` |

Break options: `V90M_BRK_NONDESTRUCTIVE_INSEQ` (0x00),
`V90M_BRK_NONDESTRUCTIVE_EXPEDITED` (0x40), `V90M_BRK_DESTRUCTIVE_EXPEDITED`
(0xC0); `len10ms` is the length in 10 ms units.

### Enums

- States: `V90M_EC_DETECT` (0), `V90M_EC_ESTABLISH`, `V90M_EC_CONNECTED`,
  `V90M_EC_ASYNC`, `V90M_EC_RELEASING`, `V90M_EC_DISCONNECTED`.
- Why an endpoint is `V90M_EC_DISCONNECTED` (`v90m_ec_status.reason`):
  `V90M_EC_R_NONE` (0), `V90M_EC_R_LOCAL`, `V90M_EC_R_PEER_DISC`,
  `V90M_EC_R_PEER_DM`, `V90M_EC_R_N400`, `V90M_EC_R_PROTOCOL`,
  `V90M_EC_R_NEGOTIATION`, `V90M_EC_R_NO_EC` (16), `V90M_EC_R_COMPRESSION`,
  `V90M_EC_R_NO_SABME`.
- Compression: `V90M_EC_COMP_NONE` (0), `V90M_EC_COMP_V42BIS`,
  `V90M_EC_COMP_V44`, `V90M_EC_COMP_MNP5`.
- The protocol the answerer's detection chose (`v90m_ec_status.protocol`,
  added in 0.7.0): `V90M_EC_PROTO_NONE` (0, not yet), `V90M_EC_PROTO_LAPM`,
  `V90M_EC_PROTO_MNP`, `V90M_EC_PROTO_ASYNC` (start-stop, no error
  control).
- The link supervisor's state (`v90m_link_status.state`):
  `V90M_LINK_NORMAL` (0), `V90M_LINK_RETRY` (what was sent again is not
  acknowledged), `V90M_LINK_POLL` (the far end polls again and again without
  progress),
  `V90M_LINK_RECOVER` (smaller frames, until the line has been clean).

### `v90m_ec_status`

| field | |
|---|---|
| `state`, `reason` | as above |
| `k_tx`, `k_rx`, `n401_tx`, `n401_rx` | |
| `comp_alg` | `V90M_EC_COMP_*`, agreed |
| `comp_tx`, `comp_rx` | agreed, per direction |
| `enc_on`, `dec_on` | our encoder / decoder in use now |
| `alg_on` | `V90M_EC_COMP_*` of the encoder / decoder in use |
| `comp_n2`, `comp_n7`, `v44_n2_tx` ... `v44_n8_rx` | compression parameters |
| `fcs32` | |
| `tx_queued`, `rx_avail`, `unacked` | |
| `rx_frames`, `rx_frames_bad`, `tx_i`, `tx_i_retx`, `rx_i`, `rx_i_dropped`, `tx_rej`, `rx_rej`, `t401_expiries`, `violations` | counters |
| `comp_in`, `comp_out`, `decomp_in`, `decomp_out` | compression counters |
| `async_overruns`, `async_framing` | start-stop fallback counters |
| `protocol` | (appended in 0.7.0, as every field below) `V90M_EC_PROTO_*` |
| `mnp_framing`, `mnp_opt`, `mnp_streamlined` | MNP: framing mode 2 or 3, parameter 8 agreed, the HST (streamlined) layout |
| `hst`, `hst_rates`, `hst_back300` | the HST profile agreed (an HST call whose caller's 0xC0 has bit 0 and a rate in common): 1; the rate mask (bit n: 2400n bit/s); the 300 bit/s back channel |
| `attn_tx`, `attn_rx` | MNP: the type of the last LN sent, received (on an HST call the channel's attention codes: 0x1R a reversal, 0x2R a retrain, 0x3R a change by marks, R the rate code) |
| `rx_unknown`, `rx_unknown_id` | MNP: valid frames of an unknown type; the first octet of the last of them |
| `peer_ld_reason` | MNP: the reason in the far end's LD, 0 none |
| `peer_busy` | (0.9.0) the far end cannot take our data now: LAPM's RNR (8.4.7), MNP's credit 0. Its `t401_expiries` meanwhile are no sign of a line in trouble |

`v90m_ec_status` grew in 0.7.0 (the fields from `protocol` on,
appended): rebuild against the new header.

### `v90m_link_status`

What the endpoint sees of the link by itself, either role, LAPM and MNP
([error-control.md](error-control.md), "Automatic link supervision").

| field | |
|---|---|
| `state` | `V90M_LINK_*` |
| `blocked` | 1: nothing is judged now (an end busy, the line stopped) |
| `limit`, `normal` | the most payload octets a new frame carries now, and the negotiated size |
| `stalls`, `polls` | times data sent again, and the far end's polls, brought no progress |
| `cuts`, `raises` | times `limit` went down, and up |

### V.32 start-up trace

With `V90M_HAS_V32_START`, call `v90m_get_v32_start(m, &s, sizeof s)`
alongside `v90m_get_diag` before reset. Log changes to `waiting` and
`receiver` with elapsed samples, the turn-around count and the last R and E
words, ending the trace at first data or failure. No payload or login
capture is needed. On V32_ERR_TRAIN the wait distinguishes the caller's
S before or after MT, R2 and E on answer, or R1, R3 and E on originate.
That is a start-up's error, and a retrain's whose far end is there but
never trains: one that fails starts another, three of ours in a row and
60 s in all at most. A far end that has gone in a retrain ends it 12 to
20 s later with V32_ERR_NO_TONE (its tone never came back) and no wait.
A timeout identifies the unmet condition, not which end caused it.
The longer synthetic matrix runs with `v32/build/test_caller --sweep`.

### Selecting legacy profiles

With `V90M_HAS_V32_UNCODED`, offer only `V90M_MOD_V32BIS` with both
ceilings zero or at least 9600, then call `v90m_set_v32_uncoded(m)`
after creation or each reset, before processing samples. Check for
`V90M_OK`. This selects only nonredundant 9600 in either role. An automatic
V.32-family peer can also accept the coding in R1 or R2. Check
`v90m_get_conn(m) == V90M_CONN_V32` and `v90m_v32_start.uncoded`
after E. The group in the basic state stays V.32bis.

The general V.22 and V.32bis masks permit family fallback. A ceiling is
an upper bound. There is no strict bis-only flag. The same applies to
companion offers such as V.34 with x2 or K56flex and V.90 with V.92.
A strict service can check the actual connection and rates before
starting its application. Keep the normal mask for automatic service.

### The sides of V.90

A V.90 or V.92 call needs an analogue modem (it receives PCM and sends V.34,
or PCM with V.92) and a digital modem (it sends PCM). By default the library
is the analogue modem when it calls and the digital modem when it answers.
With `V90M_HAS_V90_SIDES`, `v90m_set_v90_sides(m, sides)` after creation or
each reset, before processing samples, offers `V90M_V90_ANALOG`,
`V90M_V90_DIGITAL` or both, whoever calls. V.8 settles it (V.90 9.1.1): the
far end must be able to be the other one; when both ends can be both, the
calling modem is the analogue one; without a pair the call goes on with V.34
or what else is common. `v90m_negotiation.jm_pcm` tells the answerer's side,
the rates which end sends PCM. `max_down_bps` stays what this end sends and
`max_up_bps` what it receives. V.42's originator and answerer stay with the
call's direction. Only a modem on a digital connection should offer to be the
digital modem.

### A caller that sends a fax

Fax machines with V.34 answer the answer tone with V.8, as modems do, and
their CM has the call function "transmit facsimile". By default such a caller
is told that nothing is common, and the call ends in `V90M_END_NO_COMMON`.
With `V90M_HAS_FAX_ANSWER`, `v90m_set_fax_answer(m, modulations)` after
creation or each reset, before processing samples, has it answered as T.30's
Appendix VII asks of a fax machine without V.34: the JM has the fax call
function and those of `V90M_FAX_V27TER`, `V90M_FAX_V29` and `V90M_FAX_V17`
that the caller has too, and goes on until its CJ. The call then ends in
`V90M_END_FAX`. The line stays up, and the program goes on with T.30:

```c
if (st.end == V90M_END_FAX) {
    cfg.reserved[V90MFAX_CFG_AFTER_V8] = 600 - v90m_fax_since(m);   /* 75 ms */
    f = v90mfax_create(&cfg, &err);     /* from the next sample on */
}
```

`v90m_fax_since` counts the samples that the modem has sent since the last one
of the JM. If the fax's first sample goes out later than the modem's next one
would have, subtract that delay too. The value must stay above 0. A fax
machine without V.8 is not found this way: it sends CNG, 1100 Hz, which the
program has to listen for itself.

### Optional MNP5

See [MNP class 5](mnp5.md) for `v90m_ec_set_mnp5`, the answering
profile, fallback behavior, direction flags and traffic counters.
