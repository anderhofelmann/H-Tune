/*
 * H-Tune — definições comuns entre o áudio e a tela
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <cstdio>
#include <string>
#include <vector>

#include "../src/HTuneDSP.hpp"

namespace htune {

enum Param {
    kAmount = 0,        // Correção (0–100 %)
    kNaturalness,       // Naturalidade (0–100 %)
    kKeepVibrato,       // Manter vibrato
    kListenOriginal,    // Ouvir o original (comparar)
    kHistSection,       // trecho cujo histograma a tela quer ver (oculto)
    kAnalyze,           // gravar a análise da voz (editor)
    kEditorMode,        // 0 = Automático, 1 = Editor de notas
    kFormant,           // Timbre da voz (semitons, −6 a +6)
    kOutDetected,       // nota cantada (MIDI, 0 = nenhuma)
    kOutTarget,         // nota de destino (MIDI)
    kOutResult,         // altura que sai depois da correção (MIDI)
    kOutVoiced,         // há voz agora
    kOutSection,        // trecho tocando
    kOutBar,            // compasso atual
    kOutHist0,          // 12 valores: notas cantadas no trecho pedido
    kParamCount = kOutHist0 + 12
};

static constexpr int kMaxNotes = 8000;

static const char* const kKeyNames[12] = {"Dó", "Dó♯", "Ré", "Mi♭", "Mi", "Fá", "Fá♯", "Sol", "Lá♭", "Lá", "Si♭", "Si"};
static const char* const kScaleNames[kScaleCount] = {"Maior", "Menor", "Pentatônica", "Cromática"};

inline std::string sectionsToString(const std::vector<Section>& v)
{
    std::string s;
    char buf[48];
    for (const Section& x : v) {
        std::snprintf(buf, sizeof buf, "%s%d:%d:%d", s.empty() ? "" : ";", x.bar, x.key, x.scale);
        s += buf;
    }
    return s;
}

inline std::vector<Section> sectionsFromString(const char* text)
{
    Section tmp[kMaxSections];
    const int n = parseSections(text, tmp, kMaxSections);
    return std::vector<Section>(tmp, tmp + n);
}

inline std::string sectionName(const Section& s)
{
    std::string n = kKeyNames[s.key];
    if (s.scale == kScaleMinor) n += " menor";
    else if (s.scale == kScaleMajor) n += " maior";
    else if (s.scale == kScalePentatonic) n += " pentatônica";
    else n += " (cromática)";
    return n;
}

} // namespace htune
