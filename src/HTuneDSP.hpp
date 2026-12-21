/*
 * H-Tune — correção de afinação vocal
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Motor de áudio, sem dependências: detecção de altura (YIN) e mudança de
 * altura por PSOLA (sobreposição de ciclos da voz), que preserva o timbre.
 * Tudo aqui é seguro para tempo real: nada aloca memória depois de prepare().
 */
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>

#include "HTuneEditor.hpp"

namespace htune {

// ───────────────────────────── escalas e trechos ─────────────────────────────

enum Scale { kScaleMajor = 0, kScaleMinor = 1, kScalePentatonic = 2, kScaleChromatic = 3, kScaleCount };

// máscara de 12 bits: quais classes de nota (0 = Dó) são permitidas
inline uint16_t scaleMask(int key, int scale)
{
    static const int major[] = {0, 2, 4, 5, 7, 9, 11};
    static const int minor[] = {0, 2, 3, 5, 7, 8, 10};
    static const int penta[] = {0, 2, 4, 7, 9};
    const int* steps = major;
    int count = 7;
    switch (scale) {
    case kScaleMinor: steps = minor; break;
    case kScalePentatonic: steps = penta; count = 5; break;
    case kScaleChromatic: return 0x0FFF;
    default: break;
    }
    uint16_t mask = 0;
    for (int i = 0; i < count; ++i)
        mask |= uint16_t(1u << ((key + steps[i]) % 12));
    return mask;
}

struct Section {
    int bar;   // compasso onde o trecho começa (o primeiro é 1)
    int key;   // 0 = Dó ... 11 = Si
    int scale;
    Section(int b = 1, int k = 0, int s = kScaleMajor) : bar(b), key(k), scale(s) {}
};

static constexpr int kMaxSections = 64;
static constexpr int kMaxBars = 2048;

// "1:9:1;17:0:0" → trechos (compasso:tom:escala), em ordem de compasso
inline int parseSections(const char* text, Section* out, int maxCount)
{
    int n = 0;
    const char* p = text;
    while (p && *p && n < maxCount) {
        int bar = 0, key = 0, scale = 0, used = 0;
        if (std::sscanf(p, "%d:%d:%d%n", &bar, &key, &scale, &used) != 3)
            break;
        if (bar >= 1 && key >= 0 && key < 12 && scale >= 0 && scale < kScaleCount)
            out[n++] = Section{bar, key, scale};
        p += used;
        while (*p == ';' || *p == ' ')
            ++p;
    }
    std::sort(out, out + n, [](const Section& a, const Section& b) { return a.bar < b.bar; });
    if (n == 0) {
        out[0] = Section{};
        n = 1;
    }
    out[0].bar = 1; // o primeiro trecho sempre cobre o começo da música
    return n;
}

inline int sectionForBar(const Section* s, int count, int bar)
{
    int idx = 0;
    for (int i = 0; i < count; ++i)
        if (s[i].bar <= bar)
            idx = i;
    return idx;
}

// Krumhansl-Kessler: perfis de tom maior e menor
inline void detectKey(const float hist[12], int& key, int& scale)
{
    static const float maj[12] = {6.35f, 2.23f, 3.48f, 2.33f, 4.38f, 4.09f, 2.52f, 5.19f, 2.39f, 3.66f, 2.29f, 2.88f};
    static const float min[12] = {6.33f, 2.68f, 3.52f, 5.38f, 2.60f, 3.53f, 2.54f, 4.75f, 3.98f, 2.69f, 3.34f, 3.17f};
    auto corr = [&](const float* prof, int k) {
        float mx = 0, mp = 0;
        for (int i = 0; i < 12; ++i) { mx += hist[i]; mp += prof[i]; }
        mx /= 12; mp /= 12;
        float num = 0, dx = 0, dp = 0;
        for (int i = 0; i < 12; ++i) {
            const float a = hist[(i + k) % 12] - mx, b = prof[i] - mp;
            num += a * b; dx += a * a; dp += b * b;
        }
        return (dx > 0 && dp > 0) ? num / std::sqrt(dx * dp) : -1.f;
    };
    float best = -2.f;
    key = 0; scale = kScaleMajor;
    for (int k = 0; k < 12; ++k) {
        const float a = corr(maj, k), b = corr(min, k);
        if (a > best) { best = a; key = k; scale = kScaleMajor; }
        if (b > best) { best = b; key = k; scale = kScaleMinor; }
    }
}

// ───────────────────────────── utilidades ─────────────────────────────

inline float freqToMidi(float f) { return 69.f + 12.f * std::log2(f / 440.f); }

struct Biquad { // passa-baixa (RBJ) para a decimação do detector
    float b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0, z1 = 0, z2 = 0;
    void lowpass(double sr, double fc, double q)
    {
        const double w = 2 * M_PI * fc / sr, c = std::cos(w), al = std::sin(w) / (2 * q), a0 = 1 + al;
        b0 = float((1 - c) / 2 / a0); b1 = float((1 - c) / a0); b2 = b0;
        a1 = float(-2 * c / a0); a2 = float((1 - al) / a0);
        z1 = z2 = 0;
    }
    float run(float x)
    {
        const float y = b0 * x + z1;
        z1 = b1 * x - a1 * y + z2;
        z2 = b2 * x - a2 * y;
        return y;
    }
};

// ───────────────────────────── motor ─────────────────────────────

class Engine {
public:
    // limites da voz (Hz): cobre de baixo profundo a soprano
    static constexpr float kMinFreq = 75.f;
    static constexpr float kMaxFreq = 1100.f;

    void prepare(double sampleRate)
    {
        sr = sampleRate;
        decim = std::max(1, int(sr / 16000.0));
        decRate = sr / decim;
        maxPeriod = int(std::ceil(sr / kMinFreq));
        lookIn = int(1.5 * maxPeriod) + 4;
        latencyFrames = lookIn + maxPeriod;

        size = 1;
        while (size < size_t(8 * (latencyFrames + maxPeriod) + 4096))
            size <<= 1;
        mask = size - 1;
        inBuf.assign(size, 0.f);
        acc.assign(size, 0.f);
        wsum.assign(size, 0.f);

        decN = int(std::ceil(2.2 * decRate / kMinFreq)); // janela do detector (≈ 2 períodos do grave)
        decSize = 1;
        while (decSize < size_t(4 * decN)) decSize <<= 1;
        decMask = decSize - 1;
        decBuf.assign(decSize, 0.f);
        yinD.assign(decN / 2 + 2, 0.f);
        hopDec = std::max(1, int(decRate * 0.004)); // uma estimativa a cada 4 ms

        gainCoef = float(1.0 - std::exp(-1.0 / (0.01 * sr)));
        aaf1.lowpass(sr, decRate * 0.42, 0.54);
        aaf2.lowpass(sr, decRate * 0.42, 1.31);

        marks.assign(4096, 0.0);
        est.assign(1024, Estimate{});
        hann.resize(4097);
        for (int i = 0; i <= 4096; ++i)
            hann[i] = 0.5f - 0.5f * std::cos(2.0 * M_PI * i / 4096.0);
        hist.assign(size_t(kMaxBars) * 12, 0.f);
        reset();
    }

    void reset()
    {
        std::fill(inBuf.begin(), inBuf.end(), 0.f);
        std::fill(acc.begin(), acc.end(), 0.f);
        std::fill(wsum.begin(), wsum.end(), 0.f);
        std::fill(decBuf.begin(), decBuf.end(), 0.f);
        w = 0; dw = 0; decCount = 0; hopCount = 0;
        markHead = markTail = 0; lastMarkVoiced = false;
        estHead = 0; estCount = 0;
        nextSyn = double(int(sr / 150.0)); prevSyn = 0;
        lastSynTime = 0;
        corr = 0; centerMidi = -1; targetMidi = -1; lastVoiced = false;
        outDetMidi = outTgtMidi = 0; outVoiced = false;
    }

    int latency() const { return latencyFrames; }

    // ── editor de notas ──
    Analysis* analysis = nullptr;   // onde a análise é gravada (dono: o plugin)
    bool analyzing = false;         // gravar a análise enquanto a música toca
    bool editorMode = false;        // corrigir pelas notas editadas (em vez do automático)
    const EditNote* notes = nullptr;
    int nNotes = 0;
    // posição da música no início deste bloco de áudio (amostras)
    void setTimeline(bool isPlaying, int64_t frameAtBlockStart)
    {
        playing = isPlaying;
        offset = frameAtBlockStart - w;
    }

    // parâmetros
    float amount = 0.8f;       // 0..1 quanto puxa para a nota
    float naturalness = 0.65f; // 0..1 deixa os deslizes
    bool keepVibrato = true;
    bool listenOriginal = false;
    float formant = 0.f;        // timbre global (semitons)

    // no editor: atraso extra para poder adiantar notas (até 160 ms)
    void setEditorLatency(bool on)
    {
        const int want = on ? int(0.16 * sr) : 0;
        if (want == extraLook) return;
        extraLook = want;
        latencyFrames = lookIn + extraLook + maxPeriod;
    }

    void setSections(const Section* s, int count)
    {
        nSections = std::min(count, kMaxSections);
        std::copy(s, s + nSections, sections);
    }
    void setBar(int bar) { curBar = std::max(1, bar); }

    // saídas para a tela
    float outDetMidi = 0, outTgtMidi = 0, outShift = 0;
    bool outVoiced = false;
    int outSection = 0;

    // histograma das notas cantadas num intervalo de compassos (para detectar o tom)
    void histogram(int barFrom, int barTo, float out12[12]) const
    {
        std::fill(out12, out12 + 12, 0.f);
        barFrom = std::max(1, barFrom); barTo = std::min(kMaxBars, barTo);
        for (int b = barFrom; b <= barTo; ++b)
            for (int k = 0; k < 12; ++k)
                out12[k] += hist[size_t(b - 1) * 12 + k];
    }
    void clearHistogram() { std::fill(hist.begin(), hist.end(), 0.f); }

    void process(const float* in, float* out, int n)
    {
        for (int i = 0; i < n; ++i) {
            const float x = in[i];
            inBuf[w & mask] = x;

            // detector: decima e roda o YIN a cada passo
            const float lp = aaf2.run(aaf1.run(x));
            if (++decCount >= decim) {
                decCount = 0;
                decBuf[dw & decMask] = lp;
                ++dw;
                if (++hopCount >= hopDec && dw >= int64_t(decN)) {
                    hopCount = 0;
                    runDetector();
                }
            }
            ++w;

            extendMarks();
            while (nextSyn <= double(w - lookIn - extraLook))
                placeGrain();

            const int64_t r = w - 1 - latencyFrames; // saída = entrada atrasada exatamente latencyFrames
            float y = 0.f;
            if (r >= 0) {
                const size_t ri = size_t(r) & mask;
                const float ws = wsum[ri];
                y = ws > 1e-6f ? acc[ri] / std::max(ws, 0.25f) : 0.f;
                acc[ri] = 0.f; wsum[ri] = 0.f;
                if (listenOriginal)
                    y = inBuf[ri];
                else if (editorMode) {
                    // volume da nota que está saindo agora (com rampa de ~10 ms)
                    float g = 1.f;
                    const int k = notes && nNotes ? findNote(notes, nNotes, int64_t(warpToSrc(notes, nNotes, double(r + offset), sr))) : -1;
                    if (k >= 0 && notes[k].gainDb != 0.f) g = std::pow(10.f, notes[k].gainDb / 20.f);
                    gainCur += (g - gainCur) * gainCoef;
                    y *= gainCur;
                }
            }
            out[i] = y;
        }
    }

private:
    struct Estimate { int64_t t = 0; float midi = 0; bool voiced = false; float rms = 0; };

    // ── detecção (YIN sobre o sinal decimado, refinada na taxa cheia) ──
    void runDetector()
    {
        const int N = decN, W = N / 2;
        const int64_t start = dw - N;
        auto D = [&](int64_t idx) { return decBuf[size_t(idx) & decMask]; };

        float energy = 0;
        for (int j = 0; j < N; ++j) { const float v = D(start + j); energy += v * v; }
        const float rms = std::sqrt(energy / N);

        const int tauMin = std::max(2, int(decRate / kMaxFreq));
        const int tauMax = std::min(W, int(decRate / kMinFreq));
        yinD[0] = 1.f;
        float running = 0;
        int best = -1;
        for (int tau = 1; tau <= tauMax; ++tau) {
            float s = 0;
            for (int j = 0; j < W; ++j) {
                const float d = D(start + j) - D(start + j + tau);
                s += d * d;
            }
            running += s;
            yinD[tau] = running > 0 ? s * tau / running : 1.f;
        }
        const float thr = 0.15f;
        for (int tau = tauMin; tau < tauMax; ++tau) {
            if (yinD[tau] < thr) {
                while (tau + 1 < tauMax && yinD[tau + 1] < yinD[tau]) ++tau;
                best = tau;
                break;
            }
        }
        if (best < 0) { // sem mínimo abaixo do limite: pega o menor, se for bom o bastante
            float mn = 1e9f;
            for (int tau = tauMin; tau < tauMax; ++tau)
                if (yinD[tau] < mn) { mn = yinD[tau]; best = tau; }
            if (mn > 0.3f) best = -1;
        }

        Estimate e;
        e.t = w - int64_t(N) * decim / 2; // centro da janela, na taxa cheia
        e.voiced = best > 0 && rms > 0.0025f;
        if (e.voiced) {
            // interpolação parabólica e refinamento na taxa cheia
            float tauF = float(best);
            if (best > 1 && best < tauMax - 1) {
                const float a = yinD[best - 1], b = yinD[best], c = yinD[best + 1], den = a - 2 * b + c;
                if (std::fabs(den) > 1e-9f) tauF += 0.5f * (a - c) / den;
            }
            const float period = refinePeriod(tauF * decim);
            const float f = float(sr / period);
            e.midi = freqToMidi(f);
            if (!(f > kMinFreq * 0.9f && f < kMaxFreq * 1.1f)) e.voiced = false;
        }
        // proteção contra saltos de oitava isolados
        if (e.voiced && estCount > 0) {
            const Estimate& p = est[(estHead + est.size() - 1) % est.size()];
            if (p.voiced) {
                const float diff = e.midi - p.midi;
                if (std::fabs(std::fabs(diff) - 12.f) < 0.7f && octaveGuard < 3) { e.midi = p.midi; ++octaveGuard; }
                else octaveGuard = 0;
            }
        }
        e.rms = rms;
        // grava a análise (um ponto a cada 8 ms), presa à posição da música
        if (analysis && analyzing && playing && (recSkip++ & 1) == 0)
            analysis->append(e.t + offset, e.voiced ? e.midi : 0.f, rms);
        est[estHead] = e;
        estHead = (estHead + 1) % est.size();
        estCount = std::min<int>(estCount + 1, int(est.size()));
    }

    // procura o período exato na taxa cheia, perto do valor estimado
    float refinePeriod(float approx)
    {
        const int W = std::min(int(approx * 2.5f), maxPeriod * 2);
        const int64_t start = w - W - int64_t(approx) - decim * 2 - 2;
        if (start < 0) return approx;
        auto X = [&](int64_t idx) { return inBuf[size_t(idx) & mask]; };
        auto diff = [&](int tau) {
            float s = 0;
            for (int j = 0; j < W; j += 2) { const float d = X(start + j) - X(start + j + tau); s += d * d; }
            return s;
        };
        const int c = int(std::lround(approx)), span = decim + 1;
        int bestT = c; float bestV = 1e30f;
        for (int t = std::max(2, c - span); t <= c + span; ++t) {
            const float v = diff(t);
            if (v < bestV) { bestV = v; bestT = t; }
        }
        const float a = diff(bestT - 1), b = bestV, cc = diff(bestT + 1), den = a - 2 * b + cc;
        float off = std::fabs(den) > 1e-12f ? 0.5f * (a - cc) / den : 0.f;
        off = std::max(-0.5f, std::min(0.5f, off));
        return float(bestT) + off;
    }

    const Estimate* estimateAt(int64_t t) const
    {
        const Estimate* found = nullptr;
        for (int k = 1; k <= estCount; ++k) {
            const Estimate& e = est[(estHead + est.size() - k) % est.size()];
            if (e.t <= t) { found = &e; break; }
            found = &e; // a mais antiga, se nenhuma for anterior
        }
        return found;
    }

    float periodAt(int64_t t) const
    {
        const Estimate* e = estimateAt(t);
        if (e && e->voiced)
            return float(sr) / (440.f * std::exp2((e->midi - 69.f) / 12.f));
        return float(sr / 150.0); // trecho sem voz: "período" fixo, só repassa o som
    }

    // ── marcas de análise: uma por ciclo da voz, no pico do ciclo ──
    void extendMarks()
    {
        const size_t cap = marks.size();
        if (markHead == markTail) { marks[markTail] = 0.0; markTail = (markTail + 1) % cap; }
        for (;;) {
            const double last = marks[(markTail + cap - 1) % cap];
            const float T = periodAt(int64_t(last));
            const double cand = last + T;
            const int rad = int(T * 0.25f);
            if (int64_t(cand) + rad + 1 >= w) break;
            double pos = cand;
            const Estimate* e = estimateAt(int64_t(cand));
            if (e && e->voiced && lastMarkVoiced && int64_t(cand) + rad + int(T) / 2 + 1 < w) {
                // alinha pelo formato da onda: o ciclo novo começa na mesma "fase" do anterior
                // (mais robusto que procurar o pico, inclusive com áudio saturado)
                const int half = std::max(4, int(T) / 2), step = half > 64 ? 2 : 1;
                const int64_t l = int64_t(std::lround(last));
                float bestScore = -1e30f;
                for (int k = -rad; k <= rad; ++k) {
                    const int64_t c = int64_t(cand) + k;
                    float dot = 0, en = 1e-9f;
                    for (int j = -half; j < half; j += step) {
                        const float b = inBuf[size_t(c + j) & mask];
                        dot += inBuf[size_t(l + j) & mask] * b;
                        en += b * b;
                    }
                    const float score = dot / std::sqrt(en);
                    if (score > bestScore) { bestScore = score; pos = double(c); }
                }
            } else if (e && e->voiced) {
                // primeiro ciclo da frase: começa no pico
                float bestV = -1e9f;
                for (int k = -rad; k <= rad; ++k) {
                    const int64_t idx = int64_t(cand) + k;
                    const float v = inBuf[size_t(idx) & mask];
                    if (v > bestV) { bestV = v; pos = double(idx); }
                }
            }
            if (pos <= last + T * 0.5) pos = cand;
            lastMarkVoiced = e && e->voiced;
            marks[markTail] = pos;
            markTail = (markTail + 1) % cap;
            if (markTail == markHead) markHead = (markHead + 1) % cap; // descarta as muito antigas
        }
        // descarta marcas que já ficaram para trás
        while (((markHead + 1) % cap) != markTail && marks[(markHead + 1) % cap] < nextSyn - 2.0 * maxPeriod)
            markHead = (markHead + 1) % cap;
    }

    size_t nearestMark(double s, double limit) const
    {
        const size_t cap = marks.size();
        size_t best = markHead;
        double bestD = 1e18;
        for (size_t k = markHead; k != markTail; k = (k + 1) % cap) {
            const double m = marks[k];
            if (m > limit) break;
            const double d = std::fabs(m - s);
            if (d < bestD) { bestD = d; best = k; }
            else if (m > s) break;
        }
        return best;
    }

    // ── correção: decide para qual nota ir e quanto deslocar ──
    // t: instante de onde vem o som (origem); destK: nota que soa agora (editor)
    float computeShift(int64_t t, float& detMidi, bool& voiced, int destK = -1)
    {
        const Estimate* e = estimateAt(t);
        voiced = e && e->voiced;
        const double dt = std::max(1e-4, double(t - lastSynTime) / sr);
        lastSynTime = t;
        if (!voiced) {
            lastVoiced = false;
            corr *= float(std::exp(-dt / 0.03)); // volta suave ao original
            return corr;
        }
        detMidi = e->midi;
        if (editorMode) {
            // nota editada que contém este instante: vai para a nota pedida
            const int k = destK;
            float desired = 0.f, tau = 0.03f;
            if (k >= 0) {
                const EditNote& nt = notes[k];
                desired = nt.target - nt.center;
                tau = nt.transition;
                if (nt.vibrato < 0.999f) // achata a oscilação em volta do centro
                    desired += (1.f - nt.vibrato) * std::max(-1.5f, std::min(1.5f, nt.center - detMidi));
                targetMidi = nt.target;
            } else targetMidi = std::round(detMidi);
            lastVoiced = true;
            corr += float((desired - corr) * (1.0 - std::exp(-dt / tau)));
            corr = std::max(-12.f, std::min(12.f, corr));
            return corr;
        }
        // centro da nota: segue devagar dentro da nota (o vibrato fica de fora)
        // e rápido quando a voz muda de nota
        // nota nova: média desde o início da nota (assenta rápido e cancela o vibrato);
        // depois de 250 ms, média móvel lenta
        const float away = std::fabs(detMidi - centerMidi);
        if (!lastVoiced || centerMidi < 0 || away > 0.7f) {
            noteSum = detMidi * dt; noteDur = dt; centerMidi = detMidi;
        } else {
            noteSum += detMidi * dt; noteDur += dt;
            if (noteDur < 0.25) centerMidi = float(noteSum / noteDur);
            else centerMidi += float((detMidi - centerMidi) * (1.0 - std::exp(-dt / 0.12)));
        }
        // velocidade da voz (semitons/s) numa versão suavizada da altura: só um
        // deslize de verdade passa de ~6 st/s (o vibrato e o ruído da medição, não)
        if (!lastVoiced) { detSmooth = detMidi; slopeSmooth = 0; }
        const float prevSmooth = detSmooth;
        detSmooth += float((detMidi - detSmooth) * (1.0 - std::exp(-dt / 0.06)));
        slopeSmooth += float((std::fabs(detSmooth - prevSmooth) / dt - slopeSmooth) * (1.0 - std::exp(-dt / 0.03)));
        const float slope = slopeSmooth;
        lastVoiced = true;

        const int si = sectionForBar(sections, nSections, curBar);
        outSection = si;
        const uint16_t m = scaleMask(sections[si].key, sections[si].scale);
        const float ref = keepVibrato ? centerMidi : detMidi;

        // nota permitida mais próxima, com histerese para não ficar trocando
        auto allowed = [&](int note) { return (m >> (((note % 12) + 12) % 12)) & 1; };
        int bestNote = int(std::lround(ref));
        float bd = 1e9f;
        for (int d = -6; d <= 6; ++d) {
            const int note = int(std::lround(ref)) + d;
            if (!allowed(note)) continue;
            const float dist = std::fabs(float(note) - ref);
            if (dist < bd) { bd = dist; bestNote = note; }
        }
        if (targetMidi >= 0 && allowed(int(targetMidi)) && std::fabs(ref - targetMidi) < std::fabs(ref - float(bestNote)) + 0.25f)
            bestNote = int(targetMidi);
        targetMidi = float(bestNote);

        float desired = (targetMidi - ref) * amount;
        // durante um deslize, a naturalidade deixa a voz passar sem forçar a nota
        desired *= 1.f / (1.f + naturalness * std::max(0.f, slope - 6.f) / 6.f);
        const double tau = 0.004 + double(naturalness * naturalness) * 0.28;
        corr += float((desired - corr) * (1.0 - std::exp(-dt / tau)));
        corr = std::max(-6.f, std::min(6.f, corr));

        // aprende o tom: soma a nota cantada no compasso atual
        if (curBar >= 1 && curBar <= kMaxBars) {
            const int pc = ((int(std::lround(detMidi)) % 12) + 12) % 12;
            hist[size_t(curBar - 1) * 12 + pc] += float(dt);
        }
        return corr;
    }

    void placeGrain()
    {
        const double s0 = nextSyn; // instante em que este ciclo vai soar

        // editor: de onde vem o som (nota movida no tempo) e timbre da nota
        double src = s0;
        int destK = -1;
        float form = formant;
        if (editorMode && notes && nNotes) {
            // mapa de tempo contínuo: notas movidas esticam ou encurtam as vizinhas
            src = warpToSrc(notes, nNotes, s0 + double(offset), sr) - double(offset);
            destK = findNote(notes, nNotes, int64_t(src) + offset);
            if (destK >= 0) form += notes[destK].formant;
        }

        float detMidi = 0; bool voiced = false;
        const float shift = computeShift(int64_t(src), detMidi, voiced, destK);
        const float ratio = std::exp2(shift / 12.f);
        const float q = std::exp2(form / 12.f); // > 1: formantes sobem (voz mais clara)

        const size_t cap = marks.size();
        const size_t ak = nearestMark(src, double(w - maxPeriod - 2));
        const double a = marks[ak];
        const float T = std::min(periodAt(int64_t(a)), float(maxPeriod));
        // espaçamento real até o próximo ciclo: sem correção, o som sai idêntico
        const size_t nk = (ak + 1) % cap;
        double spacing = T;
        if (nk != markTail) { const double d = marks[nk] - a; if (d > T * 0.5 && d < T * 1.5) spacing = d; }
        // sem correção nem timbre: o ciclo volta exatamente ao seu lugar
        double s = s0;
        // (só quando o tempo não está sendo esticado nem encurtado aqui)
        const double lag = s0 - src;
        const bool steady = std::fabs(lag - prevLag) < 2.0;
        prevLag = lag;
        if (std::fabs(shift) < 1e-3f && std::fabs(form) < 1e-3f && steady) {
            if (!editorMode) s = a + lag;
            else {
                // no editor, volta ao lugar aos poucos (sem salto entre ciclos)
                const double d = (a + lag) - s0;
                s = std::fabs(d) < 1.0 ? a + lag : s0 + 0.15 * d;
            }
        }
        nextSyn = std::max(s0 + 1.0, s + spacing / double(ratio));

        // janela assimétrica: sobe desde o ciclo anterior e desce até o próximo.
        // Janelas vizinhas somam 1, então nada some nem estoura.
        const int64_t si = int64_t(std::lround(s));
        const int64_t readPos = w - 1 - latencyFrames;
        const float lo = 0.5f * T, hi = 1.5f * T;
        int L = int(std::min(hi, std::max(lo, float(s - prevSyn))));
        int R = int(std::min(hi, std::max(lo, float(nextSyn - s))));
        L = std::max(2, std::min<int>(L, int(si - readPos - 1)));
        R = std::max(2, R);
        {
            const double newest = double(w - 1);
            for (int k = -L; k < R; ++k) {
                const float wv = k < 0 ? hann[size_t(float(k + L) / L * 2048.f)] : hann[2048 + size_t(float(k) / R * 2047.f)];
                // timbre: o ciclo é lido mais rápido (formantes sobem) ou mais devagar (descem)
                const double pos = std::min(newest, a + double(k) * q);
                const int64_t i0 = int64_t(std::floor(pos));
                const float fr = float(pos - double(i0));
                const float x = inBuf[size_t(i0) & mask] * (1.f - fr) + inBuf[size_t(i0 + 1) & mask] * fr;
                const size_t o = size_t(si + k) & mask;
                acc[o] += x * wv;
                wsum[o] += wv;
            }
        }
        prevSyn = s;

        outVoiced = voiced;
        if (voiced) { outDetMidi = detMidi; outTgtMidi = targetMidi; outShift = shift; }
    }

    double sr = 48000;
    int decim = 3, maxPeriod = 640, lookIn = 960, latencyFrames = 1600;
    double decRate = 16000;
    size_t size = 0, mask = 0, decSize = 0, decMask = 0;
    std::vector<float> inBuf, acc, wsum, decBuf, yinD, hann, hist;
    int decN = 0, hopDec = 64, decCount = 0, hopCount = 0, octaveGuard = 0;
    int64_t w = 0, dw = 0, lastSynTime = 0;
    Biquad aaf1, aaf2;

    std::vector<double> marks;
    size_t markHead = 0, markTail = 0;
    bool lastMarkVoiced = false;
    std::vector<Estimate> est;
    size_t estHead = 0;
    int estCount = 0;
    double nextSyn = 0, prevSyn = 0, prevLag = 0;
    int extraLook = 0;

    float corr = 0, centerMidi = -1, targetMidi = -1, detSmooth = 0, slopeSmooth = 0;
    double noteSum = 0, noteDur = 0;
    bool lastVoiced = false;
    Section sections[kMaxSections];
    int nSections = 1, curBar = 1;
    bool playing = false;
    int64_t offset = 0;
    int recSkip = 0;
    float gainCur = 1.f, gainCoef = 0.002f;
};

} // namespace htune
