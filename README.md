# H-Tune

**Correção de afinação vocal natural, para Linux.** Plugin LV2, VST3 e CLAP feito para o Ardour (funciona em outros programas também), com tom por trecho para músicas que modulam e um **editor de notas** para colocar cada nota no lugar.

Desenvolvido por Anderson Höfelmann **com ajuda de IA** (Claude, da Anthropic): o código foi escrito em conjunto com a IA, a partir das ideias, decisões e revisões do autor.

> [!WARNING]
> **Versão alfa (0.1.0-alfa), ainda não testada no Ardour.** O motor de áudio passou nos testes automáticos com voz sintética e o plugin foi testado num host LV2 de testes, mas **ainda não foi usado por ninguém numa sessão real do Ardour, com voz de verdade**. Pode ter falhas. Use em cópias dos seus projetos e conte o que encontrar em *Issues*.

*English below.*

![H-Tune](docs/h-tune.png)

## Por que outro corretor de afinação?

Os corretores livres costumam ser difíceis de usar ou soar robóticos. O H-Tune corrige **só o centro de cada nota**: o vibrato, os deslizes e o timbre da sua voz ficam como você cantou.

- **Natural:** mudança de altura por PSOLA (trabalha ciclo a ciclo da voz), que preserva o timbre. Sem correção, a saída é idêntica à entrada.
- **Tom por trecho:** cada trecho da música tem o seu tom e escala (maior, menor, pentatônica ou cromática). O plugin acompanha o compasso do Ardour e troca de tom sozinho. "Detectar pela gravação" sugere o tom a partir do que você cantou.
- **Simples:** dois botões (Correção e Naturalidade), "Manter vibrato", presets e "Ouvir o original" para comparar.
- **Editor de notas** (inspirado no Melodyne): analise a faixa e as notas aparecem como blocos sobre um teclado, alinhadas aos compassos. Arraste um bloco para mudar a nota, ajuste volume, vibrato e transição de cada nota, divida notas, marque passagens como "mantidas" e use o **Afinar tudo** com **Centro** e **Oscilação** separados. Tudo fica salvo na sessão do Ardour.
- **Tempo e quantização:** a ferramenta **Tempo** adianta ou atrasa uma nota (até 150 ms) e a nota vizinha estica ou encurta junto, sem sobrepor nem deixar buraco e o botão **Quantizar** coloca todas as notas na grade (semínima, colcheia ou semicolcheia), com força ajustável, seguindo o andamento do Ardour.
- **Timbre (formantes):** deixe a voz mais clara ou mais escura sem mudar a nota, na voz toda (modo Automático) ou só numa nota (editor).
- **Telas de qualquer tamanho:** a janela pode ser redimensionada, do notebook ao monitor grande.

- **Junto com o [H-Chord](https://github.com/anderhofelmann/H-Chord):** depois de analisada no editor, cada voz envia as suas notas para o H-Chord, que reconhece os acordes cantados por um quarteto ou coro (com inversões) ou sugere acordes para uma melodia.

Medido com voz sintética (vogal "a" com vibrato, notas desafinadas de 15 a 38 cents): o erro médio cai de **27 cents para cerca de 3 cents**, abaixo do que o ouvido percebe (~5), com o vibrato e os formantes preservados.

> Voz solo (mono). Não corrige acordes. Atraso de ~33 ms, compensado automaticamente pelo Ardour.

## Telas

**Editor de notas** num monitor grande, depois de **Quantizar**: o contorno cinza mostra onde cada nota foi cantada. Trechos e atalhos à esquerda, a nota selecionada (com Timbre e Tempo) à direita, faixa de volume embaixo.

![Editor de notas](docs/editor.png)

| Editor numa janela menor | Modo Automático |
|---|---|
| ![Editor compacto](docs/editor-compacto.png) | ![Modo Automático](docs/h-tune.png) |

*Capturas da versão 0.1.0-alfa com uma voz sintética de teste. Laranja = fora do lugar, azul = no lugar; a linha cinza é a voz cantada e a branca, como vai sair.*

## Como usar o editor

1. Na faixa de voz, abra o H-Tune e vá na aba **Editor de notas**.
2. Clique em **Analisar a voz**, dê play na faixa do começo ao fim e clique em **Parar análise**.
3. As notas aparecem como blocos. Arraste para cima ou para baixo para mudar a nota (Ctrl = ajuste fino de 5 cents), ou use **Afinar tudo**.
4. Na faixa **Volume**, arraste o bloco para mudar o volume da nota (ou Shift + ↑↓).
5. Para mudar o tempo: escolha a ferramenta **Tempo** e arraste a nota para os lados, use os botões ±10 ms no painel da nota ou Alt + ← →. Para todas de uma vez, **Quantizar** → escolha a grade e a força → **Aplicar** (**Zerar tempos** desfaz).
6. **Timbre** no painel da nota: para a direita fica mais claro, para a esquerda mais escuro.
7. No modo editor o atraso sobe para ~193 ms (para poder adiantar notas); o Ardour compensa sozinho.
8. Edite a gravação no Ardour *antes* de analisar: as correções ficam presas à posição na música. Se mover a gravação depois, analise de novo.

## Instalar

**Jeito mais fácil: pacote .deb** (Ubuntu 20.04 em diante)

1. Na página [Releases](https://github.com/anderhofelmann/H-Tune/releases), baixe o `.deb` da sua máquina: `h-tune_…_amd64.deb` (Intel/AMD, a maioria) ou `h-tune_…_arm64.deb` (ARM).
2. Dê dois cliques no arquivo e escolha **Instalar** (o Ubuntu pede a sua senha). Se preferir o terminal, na pasta do arquivo:
   ```bash
   sudo apt install ./h-tune_0.1.0~alfa_amd64.deb
   ```
3. No Ardour, adicione **H-Tune** na faixa de voz. Se não aparecer: *Janela → Gerenciador de Plugins → Procurar novos plugins*.

Os plugins vão para `/usr/lib/lv2`, `/usr/lib/vst3` e `/usr/lib/clap`, onde o Ardour já procura. Para remover: no gerenciador de programas, ou `sudo apt remove h-tune`. Versões novas instalam por cima.

**Sem senha (só para o seu usuário):** baixe o `.tar.gz`, descompacte e rode `./instalar.sh` na pasta. Ele copia para `~/.lv2`, `~/.vst3` e `~/.clap`. Para remover: `./instalar.sh --remover`. Use um jeito ou o outro: com os dois, o plugin aparece duplicado no Ardour.

**Ardour em Flatpak:** o Flatpak só enxerga pastas liberadas para ele. Use o `.tar.gz` com `./instalar.sh` e rode uma vez:
`flatpak override --user --filesystem=~/.lv2:ro --filesystem=~/.vst3:ro --filesystem=~/.clap:ro org.ardour.Ardour`
O Ardour do Ubuntu Studio, do apt e do site ardour.org não precisa disso.

## Compilar a partir do código

```bash
sudo apt install build-essential pkg-config git libgl1-mesa-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev
git clone --recursive https://github.com/anderhofelmann/h-tune
cd h-tune
make test      # testes do motor de áudio
make           # plugins em bin/
./empacotar-deb.sh 0.1.0-alfa   # gera o .deb (opcional)
./instalar.sh
```

## Próximas etapas

- Testes com voz real no Ardour e ajustes finos de som.
- Esticar ou encurtar a duração de uma nota.

## Estrutura

- `src/HTuneDSP.hpp`: motor de áudio sem dependências (detecção YIN + PSOLA).
- `src/HTuneEditor.hpp`: análise gravada, divisão em notas e edições.
- `plugin/`: plugin e tela, com o [DPF](https://github.com/DISTRHO/DPF).
- `tests/`: testes com voz sintética e um mini-host LV2.

## Licença

GPL v3 ou posterior. © 2026 Anderson Höfelmann, desenvolvido com ajuda de IA (Claude, da Anthropic). Fontes: Inter (SIL OFL 1.1) e DejaVu (símbolos).

H-Tune é um projeto independente, sem relação com a Antares ou com a marca Auto-Tune®, nem com a Celemony (Melodyne®).

---

## English

> **Alpha (0.1.0-alpha), not yet tested in a real Ardour session with a real voice.** Automated tests with synthetic voices pass; expect bugs. Please report issues.

**Natural vocal pitch correction for Linux** (LV2, VST3, CLAP), designed for Ardour. It corrects only the *center* of each note, so vibrato, slides and the singer's timbre are kept (PSOLA pitch shifting). Each song section can have its own key and scale, following Ardour's bar position, which suits songs that modulate. A Melodyne-inspired **note editor** shows the analysed notes as blocks you can drag, with per-note volume, vibrato, transition, timbre (formant) and timing, plus a **Quantize** button that snaps notes to the grid. Developed by Anderson Höfelmann **with the help of AI** (Claude, by Anthropic).

Install: download the package for your CPU from *Releases*, run `./instalar.sh` (installs to `~/.lv2`, `~/.vst3`, `~/.clap`). Build from source: `make test && make`. License: GPL-3.0-or-later. Independent project, not affiliated with Antares (Auto-Tune®) or Celemony (Melodyne®).
