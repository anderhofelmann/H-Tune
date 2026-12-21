#!/bin/bash
# H-Tune — instala os plugins na sua pasta pessoal (não precisa de senha).
#   ./instalar.sh             instala
#   ./instalar.sh --remover   remove
set -e
cd "$(dirname "$0")"

LV2_DIR="$HOME/.lv2"; VST3_DIR="$HOME/.vst3"; CLAP_DIR="$HOME/.clap"

if [ "$1" = "--remover" ]; then
    rm -rf "$LV2_DIR/h-tune.lv2" "$VST3_DIR/h-tune.vst3" "$CLAP_DIR/h-tune.clap"
    echo "H-Tune removido."
    exit 0
fi

# procura os plugins: ao lado deste script (pacote pronto) ou em bin/ (compilado aqui)
SRC=.
[ -d bin/h-tune.lv2 ] && SRC=bin
if [ ! -d "$SRC/h-tune.lv2" ]; then
    echo "Não encontrei os plugins. Baixe o pacote pronto na página Releases do GitHub,"
    echo "ou compile com: make"
    exit 1
fi

# confere se o pacote é do tipo de processador deste computador
ARQ=$(uname -m)
if [ -f "$SRC/ARQUITETURA" ] && [ "$(cat "$SRC/ARQUITETURA")" != "$ARQ" ]; then
    echo "Este pacote é para $(cat "$SRC/ARQUITETURA"), mas este computador é $ARQ."
    echo "Baixe o pacote certo na página Releases."
    exit 1
fi

mkdir -p "$LV2_DIR" "$VST3_DIR" "$CLAP_DIR"
rm -rf "$LV2_DIR/h-tune.lv2" "$VST3_DIR/h-tune.vst3" "$CLAP_DIR/h-tune.clap"
cp -r "$SRC/h-tune.lv2" "$LV2_DIR/"
cp -r "$SRC/h-tune.vst3" "$VST3_DIR/"
cp "$SRC/h-tune.clap" "$CLAP_DIR/"

echo "H-Tune instalado:"
echo "  LV2  → $LV2_DIR/h-tune.lv2"
echo "  VST3 → $VST3_DIR/h-tune.vst3"
echo "  CLAP → $CLAP_DIR/h-tune.clap"
echo
echo "Abra o Ardour e procure \"H-Tune\" na lista de plugins da faixa de voz."
echo "Se não aparecer: Janela → Gerenciador de Plugins → Procurar novos plugins."
