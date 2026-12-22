/* T.30: the fax session, both roles, over an abstract pump, so that it can
 * be tested without audio. Time comes from t30_tick, 8000 a second. */
#ifndef V90M_FAX_T30_H
#define V90M_FAX_T30_H
#include <stddef.h>
#include <stdint.h>
#include "fpump.h"
#include "t4.h"

/* what the session asks of the line. One thing is sent or heard at a time */
typedef enum { T30_LINE_SILENT, T30_LINE_CNG, T30_LINE_CED, T30_LINE_SEND, T30_LINE_LISTEN } t30_line;
typedef struct {
    void *user;
    /* SEND: mode, short_train; bits are taken from t30_getbit until it says
     * -1, then the owner calls t30_sent. LISTEN: mode is the page's (FP_NONE:
     * none); V.21 is always listened for with it, whichever comes first wins */
    void (*line)(void *user, t30_line what, fp_mode mode, int short_train);
} t30_pump;

/* a page's parameters */
typedef struct {
    int width;                  /* pixels: 1728, 2048, 2432 at 204 dots an inch, and their multiples */
    int xres, yres;             /* pixels a metre: 8031 by 3850, 7700, 15400; 16063 by 15400; 11811 by 11811 */
    t4_coding coding;
    int length_mm;              /* 297 (A4), 364 (B4), 0 unlimited */
} t30_page;

typedef enum {                  /* how it ended */
    T30_OK = 0, T30_RUNNING, T30_NO_ANSWER, T30_NOT_FAX, T30_INCOMPATIBLE, T30_TRAIN_FAILED,
    T30_NO_REPLY, T30_PAGE_REJECTED, T30_FAR_DISCONNECT, T30_LOST, T30_OUR_STOP, T30_PROTOCOL
} t30_end;

typedef struct {
    int      calling, sending;          /* who we are; polling is stage 4 */
    unsigned modes;                     /* 1u << fp_mode */
    unsigned codings;                   /* 1u << t4_coding */
    int      ecm;
    int      max_width;                 /* pixels at 204 dots an inch */
    unsigned resolutions;               /* T30_RES_* */
    int      min_scan_ms;               /* receiving without ECM: 0, 5, 10, 20, 40 */
    char     id[21];                    /* TSI / CSI: digits, +, space; "" none */
    uint8_t  nsf[32]; int nsf_len;      /* 0: none is sent */
    void    *user;
    /* sending. next_page: 1 and *p, or 0: no more. The coding is what the
     * session agreed on: *p comes with the document's, the callback may be
     * asked again with another (want). read: coded octets, 0 at the end */
    int  (*next_page)(void *user, t30_page *p, const t30_page *want);
    int  (*read)(void *user, uint8_t *buf, int max);
    /* the page asked for again from its beginning */
    void (*rewind)(void *user);
    /* receiving: the page begins, its coded octets in order, its end (good:
     * confirmed to the far end; bad_rows without ECM) */
    void (*page_begin)(void *user, const t30_page *p);
    void (*write)(void *user, const uint8_t *buf, int n);
    void (*page_end)(void *user, int good, long rows, long bad_rows);
    void (*ended)(void *user, t30_end why);
} t30_cfg;
#define T30_RES_STD   0x01u     /* 204 x 98: always */
#define T30_RES_FINE  0x02u     /* 204 x 196 */
#define T30_RES_SFINE 0x04u     /* 204 x 391 */
#define T30_RES_300   0x08u     /* 300 x 300 */
#define T30_RES_400   0x10u     /* 408 x 391 */

typedef struct t30 t30_t;
int  t30_init(t30_t *s, const t30_cfg *cfg, const t30_pump *pump);
void t30_tick(t30_t *s);
int  t30_getbit(void *s);                    /* fp_getbit_fn */
void t30_sent(t30_t *s);                     /* the pump is done */
void t30_putbit_v21(void *s, int bit);       /* fp_putbit_fn */
void t30_putbit_page(void *s, int bit);
void t30_rx_state(t30_t *s, fp_mode mode, fp_rxstate st);
void t30_stop(t30_t *s);                     /* our side ends the call: DCN */
t30_end t30_ended(const t30_t *s);
/* for a status: the rate in use, ECM, the far end's id, pages confirmed */
int  t30_bitrate(const t30_t *s);
int  t30_ecm(const t30_t *s);
const char *t30_far_id(const t30_t *s);
int  t30_pages(const t30_t *s);

#include "t30_priv.h"
#endif
