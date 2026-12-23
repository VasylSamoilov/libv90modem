/* fp34's state. Nothing here is for the session. */
#ifndef V90M_FAX_FP34_PRIV_H
#define V90M_FAX_FP34_PRIV_H
#include "fp34.h"

struct fp34 {
    fp34_cfg cfg;
    fp34_cb  cb;
    void    *user;
    int      calling, source;
};
#endif
