# =============================================================================
# Makefile - Oni (2001, Bungie) -> Linux/armhf (ARMv7-A, ILP32) + SDL2
# =============================================================================
#
# Target: a 32-bit ARM (armhf) binary that runs on aarch64 PortMaster devices
# via the AArch32 execution state. ILP32 keeps void*/long at 4 bytes so Oni's
# on-disk template data layout matches memory (see AGENTS.md sections 0 / 5.1).
#
# This is a FOUNDATION/scaffold build. It is NOT expected to link a complete
# game yet. Its jobs are:
#   * encode the correct toolchain, flags, defines, and include paths
#   * build the source list the way OniVCProj.dsp does (platform/tool/engine
#     files subtracted, the OpenGL draw engine + Platform_Linux added)
#   * let you compile a representative subset and categorize the blockers
#
# Source selection is done by discovering .c files under the engine + game roots
# and then filtering out platform/tool/dead-engine paths. This mirrors the .dsp
# intent (the .dsp is the canonical reference) without hand-maintaining ~480
# explicit paths. See SRC_EXCLUDE below; adjust there, not in a giant list.
#
# Usage:
#   make                # build everything (expect blockers; see README notes)
#   make oni            # link the game binary (only once it compiles+links)
#   make obj/<file>.o   # compile a single object to triage one file
#   make list-sources   # print the resolved source list
#   make print-flags    # print the resolved compiler flags / includes
#   make clean
#
# Cross vs native: set CROSS to the armhf triple prefix. Inside the PortMaster
# aarch64 builder you typically use the cross compiler:
#   make CROSS=arm-linux-gnueabihf-
# If you are already on an armhf userland, leave CROSS empty (native gcc).
# =============================================================================

# ---- toolchain --------------------------------------------------------------
CROSS   ?= arm-linux-gnueabihf-
CC      := $(CROSS)gcc
PKGCONFIG ?= pkg-config

# Sysroot / SDL flags. When cross-compiling, point SDL2_CFLAGS/SDL2_LIBS at the
# armhf SDL2 (e.g. via a sysroot pkg-config), or override on the command line.
SDL2_CFLAGS ?= $(shell $(PKGCONFIG) --cflags sdl2 2>/dev/null)
SDL2_LIBS   ?= $(shell $(PKGCONFIG) --libs sdl2 2>/dev/null)
ifeq ($(strip $(SDL2_LIBS)),)
SDL2_LIBS   := -lSDL2
endif

# ---- layout -----------------------------------------------------------------
ROOT      := $(abspath .)
BFW       := $(ROOT)/BungieFrameWork
BFW_SRC   := $(BFW)/BFW_Source
BFW_HDR   := $(BFW)/BFW_Headers
ONI       := $(ROOT)/OniProj/OniGameSource
OBJDIR    := $(ROOT)/build/obj
BIN       := $(ROOT)/build/oni

# ---- target arch flags ------------------------------------------------------
# armhf / ARMv7-A, ILP32, hardware float (NEON kept off for portability; the
# game's perf-critical asm paths are disabled, plain C is used).
# neon-vfpv4 + cortex-a53 tuning: the RG34xxSP's cores are Cortex-A53 running
# AArch32; NEON enables auto-vectorization of the software-T&L vertex loops.
ARCHFLAGS := -marm -march=armv7-a -mfpu=neon-vfpv4 -mtune=cortex-a53 -mfloat-abi=hard

# ---- defines ----------------------------------------------------------------
# Mirror the .dsp ShippingVersion semantics: asserts off, tools/console out.
# UUmPlatform/UUmProcessor are auto-detected in BFW.h from __linux__/__arm__,
# but we pin them explicitly for clarity and to fail fast on a wrong toolchain.
DEFINES := \
	-DUUmPlatform=UUmPlatform_Linux \
	-DUUmProcessor=UUmProcessor_ARM \
	-DUUmCompiler=UUmCompiler_GCC \
	-DSHIPPING_VERSION=1 \
	-DDEBUGGING=0 \
	-DDEBUG_EXTERNAL=0 \
	-DCONSOLE_DEBUGGING_COMMANDS=1 \
	-D__ONADA__
# CONSOLE_DEBUGGING_COMMANDS=1: the AE game data's .bsl scripts call commands
# (chr_set_class, chr_weapon, ...) that live behind this flag — retail+Daodan
# behavior. Without it the cutscene scripts die with parse errors mid-run
# ("Illegal token" on the unrecognized command) and never hand over control.
# __ONADA__ selects the active OpenGL engine (lowercase gl_engine.c/gl_utility.c/
# gl_geometry_draw_method.c — the "StefanGL"/Onada variant the shipping .dsp uses;
# their bodies are entirely #ifdef __ONADA__). The alternative GL_* engine
# (#ifndef __ONADA__) is excluded from the build. See gl_code_version.h.

# ---- compiler flags ---------------------------------------------------------
# -fno-strict-aliasing is ESSENTIAL: the template/swap-code aliases heavily.
# -fwrapv: the code relies on wrapping signed integer arithmetic.
# -include BFW.h: the .dsp force-includes BFW_MasterHeader.h; BFW.h is the
#   config core. (Switch to -include BFW_MasterHeader.h to match the .dsp
#   exactly once the dependent headers all have Linux branches.)
CFLAGS := \
	-std=gnu99 \
	-O2 \
	-g \
	-funwind-tables \
	-fasynchronous-unwind-tables \
	-fno-omit-frame-pointer \
	-D_GNU_SOURCE \
	-fno-strict-aliasing \
	-fwrapv \
	$(ARCHFLAGS) \
	-include BFW.h \
	-fcommon \
	-Wno-multichar \
	$(DEFINES) \
	$(SDL2_CFLAGS)

# ---- include paths ----------------------------------------------------------
# Derived from OniProj/OniWin32Projs/OniVCDirectories.txt with the bogus
# "BungieSource/" prefix fixed to this checkout's real roots. ToolSource and
# the dead draw engines are intentionally omitted.
INCLUDES := \
	-I$(BFW_HDR) \
	-I$(BFW_SRC)/BFW_Akira \
	-I$(BFW_SRC)/BFW_Object \
	-I$(BFW_SRC)/BFW_Batou \
	-I$(BFW_SRC)/BFW_Bink \
	-I$(BFW_SRC)/BFW_Bink/BinkHeaders \
	-I$(BFW_SRC)/BFW_Console \
	-I$(BFW_SRC)/BFW_DialogManager \
	-I$(BFW_SRC)/BFW_DialogManager/DM_Cursor \
	-I$(BFW_SRC)/BFW_DialogManager/VM_Views \
	-I$(BFW_SRC)/BFW_FileManager \
	-I$(BFW_SRC)/BFW_FileManager/Platform_Linux \
	-I$(BFW_SRC)/BFW_Utility/Platform_Linux \
	-I$(BFW_SRC)/BFW_LocalInput/Platform_Linux \
	-I$(BFW_SRC)/BFW_FileFormat \
	-I$(BFW_SRC)/BFW_FileFormat/BMP \
	-I$(BFW_SRC)/BFW_FileFormat/PSD \
	-I$(BFW_SRC)/BFW_FileFormat/DDS \
	-I$(BFW_SRC)/BFW_Group \
	-I$(BFW_SRC)/BFW_Effect \
	-I$(BFW_SRC)/BFW_LocalInput \
	-I$(BFW_SRC)/BFW_MathLib \
	-I$(BFW_SRC)/BFW_Motoko \
	-I$(BFW_SRC)/BFW_Motoko/Engines/OGL_Common \
	-I$(BFW_SRC)/BFW_Motoko/Engines \
	-I$(BFW_SRC)/BFW_Motoko/Engines/GeomEngine/Software \
	-I$(BFW_SRC)/BFW_Motoko/Engines/GeomEngine/GeomOpenGL \
	-I$(BFW_SRC)/BFW_Motoko/Engines/DrawEngine/OpenGL \
	-I$(BFW_SRC)/BFW_Motoko/Engines/DrawEngine/Software \
	-I$(BFW_SRC)/BFW_Motoko/Engines/DrawEngine/3DFX_Glide \
	-I$(BFW_SRC)/BFW_Motoko/Engines/DrawEngine/RAVE \
	-I$(BFW_SRC)/BFW_Motoko/Manager \
	-I$(BFW_SRC)/BFW_NetworkManager \
	-I$(BFW_SRC)/BFW_NetworkManager/NM_Queues \
	-I$(BFW_SRC)/BFW_RedPig \
	-I$(BFW_SRC)/BFW_RemoteInput \
	-I$(BFW_SRC)/BFW_Shared \
	-I$(BFW_SRC)/BFW_SoundSystem2 \
	-I$(BFW_SRC)/BFW_SoundSystem2/Platform_Linux \
	-I$(BFW_SRC)/BFW_TemplateManager \
	-I$(BFW_SRC)/BFW_TextSystem \
	-I$(BFW_SRC)/BFW_Totoro \
	-I$(BFW_SRC)/BFW_Utility \
	-I$(BFW_SRC)/BFW_WindowManager \
	-I$(BFW_SRC)/BFW_WindowManager/WM_Cursor \
	-I$(BFW_SRC)/BFW_WindowManager/WM_Dialog \
	-I$(BFW_SRC)/BFW_WindowManager/WM_DrawContext \
	-I$(BFW_SRC)/BFW_WindowManager/WM_PartSpecification \
	-I$(BFW_SRC)/BFW_WindowManager/WM_Utilities \
	-I$(BFW_SRC)/BFW_WindowManager/WM_Windows \
	-I$(BFW_SRC)/BFW_CommandLine \
	-I$(BFW)/BFW_ToolSource/Win32/ModelExporter \
	-I$(ONI) \
	-I$(ONI)/Platform_Linux \
	-I$(ONI)/Oni_AI \
	-I$(ONI)/Oni_Networking \
	-I$(ONI)/Oni_Windows \
	-I$(ONI)/Oni_Object \
	-I$(ONI)/Oni_BinaryData \
	-I$(ONI)/Oni_OutGameUI

# ---- source discovery -------------------------------------------------------
# All engine + game .c files...
ALL_C := $(shell find $(BFW_SRC) $(ONI) -name '*.c')

# ...minus platform/tool/dead-engine paths and CPU-specific asm files.
# Each pattern matches the .dsp's exclusions (platform forks not for Linux,
# Direct3D/RAVE/Glide/Software draw engines, AltiVec, 3DNow, the Win32 GL
# context file, the alternate capital-GL engine variant, etc.).
SRC_EXCLUDE := \
	/Platform_Win32/ \
	/Platform_MacOS/ \
	/Engines/DrawEngine/Direct3D/ \
	/Engines/DrawEngine/RAVE/ \
	/3DFX_Glide/MG_ \
	/3DFX_Glide/rasterizer_3dfx \
	/3DFX_Glide/lrar_cache.c \
	/Engines/DrawEngine/Software/ \
	/Engines/DrawEngine/EmptyEngine/ \
	/Engines/GeomEngine/EmptyGeomEngine/ \
	/Engines/GeomEngine/GeomOpenGL/ \
	/Engines/OGL_Common/ \
	/Manager/Win32/ \
	/Manager/AltiVec/ \
	/NM_WinSock/ \
	/NM_OpenTransport/ \
	/BFW_SoundSystem/ \
	/gl_mswindows.c \
	/gl_macos.c \
	/GL_Platform_Windows.c \
	/GL_Platform_MacOS.c \
	/GL_DrawEngine_Method.c \
	/GL_Draw_Functions.c \
	/GL_Utility_Functions.c \
	/bfw_math_3dnow.c \
	_AltiVec.c \
	/MS_GC_Method_Camera.c \
	/BFW_ConsoleVariable.c \
	/Oni_AI_Action.c \
	/Oni_AI_Activity.c \
	/Oni_AI_Behaviour.c \
	/Oni_AI_Group.c \
	/Oni_AI_Profile.c \
	/Oni_AI_Setup.c \
	/BFW_DebuggerSymbols/ \
	_MacOS.c \
	/Oni_Networking/ \
	/Oni_Sound.c \
	/Oni_Win_Sound.c \
	/BFW_DialogManager/ \
	/Oni_UnitViewer.c \
	/Oni_ObjectFile.c \
	/Oni_Obj_Tools.c \
	/BFW_TemplateManager.c \
	/Oni_Win_Multiplayer.c \
	/Oni_Dialogs.c

# Build a grep -v filter chain from SRC_EXCLUDE.
EXCLUDE_FILTER := $(foreach p,$(SRC_EXCLUDE),| grep -v '$(p)')

GAME_SRC := $(shell echo "$(ALL_C)" | tr ' ' '\n' $(EXCLUDE_FILTER))

# Explicitly add the Linux/SDL platform layer (it lives under Platform_Linux,
# which is NOT excluded, so it is already included; listed here for clarity).
LINUX_SRC := $(ONI)/Platform_Linux/Oni_Platform_SDL.c

# Final source list (de-duplicated).
SOURCES := $(sort $(GAME_SRC) $(LINUX_SRC))

# Map sources to objects under build/obj, preserving a flattened-ish path by
# hashing the directory into the object name to avoid collisions.
OBJECTS := $(patsubst $(ROOT)/%.c,$(OBJDIR)/%.o,$(SOURCES))

# ---- link -------------------------------------------------------------------
LDLIBS := $(SDL2_LIBS) -lGL -lm -lpthread -ldl

# =============================================================================
# rules
# =============================================================================
.PHONY: all oni clean list-sources print-flags count

all: $(OBJECTS)
	@echo "Compiled $(words $(OBJECTS)) objects (or attempted). To link: make oni"

oni: $(BIN)

$(BIN): $(OBJECTS)
	@mkdir -p $(dir $@)
	$(CC) $(ARCHFLAGS) -rdynamic -o $@ $(OBJECTS) $(LDLIBS)

$(OBJDIR)/%.o: $(ROOT)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

list-sources:
	@for s in $(SOURCES); do echo $$s; done

count:
	@echo "sources: $(words $(SOURCES))"

print-flags:
	@echo "CC       = $(CC)"
	@echo "CFLAGS   = $(CFLAGS)"
	@echo "INCLUDES = $(INCLUDES)"
	@echo "LDLIBS   = $(LDLIBS)"

clean:
	rm -rf $(ROOT)/build

# =============================================================================
# Template Extractor (generates templatechecksum.c)
# =============================================================================
# Builds the TEVCProj console tool for armhf (SAME CFLAGS/INCLUDES as the game so
# struct sizes/swap codes match the game's ILP32 layout). Bootstrapped with a stub
# templatechecksum.c (the tool both generates and links against those symbols).
# Run the resulting binary with CWD = OniProj/OniWin32Projs/TEVCProj so its
# ../../TemplateFileList.txt and ../../../BungieFrameWork paths resolve. See AGENTS.md §0b.
TE_SRCDIR := $(BFW)/BFW_ToolSource/Common/TemplateExtractor
TEVCDIR   := $(ROOT)/OniProj/OniWin32Projs/TEVCProj
TE_BIN    := $(TEVCDIR)/te_extract

TE_INCLUDES := $(INCLUDES) -I$(TE_SRCDIR) -I$(BFW)/BFW_ToolSource/Common/Imp

TE_SOURCES := \
	$(TE_SRCDIR)/TE_Extract.c \
	$(TE_SRCDIR)/TE_Parser.c \
	$(TE_SRCDIR)/TE_Symbol.c \
	$(TE_SRCDIR)/TemplateExtractor.c \
	$(TEVCDIR)/te_main.c \
	$(TEVCDIR)/templatechecksum_stub.c \
	$(BFW_SRC)/BFW_Utility/BFW_Error.c \
	$(BFW_SRC)/BFW_Utility/BFW_Memory.c \
	$(BFW_SRC)/BFW_Utility/BFW_Utility.c \
	$(BFW_SRC)/BFW_Utility/BFW_String.c \
	$(BFW_SRC)/BFW_Utility/BFW_BitVector.c \
	$(BFW_SRC)/BFW_Utility/BFW_Timer.c \
	$(BFW_SRC)/BFW_AppUtilities/BFW_AppUtilities.c \
	$(BFW_SRC)/BFW_Group/BFW_Group.c \
	$(BFW_SRC)/BFW_MathLib/BFW_MathLib.c \
	$(BFW_SRC)/BFW_MathLib/BFW_MathLib_Matrix.c \
	$(BFW_SRC)/BFW_MathLib/EulerAngles.c \
	$(BFW_SRC)/BFW_MathLib/Decompose.c \
	$(BFW_SRC)/BFW_MathLib/bfw_math.c \
	$(BFW_SRC)/BFW_MathLib/bfw_math_stdc.c \
	$(BFW_SRC)/BFW_FileManager/BFW_FileManager_Common.c \
	$(BFW_SRC)/BFW_FileManager/Platform_Linux/BFW_FileManager_Linux.c \
	$(BFW_SRC)/BFW_Utility/Platform_Linux/BFW_Platform_Linux.c \
	$(BFW_SRC)/BFW_TemplateManager/BFW_TM_Common.c \
	$(BFW_SRC)/BFW_TemplateManager/BFW_TM_Construction.c \
	$(BFW_SRC)/BFW_TemplateManager/BFW_TM_Game.c

TE_OBJDIR  := $(ROOT)/build/te_obj
TE_OBJECTS := $(patsubst $(ROOT)/%.c,$(TE_OBJDIR)/%.o,$(TE_SOURCES))

.PHONY: extractor
extractor: $(TE_BIN)

$(TE_BIN): $(TE_OBJECTS)
	$(CC) $(ARCHFLAGS) -o $@ $(TE_OBJECTS) $(SDL2_LIBS) -lm -lpthread

$(TE_OBJDIR)/%.o: $(ROOT)/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) $(TE_INCLUDES) -c $< -o $@
