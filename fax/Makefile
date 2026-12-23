# libv90modem/fax - the fax library's own tests: host, and ARM under qemu.
# (The library itself, libv90mfax, is built by the Makefile above.)

CC      ?= cc
CFLAGS  ?= -std=c99 -O2 -Wall -Wextra -Werror
BUILD   := build
ARM_CC  ?= $(firstword $(wildcard $(CURDIR)/../../toolchains/armv5-eabi--uclibc--*/bin/arm-linux-gcc) arm-linux-gcc)
QEMU    ?= qemu-arm-static

INC     := -I. -I../include -I../test -I../sim -I../modem -I../v34 -I../v32
include sources.mk
LIB_SRC := $(patsubst fax/%,%,$(filter fax/%,$(FAX_SRC))) $(addprefix ../,$(filter-out fax/%,$(FAX_SRC)))
LIB_HDR := $(wildcard *.h ../include/v90mfax.h ../modem/*.h ../v32/*.h ../v34/v34.h ../v42/v42_hdlc.h)
# test side (double allowed)
SIM_SRC := ../sim/v32line.c ../sim/channel.c ../sim/noise.c ../sim/filt.c ../sim/resamp.c ../sim/g711.c
# test_v90mfax has the example in it
SIM_HDR := $(wildcard ../sim/*.h) ../test/test.h ../examples/fax_pipe.c
TESTS   := test_t4 test_jpeg test_jbig test_t45 test_t43 test_t44 test_fpump test_fp34 test_t30 test_v90mfax

.PHONY: all test test-arm clean build-tests build-tests-arm print-tests print-tests-arm
all: test

EXTRA_CPPFLAGS ?=
# t45.c is in no library: T.44 has it from mode 2 on, and mode 1 is what is here
T_SRC     := $(LIB_SRC) t45.c $(SIM_SRC)
T_HDR     := $(LIB_HDR) $(SIM_HDR)
T_FLAGS    = $(CFLAGS) -D_POSIX_C_SOURCE=200809L $(EXTRA_CPPFLAGS) $(INC)
T_OBJ     := $(patsubst %.c,$(BUILD)/tobj/%.o,$(subst ../,up/,$(T_SRC)))
ARM_T_OBJ := $(patsubst %.c,$(BUILD)/arm/tobj/%.o,$(subst ../,up/,$(T_SRC)))
# ar next to the compiler (arm-linux-gcc -> arm-linux-ar) when there is one
ar_for     = $(firstword $(foreach a,$(patsubst %gcc,%ar,$(filter %gcc,$(1))),$(shell command -v $(a))) ar)
$(BUILD)/tobj/%.o: %.c $(T_HDR)
	@mkdir -p $(dir $@)
	$(CC) $(T_FLAGS) -c -o $@ $<
$(BUILD)/tobj/up/%.o: ../%.c $(T_HDR)
	@mkdir -p $(dir $@)
	$(CC) $(T_FLAGS) -c -o $@ $<
$(BUILD)/arm/tobj/%.o: %.c $(T_HDR)
	@mkdir -p $(dir $@)
	$(ARM_CC) $(T_FLAGS) -c -o $@ $<
$(BUILD)/arm/tobj/up/%.o: ../%.c $(T_HDR)
	@mkdir -p $(dir $@)
	$(ARM_CC) $(T_FLAGS) -c -o $@ $<
$(BUILD)/libtest.a: $(T_OBJ)
	rm -f $@ && $(call ar_for,$(CC)) rcs $@ $(T_OBJ)
$(BUILD)/arm/libtest.a: $(ARM_T_OBJ)
	rm -f $@ && $(call ar_for,$(ARM_CC)) rcs $@ $(ARM_T_OBJ)
$(BUILD)/test_%: test/test_%.c $(BUILD)/libtest.a $(T_HDR)
	$(CC) $(T_FLAGS) -o $@ $< $(BUILD)/libtest.a -lm
$(BUILD)/arm_test_%: test/test_%.c $(BUILD)/arm/libtest.a $(T_HDR)
	$(ARM_CC) $(T_FLAGS) -static -o $@ $< $(BUILD)/arm/libtest.a -lm

test: $(addprefix $(BUILD)/,$(TESTS))
	@echo "== running host tests =="
	@fail=0; for t in $(TESTS); do $(abspath $(BUILD))/$$t || fail=1; done; \
	 if [ $$fail -eq 0 ]; then echo "ALL TESTS PASS"; else echo "TESTS FAILED"; exit 1; fi
test-arm: $(addprefix $(BUILD)/arm_,$(TESTS))
	@echo "== running ARM tests under $(QEMU) =="
	@if $(CURDIR)/../tools/par-run.sh $(abspath $(BUILD))/arm_log "$(QEMU)" "[arm]" $(addprefix $(abspath $(BUILD))/arm_,$(TESTS)); \
	 then echo "ALL ARM TESTS PASS"; else echo "ARM TESTS FAILED"; exit 1; fi

# the test programs built, not run; their paths (the top level's one pool)
build-tests: $(addprefix $(BUILD)/,$(TESTS))
build-tests-arm: $(addprefix $(BUILD)/arm_,$(TESTS))
print-tests:
	@for t in $(TESTS); do echo $(abspath $(BUILD))/$$t; done
# for ARM each case is a run of its own (arm_test_fpump:N, as the top
# Makefile's SPLIT_TESTS)
SPLIT := test_jpeg test_jbig test_t45 test_t43 test_t44 test_fpump test_fp34 test_t30 test_v90mfax
print-tests-arm:
	@for t in $(TESTS); do p=$(abspath $(BUILD))/arm_$$t; \
	 case " $(SPLIT) " in \
	 *" $$t "*) n=$$($(QEMU) $$p --cases) || { echo "$$p --cases failed" >&2; exit 1; }; n=$$(echo "$$n" | tr -d '\r'); \
	    case $$n in ''|*[!0-9]*|0) echo "$$p --cases: no case count ($$n)" >&2; exit 1 ;; esac; \
	    i=1; while [ $$i -le $$n ]; do echo $$p:$$i; i=$$((i + 1)); done ;; \
	 *) echo $$p ;; \
	 esac; done

clean:
	rm -rf $(BUILD)
