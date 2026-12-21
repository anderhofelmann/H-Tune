/*
 * H-Tune — correção de afinação vocal
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Parte de áudio do plugin: liga o motor (src/HTuneDSP.hpp) ao Ardour.
 * A tela também inclui este cabeçalho, para ler a análise da voz diretamente.
 */
#pragma once

#include "DistrhoPlugin.hpp"
#include "HTuneShared.hpp"

#include <atomic>
#include <mutex>

START_NAMESPACE_DISTRHO

using namespace htune;

class HTunePlugin : public Plugin {
public:
    HTunePlugin()
        : Plugin(kParamCount, 4 /* presets */, 4 /* estados: trechos, notas, análise, voz */)
    {
        values[kAmount] = 80.f;
        values[kNaturalness] = 65.f;
        values[kKeepVibrato] = 1.f;
        engine.prepare(getSampleRate());
        engine.analysis = &analysis;
        analysis.sampleRate = getSampleRate();
        notesA.resize(kMaxNotes); notesB.resize(kMaxNotes); pendNotes.resize(kMaxNotes);
        applySections("1:0:0");
        setLatency(uint32_t(engine.latency()));
    }

protected:
    // ── informações ──
    const char* getLabel() const override { return "H-Tune"; }
    const char* getDescription() const override
    {
        return "Correção de afinação vocal natural, com tom por trecho e editor de notas. Voz solo (mono). "
               "Desenvolvido por Anderson Höfelmann com ajuda de IA (Claude, da Anthropic).";
    }
    const char* getMaker() const override { return "Anderson Höfelmann"; }
    const char* getHomePage() const override { return "https://github.com/anderhofelmann/h-tune"; }
    const char* getLicense() const override { return "GPL-3.0-or-later"; }
    uint32_t getVersion() const override { return d_version(0, 1, 0); }

    void initAudioPort(bool input, uint32_t index, AudioPort& port) override
    {
        port.groupId = kPortGroupMono;
        Plugin::initAudioPort(input, index, port);
        port.name = input ? "Voz (entrada)" : "Voz (saída)";
        port.symbol = input ? "voz_in" : "voz_out";
    }

    void initParameter(uint32_t index, Parameter& p) override
    {
        p.hints = kParameterIsAutomatable;
        p.ranges.min = 0.f;
        p.ranges.max = 1.f;
        p.ranges.def = 0.f;
        switch (index) {
        case kAmount:
            p.name = "Correção"; p.symbol = "correcao"; p.unit = "%";
            p.ranges.max = 100.f; p.ranges.def = 80.f;
            break;
        case kNaturalness:
            p.name = "Naturalidade"; p.symbol = "naturalidade"; p.unit = "%";
            p.ranges.max = 100.f; p.ranges.def = 65.f;
            break;
        case kKeepVibrato:
            p.name = "Manter vibrato"; p.symbol = "manter_vibrato";
            p.hints |= kParameterIsBoolean | kParameterIsInteger; p.ranges.def = 1.f;
            break;
        case kListenOriginal:
            p.name = "Ouvir o original"; p.symbol = "ouvir_original";
            p.hints |= kParameterIsBoolean | kParameterIsInteger;
            break;
        case kHistSection:
            p.name = "Trecho analisado"; p.symbol = "trecho_analisado";
            p.hints = kParameterIsInteger | kParameterIsHidden; p.ranges.max = kMaxSections - 1;
            break;
        case kAnalyze:
            p.name = "Analisar a voz"; p.symbol = "analisar";
            p.hints = kParameterIsBoolean | kParameterIsInteger;
            break;
        case kEditorMode:
            p.name = "Modo editor"; p.symbol = "modo_editor";
            p.hints = kParameterIsAutomatable | kParameterIsBoolean | kParameterIsInteger;
            break;
        case kFormant:
            p.name = "Timbre da voz"; p.symbol = "timbre"; p.unit = "st";
            p.ranges.min = -6.f; p.ranges.max = 6.f; p.ranges.def = 0.f;
            break;
        case kOutDetected:
            p.name = "Nota cantada"; p.symbol = "nota_cantada";
            p.hints = kParameterIsOutput; p.ranges.max = 127.f;
            break;
        case kOutTarget:
            p.name = "Nota corrigida"; p.symbol = "nota_corrigida";
            p.hints = kParameterIsOutput; p.ranges.max = 127.f;
            break;
        case kOutResult:
            p.name = "Nota que sai"; p.symbol = "nota_saida";
            p.hints = kParameterIsOutput; p.ranges.max = 127.f;
            break;
        case kOutVoiced:
            p.name = "Voz detectada"; p.symbol = "voz_detectada";
            p.hints = kParameterIsOutput | kParameterIsBoolean;
            break;
        case kOutSection:
            p.name = "Trecho tocando"; p.symbol = "trecho_tocando";
            p.hints = kParameterIsOutput | kParameterIsInteger; p.ranges.max = kMaxSections - 1;
            break;
        case kOutBar:
            p.name = "Compasso"; p.symbol = "compasso";
            p.hints = kParameterIsOutput | kParameterIsInteger; p.ranges.max = 100000.f;
            break;
        default:
            if (index >= kOutHist0 && index < kOutHist0 + 12) {
                static const char* sym[12] = {"hist_do", "hist_dos", "hist_re", "hist_mib", "hist_mi", "hist_fa",
                                              "hist_fas", "hist_sol", "hist_lab", "hist_la", "hist_sib", "hist_si"};
                p.name = String("Histograma ") + kKeyNames[index - kOutHist0];
                p.symbol = sym[index - kOutHist0];
                p.hints = kParameterIsOutput; p.ranges.max = 1.f;
            }
            break;
        }
    }

    void initProgramName(uint32_t index, String& name) override
    {
        static const char* names[4] = {"Afinado e natural", "Só um toque", "Correção firme", "Efeito robô"};
        name = names[index];
    }

    void loadProgram(uint32_t index) override
    {
        static const float preset[4][3] = {{80, 65, 1}, {50, 85, 1}, {100, 35, 1}, {100, 0, 0}};
        values[kAmount] = preset[index][0];
        values[kNaturalness] = preset[index][1];
        values[kKeepVibrato] = preset[index][2];
    }

    void initState(uint32_t index, State& state) override
    {
        state.hints = kStateIsHostWritable;
        if (index == 0) { state.key = "sections"; state.label = "Trechos e tons"; state.defaultValue = "1:0:0"; }
        else if (index == 1) { state.key = "notes"; state.label = "Notas editadas"; state.defaultValue = ""; }
        else if (index == 2) { state.key = "analysis"; state.label = "Análise da voz"; state.defaultValue = ""; state.hints = kStateIsHostReadable; }
        else { state.key = "voz"; state.label = "Identificação da voz (para o H-Chord)"; state.defaultValue = ""; }
    }

    // ── valores ──
    float getParameterValue(uint32_t index) const override { return values[index]; }
    void setParameterValue(uint32_t index, float value) override
    {
        if (index < kOutDetected) values[index] = value;
    }

    String getState(const char* key) const override
    {
        if (std::strcmp(key, "sections") == 0) {
            std::lock_guard<std::mutex> g(textLock);
            return String(sectionsText.c_str());
        }
        if (std::strcmp(key, "notes") == 0) {
            std::lock_guard<std::mutex> g(textLock);
            return String(notesText.c_str());
        }
        if (std::strcmp(key, "analysis") == 0)
            return analysis.size() > 0 ? String(analysis.encode().c_str()) : String();
        if (std::strcmp(key, "voz") == 0) {
            std::lock_guard<std::mutex> g(textLock);
            return String(voiceId.c_str());
        }
        return String();
    }

    void setState(const char* key, const char* value) override
    {
        if (std::strcmp(key, "sections") == 0)
            applySections(value);
        else if (std::strcmp(key, "notes") == 0)
            applyNotes(value);
        else if (std::strcmp(key, "analysis") == 0 && value && *value)
            analysis.decode(value); // sessão sendo aberta
        else if (std::strcmp(key, "voz") == 0) {
            std::lock_guard<std::mutex> g(textLock);
            voiceId = value ? value : "";
        }
    }

    // ── áudio ──
    void activate() override
    {
        takePendingSections();
        engine.prepare(getSampleRate());
        engine.setSections(sections, nSections);
        setLatency(uint32_t(engine.latency()));
    }

    void sampleRateChanged(double) override
    {
        analysis.sampleRate = getSampleRate();
        engine.prepare(getSampleRate());
        engine.setSections(sections, nSections);
        setLatency(uint32_t(engine.latency()));
    }

    void run(const float** inputs, float** outputs, uint32_t frames) override
    {
        takePendingSections();

        const TimePosition& tp = getTimePosition();
        int bar = 1;
        if (tp.bbt.valid) {
            bar = tp.bbt.bar;
            // andamento da música: para desenhar compassos no editor
            if (tp.bbt.beatsPerMinute > 1 && tp.bbt.beatsPerBar > 0) {
                const double spb = 60.0 / tp.bbt.beatsPerMinute * getSampleRate();
                const double beats = (tp.bbt.bar - 1) * double(tp.bbt.beatsPerBar) + (tp.bbt.beat - 1)
                                   + (tp.bbt.ticksPerBeat > 0 ? tp.bbt.tick / tp.bbt.ticksPerBeat : 0.0);
                analysis.bpm = tp.bbt.beatsPerMinute;
                analysis.beatsPerBar = double(tp.bbt.beatsPerBar);
                analysis.bar1Frame = double(tp.frame) - beats * spb;
                analysis.tempoFromHost = true;
            }
        }
        engine.setBar(bar);
        engine.setTimeline(tp.playing, int64_t(tp.frame));
        playhead.store(int64_t(tp.frame), std::memory_order_relaxed);
        isPlaying.store(tp.playing, std::memory_order_relaxed);

        // editor: gravar a análise (ligar = começa do zero) e corrigir pelas notas
        const bool wantAnalyze = values[kAnalyze] > 0.5f;
        if (wantAnalyze && !wasAnalyzing) analysis.clear();
        wasAnalyzing = wantAnalyze;
        engine.analyzing = wantAnalyze;
        analysis.recording = wantAnalyze && tp.playing;
        engine.editorMode = values[kEditorMode] > 0.5f;
        engine.formant = values[kFormant];
        // no editor o atraso sobe (para poder adiantar notas); o Ardour compensa
        const int before = engine.latency();
        engine.setEditorLatency(engine.editorMode);
        if (engine.latency() != before) setLatency(uint32_t(engine.latency()));
        engine.notes = activeNotes->data();
        engine.nNotes = nActiveNotes;

        engine.amount = values[kAmount] / 100.f;
        engine.naturalness = values[kNaturalness] / 100.f;
        engine.keepVibrato = values[kKeepVibrato] > 0.5f;
        engine.listenOriginal = values[kListenOriginal] > 0.5f;

        engine.process(inputs[0], outputs[0], int(frames));

        values[kOutVoiced] = engine.outVoiced ? 1.f : 0.f;
        values[kOutDetected] = engine.outVoiced ? engine.outDetMidi : 0.f;
        values[kOutTarget] = engine.outVoiced ? engine.outTgtMidi : 0.f;
        values[kOutResult] = engine.outVoiced ? engine.outDetMidi + engine.outShift : 0.f;
        values[kOutSection] = float(engine.outSection);
        values[kOutBar] = float(bar);

        // histograma do trecho que a tela está olhando (para "Detectar pela gravação")
        if (++histCounter >= 16) {
            histCounter = 0;
            const int si = std::min(std::max(int(values[kHistSection]), 0), nSections - 1);
            const int from = sections[si].bar, to = si + 1 < nSections ? sections[si + 1].bar - 1 : kMaxBars;
            float h[12];
            engine.histogram(from, to, h);
            float mx = 0;
            for (float v : h) mx = std::max(mx, v);
            for (int k = 0; k < 12; ++k)
                values[kOutHist0 + k] = mx > 0 ? h[k] / mx : 0.f;
        }
    }

private:
public:
    // a tela lê estes dados diretamente (DISTRHO_PLUGIN_WANT_DIRECT_ACCESS)
    Analysis& getAnalysis() { return analysis; }
    int64_t getPlayhead() const { return playhead.load(std::memory_order_relaxed); }
    bool getIsPlaying() const { return isPlaying.load(std::memory_order_relaxed); }

private:
    void applyNotes(const char* text)
    {
        std::lock_guard<std::mutex> lk(notesLock); // o áudio só copia quando consegue esta trava
        const int n = parseNotes(text ? text : "", pendNotes.data(), kMaxNotes);
        {
            std::lock_guard<std::mutex> g(textLock);
            notesText = text ? text : "";
        }
        pendNCount = n;
        pendingNotes.store(true, std::memory_order_release);
    }

    void takePendingSections()
    {
        if (pendingNotes.load(std::memory_order_acquire) && notesLock.try_lock()) {
            pendingNotes.store(false, std::memory_order_relaxed);
            // troca de lista sem alocar: copia para a lista que o áudio não está usando
            std::vector<EditNote>* spare = activeNotes == &notesA ? &notesB : &notesA;
            std::copy(pendNotes.begin(), pendNotes.begin() + pendNCount, spare->begin());
            nActiveNotes = 0;
            activeNotes = spare;
            nActiveNotes = pendNCount;
            notesLock.unlock();
        }
        if (pendingSections.exchange(false, std::memory_order_acquire)) {
            std::copy(pendSections, pendSections + pendN, sections);
            nSections = pendN;
            engine.setSections(sections, nSections);
        }
    }

    void applySections(const char* text)
    {
        Section tmp[kMaxSections];
        const int n = parseSections(text, tmp, kMaxSections);
        {
            std::lock_guard<std::mutex> g(textLock);
            sectionsText = sectionsToString(std::vector<Section>(tmp, tmp + n));
        }
        // a lista usada pelo áudio só muda entre dois blocos de áudio (em run())
        std::copy(tmp, tmp + n, pendSections);
        pendN = n;
        pendingSections.store(true, std::memory_order_release);
    }

    Engine engine;
    Analysis analysis;
    std::vector<EditNote> notesA, notesB, pendNotes;
    std::vector<EditNote>* activeNotes = &notesA;
    int nActiveNotes = 0, pendNCount = 0;
    std::atomic<bool> pendingNotes{false};
    std::mutex notesLock;
    std::string notesText;
    std::string voiceId; // identificação desta voz no H-Chord (salva na sessão)
    bool wasAnalyzing = false;
    std::atomic<int64_t> playhead{0};
    std::atomic<bool> isPlaying{false};
    float values[kParamCount] = {};
    Section sections[kMaxSections], pendSections[kMaxSections];
    int nSections = 1, pendN = 1;
    std::atomic<bool> pendingSections{false};
    std::string sectionsText;
    mutable std::mutex textLock;
    int histCounter = 0;

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HTunePlugin)
};

END_NAMESPACE_DISTRHO
