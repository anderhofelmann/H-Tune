/*
 * H-Tune — correção de afinação vocal
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Parte de áudio do plugin: liga o motor (src/HTuneDSP.hpp) ao Ardour.
 */
#include "DistrhoPlugin.hpp"
#include "HTuneShared.hpp"

#include <atomic>
#include <mutex>

START_NAMESPACE_DISTRHO

using namespace htune;

class HTunePlugin : public Plugin {
public:
    HTunePlugin()
        : Plugin(kParamCount, 4 /* presets */, 1 /* estado: trechos */)
    {
        values[kAmount] = 80.f;
        values[kNaturalness] = 65.f;
        values[kKeepVibrato] = 1.f;
        engine.prepare(getSampleRate());
        applySections("1:0:0");
        setLatency(uint32_t(engine.latency()));
    }

protected:
    // ── informações ──
    const char* getLabel() const override { return "H-Tune"; }
    const char* getDescription() const override
    {
        return "Correção de afinação vocal natural, com tom por trecho. Voz solo (mono).";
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

    void initState(uint32_t, State& state) override
    {
        state.key = "sections";
        state.label = "Trechos e tons";
        state.defaultValue = "1:0:0";
        state.hints = kStateIsHostWritable;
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
        return String();
    }

    void setState(const char* key, const char* value) override
    {
        if (std::strcmp(key, "sections") == 0)
            applySections(value);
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
        engine.prepare(getSampleRate());
        engine.setSections(sections, nSections);
        setLatency(uint32_t(engine.latency()));
    }

    void run(const float** inputs, float** outputs, uint32_t frames) override
    {
        takePendingSections();

        const TimePosition& tp = getTimePosition();
        int bar = 1;
        if (tp.bbt.valid)
            bar = tp.bbt.bar;
        engine.setBar(bar);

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
    void takePendingSections()
    {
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
    float values[kParamCount] = {};
    Section sections[kMaxSections], pendSections[kMaxSections];
    int nSections = 1, pendN = 1;
    std::atomic<bool> pendingSections{false};
    std::string sectionsText;
    mutable std::mutex textLock;
    int histCounter = 0;

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HTunePlugin)
};

Plugin* createPlugin()
{
    return new HTunePlugin();
}

END_NAMESPACE_DISTRHO
