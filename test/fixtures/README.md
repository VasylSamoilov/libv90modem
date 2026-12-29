# test/fixtures: recordings of real calls

`fixtures.txt` lists the recordings in the tree, what `v90m-replay` must
make of each, and the golden trace in `golden/` that `make test-fixtures`
compares byte for byte (`check.sh`).

## Credit and leave

`ht802-move.raw.xz` (154 KB) is one of two recordings made by Will
Sowerbutts (willsowerbutts) from calls through a Grandstream HT802V2,
answered by his audiosocket-modem behind Asterisk's AudioSocket, in his
commit a7c751e on branch `voip-fixes` of
github.com/willsowerbutts/libv90modem. He gave written leave on issue #23
(2026-12-03, v9x-labs/libv90modem) to distribute both under this
repository's licence. It carries about 4 s of data mode: the U.S. Robotics
Sportster's V.42 start-up and one typed command.

## Our own bench calls

`v92-up-slip1.raw.xz` and `v92-up-hole160.raw.xz` (327 KB each, #150) are
bench calls of 2026-12-16 between our own test hosts: D-Modem's dmodemd,
run unmodified as a caller, dialling a v90d port through a relay that took
samples out of the upstream once. No member's call and no user data (PPP
and the harness's echo test): only what our answerer heard is kept, the
sent half blanked. `replay-v92-upstall.sh` says what the replay must make
of each.

`cxqc.raw.xz` (82 KB) is a bench call of 2026-12-25 by Vasyl Samoilov, a
Conexant CX93001 on an HT802 running v90d: 7 s of a start-up that did not
connect, so no user data. `fixtures.txt` says what it shows.

`cx93001-b1u.raw.xz`, `cx93001-v92.raw.xz`, `cx93001-z64.raw.xz` and
`cx93001-alt.raw.xz` (245 KB each) are bench calls of
2026-12-26 from a Conexant CX93001 (USB) to v90d on a Grandstream HT802, with
16-bit linear receive. The first ends inside B1u, the others within 20 ms of the
modem connecting: no login and no user data.

`courier-x2.raw.xz` is a bench call of 2026-12-28 by Vasyl Samoilov, a
U.S. Robotics Courier V.Everything with third-party firmware on an HT802
running v90d: 5.5 s of a start-up that did not connect, so no user data.

## Recordings kept out of the tree: `make replay-extra`

`courier-delay.raw.xz` (1.8 MB, the same leave) is the second recording:
123 s of a call whose data is our own soak-test filler (a call-ID line and
random bytes). It is too large for the tree and is not committed.

`make replay-extra` replays every recording listed in `extra.txt` that is
present, against the same expected modulation line, and the golden trace
`golden/courier-delay.txt`; a missing one is skipped and the target passes.
It looks in `test/fixtures/extra/` (ignored by git), or in the directory
`V90M_FIXTURE_DIR` names:

    mkdir -p test/fixtures/extra
    git -C <clone of github.com/willsowerbutts/libv90modem> show \
        a7c751e:test/fixtures/courier-delay.raw.xz > test/fixtures/extra/courier-delay.raw.xz
    make replay-extra

Today that commit is the only source (sha256
bd43040f96e051b70362c658551b0cf2fe51e78da5693036ec35cdd445c8b999). A
release asset `courier-delay.raw.xz` (next to the libv90modem tarball)
is the intended future source and would replace that step; no release has
it yet.
