# H-Tune

**Correção de afinação vocal natural, para Linux.** Plugin LV2, VST3 e CLAP feito para o Ardour (funciona em outros programas também), com tom por trecho para músicas que modulam.

> [!WARNING]
> **Versão alfa (0.1.0-alfa), ainda não testada no Ardour.** O motor de áudio passou nos testes automáticos com voz sintética e o plugin foi testado num host LV2 de testes, mas **ainda não foi usado por ninguém numa sessão real do Ardour, com voz de verdade**. Pode ter falhas. Use em cópias dos seus projetos e conte o que encontrar em *Issues*.

*English below.*

![H-Tune](docs/h-tune.png)

## Por que outro corretor de afinação?

Os corretores livres costumam ser difíceis de usar ou soar robóticos. O H-Tune corrige **só o centro de cada nota**: o vibrato, os deslizes e o timbre da sua voz ficam como você cantou.

- **Natural:** mudança de altura por PSOLA (trabalha ciclo a ciclo da voz), que preserva o timbre. Sem correção, a saída é idêntica à entrada.
- **Tom por trecho:** cada trecho da música tem o seu tom e escala (maior, menor, pentatônica ou cromática). O plugin acompanha o compasso do Ardour e troca de tom sozinho. "Detectar pela gravação" sugere o tom a partir do que você cantou.
- **Simples:** dois botões (Correção e Naturalidade), "Manter vibrato", presets e "Ouvir o original" para comparar.
- **Telas de qualquer tamanho:** a janela pode ser redimensionada, do notebook ao monitor grande.

Medido com voz sintética (vogal "a" com vibrato, notas desafinadas de 15 a 38 cents): o erro médio cai de **27 cents para cerca de 3 cents**, abaixo do que o ouvido percebe (~5), com o vibrato e os formantes preservados.

> Voz solo (mono). Não corrige acordes. Atraso de ~33 ms, compensado automaticamente pelo Ardour.

## Telas

| Tom por trecho: cada parte da música com o seu tom | Presets prontos |
|---|---|
| ![Mudança de tom](docs/mudanca-de-tom.png) | ![Presets](docs/presets.png) |

A janela pode ser redimensionada e tudo cresce junto, nítido em monitores grandes:

![Janela grande](docs/janela-grande.png)

*Capturas da versão 0.1.0-alfa tocando uma voz sintética de teste.*

## Instalar

1. Baixe o pacote da sua máquina na página [Releases](https://github.com/anderhofelmann/h-tune/releases): `linux-x86_64` (Intel/AMD) ou `linux-aarch64` (ARM). Funciona do Ubuntu 20.04 em diante.
2. Descompacte, abra um terminal na pasta e rode `./instalar.sh`. Ele copia para `~/.lv2`, `~/.vst3` e `~/.clap`, sem senha.
3. No Ardour, adicione **H-Tune** na faixa de voz. Se não aparecer: *Janela → Gerenciador de Plugins → Procurar novos plugins*.

Para remover: `./instalar.sh --remover`.

**Ardour em Flatpak:** o Flatpak só enxerga pastas liberadas para ele. Normalmente isto resolve (rode uma vez):
`flatpak override --user --filesystem=~/.lv2:ro --filesystem=~/.vst3:ro --filesystem=~/.clap:ro org.ardour.Ardour`
Se ainda assim não aparecer, abra um aviso em *Issues*. O Ardour do site ardour.org, do apt e do Ubuntu Studio não precisa disso.

## Compilar a partir do código

```bash
sudo apt install build-essential pkg-config git libgl1-mesa-dev libx11-dev libxext-dev libxrandr-dev libxcursor-dev
git clone --recursive https://github.com/anderhofelmann/h-tune
cd h-tune
make test      # testes do motor de áudio
make           # plugins em bin/
./instalar.sh
```

## Próximas etapas

- **Editor de notas** (inspirado no Melodyne): notas em blocos para arrastar, volume por nota, faixa de tons por trecho, "Afinar tudo" com centro e oscilação separados.
- Presets e acabamento.

## Estrutura

- `src/HTuneDSP.hpp`: motor de áudio sem dependências (detecção YIN + PSOLA).
- `plugin/`: plugin e tela, com o [DPF](https://github.com/DISTRHO/DPF).
- `tests/`: testes com voz sintética e um mini-host LV2.

## Licença

GPL v3 ou posterior. © 2026 Anderson Höfelmann. Fontes: Inter (SIL OFL 1.1) e DejaVu (símbolos).

H-Tune é um projeto independente, sem relação com a Antares ou com a marca Auto-Tune®, nem com a Celemony (Melodyne®).

---

## English

> **Alpha (0.1.0-alpha), not yet tested in a real Ardour session with a real voice.** Automated tests with synthetic voices pass; expect bugs. Please report issues.

**Natural vocal pitch correction for Linux** (LV2, VST3, CLAP), designed for Ardour. It corrects only the *center* of each note, so vibrato, slides and the singer's timbre are kept (PSOLA pitch shifting). Each song section can have its own key and scale, following Ardour's bar position, which suits songs that modulate.

Install: download the package for your CPU from *Releases*, run `./instalar.sh` (installs to `~/.lv2`, `~/.vst3`, `~/.clap`). Build from source: `make test && make`. License: GPL-3.0-or-later. Independent project, not affiliated with Antares (Auto-Tune®) or Celemony (Melodyne®).
