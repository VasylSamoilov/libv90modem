# MNP class 5

## Selection and reporting

The EC endpoint can use class 5 on an ordinary MNP link, answering, or
calling after `v90m_ec_set_mnp_call`.
The default is off. Detect the feature with `V90M_HAS_MNP5`. Set
`cfg.mnp.enable = 1` in the EC configuration and leave
`comp_policy` at AUTO or ALWAYS. Call `v90m_ec_set_mnp5(ec, 1)` after
each create, init or reset and before sending or receiving link bits,
before or after `v90m_ec_link_hst`, which keeps it.
Check its return. A calling endpoint that does not ask for MNP, MNP
disabled, or enabling with
NEVER gives `V90M_EINVAL`. A call already transmitting or committed to
MNP gives `V90M_ESTATE`. A zero argument disables the offer during setup.

Only a well-formed single LR parameter 9 with bit 0 set can select this
codec. The answering end's LR carries only that bit. A missing parameter,
other bits alone or an ambiguous duplicate leaves ordinary MNP
uncompressed. Both directions start on link confirmation. Compression is
continuous across LT boundaries. The existing LAPM, HST LR and HST XID
profiles keep their own agreements.

Read `v90m_ec_get_status` once the EC link is connected. Gate the
class 5 display on `protocol == V90M_EC_PROTO_MNP` and
`comp_alg == V90M_EC_COMP_MNP5`. An MNP connection or an AT compression
preference alone cannot establish which algorithm was negotiated.

| Status | Meaning |
| --- | --- |
| `comp_tx`, `comp_rx` | Negotiated directions, both for MNP5 |
| `alg_on`, `enc_on`, `dec_on` | Codec and directions in use on this connection |
| `comp_in`, `comp_out` | Local input bytes and compressed LT payload bytes produced |
| `decomp_in`, `decomp_out` | LT payload bytes consumed and recovered bytes produced |
| `comp_n2`, `comp_n7`, `v44_*` | Zero on MNP5 |

Counters exclude framing, acknowledgments and retransmissions. They
survive a destructive break, which resets both codec histories here.
A new call clears the counters. Check the connection state separately.
Class 5 can expand random or already compressed data.

## Wire format and evidence

The [Microcom patent](https://patents.google.com/patent/US5027376A/en)
describes the two coding stages. The [MNP5 wire notes](https://d-modem.github.io/D-Modem/proprietary/mnp/mnp5/)
document the observed LR parameter, code widths, bit order and flush
convention. The public material alone left details of ranking and ties
to verify. We checked a local independent D-Modem peer built at
`eca65efb` as a black box using synthetic octets. Only input and wire
output are needed to reproduce these tests.

The alphabet starts in byte order with zero frequencies. Encode each
literal by its current rank and then move it ahead of lower frequencies,
preserving tie order. Halve all frequencies at 255. After three equal
literals, encode the number of additional copies directly, up to 250.
Codes run most significant bit first. Rank 255 and flush share a ten-bit
prefix, followed by zero and one respectively. Fill the final octet with
ones. A flush preserves frequency history. A flush in place of a zero
repeat count is accepted for older equipment.

`v42/test/test_mnp5.c` contains short wire examples and fingerprints of
three 32,000-byte streams from that peer. Each starts with fresh state,
uses the high octet of the test's LCG with masks 1, 7 and 255, and ends
with one flush. The fingerprint is FNV-1a over every compressed octet.
The test fragments input and output at every byte. A separate bit-level
MNP peer in `test/api/test_mnp_call.c` transports the reference streams
with both framings, dropped frames, stalled reads and destructive breaks.
A malformed count or pad terminates with `V90M_EC_R_COMPRESSION`.

Each direction holds one 256-entry ranking, bounded bit storage and a
repeat counter inside the existing compression workspace. The receiver
can pause inside a run. Retransmissions reuse stored LT payloads, so a
lost frame cannot advance the dictionary twice. The tests establish
software interoperability. Hardware qualification is still outstanding.
