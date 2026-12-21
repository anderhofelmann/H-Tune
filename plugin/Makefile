#!/usr/bin/make -f
# H-Tune — compilação do plugin (LV2, VST3, CLAP e versão avulsa JACK)

NAME = h-tune

FILES_DSP = HTunePlugin.cpp
FILES_UI  = HTuneUI.cpp

DPF_TARGET_DIR = ../bin
DPF_BUILD_DIR  = ../build/$(NAME)

include ../dpf/Makefile.plugins.mk

BUILD_CXX_FLAGS += -std=gnu++17

# bibliotecas do C++ embutidas: roda em Ubuntus antigos e novos
LINK_FLAGS += -static-libstdc++ -static-libgcc

TARGETS = lv2_sep vst3 clap
ifeq ($(HAVE_JACK),true)
TARGETS += jack
endif

all: $(TARGETS)
