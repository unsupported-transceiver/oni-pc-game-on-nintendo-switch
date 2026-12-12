#---------------------------------------------------------------------------------
# Oni (2001, Bungie) -- Nintendo Switch port (32-bit / AArch32, android32)
#
# Ships NO game code and NO game assets: the engine is built from the
# publicly leaked source (see ../oni-armhf) and the player's own
# GameDataFolder (Windows retail) is read at run time from the SD card.
# Build with ./build.sh (the vita2hos toolchain container), like mc4_nx.
#---------------------------------------------------------------------------------
TARGET               := oni_nx
PORT_NPDM_PROGRAM_ID := 0x01000000000010B1
PORT_NPDM_VERSION    := 0.1.0
# The engine's main loop runs on the main thread; Oni mallocs heavily at
# level load. 16 MB stack to be safe (mc4 uses 10).
PORT_NPDM_MAIN_STACK := 0x1000000

# The engine: full Oni + shim + gl4es, built by oni-armhf/Makefile.switch
# (build.sh copies the archive into ./lib before the container build).
PORT_LIBS += -L$(CURDIR)/lib -loniengine

include runtime/runtime.mk
