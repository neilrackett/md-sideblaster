# Example games for the Atari ST, and Orb, MD/SideBlaster's OPL3 demo
# (opl3demo/). Everything built goes into dist/.
# Build inside atarist-toolkit-docker, with the repository root mounted
# (the demo includes the OPL's header from target/atarist/blaster):
#   from the root:  make examples
#   or here:        ST_WORKING_FOLDER=$PWD/.. stcmd make -C examples [invaders]

CC      = m68k-atari-mint-gcc
CFLAGS  = -O2 -fomit-frame-pointer -Wall
LDFLAGS = -s
DIST    = dist

GAMES = invaders sideroids breakpad landingpad sidepong launchpad sidewinder

all: $(GAMES) opl3demo

opl3demo:
	$(MAKE) -C opl3demo

invaders:   $(DIST)/INVADERS.TOS
sideroids:  $(DIST)/SIDEROID.TOS
breakpad:   $(DIST)/BREAKPAD.TOS
landingpad: $(DIST)/LANDPAD.TOS
sidepong:   $(DIST)/SIDEPONG.TOS
launchpad:  $(DIST)/LAUNCHPD.TOS
sidewinder: $(DIST)/SIDEWIND.TOS

$(DIST)/INVADERS.TOS: invaders.c
$(DIST)/SIDEROID.TOS: sideroids.c
$(DIST)/BREAKPAD.TOS: breakpad.c
$(DIST)/LANDPAD.TOS:  landingpad.c
$(DIST)/SIDEPONG.TOS: sidepong.c
$(DIST)/LAUNCHPD.TOS: launchpad.c
$(DIST)/SIDEWIND.TOS: sidewinder.c

$(DIST)/%.TOS: | $(DIST)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $<

$(DIST):
	mkdir -p $(DIST)

clean:
	rm -rf $(DIST)
	$(MAKE) -C opl3demo clean

.PHONY: all clean $(GAMES) opl3demo
