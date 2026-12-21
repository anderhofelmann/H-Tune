/*
 * H-Tune — editor de notas: análise da voz ao longo da música, divisão em
 * notas e as edições de cada nota. Sem dependências (testável sozinho).
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 */
#pragma once

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace htune {

// ───────────────────────── análise gravada ─────────────────────────

// um ponto da linha da voz: posição na música (amostras), nota (MIDI, 0 = sem voz), volume (RMS)
struct AFrame {
    int64_t t;
    float midi;
    float rms;
};

// Escrita pelo áudio (tempo real) e lida pela tela. Capacidade fixa: nada é
// realocado depois de criado, então a tela pode ler enquanto o áudio grava.
class Analysis {
public:
    static constexpr int kCapacity = 500000; // ~66 min com um ponto a cada 8 ms

    Analysis() : frames(size_t(kCapacity)) {}

    // tempo real: acrescenta um ponto (só avança no tempo; repetições são ignoradas)
    void append(int64_t t, float midi, float rms)
    {
        if (loading.load(std::memory_order_acquire)) return;
        const int n = count.load(std::memory_order_relaxed);
        if (n >= kCapacity || (n > 0 && t <= frames[size_t(n - 1)].t)) return;
        frames[size_t(n)] = AFrame{t, midi, rms};
        count.store(n + 1, std::memory_order_release);
    }

    void clear()
    {
        count.store(0, std::memory_order_release);
        version.fetch_add(1, std::memory_order_acq_rel);
    }

    int size() const { return count.load(std::memory_order_acquire); }
    const AFrame& operator[](int i) const { return frames[size_t(i)]; }

    // andamento da música (para converter amostras em compassos)
    std::atomic<double> sampleRate{48000}, bpm{120}, beatsPerBar{4}, bar1Frame{0};
    std::atomic<bool> tempoFromHost{false};
    std::atomic<bool> recording{false};
    std::atomic<uint32_t> version{0};
    std::atomic<bool> loading{false};

    double barAt(int64_t t) const // compasso (1 = primeiro), com fração
    {
        const double spb = 60.0 / std::max(1.0, bpm.load()) * sampleRate.load();
        return 1.0 + (double(t) - bar1Frame.load()) / (spb * std::max(1.0, beatsPerBar.load()));
    }
    int64_t timeOfBar(double bar) const
    {
        const double spb = 60.0 / std::max(1.0, bpm.load()) * sampleRate.load();
        return int64_t(bar1Frame.load() + (bar - 1.0) * spb * std::max(1.0, beatsPerBar.load()));
    }

    // ── salvar/carregar na sessão: texto compacto (base64) ──
    std::string encode() const;
    void decode(const std::string& text);

private:
    std::vector<AFrame> frames;
    std::atomic<int> count{0};
};

// ───────────────────────── notas e edições ─────────────────────────

enum NoteFlags : uint32_t {
    kNoteKept = 1,   // "mantida": o Afinar tudo não mexe nela (passagem fora do tom de propósito)
    kNoteManual = 2, // editada à mão: o Afinar tudo não sobrescreve
};

struct EditNote {
    int64_t start = 0, end = 0; // posição na música (amostras)
    float center = 60;          // nota cantada (média do miolo da nota, MIDI)
    float target = 60;          // nota pedida (MIDI); igual ao centro = sem mudança
    float gainDb = 0;           // volume desta nota
    float vibrato = 1;          // 1 = mantém a oscilação como cantada, 0 = achata
    float transition = 0.03f;   // tempo de chegada na nota (s)
    float level = 0;            // volume médio cantado (RMS), para desenhar a espessura
    uint32_t flags = 0;
    float timeShift = 0;        // mover no tempo (s): + atrasa, − adianta (até ±0,15 s)
    float formant = 0;          // timbre (semitons): + mais claro, − mais escuro
};

inline bool noteLess(const EditNote& a, const EditNote& b) { return a.start < b.start; }

// procura a nota que contém t (lista em ordem); -1 se nenhuma
inline int findNote(const EditNote* n, int count, int64_t t)
{
    int lo = 0, hi = count - 1, found = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (n[mid].start <= t) { found = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    return (found >= 0 && t < n[found].end) ? found : -1;
}

// nota que SOA no instante t (já com o tempo movido); maxShift em amostras
inline int findDestNote(const EditNote* n, int count, int64_t t, double sr)
{
    const int64_t maxShift = int64_t(0.16 * sr);
    int lo = 0, hi = count - 1, k = -1;
    while (lo <= hi) {
        const int mid = (lo + hi) / 2;
        if (n[mid].start <= t + maxShift) { k = mid; lo = mid + 1; }
        else hi = mid - 1;
    }
    for (int j = k; j >= 0 && j > k - 4; --j) {
        const int64_t d = int64_t(double(n[j].timeShift) * sr);
        if (t >= n[j].start + d && t < n[j].end + d) return j;
    }
    return -1;
}

// mediana do miolo (20% a 80%) dos pontos com voz
inline float coreMedian(const Analysis& a, int i0, int i1)
{
    std::vector<float> v;
    const int n = i1 - i0, a0 = i0 + n / 5, a1 = std::max(a0 + 1, i1 - n / 5);
    for (int i = a0; i < a1; ++i) if (a[i].midi > 0) v.push_back(a[i].midi);
    if (v.empty()) for (int i = i0; i < i1; ++i) if (a[i].midi > 0) v.push_back(a[i].midi);
    if (v.empty()) return 0;
    std::nth_element(v.begin(), v.begin() + long(v.size() / 2), v.end());
    return v[v.size() / 2];
}

// Divide a linha da voz em notas: um corte quando a voz some, quando há um
// buraco no tempo, ou quando a altura muda de vez (> 0,6 semitom por 3 pontos).
inline std::vector<EditNote> segmentNotes(const Analysis& a, double sr)
{
    std::vector<EditNote> out;
    const int n = a.size();
    const int64_t gap = int64_t(sr * 0.03), minLen = int64_t(sr * 0.06);
    int i = 0;
    while (i < n) {
        while (i < n && a[i].midi <= 0) ++i;
        if (i >= n) break;
        const int s = i;
        float ref = a[i].midi;
        int k = i + 1, away = 0;
        double acc = a[i].midi; int cnt = 1;
        while (k < n) {
            const AFrame& f = a[k];
            if (f.midi <= 0 || f.t - a[k - 1].t > gap) break;
            if (std::fabs(f.midi - ref) > 0.6f) {
                if (++away >= 3) { k -= 2; break; } // a nota nova começa no primeiro ponto que se afastou
            } else {
                away = 0;
                acc += f.midi; ++cnt;
                if (cnt < 12) ref = float(acc / cnt); // referência assenta nos primeiros ~100 ms
            }
            ++k;
        }
        const int e = std::max(s + 1, std::min(k, n));
        const int64_t t0 = a[s].t, t1 = (e < n && a[e].midi > 0 && a[e].t - a[e - 1].t <= gap) ? a[e].t : a[e - 1].t + int64_t(sr * 0.008);
        if (t1 - t0 >= minLen) {
            EditNote note;
            note.start = t0; note.end = t1;
            note.center = coreMedian(a, s, e);
            note.target = note.center;
            double lv = 0; for (int j = s; j < e; ++j) lv += a[j].rms;
            note.level = float(lv / (e - s));
            out.push_back(note);
        }
        i = e;
    }
    return out;
}

// divide uma nota em duas no instante t (recalcula o centro de cada parte)
inline bool splitNote(std::vector<EditNote>& notes, size_t idx, int64_t t, const Analysis& a)
{
    if (idx >= notes.size()) return false;
    EditNote n = notes[idx];
    if (t - n.start < 2000 || n.end - t < 2000) return false;
    EditNote left = n, right = n;
    left.end = t; right.start = t;
    auto range = [&](int64_t t0, int64_t t1, int& i0, int& i1) {
        i0 = 0; i1 = 0; const int c = a.size();
        while (i0 < c && a[i0].t < t0) ++i0;
        i1 = i0; while (i1 < c && a[i1].t < t1) ++i1;
    };
    int i0, i1;
    for (EditNote* p : {&left, &right}) {
        range(p->start, p->end, i0, i1);
        if (i1 > i0) {
            const float off = n.target - n.center;
            p->center = coreMedian(a, i0, i1);
            p->target = p->center + off;
        }
    }
    notes[idx] = left;
    notes.insert(notes.begin() + long(idx) + 1, right);
    return true;
}

// Quantizar: puxa o início de cada nota para a grade rítmica mais próxima.
// grid = fração da semínima (1 = semínima, 0,5 = colcheia, 0,25 = semicolcheia);
// strength 0..1 (1 = exatamente na grade). Notas "mantidas" ficam como estão.
// Cada nota anda no máximo ±0,15 s (o limite do "mover no tempo").
inline int quantizeNotes(std::vector<EditNote>& notes, const Analysis& a, double grid, float strength)
{
    const double sr = a.sampleRate.load();
    const double step = 60.0 / std::max(1.0, a.bpm.load()) * sr * grid; // amostras por divisão
    const double origin = a.bar1Frame.load();
    int moved = 0;
    for (EditNote& n : notes) {
        if (n.flags & kNoteKept) continue;
        const double g = origin + std::round((double(n.start) - origin) / step) * step;
        double sh = (g - double(n.start)) / sr * double(strength);
        sh = std::max(-0.15, std::min(0.15, sh));
        if (std::fabs(sh - double(n.timeShift)) > 1e-4) ++moved;
        n.timeShift = float(sh);
    }
    return moved;
}

// ── texto das edições (salvo na sessão e enviado ao áudio) ──
inline std::string notesToString(const std::vector<EditNote>& v)
{
    std::string s;
    s.reserve(v.size() * 64);
    char buf[160];
    for (const EditNote& n : v) {
        std::snprintf(buf, sizeof buf, "%lld,%lld,%.3f,%.3f,%.2f,%.2f,%.3f,%.4f,%u,%.4f,%.2f;", (long long)n.start, (long long)n.end,
                      n.center, n.target, n.gainDb, n.vibrato, n.transition, n.level, n.flags, n.timeShift, n.formant);
        s += buf;
    }
    return s;
}

inline int parseNotes(const char* text, EditNote* out, int maxCount)
{
    int n = 0;
    const char* p = text;
    while (p && *p && n < maxCount) {
        long long a = 0, b = 0; float c, t, g, v, tr, lv, ts = 0, fm = 0; unsigned fl = 0; int used = 0;
        if (std::sscanf(p, "%lld,%lld,%f,%f,%f,%f,%f,%f,%u,%f,%f;%n", &a, &b, &c, &t, &g, &v, &tr, &lv, &fl, &ts, &fm, &used) < 11 || used == 0) {
            ts = 0; fm = 0; used = 0; // formato antigo, sem tempo e timbre
            if (std::sscanf(p, "%lld,%lld,%f,%f,%f,%f,%f,%f,%u;%n", &a, &b, &c, &t, &g, &v, &tr, &lv, &fl, &used) < 9 || used == 0) break;
        }
        if (b > a) {
            EditNote& e = out[n++];
            e.start = a; e.end = b; e.center = c; e.target = t; e.gainDb = std::max(-24.f, std::min(12.f, g));
            e.vibrato = std::max(0.f, std::min(1.f, v)); e.transition = std::max(0.005f, std::min(0.5f, tr)); e.level = lv; e.flags = fl;
            e.timeShift = std::max(-0.15f, std::min(0.15f, ts)); e.formant = std::max(-6.f, std::min(6.f, fm));
        }
        p += used;
    }
    std::sort(out, out + n, noteLess);
    return n;
}

// ── base64 ──
inline std::string b64encode(const std::vector<uint8_t>& d)
{
    static const char* tb = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string s;
    s.reserve((d.size() + 2) / 3 * 4);
    for (size_t i = 0; i < d.size(); i += 3) {
        const uint32_t v = uint32_t(d[i]) << 16 | (i + 1 < d.size() ? uint32_t(d[i + 1]) << 8 : 0) | (i + 2 < d.size() ? d[i + 2] : 0);
        s += tb[(v >> 18) & 63]; s += tb[(v >> 12) & 63];
        s += i + 1 < d.size() ? tb[(v >> 6) & 63] : '=';
        s += i + 2 < d.size() ? tb[v & 63] : '=';
    }
    return s;
}
inline std::vector<uint8_t> b64decode(const std::string& s)
{
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        return c == '+' ? 62 : c == '/' ? 63 : -1;
    };
    std::vector<uint8_t> d;
    uint32_t acc = 0; int bits = 0;
    for (char c : s) {
        const int v = val(c);
        if (v < 0) continue;
        acc = (acc << 6) | uint32_t(v); bits += 6;
        if (bits >= 8) { bits -= 8; d.push_back(uint8_t((acc >> bits) & 255)); }
    }
    return d;
}

// Formato: "v1;sr;bpm;bpb;bar1;" + base64 de trechos contínuos:
//   [início int64][passo uint16][quantidade uint32] e, por ponto, [nota×100 uint16][volume uint8]
inline std::string Analysis::encode() const
{
    const int n = size();
    std::vector<uint8_t> d;
    auto put = [&](uint64_t v, int bytes) { for (int b = 0; b < bytes; ++b) d.push_back(uint8_t(v >> (8 * b))); };
    int i = 0;
    while (i < n) {
        int j = i + 1;
        const int64_t step = j < n ? frames[size_t(j)].t - frames[size_t(i)].t : 384;
        while (j < n && frames[size_t(j)].t - frames[size_t(j - 1)].t == step && step > 0 && step < 65536) ++j;
        if (j == i + 1 && (step <= 0 || step >= 65536)) j = i + 1;
        put(uint64_t(frames[size_t(i)].t), 8); put(uint64_t(step > 0 && step < 65536 ? step : 384), 2); put(uint64_t(j - i), 4);
        for (int k = i; k < j; ++k) {
            put(uint64_t(std::lround(std::max(0.f, std::min(655.f, frames[size_t(k)].midi)) * 100)), 2);
            put(uint64_t(std::lround(std::min(1.f, std::sqrt(std::max(0.f, frames[size_t(k)].rms))) * 255)), 1);
        }
        i = j;
    }
    char head[160];
    std::snprintf(head, sizeof head, "v1;%.0f;%.6f;%.3f;%.1f;", sampleRate.load(), bpm.load(), beatsPerBar.load(), bar1Frame.load());
    return std::string(head) + b64encode(d);
}

inline void Analysis::decode(const std::string& text)
{
    loading.store(true, std::memory_order_release);
    count.store(0, std::memory_order_release);
    double sr = 48000, b = 120, bpb = 4, b1 = 0;
    int used = 0;
    if (std::sscanf(text.c_str(), "v1;%lf;%lf;%lf;%lf;%n", &sr, &b, &bpb, &b1, &used) >= 4 && used > 0) {
        sampleRate = sr; bpm = b; beatsPerBar = bpb; bar1Frame = b1;
        const std::vector<uint8_t> d = b64decode(text.substr(size_t(used)));
        size_t p = 0;
        auto get = [&](int bytes) { uint64_t v = 0; for (int k = 0; k < bytes && p < d.size(); ++k) v |= uint64_t(d[p++]) << (8 * k); return v; };
        int n = 0;
        while (p + 14 <= d.size() && n < kCapacity) {
            const int64_t t0 = int64_t(get(8));
            const int64_t step = int64_t(get(2));
            const uint32_t cnt = uint32_t(get(4));
            for (uint32_t k = 0; k < cnt && p + 3 <= d.size() && n < kCapacity; ++k) {
                const float midi = float(get(2)) / 100.f;
                const float r = float(get(1)) / 255.f;
                frames[size_t(n++)] = AFrame{t0 + int64_t(k) * step, midi, r * r};
            }
        }
        count.store(n, std::memory_order_release);
    }
    version.fetch_add(1, std::memory_order_acq_rel);
    loading.store(false, std::memory_order_release);
}

// nota permitida mais próxima numa máscara de escala (12 bits)
inline float snapToScale(float midi, uint16_t mask)
{
    const int base = int(std::lround(midi));
    float best = float(base), bd = 1e9f;
    for (int d = -6; d <= 6; ++d) {
        const int note = base + d;
        if (!((mask >> (((note % 12) + 12) % 12)) & 1)) continue;
        const float dist = std::fabs(float(note) - midi);
        if (dist < bd) { bd = dist; best = float(note); }
    }
    return best;
}

} // namespace htune
