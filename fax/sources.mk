# libv90mfax's sources, from the top directory: its own, and what it shares
# with the modem (V.32bis's code, points and Viterbi decoder for V.17, V.21,
# the sine table, HDLC's FCS; and for the V.34 fax pump V.8, V.34's code and
# phase 2's receivers)
FAX_SRC := $(addprefix fax/,v90mfax.c v90mfax_pic.c t30.c t30_frame.c t4.c t4_tabs.c jpeg_enc.c jpeg_dec.c jpeg_col.c jpeg_tabs.c jbig.c t43.c t44.c t44_page.c \
             fpump.c fp_code.c fp_tx.c fp_rx.c fp_rx21.c fp_tabs.c fp34.c fp34_p2.c fp34_cc.c fp34_pc.c) \
           $(addprefix v32/,v32_code.c v32_viterbi.c v32_tabs.c v32_tabs_terbo.c v32_slice_tabs.c) \
           modem/hst_tabs.c modem/sintab.c modem/v21.c v42/v42_hdlc.c \
           $(addprefix v34/,v34_core.c v34_constel.c v34_nl.c v34_params.c v34_rx.c v34_shell.c v34_train.c v34_tx.c) \
           $(addprefix modem/,v34mod.c v34up.c v34train.c v34mp.c qamrx.c v34_tabs.c ec.c ecdly.c dpsk.c probe.c info.c \
             p2common.c tonedet.c v8ans.c v8orig.c v8rx.c v8msg.c async.c anstone.c ansam.c qc.c qc_tab.c) \
           v90/v90_pcm.c v90/v90_seq.c
