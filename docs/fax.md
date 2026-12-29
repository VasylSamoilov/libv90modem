# Fax: libv90mfax

A fax machine in software, both ways. It is a library of its own
(`libv90mfax.a`, `libv90mfax.so`, `v90mfax.h`, `libv90mfax.pc`), built and
installed with libv90modem: a program that only wants the modem gets none of
it, and one that wants both can link both.

A program that wants both and has little room can take them in one archive:
`make combined` builds `$(BUILD)/libv90modem-fax.a`, which has the functions
of both headers and what the two libraries share only once. Linked with
`-Wl,--gc-sections`, the page codings that the program does not call are left
out. Super G3 is not in it: `V90MFAX_V34` is then `V90MFAX_EINVAL`. With
`FAX_V34=1` it is, and the archive is `libv90modem-fax-v34.a`. `make
check-combined`, with either, runs the fax library's tests on it.

What it does:

| | |
|---|---|
| Procedure | T.30, Group 3: the caller sends, the called machine receives |
| Rates | V.27ter 2400 and 4800, V.29 7200 and 9600, V.17 7200 to 14400 bit/s, falling back when the training fails or a page is refused |
| Pages | MH, MR (T.4) and MMR (T.6); A4, B4 and A3 width; standard, fine and superfine, 300 and 400 dots an inch |
| Error correction | T.30 Annex A (ECM), 256- and 64-octet frames; MMR, JBIG, grey, colour and Super G3 need it |
| On request: Super G3 | T.30 Annex F over V.8 and V.34 half duplex, 2400 to 33600 bit/s; a far end without it gets the rates above |
| On request: JBIG | T.85, stripes of 128 rows or any height |
| On request: grey and colour | JPEG (T.4 Annex E): L* or L*a*b*, 8 or 12 bits, 100 to 400 dots an inch |
| On request, never read by another maker's machine | T.43 (T.4 Annex G): grey and colour without loss; T.44 mode 1 (Annex H): colour in layers |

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
PBM, PGM and PPM files, on standard input and output.

Pages cross the API as coded octets. `v90mfax_enc_*` makes them from rows of
pixels, `v90mfax_dec_*` turns them back. The far end may not take a page as
it is: `next_page` is then called with `want`, the form it can take. Another
coding is only a matter of encoding the rows again; another width or
resolution means scaling the picture, and a program that does not returns 0.
When grey has to become black and white, take a screen of clustered dots as
`fax_pipe` does: MMR makes three times as many octets of finely scattered ones.

### Showing a page while it comes

Without error correction `write` gets the page in pieces of 64 octets. With
it, only whole blocks of up to 64 KB, which take 36 s at 14400 bit/s.
`v90mfax_get_block` shows the block that is being collected: the page's
parameters and its octets up to the first frame that is missing. They are
provisional, so a program draws them after what `write` gave and forgets
them when the next `write` comes. After a damaged frame the picture stands
still until that frame has been sent again. `v90mfax_get_status` says in
`reserved` where the call is (`V90MFAX_ST_PHASE`) and how many frames came
right and wrong.

### A log of the call

`v90mfax_on_event`, called between `v90mfax_init` and the first
`v90mfax_run`, names a function that is told what goes on: every frame each
way with its information field, the training checks and how long each was
without an error, the page signals with their level and SNR, commands that
came again, frames with errors, and waits that ended without a command. The
time of each is in ms since the call began. `v90mfax_read_caps` reads a DIS
(what the called side can do) or a DCS (what the caller chose).

- What a caller can do is not known: it only sends the DCS. A DTC (0x81),
  from a caller that wants to poll, is the exception.
- An information field is whatever the far end sent. Numbers (TSI 0xC2, SUB
  0xC3, SID 0xC5) are read backwards, the last digit first; a maker's own
  frame (NSS 0xC4) begins with T.35's country code, its bits reversed.
- SUB and SID come only from a caller that sends them unasked: our DIS does
  not say that we take them (bits 49 and 50).
- The caller's CNG is not listened for and not told.

`v90mfax_get_status` has the rows of a page without error correction while it
comes (`V90MFAX_ST_ROWS`, `V90MFAX_ST_BAD_ROWS`), and also in `page_end` the
most bad ones in a row (`V90MFAX_ST_BAD_RUN`).

`v90mfax_cfg.reserved[V90MFAX_CFG_MAX_RATE]` limits the rates offered, for a
line that is better off without the fast ones, or a test.

### One number for modems and faxes

A program that answers with the modem library finds a fax machine by its V.8
or by its CNG. With V.8 the modem library completes the exchange
(`v90m_set_fax_answer`, [api.md](api.md#a-caller-that-sends-a-fax)) and ends
the call in `V90M_END_FAX`. The fax engine then begins with DIS, without a
second answer tone: `v90mfax_cfg.reserved[V90MFAX_CFG_AFTER_V8]` is how many
samples of silence come before it. T.30 wants 75 ms, 600 samples, between the
JM's end and DIS; `v90m_fax_since` says how many have gone. After CNG begin
with CED as in any call: leave the value 0.

### The program answers for itself

A program that hands the pages on, such as a modem with fax commands, may
need the far end to wait, or want to judge the pages itself. With
`reserved[V90MFAX_CFG_HOLD]` 1, called and without `ecm`, the confirmation of
the first good training and the answer to each page go out only after
`v90mfax_answer(f, verdict)`. `V90MFAX_OWN` is the engine's own answer; for a
page also `V90MFAX_MCF`, `V90MFAX_RTN` and `V90MFAX_RTP`. Until then the far
end repeats its command, as a rule three times at intervals of about 3 s, and
hangs up if nothing comes: answer within 9 s. Bad trainings and later ones
are answered at once. `v90mfax_status.pages` counts a page once its answer
has been given.

A sender waits the same way with `V90MFAX_CFG_HOLD` and `calling`. After the
far end's DIS, and after its answer to each page, nothing goes out until
`v90mfax_answer(f, V90MFAX_OWN)`; `next_page` is asked then, so the program can
choose the page by the DIS (`v90mfax_on_event`, `v90mfax_read_caps`) and by what
became of the last one (the frames MCF, RTP, RTN). A page that was refused is
not repeated by the engine: `next_page` gives it again, or another. The engine
goes one rate down after each refusal, and `reserved[V90MFAX_PAGE_MAX_RATE]` of
a page can ask for less. MR is sent as MR, without the engine's preference for
MH. `peek_page` says at the page's end what follows; a page whose coding is -1
stands for another document (EOM). The far end waits about 6 s between pages,
and after a DIS it repeats it for some 35 s. The engine sets the program no
limit of its own: `v90mfax_stop` ends a call that the program has given up.

## Set your own limits

**The far end decides how much it sends.** With error correction or Super G3
every block that arrives counts as progress, so a page without end, or a
document without end, goes on until the library's own limit of 12 hours a
call. (Without a page or block confirmed for 30 minutes it ends by itself.) A server must bound what it takes itself, and call `v90mfax_stop` (from
a callback, too) when it is too much:

- octets a page, counted in `write`;
- pages a call, counted in `page_begin`;
- the call's time, counted in samples;
- rows a page, when it decodes: in MMR one bit can be a row, in JBIG a few
  octets can be any number of them. `v90mfax_pic_dec_create` takes the limit;
  for MH, MR and MMR count them in the row callback.

After the stop ignore what `write` still brings; `page_end` comes with `good`
0 for the page under way. `fax_pipe` does all of it (`enough()`, option `-l`).

**A few octets of a picture can be seconds of work,** and all of it is done
inside `v90mfax_pic_dec_write`. Measured on one x86 server core, pages made to
cost the most, 4864 wide and 6600 rows:

| | octets | CPU |
|---|---|---|
| JBIG | 22 | 0.2 s |
| T.43, 24 planes | 2550 | 7 s |
| T.44, a JBIG mask and two T.43 layers | 13541 | 13 s |
| JPEG, grey, nothing on it | 125540 | 0.2 s |

So a server that takes T.43 or T.44 keeps the octets, decodes them after
`page_end` or in another thread, and gives `v90mfax_pic_dec_create` no more
rows than its pages have. MH, MR and MMR are done in no time.

The same holds for sending: `read` must come to its end.

## Super G3

It is off until the program asks for it: add `V90MFAX_V34` to `rates`, with
`ecm` (without it: `V90MFAX_EINVAL`). The call then begins with V.8: the called
side answers with ANSam, and when both have V.34 fax everything up to the end
goes over it. When the far end has no V.8, or has it without V.34 fax, the
call goes on as without the option. A far end that is found to have V.8 only
by its DIS (bit 6) is called again with CI, once.

There is no training check (TCF) over V.34: the rate is what the two pumps
agreed on. When frames arrive damaged the receiver asks for a lower one at
the next turn: by 2400 bit/s, by 4800 when over half were bad, and by a third
when next to none was good, or down to what the line's error is right for; the
sender does after the second request for the same block, by 2400, or by 4800
above 14400. It never goes up again
during a call. `bitrate` in the status is the page channel's.

## JBIG, grey and colour

These pages cross the API as the octets of a file, and the page says what
they are:

```c
p->coding = V90MFAX_JPEG;
p->xres = p->yres = 7874;                       /* 200 dots an inch */
p->reserved[V90MFAX_PAGE_KIND] = V90MFAX_K_COLOUR;
```

To receive them, ask for them; a program that does not is never sent any:

```c
c.codings |= 1u << V90MFAX_JBIG;
c.codings |= 1u << V90MFAX_JPEG | V90MFAX_TAKES(V90MFAX_K_COLOUR | V90MFAX_K_FULL);
```

Without `V90MFAX_K_COLOUR` only grey is offered. What the far end did not say
it takes is not sent to it: `next_page` is called with `want`, first as a
lesser page of the same coding, or as JPEG for T.43 and T.44 (grey for colour, 8 bits for 12, one a* and b* for four pixels,
a lower resolution), and if the program returns 0, in the best black and
white coding that both have among `codings`, down to MH. If it returns 0 to
all, the call ends in `V90MFAX_INCOMPATIBLE`.

A fax JPEG is not a camera's: its samples are CIELAB (T.42) and it has a
`G3FAX` marker. The session does not look into the octets, sending or
receiving. A page may have zeros after its end (T.4 E.6.1).

### Which coding for colour

**No other maker's machine has ever read a T.43 or T.44 page from us, nor
have we read one of theirs.** That they are right is said by the texts and by
our own two ends only, and where the texts leave room a reading was chosen
(`fax/t43.h` and `fax/t44.h` list them). JPEG has at least met BinModem. So
take JPEG where a page has to arrive, and the other two between machines that
you know:

| | for | A4 width, 300 rows of the test's picture |
|---|---|---|
| `V90MFAX_JPEG` | photographs, and anything that must arrive | 56 kB |
| `V90MFAX_T43` | no loss from the coding; with `V90MFAX_K_ONEBIT` drawings in eight colours | 106 kB; 3 kB |
| `V90MFAX_T44` | letters on or beside pictures; always colour | 34 kB |

A far end that takes T.43 or T.44 takes JPEG as well (T.30 Table 2, notes 25
and 50), so to receive them ask for JPEG too, and for T.44 with
`V90MFAX_K_COLOUR`; otherwise `v90mfax_create` gives `V90MFAX_EINVAL`:

```c
c.codings |= 1u << V90MFAX_JPEG | 1u << V90MFAX_T43 | 1u << V90MFAX_T44
           | V90MFAX_TAKES(V90MFAX_K_COLOUR | V90MFAX_K_FULL);
```

A T.44 page names in its kind what it is made of (`V90MFAX_K_MMR`: its masks
are MMR, `V90MFAX_K_T43`: its layers are T.43); without any it is MH and JPEG.
What the far end lacks is taken out of `want`. The coder takes plain rows of
R G B and makes the layers itself: what is nearly black is the mask, in the
page's full resolution, the rest the background, which `V90MFAX_K_LOW100` and
`V90MFAX_K_LOW200` make coarser. Dark parts of a photograph (red, green and
blue all under 48 of 255) become one shade in every 256 rows: a page that is
only a photograph is better as JPEG.

`V90MFAX_K_PLANES` and `V90MFAX_K_LONG` make the decoder hold a whole page of
`max_rows`, 12 MB and more: leave them out of `V90MFAX_TAKES` without a need.

### Their coders

`v90mfax_pic_enc_*` makes such a page of rows of pixels, `v90mfax_pic_dec_*`
turns it back: sRGB (3 octets a pixel) or grey (1), packed bits as for MH for
JBIG. Both take the `v90mfax_page` that crosses the API anyway:
the encoder `next_page`'s own or `want`, the decoder `page_begin`'s.

```c
v90mfax_pic_enc_t *e = v90mfax_pic_enc_create(want, rows, 75, put, &me);
for (y = 0; y < rows; y++) v90mfax_pic_enc_row(e, row(y));
v90mfax_pic_enc_end(e);                         /* put() has had all of it */

v90mfax_pic_dec_t *d = v90mfax_pic_dec_create(p, MAX_ROWS, got_row, &me);
v90mfax_pic_dec_write(d, buf, n);               /* 1: whole, V90MFAX_EDATA: broken */
if (v90mfax_pic_dec_end(d, &rows) != V90MFAX_OK) not_whole();
```

The decoder may be given anything: a page of another width than the far end
announced, colour for grey, or more rows than allowed is `V90MFAX_EDATA`.
That says nothing about the call: `page_end` was still `good`, since the
octets are the ones that were sent. Keep them beside the picture.

Colours outside T.42's gamut range keep their lightness and hue and become
paler: a pure sRGB blue (0, 0, 255) arrives as 70, 40, 191. The encoder does
not make other ranges or illuminants; the decoder takes them.

`fax_pipe send` takes PPM and PGM files, and with `-b` sends PBM ones as
JBIG. What the far end cannot take it makes anew from the file, as grey, at
another size, or as black dots. `fax_pipe -b -j receive DIR` keeps the coded
page and the picture made of it. With `-m` it takes T.43 and T.44 too, or
sends pictures as T.43; with `-k` it sends colour as T.44.

## With error correction and without

With it (`ecm`, the default) what arrives is octet for octet what was sent.
Without it T.4 has no checksum: a damaged row is noticed only when it does
not decode, and MR carries an error on into the next rows. Such a page is
judged as T.30 leaves it to the receiver: refused (RTN) when over 5 % of its
rows are bad, when bad rows follow each other for more than 2.5 mm, or when
it came in pieces; taken with a request for new training (RTP) over 1 %.
A sender tries a page three times, each time at a lower rate.

A page ends with T.4's mark for it (RTC, six EOLs) or, as in T.30's Figure
5-2b, with its signal: some modems stop before the mark is out. Such a page is
judged by its rows like any other, and the event `V90MFAX_EV_NO_RTC` comes
just before its `page_end`. When the command after it is not there 5 s after
the signal, the sender may have been in the page still, and it is refused.
Else nothing tells whether rows are missing at its end: show the page as
possibly incomplete.

Programs that show a TIFF file may refuse a whole page for one damaged row.
To store a page without any, code it again from the rows the decoder hands
on: `v90mfax_enc_row` in the `v90mfax_row_fn`, `v90mfax_enc_end` after the
last. Keep the count of bad rows with it: such a page looks whole and is not.
`v90mfax_enc_init` and `v90mfax_dec_init` do it without an allocation.

So without error correction we ask the program for MH even where the far end
takes MR (`next_page` with `want`): of 400 single wrong bits 2 went unseen in
MH, 70 in MR. It costs time, about a third more for a page of text. Leave MH
out of what `next_page` can give (return 0) and MR is sent.

A page for which `page_end` says `good` 1 is confirmed to the far end as soon as
`page_end` returns: store it there. If that fails, call `v90mfax_stop` in
`page_end`: the far end then gets no confirmation, and knows that the page did not
arrive. A stop at any later time lets a confirmation that is under way go out first.

## A page that was not good

The far end decides what comes after it, and `page_begin` says it for the
next page, in `reserved[V90MFAX_PAGE_AGAIN]`:

- `V90MFAX_NEXT_PAGE`: the next one. If the last was not good, the far end has
  given it up; what you have of it is all there will be.
- `V90MFAX_SAME_PAGE`: the last one once more, from its beginning. It takes
  the other's place.
- `V90MFAX_MAYBE_SAME`: one or the other. Without error correction we refuse a
  page (RTN), and T.30 leaves it to the sender to repeat it or to go on; there
  is no page number to tell. Only after the document's last page is it sure to
  be the same. Keep both.

A call in which a page was given up, or may have been, ends in
`V90MFAX_PAGE_LOST`, not in `V90MFAX_DONE`, though the far end said goodbye in
order. So `V90MFAX_DONE` alone means that the document is whole, also for a
program that does not look at `reserved`. After an RTN the receiver gets
`V90MFAX_PAGE_LOST` even when the page did come again: look at the pages. When
the last page itself is not taken the end is `V90MFAX_PAGE_REJECTED`.

Sending, we never go on after a page that the far end does not take: the call
ends in `V90MFAX_PAGE_REJECTED`, and `v90mfax_status.pages` is how many it
confirmed.

`fax_pipe` numbers its files so: a given-up page keeps its own, and the
`RESULT` line says `page lost`, with exit code 1.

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
  (SUB, SEP, PWD), T.38, V.33 and Group 1 and 2. In colour: 600 dots an
  inch and more, sYCC, and T.44's modes 2 to 4.
- T.43 and T.44 have met our own machine only, on simulated lines.
- Super G3, JBIG and JPEG, grey and colour, have met BinModem 6.7.0's and
  our own machine, on simulated lines only, never on a real one. Over V.34
  with BinModem 10 of 10 calls of three pages at 9600 to 33600 bit/s, both
  directions, and 16 of 16 with noise on the line went through; so did
  colour, grey, JBIG, documents of several kinds, and the fallback. The
  V.34 rate changes in the middle of a call with it too: with 35 s of noise in
  a call of three pages 10 of 12 went through. In the other two BinModem hung
  up while it waited for a page, which we report as `V90MFAX_FAR_DISCONNECT`.
- The receiver never asks the sender to wait (RNR): `write` must keep up.
- One machine calling another that calls as well ends in `V90MFAX_NO_ANSWER`
  (the one that gives up last: `V90MFAX_FAR_DISCONNECT`), two that were both called in `V90MFAX_NOT_FAX`: neither has a sign of its own.
- V.29 has no talker echo protection of its own in the standard; with `tep`
  we send V.17's ahead of it.
