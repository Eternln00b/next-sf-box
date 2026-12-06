#
# Makefile - Snes9x bare-metal (Circle + circle-stdlib + libretro), Raspberry Pi 1 / 2 / 3, 32 bits
#
#   make RASPPI=3   ->  kernel8-32.img (Pi 3, Zero 2 W : Cortex-A53)
#   make RASPPI=2   ->  kernel7.img    (Pi 2 : Cortex-A7)
#   make RASPPI=1   ->  kernel.img     (Pi 1, Zero, Zero W : ARM1176, un cœur)
#
# Arborescence (préparée par setup.sh) :
#   mon-projet/
#   |-- circle-stdlib/            sous-module, source seulement (jamais compilé ici)
#   |-- build/piN/circle-stdlib/  copie configurée et compilée pour le Pi N
#   |-- build/piN/obj/            objets de ce Makefile, un dossier par modèle
#   |-- snes9x/                   snes9xgit/snes9x (1.63), cœur + libretro/
#   `-- src/                      ce Makefile + le code Circle
#

RASPPI	?= 3
BUILD	= ../build/pi$(RASPPI)
CSTDLIB	= $(BUILD)/circle-stdlib
OBJDIR	= $(BUILD)/obj

# Carte emuBoot (setup.sh -e) : données dans /os/NextSFBox/ au lieu de la racine
# (os_paths.h) ; les objets de src/ sont rangés à part pour ne pas mélanger
# les deux versions (ceux de l'émulateur servent aux deux)
EMUBOOT	?= 0
ifeq ($(EMUBOOT),1)
DEFINE	+= -DEMUBOOT
SRCOBJ	= $(OBJDIR)/src-emuboot
else
SRCOBJ	= $(OBJDIR)/src
endif
SX	= ../snes9x

ifeq ($(wildcard $(CSTDLIB)/Config.mk),)
$(error $(CSTDLIB) n'est pas prêt : lance ./setup.sh)
endif

# 1. Configuration générée par "./configure" de circle-stdlib
#    (définit CIRCLEHOME, CIRCLE_STDLIB_INCLUDES, CIRCLE_STDLIB_LIBS, etc.)
include $(CSTDLIB)/Config.mk

OPTIMIZE = -O3 -fomit-frame-pointer
C_STANDARD = -std=gnu99

# ---------------------------------------------------------------------------
# 2. Plateforme Circle (reprise d'Advice OS) + hôte libretro + navigateur
# ---------------------------------------------------------------------------
OBJS	= main.o kernel.o sound_core.o vc4_video.o ui.o bgload.o splash.o \
	  app_main.o lr_host.o browser.o pad.o menu.o config.o zipfile.o theme.o

# ---------------------------------------------------------------------------
# 3. Cœur Snes9x, interface libretro (liste reprise de libretro/Makefile.common)
# ---------------------------------------------------------------------------
SX_CXX	= apu/apu.cpp apu/bapu/dsp/sdsp.cpp apu/bapu/smp/smp.cpp \
	  apu/bapu/smp/smp_state.cpp bsx.cpp c4.cpp c4emu.cpp cheats.cpp \
	  cheats2.cpp clip.cpp conffile.cpp controls.cpp cpu.cpp cpuexec.cpp \
	  cpuops.cpp crosshairs.cpp dma.cpp dsp.cpp dsp1.cpp dsp2.cpp dsp3.cpp \
	  dsp4.cpp fxinst.cpp fxemu.cpp gfx.cpp globals.cpp memmap.cpp obc1.cpp \
	  msu1.cpp ppu.cpp stream.cpp sa1.cpp sa1cpu.cpp screenshot.cpp sdd1.cpp \
	  sdd1emu.cpp seta.cpp seta010.cpp seta011.cpp seta018.cpp snapshot.cpp \
	  snes9x.cpp spc7110.cpp srtc.cpp tile.cpp tileimpl-n1x1.cpp \
	  tileimpl-n2x1.cpp tileimpl-h2x1.cpp sha256.cpp bml.cpp movie.cpp \
	  fscompat.cpp libretro/libretro.cpp
SX_C	= filter/snes_ntsc.c

OBJS	+= $(addprefix $(SX)/,$(SX_CXX:.cpp=.o) $(SX_C:.c=.o))

INCLUDE	+= -I . -I $(SX)/libretro -I $(SX)/libretro/libretro-common/include \
	   -I $(SX) -I $(SX)/apu -I $(SX)/apu/bapu

# options de libretro/Makefile : interface libretro, sans zip ni PNG
DEFINE	+= -D__LIBRETRO__ -DRIGHTSHIFT_IS_SAR -DALLOW_CPU_OVERCLOCK \
	   -DHAVE_STDINT_H -DHAVE_STRINGS_H

# ---------------------------------------------------------------------------
# 4. Bibliothèques
# ---------------------------------------------------------------------------
LIBS	:= $(CIRCLE_STDLIB_LIBS)

# ---------------------------------------------------------------------------
# 5. Objets rangés par modèle : $(SRCOBJ)/... et $(OBJDIR)/sx/...
# ---------------------------------------------------------------------------
objpath = $(patsubst $(SX)/%,$(OBJDIR)/sx/%,$(filter $(SX)/%,$(1))) \
	  $(addprefix $(SRCOBJ)/,$(filter-out $(SX)/%,$(1)))
OBJS	:= $(call objpath,$(OBJS))

# Règles de compilation de Circle (kernel.img, kernel7.img ou kernel8-32.img)
include $(CIRCLEHOME)/Rules.mk

DEPS	:= $(OBJS:.o=.d)
DEPFLAGS = -MMD -MP

# le cœur Snes9x : C++17, avertissements du code tiers coupés
SX_CPPFLAGS = -std=gnu++17 -fno-rtti -fno-exceptions -w

$(OBJDIR)/sx/%.o: $(SX)/%.cpp
	@echo "  CPP   $(patsubst $(OBJDIR)/%,%,$@)"
	@mkdir -p $(@D)
	@$(CPP) $(CPPFLAGS) $(SX_CPPFLAGS) $(DEPFLAGS) -c -o $@ $<

$(OBJDIR)/sx/%.o: $(SX)/%.c
	@echo "  CC    $(patsubst $(OBJDIR)/%,%,$@)"
	@mkdir -p $(@D)
	@$(CC) $(CFLAGS) $(C_STANDARD) -w $(DEPFLAGS) -c -o $@ $<

$(SRCOBJ)/%.o: %.c
	@echo "  CC    $(patsubst $(OBJDIR)/%,%,$@)"
	@mkdir -p $(@D)
	@$(CC) $(CFLAGS) $(C_STANDARD) $(DEPFLAGS) -c -o $@ $<

$(SRCOBJ)/%.o: %.cpp
	@echo "  CPP   $(patsubst $(OBJDIR)/%,%,$@)"
	@mkdir -p $(@D)
	@$(CPP) $(CPPFLAGS) $(DEPFLAGS) -c -o $@ $<

INCLUDE	:= $(CIRCLE_STDLIB_INCLUDES) $(INCLUDE)

# GPU (addon vc4 de Circle, compilé par setup.sh) : EGL / OpenGL ES 2 / Dispmanx,
# VCHIQ (canal ARM <-> GPU) et l'émulation Linux dont VCHIQ a besoin
VC4	= $(CIRCLEHOME)/addon/vc4
VC4_LIBS = $(VC4)/interface/bcm_host/libbcm_host.a \
	   $(VC4)/interface/khronos/libkhrn_client.a \
	   $(VC4)/interface/vmcs_host/libvmcs_host.a \
	   $(VC4)/interface/vcos/libvcos.a \
	   $(VC4)/vchiq/libvchiq.a \
	   $(CIRCLEHOME)/addon/linux/liblinuxemu.a
LIBS	:= $(VC4_LIBS) $(CIRCLEHOME)/lib/sound/libsound.a $(LIBS)

$(SRCOBJ)/vc4_video.o $(SRCOBJ)/ui.o: INCLUDE += -I $(VC4)/interface/khronos/include
$(SRCOBJ)/ui.o: CFLAGS += -Wno-maybe-uninitialized

-include $(DEPS)

# "make clean" de Circle ne nettoie que src/ : on nettoie aussi les objets
clean: clean-obj
clean-obj:
	rm -rf $(OBJDIR)

.PHONY: clean-obj
