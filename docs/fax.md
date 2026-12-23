# Fax: libv90mfax

A fax machine in software, both ways. It is a library of its own
(`libv90mfax.a`, `libv90mfax.so`, `v90mfax.h`, `libv90mfax.pc`), built and
installed with libv90modem: a program that only wants the modem gets none of
it, and one that wants both can link both.

What it does:

| | |
|---|---|
| Procedure | T.30, Group 3: the caller sends, the called machine receives |
| Rates | V.27ter 2400 and 4800, V.29 7200 and 9600, V.17 7200 to 14400 bit/s, falling back when the training fails or a page is refused |
| Pages | MH, MR (T.4) and MMR (T.6); A4, B4 and A3 width; standard, fine and superfine, 300 and 400 dots an inch |
| Error correction | T.30 Annex A (ECM), 256- and 64-octet frames; MMR needs it |

## A call

The program places or answers the call. From the moment it is answered it
gives `v90mfax_run` every sample it hears and sends what it gets back, 8000 a
second, 16-bit linear; over VoIP the coding must be G.711 with echo
cancellation and silence suppression off, as for a modem. When
`v90mfax_ended` is no longer `V90MFAX_RUNNING`, it hangs up.

```c
v90mfax_cfg c;
v90mfax_cfg_default(&c);        /* everything offered, receiving */
c.user = &me;
c.page_begin = page_begin;      /* a page and its parameters */
c.write = write_page;           /* its coded octets */
c.page_end = page_end;          /* good: we confirmed it */
strcpy(c.id, "+1 555 0100");
v90mfax_t *f = v90mfax_create(&c, NULL);
while (v90mfax_ended(f) == V90MFAX_RUNNING) {
    read_line(x, 160);
    v90mfax_run(f, x, x, 160);
    write_line(x, 160);
}
hang_up();
v90mfax_destroy(f);
```

To send, set `calling` and give `next_page`, `peek_page`, `read` and
`rewind`. [`examples/fax_pipe.c`](../examples/fax_pipe.c) does both, with
PBM files, on standard input and output.

Pages cross the API as coded octets. `v90mfax_enc_*` makes them from rows of
pixels, `v90mfax_dec_*` turns them back. The far end may not take a page as
it is: `next_page` is then called with `want`, the form it can take. Another
coding is only a matter of encoding the rows again; another width or
resolution means scaling the picture, and a program that does not returns 0.

## With error correction and without

With it (`ecm`, the default) what arrives is octet for octet what was sent.
Without it T.4 has no checksum: a damaged row is noticed only when it does
not decode, and MR carries an error on into the next rows. Such a page is
judged as T.30 leaves it to the receiver: refused (RTN) when over 5 % of its
rows are bad, when bad rows follow each other for more than 2.5 mm, or when
its end never came; taken with a request for new training (RTP) over 1 %.
A sender tries a page three times, each time at a lower rate.

So without error correction we ask the program for MH even where the far end
takes MR (`next_page` with `want`): of 400 single wrong bits 2 went unseen in
MH, 70 in MR. It costs time, about a third more for a page of text. Leave MH
out of what `next_page` can give (return 0) and MR is sent.

A page for which `page_end` said `good` 0 may come again as a new one. A
page for which it said 1 has been confirmed to the far end: store it before
the call goes on.

## Limits

- Tried on a real line with one modem, a U.S. Robotics 56K with its own
  T.30 (Class 2.0): V.17 at 14400, V.29 at 9600 and V.27ter at 4800 and
  2400 bit/s, both directions, MH, without error correction, which it does
  not have. Error correction has met only our own machine and BinModem
  6.7.0's, on simulated lines (V.17 and V.29, both directions). So have MR
  (received from BinModem) and MMR (both directions). No fax machine proper
  has been tried yet.
- V.27ter does not work with BinModem 6.7.0. The scrambler's guard against
  repeating patterns (V.27ter, 9 and Figure I-2) is in ours and in the U.S.
  Robotics modem's, and BinModem's signal reads as if it had none; with ours
  taken out all three calls tried with it went through.
- Not there: polling (the called machine sends), subaddresses and passwords
  (SUB, SEP, PWD), colour and grey, JBIG, Super G3 (V.34 half duplex),
  T.38, V.33 and Group 1 and 2.
- The receiver never asks the sender to wait (RNR): `write` must keep up.
- One machine calling another that calls as well ends in
  `V90MFAX_INCOMPATIBLE` or `V90MFAX_NO_REPLY`.
- V.29 has no talker echo protection of its own in the standard; with `tep`
  we send V.17's ahead of it.
