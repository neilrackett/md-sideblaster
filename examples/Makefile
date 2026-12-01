# Example games for the Atari ST, and Orb, MD/SideBlaster's OPL3 demo
# (opl3demo/, which builds OPL3DEMO.TOS here).
# Build inside atarist-toolkit-docker, with the repository root mounted
# (the demo includes the OPL's header from target/atarist/blaster):
#   from the root:  make examples
#   or here:        ST_WORKING_FOLDER=$PWD/.. stcmd make -C examples [invaders]

CC      = m68k-atari-mint-gcc
CFLAGS  = -O2 -fomit-frame-pointer -Wall
LDFLAGS = -s

GAMES = invaders sideroids breakpad landingpad sidepong launchpad sidewinder

all: $(GAMES) opl3demo

opl3demo:
	$(MAKE) -C opl3demo

invaders:   INVADERS.TOS
sideroids:  SIDEROID.TOS
breakpad:   BREAKPAD.TOS
landingpad: LANDPAD.TOS
sidepong:   SIDEPONG.TOS
launchpad:  LAUNCHPD.TOS
sidewinder: SIDEWIND.TOS

INVADERS.TOS: invaders.c
SIDEROID.TOS: sideroids.c
BREAKPAD.TOS: breakpad.c
LANDPAD.TOS:  landingpad.c
SIDEPONG.TOS: sidepong.c
LAUNCHPD.TOS: launchpad.c
SIDEWIND.TOS: sidewinder.c

%.TOS:
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

clean:
	rm -f *.TOS
	$(MAKE) -C opl3demo clean

.PHONY: all clean $(GAMES) opl3demo
