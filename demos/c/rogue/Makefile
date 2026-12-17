# Rogue 5.4.4 for the Vircon32 console, built with v32c++.
#
#   make          transpile, compile, assemble and pack bin/rogue.v32
#   make debug    the same, with debug info for the assembler and v32c++
#   make clean
#   make kbdcheck  play scripted sessions in v32sim: v32kbd keyboard, gamepad,
#                  both at once (tests/*.cmd; needs v32sim on PATH)
#
# Needs v32c++ and the Vircon32 DevTools (compile, assemble, packrom) on
# PATH. There is nothing else to convert: the game has no texture and no
# sound of its own -- it draws with the BIOS font.

# --- Configuration ---
DEMO          = rogue
# -I ../../../libc finds the C library and curses that v32c++ ships
# (stdio.h, stdlib.h, curses.h, ... and their .c files); -I v32 finds this
# port's config.h; -I src finds rogue.h from the files in v32/. The whole
# program is pooled into one translation unit by the #include lines in
# $(DEMO).c -- Vircon32 C compiles exactly one file.
TRANSPILER    = v32c++ --no-build-scripts -I ../../../libc -I v32 -I src
SOURCES       = $(DEMO).c $(wildcard src/*.c) $(wildcard src/*.h) \
                $(wildcard v32/*.c) $(wildcard v32/*.h) \
                $(wildcard ../../../libc/*.c) $(wildcard ../../../libc/*.h)
COMPILER      = compile
OPTIMIZER     = v32opt -O3 -v
ASSEMBLER     = assemble
PACKER        = packrom

# Is the optimizer installed? Non-empty = found: the *Opt variants are
# built alongside the regular ones. Force it off with `make HAVE_OPTIMIZER=`.
HAVE_OPTIMIZER := $(shell command -v $(firstword $(OPTIMIZER)) 2>/dev/null)

# Empty by default; set by the debug target
DEBUG_FLAGS     =
ASM_DEBUG_FLAGS =

# A fixed random seed, for reproducible test runs: make SEED=3
ifdef SEED
TRANSPILER   += -DV32LIBC_FIXED_TIME=$(SEED)
endif

# The gamepad port of a v32kbd keyboard (v32io), 0-3; 2 (gamepad 3) unless
# set: make KBD_PORT=1. KBD_PORT=-1 leaves the keyboard out.
ifdef KBD_PORT
TRANSPILER   += -DROGUE_KBD_PORT=$(KBD_PORT)
endif

# --- Phony Targets ---
.PHONY: all clang asm vbin v32 debug clean prep kbdcheck

all: prep clang asm vbin v32

debug: DEBUG_FLAGS = -g
debug: ASM_DEBUG_FLAGS = -g program
debug: all

# --- Build Rules ---
prep:
	@mkdir -p bin obj
ifeq ($(HAVE_OPTIMIZER),)
	@echo "note: $(firstword $(OPTIMIZER)) not found in PATH -- skipping the optimized (Opt) build"
endif

clang: obj/$(DEMO).c

# Transpile C to Vircon32 C (this also writes obj/$(DEMO).xml)
obj/$(DEMO).c: $(SOURCES) | prep
	$(TRANSPILER) $(DEBUG_FLAGS)    -o obj/$(DEMO).c  $(DEMO).c

# Compile Vircon32 C to assembly
asm: obj/$(DEMO).asm

obj/$(DEMO).asm: obj/$(DEMO).c
	$(COMPILER)   $(DEBUG_FLAGS) -o obj/$(DEMO).asm    obj/$(DEMO).c
ifneq ($(HAVE_OPTIMIZER),)
	$(OPTIMIZER)  $(DEBUG_FLAGS) -o obj/$(DEMO)Opt.asm obj/$(DEMO).asm
endif
# Assemble to binary
vbin: obj/$(DEMO).vbin

obj/$(DEMO).vbin: obj/$(DEMO).asm
	$(ASSEMBLER) $(ASM_DEBUG_FLAGS) -o obj/$(DEMO).vbin    obj/$(DEMO).asm
ifneq ($(HAVE_OPTIMIZER),)
	$(ASSEMBLER) $(ASM_DEBUG_FLAGS) -o obj/$(DEMO)Opt.vbin obj/$(DEMO)Opt.asm
endif

# Pack the cartridge
v32: bin/$(DEMO).v32

bin/$(DEMO).v32: obj/$(DEMO).vbin
	$(PACKER) obj/$(DEMO).xml    -o bin/$(DEMO).v32
ifneq ($(HAVE_OPTIMIZER),)
	$(PACKER) obj/$(DEMO)Opt.xml -o bin/$(DEMO)Opt.v32
endif

# --- Scripted play in v32sim ---
# Each tests/NAME.cmd is a v32sim batch script, played on a fresh memory card:
# the keyboard sessions with a v32kbd on gamepad 3 (port 2) or on
# KBD_PORT when it is set, the gamepad one with no keyboard at all.
SIM      = v32sim
KBDCHECK = keyboard keyboard-save gamepad mixed

kbdcheck: bin/$(DEMO).v32
	@for t in $(KBDCHECK); do \
	    kbd="--v32kbd=$(or $(KBD_PORT),2) --kbd-sync"; \
	    if [ "$$t" = gamepad ]; then kbd=""; fi; \
	    printf 'V32-MEMC' > obj/kbdcheck.memc; \
	    head -c 1048576 /dev/zero >> obj/kbdcheck.memc; \
	    if $(SIM) -q --fast $$kbd -M obj/kbdcheck.memc bin/$(DEMO).v32 \
	        < tests/$$t.cmd > obj/kbdcheck-$$t.log 2>&1; \
	    then echo "ok   $$t"; \
	    else echo "FAIL $$t (see obj/kbdcheck-$$t.log)"; exit 1; fi; \
	done

# --- Clean Up ---
clean:
	rm -f bin/*.v32 obj/*
