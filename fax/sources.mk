# libv90mfax's sources, from the top directory: its own, and what it shares
# with the modem (V.32bis's code, points and Viterbi decoder for V.17, V.21,
# the sine table, HDLC's FCS)
FAX_SRC := $(addprefix fax/,v90mfax.c t30.c t30_frame.c t4.c t4_tabs.c jpeg_enc.c jpeg_dec.c jpeg_col.c jpeg_tabs.c jbig.c t45.c t43.c t44.c fpump.c fp_code.c fp_tx.c fp_rx.c fp_rx21.c fp_tabs.c) \
           $(addprefix v32/,v32_code.c v32_viterbi.c v32_tabs.c v32_tabs_terbo.c v32_slice_tabs.c) \
           modem/hst_tabs.c modem/sintab.c modem/v21.c v42/v42_hdlc.c
