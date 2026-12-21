#!/usr/bin/make -f
# H-Tune — correção de afinação vocal
#   make          compila os plugins em bin/
#   make test     roda os testes do motor de áudio
#   make install  instala na sua pasta pessoal (~/.lv2, ~/.vst3, ~/.clap)

all: dgl plugin

dgl:
	$(MAKE) -C dpf/dgl opengl
	$(MAKE) -C dpf/utils/lv2-ttl-generator

plugin: dgl
	$(MAKE) -C plugin
	./dpf/utils/generate-ttl.sh bin

test:
	@mkdir -p build
	$(CXX) -O2 -std=c++17 -Isrc tests/dsp_test.cpp -o build/dsp_test
	cd build && ./dsp_test

install:
	./instalar.sh

clean:
	$(MAKE) -C dpf/dgl clean
	$(MAKE) -C plugin clean
	rm -rf bin build

.PHONY: all dgl plugin test install clean
