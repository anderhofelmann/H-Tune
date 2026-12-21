#!/bin/bash
# Gera o pacote .deb a partir dos plugins compilados em bin/.
#   ./empacotar-deb.sh VERSAO [ARQUITETURA]
#   ex.: ./empacotar-deb.sh 0.1.0-alfa amd64
# O pacote instala os plugins nas pastas do sistema (/usr/lib/lv2, /usr/lib/vst3,
# /usr/lib/clap), onde o Ardour já procura. Instale com dois cliques no arquivo,
# ou no terminal: sudo apt install ./ARQUIVO.deb
set -e
cd "$(dirname "$0")"

NOME="h-tune"
TITULO="H-Tune"
RESUMO="correção de afinação vocal natural"
DESCRICAO="Corrige só o centro de cada nota cantada, mantendo vibrato, deslizes e timbre (PSOLA). Tom por trecho, para músicas que modulam, e um editor de notas inspirado no Melodyne: arrastar notas, volume, timbre, tempo e quantizar."

VERSAO="${1:?informe a versão, ex.: 0.1.0-alfa}"
ARQ="${2:-$(dpkg --print-architecture)}"
# versões alfa/beta vêm antes da versão final para o apt (0.1.0~alfa < 0.1.0)
VDEB="$(echo "${VERSAO#v}" | sed -E 's/-(alfa|alpha|beta|rc)/~\1/; s/-/./g')"

[ -d "bin/$NOME.lv2" ] || { echo "Compile antes: make"; exit 1; }

RAIZ="$(mktemp -d)"
trap 'rm -rf "$RAIZ"' EXIT
install -d "$RAIZ/DEBIAN" "$RAIZ/usr/lib/lv2" "$RAIZ/usr/lib/vst3" "$RAIZ/usr/lib/clap" "$RAIZ/usr/share/doc/$NOME"
cp -r "bin/$NOME.lv2" "$RAIZ/usr/lib/lv2/"
cp -r "bin/$NOME.vst3" "$RAIZ/usr/lib/vst3/"
cp "bin/$NOME.clap" "$RAIZ/usr/lib/clap/"
cp LEIA-ME.txt README.md "$RAIZ/usr/share/doc/$NOME/"
cat > "$RAIZ/usr/share/doc/$NOME/copyright" <<COPY
Format: https://www.debian.org/doc/packaging-manuals/copyright-format/1.0/
Upstream-Name: $TITULO
Source: https://github.com/anderhofelmann/$TITULO

Files: *
Copyright: 2026 Anderson Höfelmann
License: GPL-3.0-or-later
 Veja /usr/share/common-licenses/GPL-3.
 Desenvolvido com ajuda de IA (Claude, da Anthropic).

Files: dpf/*
Copyright: Filipe Coelho e colaboradores
License: ISC

Files: src/fonts/*
Copyright: Rasmus Andersson (Inter); Bitstream e DejaVu (DejaVu Sans)
License: OFL-1.1 e Bitstream Vera
COPY
find "$RAIZ/usr" -type d -exec chmod 755 {} +
find "$RAIZ/usr" -type f -exec chmod 644 {} +
find "$RAIZ/usr/lib" -name '*.so' -exec chmod 755 {} +
find "$RAIZ/usr/lib" -name '*.clap' -exec chmod 755 {} +

TAM=$(du -sk "$RAIZ/usr" | cut -f1)
cat > "$RAIZ/DEBIAN/control" <<CTRL
Package: $NOME
Version: $VDEB
Section: sound
Priority: optional
Architecture: $ARQ
Depends: libc6 (>= 2.29), libgl1, libx11-6, libxcursor1, libxext6, libxrandr2
Installed-Size: $TAM
Maintainer: Anderson Höfelmann <anderhofelmann@users.noreply.github.com>
Homepage: https://github.com/anderhofelmann/$TITULO
Description: $RESUMO
$(echo "$DESCRICAO" | fold -s -w 78 | sed "s/ *$//; s/^/ /")
 .
 Plugins LV2, VST3 e CLAP. Desenvolvido por Anderson Höfelmann com ajuda
 de IA (Claude, da Anthropic). Versão alfa: use em cópias dos seus projetos.
CTRL
# depois de instalar: lembra de remover a cópia antiga da pasta pessoal, se houver
cat > "$RAIZ/DEBIAN/postinst" <<POST
#!/bin/sh
set -e
echo "$TITULO instalado em /usr/lib/lv2, /usr/lib/vst3 e /usr/lib/clap."
echo "Se você tinha instalado antes com ./instalar.sh, remova aquela cópia:"
echo "  ./instalar.sh --remover   (ou apague ~/.lv2/$NOME.lv2 e ~/.vst3/$NOME.vst3)"
exit 0
POST
chmod 755 "$RAIZ/DEBIAN/postinst"

# nome do arquivo sem "~" (o GitHub troca "~" por "." ao publicar)
SAIDA="${NOME}_${VERSAO#v}_${ARQ}.deb"
dpkg-deb --root-owner-group --build "$RAIZ" "$SAIDA" >/dev/null
echo "$SAIDA"
