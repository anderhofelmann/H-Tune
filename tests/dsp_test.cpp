// Testes do motor de áudio do H-Tune com uma voz sintética.
// Compilar: g++ -O2 -std=c++17 -I../src dsp_test.cpp -o dsp_test && ./dsp_test
#include "HTuneDSP.hpp"

#include <chrono>
#include <complex>
#include <cstdio>
#include <string>
#include <vector>

using namespace htune;

static const double SR = 48000;

// ressonador de 2 polos (formante)
struct Reson {
    double a1, a2, g, y1 = 0, y2 = 0;
    Reson(double f, double bw) { const double r = std::exp(-M_PI * bw / SR); a1 = 2 * r * std::cos(2 * M_PI * f / SR); a2 = -r * r; g = 1 - r; }
    double run(double x) { const double y = g * x + a1 * y1 + a2 * y2; y2 = y1; y1 = y; return y; }
};

struct Note { double midi, dur; double cents; };

// voz sintética: pulsos glotais (dente de serra suavizado) + 3 formantes de "a"
static std::vector<float> makeVoice(const std::vector<Note>& notes, bool vibrato, std::vector<double>* trueMidi = nullptr)
{
    std::vector<float> out;
    Reson f1(750, 90), f2(1200, 110), f3(2600, 160);
    double phase = 0, t = 0, prevMidi = notes[0].midi + notes[0].cents / 100;
    for (const Note& n : notes) {
        const int len = int(n.dur * SR);
        const double target = n.midi + n.cents / 100;
        for (int i = 0; i < len; ++i, t += 1 / SR) {
            const double glide = std::min(1.0, i / (0.05 * SR)); // 50 ms de deslize entre notas
            double m = prevMidi + (target - prevMidi) * (glide * glide * (3 - 2 * glide));
            if (vibrato) m += 0.25 * std::sin(2 * M_PI * 5.5 * t) * std::min(1.0, i / (0.25 * SR));
            const double f = 440 * std::pow(2, (m - 69) / 12);
            phase += f / SR;
            if (phase >= 1) phase -= 1;
            const double src = (2 * phase - 1) - 0.0; // dente de serra
            double y = f3.run(f2.run(f1.run(src)) * 6) * 9;
            const double env = std::min(1.0, i / (0.02 * SR)) * std::min(1.0, (len - i) / (0.02 * SR));
            out.push_back(float(y * env * 0.4));
            if (trueMidi) trueMidi->push_back(m);
        }
        prevMidi = target;
    }
    float pk = 1e-9f;
    for (float v : out) pk = std::max(pk, std::fabs(v));
    for (float& v : out) v *= 0.5f / pk; // pico em -6 dB: nada de saturação
    return out;
}

// detector independente (YIN simples na taxa cheia), um valor a cada 10 ms
static std::vector<double> analyzePitch(const std::vector<float>& x)
{
    std::vector<double> res;
    const int W = 1200, hop = 480, tmax = 700;
    std::vector<double> d(tmax + 1);
    for (size_t s = 0; s + W + tmax < x.size(); s += hop) {
        double run = 0; int best = -1;
        d[0] = 1;
        for (int tau = 1; tau <= tmax; ++tau) {
            double sum = 0;
            for (int j = 0; j < W; ++j) { const double v = x[s + j] - x[s + j + tau]; sum += v * v; }
            run += sum; d[tau] = run > 0 ? sum * tau / run : 1;
        }
        for (int tau = 40; tau < tmax; ++tau) if (d[tau] < 0.12) { while (tau + 1 < tmax && d[tau + 1] < d[tau]) ++tau; best = tau; break; }
        if (best < 0) { res.push_back(-1); continue; }
        double tf = best; const double a = d[best - 1], b = d[best], c = d[best + 1], den = a - 2 * b + c;
        if (std::fabs(den) > 1e-12) tf += 0.5 * (a - c) / den;
        res.push_back(69 + 12 * std::log2(SR / tf / 440));
    }
    return res;
}

// média do erro (cents) em relação ao semitom mais próximo, no meio de cada nota
static double meanCentsError(const std::vector<double>& p, const std::vector<Note>& notes, double offsetSec)
{
    double sum = 0; int cnt = 0, frame0 = 0;
    double t = 0;
    for (const Note& n : notes) {
        const int a = int((t + n.dur * 0.35 + offsetSec) / 0.01), b = int((t + n.dur * 0.85 + offsetSec) / 0.01);
        // média da nota (o vibrato se cancela)
        double s = 0; int c = 0;
        for (int k = a; k < b && k < int(p.size()); ++k) if (p[k] > 0) { s += p[k]; ++c; }
        if (c > 5) { const double m = s / c; sum += std::fabs(m - std::round(m)) * 100; ++cnt; }
        t += n.dur;
    }
    (void)frame0;
    return cnt ? sum / cnt : 999;
}

// envelope espectral médio: posição dos 2 primeiros formantes
static void formants(const std::vector<float>& x, double& f1, double& f2)
{
    const int N = 4096;
    std::vector<double> mag(N / 2, 0);
    int frames = 0;
    for (size_t s = SR / 2; s + N < x.size(); s += N) {
        for (int k = 1; k < 200; ++k) { // só até ~2.3 kHz, de 11,7 em 11,7 Hz
            std::complex<double> acc = 0;
            for (int j = 0; j < N; j += 1) {
                const double wv = 0.5 - 0.5 * std::cos(2 * M_PI * j / N);
                acc += std::polar(x[s + j] * wv, -2 * M_PI * k * j / N);
            }
            mag[k] += std::abs(acc);
        }
        if (++frames >= 6) break;
    }
    // suaviza ~ 250 Hz para seguir o envelope, não os harmônicos
    std::vector<double> sm(200, 0);
    for (int k = 1; k < 200; ++k) { double s = 0; int c = 0; for (int j = std::max(1, k - 11); j <= std::min(199, k + 11); ++j) { s += mag[j]; ++c; } sm[k] = s / c; }
    auto peak = [&](double lo, double hi) { int b = 1; double v = -1; for (int k = 1; k < 200; ++k) { const double f = k * SR / N; if (f >= lo && f <= hi && sm[k] > v) { v = sm[k]; b = k; } } return b * SR / N; };
    f1 = peak(450, 950); f2 = peak(1000, 1700);
}

static void writeWav(const char* path, const std::vector<float>& x)
{
    FILE* f = std::fopen(path, "wb"); if (!f) return;
    const uint32_t n = uint32_t(x.size()), bytes = n * 2, sr = uint32_t(SR), br = sr * 2;
    const uint16_t fmt = 1, ch = 1, ba = 2, bits = 16;
    const uint32_t riff = 36 + bytes, fmtlen = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f); std::fwrite(&fmtlen, 4, 1, f);
    std::fwrite(&fmt, 2, 1, f); std::fwrite(&ch, 2, 1, f); std::fwrite(&sr, 4, 1, f); std::fwrite(&br, 4, 1, f); std::fwrite(&ba, 2, 1, f); std::fwrite(&bits, 2, 1, f);
    std::fwrite("data", 1, 4, f); std::fwrite(&bytes, 4, 1, f);
    for (float v : x) { const int16_t s = int16_t(std::max(-1.f, std::min(1.f, v)) * 32000); std::fwrite(&s, 2, 1, f); }
    std::fclose(f);
}

static std::vector<float> run(Engine& e, const std::vector<float>& in)
{
    std::vector<float> out(in.size() + e.latency());
    std::vector<float> padIn(in); padIn.resize(out.size(), 0.f);
    for (size_t i = 0; i < out.size(); i += 256) {
        const int n = int(std::min<size_t>(256, out.size() - i));
        e.process(padIn.data() + i, out.data() + i, n);
    }
    out.erase(out.begin(), out.begin() + e.latency()); // compensa o atraso, como o Ardour faz
    return out;
}

static std::vector<float> readWav16(const char* path)
{
    std::vector<float> x; FILE* f = std::fopen(path, "rb"); if (!f) return x;
    char hdr[44]; if (std::fread(hdr, 1, 44, f) != 44) { std::fclose(f); return x; }
    int16_t s; while (std::fread(&s, 2, 1, f) == 1) x.push_back(s / 32768.f);
    std::fclose(f); return x;
}

int main(int argc, char** argv)
{
    // "dsp_test analisar arquivo.wav": erro de afinação da melodia de teste num arquivo
    if (argc == 3 && std::string(argv[1]) == "analisar") {
        const std::vector<Note> m = {{64, 0.6, -35}, {67, 0.5, +28}, {69, 0.7, -22}, {71, 0.4, +18}, {72, 0.8, -30},
                                     {69, 0.5, +33}, {67, 0.6, -15}, {65, 0.5, +26}, {64, 0.9, -38}};
        const auto x = readWav16(argv[2]);
        double f1, f2; formants(x, f1, f2);
        std::printf("%s: erro médio %.1f cents · formantes %.0f/%.0f Hz\n", argv[2], meanCentsError(analyzePitch(x), m, 0), f1, f2);
        return 0;
    }
    // "dsp_test processar entrada.wav saida.wav correcao naturalidade": o motor direto, sem o plugin
    if (argc == 6 && std::string(argv[1]) == "processar") {
        const auto x = readWav16(argv[2]);
        Section d{1, 0, kScaleMajor};
        Engine e; e.prepare(SR); e.setSections(&d, 1); e.amount = float(std::atof(argv[4]) / 100); e.naturalness = float(std::atof(argv[5]) / 100);
        writeWav(argv[3], run(e, x));
        return 0;
    }
    int fails = 0;
    auto check = [&](bool ok, const std::string& what) { std::printf("%s %s\n", ok ? "[ok]  " : "[FALHA]", what.c_str()); if (!ok) ++fails; };

    // melodia em Dó maior, cantada desafinada
    const std::vector<Note> mel = {
        {64, 0.6, -35}, {67, 0.5, +28}, {69, 0.7, -22}, {71, 0.4, +18}, {72, 0.8, -30},
        {69, 0.5, +33}, {67, 0.6, -15}, {65, 0.5, +26}, {64, 0.9, -38},
    };
    Section dmaior{1, 0, kScaleMajor};

    for (int vib = 0; vib <= 1; ++vib) {
        const auto in = makeVoice(mel, vib == 1);
        Engine e; e.prepare(SR); e.setSections(&dmaior, 1); e.setBar(1);
        e.amount = 1.0f; e.naturalness = 0.25f; e.keepVibrato = true;
        const auto out = run(e, in);
        const double errIn = meanCentsError(analyzePitch(in), mel, 0), errOut = meanCentsError(analyzePitch(out), mel, 0);
        char buf[200];
        std::snprintf(buf, sizeof buf, "%s: erro médio %.1f cents → %.1f cents depois da correção", vib ? "com vibrato" : "sem vibrato", errIn, errOut);
        check(errOut < 5.0 && errIn > 20, buf);
        double a1, a2, b1, b2; formants(in, a1, a2); formants(out, b1, b2);
        std::snprintf(buf, sizeof buf, "timbre preservado: formantes %.0f/%.0f Hz → %.0f/%.0f Hz", a1, a2, b1, b2);
        check(std::fabs(b1 - a1) / a1 < 0.12 && std::fabs(b2 - a2) / a2 < 0.12, buf);
        if (vib) { writeWav("voz_original.wav", in); writeWav("voz_corrigida.wav", out); }

        // vibrato mantido: a oscilação continua lá
        if (vib) {
            const auto p = analyzePitch(out);
            double mn = 1e9, mx = -1e9; // dentro da nota mais longa (a última), 0,3 s
            const int a = 480, b = 520; // última nota (4,6 s a 5,5 s)
            for (int k = a; k < b && k < int(p.size()); ++k) if (p[k] > 0) { mn = std::min(mn, p[k]); mx = std::max(mx, p[k]); }
            std::snprintf(buf, sizeof buf, "vibrato mantido: oscilação de %.0f cents (cantado: ~50)", (mx - mn) * 100);
            check((mx - mn) * 100 > 25, buf);
        }
    }

    // sem correção (Correção 0%): o som sai igual, só atrasado
    {
        const auto in = makeVoice(mel, true);
        Engine e; e.prepare(SR); e.setSections(&dmaior, 1); e.amount = 0.f;
        const auto out = run(e, in);
        double sig = 0, err = 0;
        for (size_t i = SR / 2; i < in.size() - SR / 2; ++i) { sig += double(in[i]) * in[i]; const double d = double(out[i]) - in[i]; err += d * d; }
        char buf[120]; const double snr = 10 * std::log10(sig / std::max(1e-12, err));
        std::snprintf(buf, sizeof buf, "correção 0%%: som igual ao original (diferença a %.1f dB abaixo)", snr);
        check(snr > 25, buf);
    }

    // timbre (formantes): muda a cor da voz sem mudar a nota
    for (float fm : {3.f, -3.f}) {
        // voz grave (Lá2, 110 Hz): harmônicos densos, os formantes aparecem com precisão
        const std::vector<Note> grave = {{45, 1.5, 0}, {47, 1.0, 0}};
        const auto in = makeVoice(grave, false);
        Engine e; e.prepare(SR); e.setSections(&dmaior, 1); e.amount = 0.f; e.formant = fm;
        const auto out = run(e, in);
        double a1, a2, b1, b2; formants(in, a1, a2); formants(out, b1, b2);
        const auto pi = analyzePitch(in), po = analyzePitch(out);
        double d = 0; int c = 0; for (size_t k = 30; k < std::min(pi.size(), po.size()) - 30; ++k) if (pi[k] > 0 && po[k] > 0) { d += std::fabs(po[k] - pi[k]); ++c; }
        const double expect = a1 * std::pow(2.0, fm / 12.0);
        char buf[200]; std::snprintf(buf, sizeof buf, "timbre %+.0f semitons: 1º formante %.0f → %.0f Hz (esperado ~%.0f), nota igual (diferença %.1f cents)", fm, a1, b1, expect, c ? d / c * 100 : 999);
        check(std::fabs(b1 - expect) / expect < 0.08 && c && d / c * 100 < 4, buf);
    }

    // nota longa com a naturalidade padrão (65%): chega na nota certa
    {
        const std::vector<Note> m2 = {{63, 1.2, +65}, {72, 1.2, +30}};
        const auto in = makeVoice(m2, true);
        Section crom{1, 0, kScaleChromatic};
        Engine e; e.prepare(SR); e.setSections(&crom, 1); e.amount = 1.f; e.naturalness = 0.65f;
        const auto p = analyzePitch(run(e, in));
        auto mean = [&](int a, int b) { double s = 0; int c = 0; for (int k = a; k < b; ++k) if (p[k] > 0) { s += p[k]; ++c; } return c ? s / c : 0; };
        const double a = mean(40, 110), b = mean(160, 230);
        char buf[160]; std::snprintf(buf, sizeof buf, "notas longas (naturalidade 65%%): 63,65 → %.3f e 72,30 → %.3f", a, b);
        check(std::fabs(a - 64) < 0.03 && std::fabs(b - 72) < 0.03, buf);
    }

    // escala menor: Lá menor puxa Sol♯ cantado (68,4) para Lá (69) ou Sol (67)
    {
        const std::vector<Note> m2 = {{68, 0.8, +40}};
        const auto in = makeVoice(m2, false);
        Section lamenor{1, 9, kScaleMinor};
        Engine e; e.prepare(SR); e.setSections(&lamenor, 1); e.amount = 1.f; e.naturalness = 0.1f;
        const auto p = analyzePitch(run(e, in));
        double s = 0; int c = 0; for (int k = 30; k < 70 && k < int(p.size()); ++k) if (p[k] > 0) { s += p[k]; ++c; }
        const double m = c ? s / c : 0;
        char buf[120]; std::snprintf(buf, sizeof buf, "Lá menor: Sol♯+40 cantado vira %.2f (esperado 69 = Lá)", m);
        check(std::fabs(m - 69) < 0.1, buf);
    }

    // trechos com tons diferentes
    {
        Section secs[3]; const int n = parseSections("1:9:1;17:0:0;33:3:0", secs, kMaxSections);
        check(n == 3 && sectionForBar(secs, n, 20) == 1 && sectionForBar(secs, n, 40) == 2 && sectionForBar(secs, n, 3) == 0, "trechos: compasso 20 usa o 2º trecho, 40 o 3º");
        float hist[12] = {}; for (int pc : {9, 11, 0, 2, 4, 5, 7, 9, 0, 4, 9}) hist[pc] += 1; int key, sc; detectKey(hist, key, sc);
        char buf[80]; std::snprintf(buf, sizeof buf, "detectar tom: notas de Lá menor → tom %d escala %d", key, sc);
        check(key == 9 && sc == kScaleMinor, buf);
    }

    // estabilidade: silêncio e ruído não geram lixo
    {
        Engine e; e.prepare(SR); e.amount = 1.f;
        std::vector<float> in(SR, 0.f); for (size_t i = SR / 2; i < in.size(); ++i) in[i] = float((std::rand() / double(RAND_MAX) - 0.5) * 0.1);
        const auto out = run(e, in); bool finite = true; double pk = 0;
        for (float v : out) { if (!std::isfinite(v)) finite = false; pk = std::max(pk, double(std::fabs(v))); }
        check(finite && pk < 0.2, "silêncio e ruído: saída estável, sem estouros");
    }

    for (double sr : {44100.0, 96000.0}) {
        Engine e; e.prepare(sr);
        char buf[80]; std::snprintf(buf, sizeof buf, "taxa %.0f Hz: atraso de %.1f ms", sr, e.latency() * 1000.0 / sr);
        check(e.latency() * 1000.0 / sr < 40, buf);
    }

    // ── editor de notas ──
    {
        auto runTL = [&](Engine& e, const std::vector<float>& in) { // como o Ardour: posição da música a cada bloco
            std::vector<float> out(in.size() + e.latency());
            std::vector<float> padIn(in); padIn.resize(out.size(), 0.f);
            for (size_t i = 0; i < out.size(); i += 256) {
                const int n = int(std::min<size_t>(256, out.size() - i));
                e.setTimeline(true, int64_t(i));
                e.process(padIn.data() + i, out.data() + i, n);
            }
            out.erase(out.begin(), out.begin() + e.latency());
            return out;
        };
        const auto in = makeVoice(mel, true);
        static Analysis an;
        an.clear(); an.sampleRate = SR;
        Engine rec; rec.prepare(SR); rec.analysis = &an; rec.analyzing = true; rec.amount = 0.f;
        runTL(rec, in);
        auto notes = segmentNotes(an, SR);
        char buf[200];
        bool centersOk = notes.size() == mel.size();
        for (size_t k = 0; centersOk && k < notes.size(); ++k)
            centersOk = std::fabs(notes[k].center - float(mel[k].midi + mel[k].cents / 100)) < 0.08f;
        std::snprintf(buf, sizeof buf, "editor: análise achou %zu notas (cantadas: %zu), centros certos", notes.size(), mel.size());
        check(centersOk, buf);

        if (notes.size() == mel.size()) {
            // salvar e carregar na sessão
            const std::string enc = an.encode();
            static Analysis an2; an2.decode(enc);
            bool same = an2.size() == an.size();
            for (int i = 0; same && i < an.size(); i += 7) same = std::fabs(an2[i].midi - an[i].midi) < 0.01f && an2[i].t == an[i].t;
            std::snprintf(buf, sizeof buf, "editor: análise salva e recarregada igual (%d pontos, %zu KB de texto)", an.size(), enc.size() / 1024);
            check(same, buf);
            EditNote parsed[64];
            const int np = parseNotes(notesToString(notes).c_str(), parsed, 64);
            check(np == int(notes.size()) && parsed[3].start == notes[3].start && std::fabs(parsed[3].center - notes[3].center) < 0.01f, "editor: notas salvas e recarregadas iguais");

            // edição: nota 3 (Lá-22, 68,78) vai para Si (71); nota 5 (Dó) 6 dB mais baixa
            notes[2].target = 71.f; notes[2].flags |= kNoteManual;
            notes[4].gainDb = -6.f;
            Engine ed; ed.prepare(SR); ed.editorMode = true; ed.notes = notes.data(); ed.nNotes = int(notes.size());
            const auto out = runTL(ed, in);
            const auto p = analyzePitch(out);
            auto noteMean = [&](int idx) { double t0 = 0; for (int k = 0; k < idx; ++k) t0 += mel[size_t(k)].dur;
                const int a = int((t0 + mel[size_t(idx)].dur * 0.35) / 0.01), b = int((t0 + mel[size_t(idx)].dur * 0.85) / 0.01);
                double s = 0; int c = 0; for (int k = a; k < b; ++k) if (p[size_t(k)] > 0) { s += p[size_t(k)]; ++c; } return c ? s / c : 0.0; };
            const double moved = noteMean(2), kept = noteMean(0), kept2 = noteMean(6);
            std::snprintf(buf, sizeof buf, "editor: nota arrastada 68,78 → %.2f (pedido 71); outras intactas: %.2f e %.2f", moved, kept, kept2);
            check(std::fabs(moved - 71) < 0.05 && std::fabs(kept - 63.65) < 0.05 && std::fabs(kept2 - 66.85) < 0.05, buf);
            auto rmsOf = [&](const std::vector<float>& x, int idx) { double t0 = 0; for (int k = 0; k < idx; ++k) t0 += mel[size_t(k)].dur;
                const size_t a = size_t((t0 + mel[size_t(idx)].dur * 0.3) * SR), b = size_t((t0 + mel[size_t(idx)].dur * 0.8) * SR);
                double s = 0; for (size_t k = a; k < b; ++k) s += double(x[k]) * x[k]; return std::sqrt(s / double(b - a)); };
            const double db = 20 * std::log10(rmsOf(out, 4) / rmsOf(in, 4)), db0 = 20 * std::log10(rmsOf(out, 3) / rmsOf(in, 3));
            std::snprintf(buf, sizeof buf, "editor: volume da nota 5 %.1f dB (pedido −6); vizinha %.1f dB", db, db0);
            check(std::fabs(db + 6) < 0.6 && std::fabs(db0) < 0.6, buf);

            // mover no tempo: nota 4 (Si, começa em 2,2 s) adiantada 100 ms
            {
                auto v = notes; v[2].target = v[2].center; v[4].gainDb = 0; // sem as edições anteriores
                Engine e0; e0.prepare(SR); e0.editorMode = true; e0.setEditorLatency(true); e0.notes = v.data(); e0.nNotes = int(v.size());
                const auto out0 = runTL(e0, in);
                v[3].timeShift = -0.1f;
                Engine mv; mv.prepare(SR); mv.editorMode = true; mv.setEditorLatency(true); mv.notes = v.data(); mv.nNotes = int(v.size());
                const auto o2 = runTL(mv, in);
                const auto p2 = analyzePitch(o2);
                double s = 0; int c = 0; for (int k = 172; k < 178; ++k) if (p2[size_t(k)] > 0) { s += p2[size_t(k)]; ++c; }
                const double early = c ? s / c : 0;
                std::snprintf(buf, sizeof buf, "editor: nota adiantada 100 ms já soa em 1,72–1,78 s: %.2f (Si cantado = 71,18; antes ali era Lá, 68,78)", early);
                check(std::fabs(early - 71.18) < 0.3, buf);
                // coeso: nenhum buraco na voz (janelas de 10 ms com som na entrada também têm som na saída)
                auto gaps = [&](const std::vector<float>& o) { // janelas de 10 ms com a voz quase sumida
                    int bad = 0;
                    for (size_t a = size_t(0.3 * SR); a + 480 < in.size() - size_t(0.5 * SR); a += 480) {
                        double so = 0;
                        for (size_t k = a; k < a + 480; ++k) so += double(o[k]) * o[k];
                        if (std::sqrt(so / 480) < 0.03) ++bad; // voz de teste ~0,28 RMS; só o fade entre notas fica abaixo
                    }
                    return bad;
                };
                const int g1 = gaps(o2);
                // atrasar: a nota anterior (Lá) estica e ocupa o lugar
                auto w = v; w[3].timeShift = 0.1f;
                Engine dl; dl.prepare(SR); dl.editorMode = true; dl.setEditorLatency(true); dl.notes = w.data(); dl.nNotes = int(w.size());
                const auto o3 = runTL(dl, in);
                const auto p3 = analyzePitch(o3);
                double s3 = 0; int c3 = 0; for (int k = 178; k < 184; ++k) if (p3[size_t(k)] > 0) { s3 += p3[size_t(k)]; ++c3; }
                const double stretched = c3 ? s3 / c3 : 0;
                const int g2 = gaps(o3);
                std::snprintf(buf, sizeof buf, "editor: nota atrasada 100 ms: em 1,78–1,84 s ainda soa o Lá esticado (%.2f); trechos sem voz: %d e %d (sem mover: %d)", stretched, g1, g2, gaps(out0));
                check(std::fabs(stretched - 68.78) < 0.4 && g1 <= gaps(out0) + 1 && g2 <= gaps(out0) + 1, buf);
                // limite: a nota não pode atropelar a vizinha
                float lo, hi; shiftRange(v.data(), int(v.size()), 3, SR, lo, hi);
                std::snprintf(buf, sizeof buf, "editor: limites de tempo da nota respeitam as vizinhas (%.0f a %+.0f ms)", lo * 1000.0, hi * 1000.0);
                check(lo >= -0.15f && hi <= 0.15f && lo < 0 && hi > 0, buf);
                std::snprintf(buf, sizeof buf, "editor: atraso no modo editor %.0f ms (para poder adiantar notas)", mv.latency() * 1000.0 / SR);
                check(mv.latency() * 1000.0 / SR < 200, buf);
            }

            // quantizar: com 120 bpm e grade de colcheia (0,25 s), os inícios caem na grade
            {
                auto v = notes;
                an.bpm = 120; an.beatsPerBar = 4; an.bar1Frame = 0;
                quantizeNotes(v, an, 0.5, 1.f);
                double worst = 0; int inReach = 0;
                for (const EditNote& n : v) {
                    const double s = double(n.start) / SR + n.timeShift, g = std::round(s / 0.25) * 0.25;
                    if (std::fabs(std::round(double(n.start) / SR / 0.25) * 0.25 - double(n.start) / SR) <= 0.15) { worst = std::max(worst, std::fabs(s - g)); ++inReach; }
                }
                std::snprintf(buf, sizeof buf, "editor: quantizar em colcheias: %d notas no alcance, maior distância da grade %.1f ms", inReach, worst * 1000);
                check(inReach >= 7 && worst < 0.002, buf);
                auto h = notes; quantizeNotes(h, an, 0.5, 0.5f);
                const double half = double(h[1].timeShift), full = double(v[1].timeShift);
                std::snprintf(buf, sizeof buf, "editor: quantizar com força 50%% move metade (%.0f ms de %.0f ms)", half * 1000, full * 1000);
                check(std::fabs(half - full / 2) < 0.002, buf);
            }

            // dividir uma nota em duas
            auto v = notes; const int64_t mid = (v[4].start + v[4].end) / 2;
            check(splitNote(v, 4, mid, an) && v.size() == notes.size() + 1 && v[5].start == mid, "editor: dividir uma nota em duas");
        }
    }

    // desempenho: 30 s de voz com correção
    {
        std::vector<Note> longMel; for (int k = 0; k < 6; ++k) for (const Note& n : mel) longMel.push_back(n);
        const auto in = makeVoice(longMel, true);
        Engine e; e.prepare(SR); e.setSections(&dmaior, 1); e.amount = 1.f;
        const auto t0 = std::chrono::steady_clock::now();
        run(e, in);
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        const double factor = (in.size() / SR) / secs;
        char buf[120]; std::snprintf(buf, sizeof buf, "desempenho: %.0fx mais rápido que o tempo real (um núcleo)", factor);
        check(factor > 20, buf);
    }

    std::printf("\n%s\n", fails ? "ALGUNS TESTES FALHARAM" : "Todos os testes passaram.");
    return fails ? 1 : 0;
}
