# Orb, MD/SideBlaster's OPL3 demo (opl3demo/), built into dist/. The
# example games that were here are Xpad games now, in atarist-xpad.
# Build inside atarist-toolkit-docker, with the repository root mounted
# (the demo includes the OPL's header from target/atarist/blaster):
#   from the root:  make examples
#   or here:        ST_WORKING_FOLDER=$PWD/.. stcmd make -C examples

all: opl3demo

opl3demo:
	$(MAKE) -C opl3demo

clean:
	$(MAKE) -C opl3demo clean

.PHONY: all clean opl3demo
