/*
 * H-Tune — correção de afinação vocal
 * Copyright (C) 2026 Anderson Höfelmann
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tela do plugin (NanoVG). Desenhada numa base de 880 × 610 e ampliada para
 * ocupar a janela: funciona de notebooks a monitores grandes.
 */
#include "DistrhoUI.hpp"
#include "HTunePlugin.hpp"
#include "HTuneShared.hpp"
#include "../src/fonts/Fonts.hpp"

#include <cmath>
#include <cstdio>
#include <random>
#include <sys/stat.h>
#include <cstring>
#include <deque>
#include <functional>
#include <string>
#include <vector>

START_NAMESPACE_DISTRHO

using namespace htune;

namespace {
const float BW = 880.f, BH = 610.f;

Color hex(uint32_t rgb, float a = 1.f)
{
    return Color(int((rgb >> 16) & 255), int((rgb >> 8) & 255), int(rgb & 255), a);
}

const uint32_t cBg = 0x14161B, cPanel = 0x1B1E25, cLine = 0x2A2E38, cDark = 0x12141A, cText = 0xE9ECF2,
               cMuted = 0xA3AAB8, cDim = 0x8A92A2, cAccent = 0x4C9BFF, cAmber = 0xF2A541, cWhiteKey = 0xDDE2EA;

std::string noteName(float midi)
{
    const int n = int(std::lround(midi));
    return std::string(kKeyNames[((n % 12) + 12) % 12]) + std::to_string(n / 12 - 1);
}

enum HitId {
    hNone, hTabAuto, hTabEditor, hPreset, hPresetItem, hPower, hDetect, hAddSection, hSegment, hDelete,
    hBarMinus, hBarPlus, hKey, hScale, hKnobAmount, hKnobNat, hToggleVib, hToggleOrig,
    // editor de notas
    eUndo, eAnalyze, eConfirmYes, eConfirmNo, eCenter, eOsc, eToolSel, eToolSplit, eZoomIn, eZoomOut, eFit,
    eOverview, eSectionJump, eRoll, eVolLane, eInsTune, eInsVib, eInsGain, eInsGainMinus, eInsGainPlus, eInsTrans,
    eInsKept, eInsReset, eToolTime, eQuant, eQuantGrid, eQuantApply, eQuantReset, eQuantStrength, eInsFormant, eInsTimeMinus, eInsTimePlus,
    hTimbre
};

struct Hit {
    float x, y, w, h;
    HitId id;
    int data;
};
} // namespace

class HTuneUI : public UI {
public:
    HTuneUI()
        : UI(DISTRHO_UI_DEFAULT_WIDTH, DISTRHO_UI_DEFAULT_HEIGHT)
    {
        const double sf = getScaleFactor();
        setGeometryConstraints(uint(780 * sf), uint(540 * sf), false, false);
        fReg = createFontFromMemory("inter", htune_fonts::interRegular, uint(htune_fonts::interRegularSize), false);
        fBold = createFontFromMemory("inter-semibold", htune_fonts::interSemiBold, uint(htune_fonts::interSemiBoldSize), false);
        fSym = createFontFromMemory("simbolos", htune_fonts::dejavuSymbols, uint(htune_fonts::dejavuSymbolsSize), false);
        values[kAmount] = 80; values[kNaturalness] = 65; values[kKeepVibrato] = 1;
        secs = sectionsFromString("1:0:0");
    }

protected:
    // ── vindo do plugin / Ardour ──
    void parameterChanged(uint32_t index, float value) override
    {
        if (index >= kParamCount) return;
        if (index == kOutSection && int(value) != int(values[kOutSection]) && values[kOutVoiced] > -1) {
            // acompanhando a música: seleciona o trecho que começou a tocar
            sel = std::min(int(value), int(secs.size()) - 1);
            setParameterValue(kHistSection, float(sel));
        }
        values[index] = value;
        if (index == kEditorMode) editorTab = value > 0.5f;
        if (index < kOutDetected) repaint();
    }

    void stateChanged(const char* key, const char* value) override
    {
        if (std::strcmp(key, "sections") == 0) {
            secs = sectionsFromString(value);
            sel = std::min(sel, int(secs.size()) - 1);
            repaint();
        } else if (std::strcmp(key, "voz") == 0) {
            voiceId = value ? value : "";
        } else if (std::strcmp(key, "notes") == 0) {
            std::vector<EditNote> tmp(kMaxNotes);
            const int n = parseNotes(value ? value : "", tmp.data(), kMaxNotes);
            tmp.resize(size_t(n));
            enotes = tmp;
            esel = std::min(esel, int(enotes.size()) - 1);
            repaint();
        }
    }

    void uiIdle() override
    {
        // linha da voz: guarda os últimos ~4 s
        const bool v = values[kOutVoiced] > 0.5f;
        history.push_back({v ? values[kOutDetected] : 0.f, v ? values[kOutResult] : 0.f});
        while (history.size() > 160) history.pop_front();
        if (toastTimer > 0) --toastTimer;
        if (editorTab || values[kAnalyze] > 0.5f || wasRecording) editorIdle();
        if (++voiceTick % 60 == 0) syncVoice();
        repaint();
    }

    // ── desenho ──
    void onNanoDisplay() override
    {
        if (editorTab) { drawEditor(); return; }
        const float W = float(getWidth()), H = float(getHeight());
        sc = std::min(W / BW, H / BH);
        ox = (W - BW * sc) * 0.5f;
        oy = (H - BH * sc) * 0.5f;
        hits.clear();

        beginPath(); rect(0, 0, W, H); fillColor(hex(cBg)); fill();
        save();
        translate(ox, oy);
        scale(sc, sc);

        drawHeader();
        drawSections();
        drawKeyPanel(20, 162, 250, 400);
        drawCenter(286, 162, 348, 400);
        drawControls(650, 162, 210, 400);
        drawFooter();
        if (presetOpen) drawPresetMenu();
        if (toastTimer > 0) drawToast();
        restore();
    }

    // ── mouse ──
    bool onMouse(const MouseEvent& ev) override
    {
        if (editorTab) return editorMouse(ev);
        const float x = float((ev.pos.getX() - ox) / sc), y = float((ev.pos.getY() - oy) / sc);
        lastMouseX = x;
        if (!ev.press) {
            if (dragParam >= 0) { editParameter(uint32_t(dragParam), false); dragParam = -1; }
            return false;
        }
        if (ev.button != 1) return false;
        const Hit* h = nullptr;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
            if (x >= it->x && x <= it->x + it->w && y >= it->y && y <= it->y + it->h) { h = &*it; break; }
        if (presetOpen && (!h || h->id != hPresetItem)) { presetOpen = false; repaint(); if (!h || h->id == hPreset) return true; }
        if (!h) return false;
        click(*h, y);
        repaint();
        return true;
    }

    bool onMotion(const MotionEvent& ev) override
    {
        if (editorTab) return editorMotion(ev);
        if (dragParam < 0) return false;
        const float y = float((ev.pos.getY() - oy) / sc);
        if (dragParam == kFormant) { setTimbreFromX(float((ev.pos.getX() - ox) / sc)); repaint(); return true; }
        setParam(uint32_t(dragParam), std::max(0.f, std::min(100.f, dragStartValue + (dragStartY - y) * 0.6f)));
        repaint();
        return true;
    }

    bool onKeyboard(const KeyboardEvent& ev) override
    {
        return editorTab ? editorKey(ev) : false;
    }

    bool onScroll(const ScrollEvent& ev) override
    {
        if (editorTab) return editorScroll(ev);
        const float x = float((ev.pos.getX() - ox) / sc), y = float((ev.pos.getY() - oy) / sc);
        for (const Hit& h : hits)
            if (h.id == hTimbre && x >= h.x && x <= h.x + h.w && y >= h.y && y <= h.y + h.h) {
                setParam(kFormant, std::max(-6.f, std::min(6.f, values[kFormant] + (ev.delta.getY() > 0 ? 0.5f : -0.5f))), true);
                repaint();
                return true;
            }
        for (const Hit& h : hits)
            if ((h.id == hKnobAmount || h.id == hKnobNat) && x >= h.x && x <= h.x + h.w && y >= h.y && y <= h.y + h.h) {
                const uint32_t p = h.id == hKnobAmount ? kAmount : kNaturalness;
                setParam(p, std::max(0.f, std::min(100.f, values[p] + float(ev.delta.getY()) * 2.f)), true);
                repaint();
                return true;
            }
        return false;
    }

private:
    // ───────────────────────────── ações ─────────────────────────────
    void click(const Hit& h, float y)
    {
        Section& cur = secs[size_t(sel)];
        switch (h.id) {
        case hTabAuto: editorTab = false; setParam(kEditorMode, 0.f, true); break;
        case hTabEditor: editorTab = true; setParam(kEditorMode, 1.f, true); break;
        case hPreset: presetOpen = !presetOpen; break;
        case hPresetItem: {
            static const float p[4][3] = {{80, 65, 1}, {50, 85, 1}, {100, 35, 1}, {100, 0, 0}};
            setParam(kAmount, p[h.data][0], true); setParam(kNaturalness, p[h.data][1], true); setParam(kKeepVibrato, p[h.data][2], true);
            presetIndex = h.data; presetOpen = false;
            break;
        }
        case hPower: setParam(kListenOriginal, values[kListenOriginal] > 0.5f ? 0.f : 1.f, true); break;
        case hToggleOrig: setParam(kListenOriginal, values[kListenOriginal] > 0.5f ? 0.f : 1.f, true); break;
        case hToggleVib: setParam(kKeepVibrato, values[kKeepVibrato] > 0.5f ? 0.f : 1.f, true); presetIndex = -1; break;
        case hTimbre:
            dragParam = kFormant; editParameter(kFormant, true);
            setTimbreFromX(lastMouseX);
            break;
        case hKnobAmount: case hKnobNat:
            dragParam = h.id == hKnobAmount ? kAmount : kNaturalness;
            dragStartY = y; dragStartValue = values[dragParam];
            editParameter(uint32_t(dragParam), true);
            presetIndex = -1;
            break;
        case hSegment: sel = h.data; setParameterValue(kHistSection, float(sel)); break;
        case hKey: cur.key = h.data; pushSections(); break;
        case hScale: cur.scale = h.data; pushSections(); break;
        case hAddSection: addSection(); break;
        case hDelete:
            if (sel > 0) { secs.erase(secs.begin() + sel); sel = std::max(0, sel - 1); pushSections(); setParameterValue(kHistSection, float(sel)); }
            break;
        case hBarMinus: case hBarPlus: {
            if (sel == 0) break;
            const int lo = secs[size_t(sel - 1)].bar + 1;
            const int hi = sel + 1 < int(secs.size()) ? secs[size_t(sel + 1)].bar - 1 : 100000;
            cur.bar = std::max(lo, std::min(hi, cur.bar + (h.id == hBarPlus ? 1 : -1)));
            pushSections();
            break;
        }
        case hDetect: detectKeyForSelection(); break;
        default: break;
        }
    }

    void setTimbreFromX(float x)
    {
        float v = (x - timbreX) / timbreW * 12.f - 6.f;
        v = std::round(std::max(-6.f, std::min(6.f, v)) * 2.f) / 2.f; // passos de meio semitom
        if (std::fabs(v) < 0.26f) v = 0.f;
        values[kFormant] = v;
        setParameterValue(kFormant, v);
    }

    void setParam(uint32_t index, float v, bool gesture = false)
    {
        values[index] = v;
        if (gesture) editParameter(index, true);
        setParameterValue(index, v);
        if (gesture) editParameter(index, false);
    }

    void pushSections() { setState("sections", sectionsToString(secs).c_str()); }

    void addSection()
    {
        if (int(secs.size()) >= kMaxSections) return;
        int bar = std::max(int(values[kOutBar]), secs[size_t(sel)].bar + 1);
        bool taken = true;
        while (taken) { taken = false; for (const Section& s : secs) if (s.bar == bar) { taken = true; bar += 4; } }
        Section n = secs[size_t(sel)];
        n.bar = bar;
        secs.push_back(n);
        std::sort(secs.begin(), secs.end(), [](const Section& a, const Section& b) { return a.bar < b.bar; });
        for (size_t i = 0; i < secs.size(); ++i) if (secs[i].bar == bar) sel = int(i);
        pushSections();
        setParameterValue(kHistSection, float(sel));
        toast("Novo trecho no compasso " + std::to_string(bar) + ". Escolha o tom dele à esquerda.");
    }

    void detectKeyForSelection()
    {
        float h[12], total = 0;
        for (int k = 0; k < 12; ++k) { h[k] = values[kOutHist0 + k]; total += h[k]; }
        if (total < 0.5f) { toast("Toque este trecho com a voz uma vez; depois clique de novo."); return; }
        int key, scale;
        detectKey(h, key, scale);
        secs[size_t(sel)].key = key;
        secs[size_t(sel)].scale = scale;
        pushSections();
        toast("Tom detectado neste trecho: " + sectionName(secs[size_t(sel)]) + ".");
    }

    void toast(const std::string& msg) { toastText = msg; toastTimer = 150; }

    // ── envia as notas desta voz para o H-Chord (aba "Harmonizar pela voz") ──
    // Um arquivo por faixa em ~/.local/share/h-tune-vozes, atualizado sozinho
    // quando as notas mudam. O H-Chord lê todas as vozes dessa pasta.
    static std::string voicesDir()
    {
        const char* x = std::getenv("XDG_DATA_HOME");
        if (x && *x) return std::string(x) + "/h-tune-vozes";
        const char* h = std::getenv("HOME");
        return std::string(h ? h : ".") + "/.local/share/h-tune-vozes";
    }

    void syncVoice()
    {
        HTunePlugin* p = plug();
        if (!p || enotes.empty()) return;
        const Analysis& a = p->getAnalysis();
        const double sr = a.sampleRate.load();
        std::string body;
        char line[96];
        for (const EditNote& e : enotes) {
            const double s0 = warpToDst(enotes.data(), int(enotes.size()), double(e.start), sr);
            const double s1 = warpToDst(enotes.data(), int(enotes.size()), double(e.end), sr);
            std::snprintf(line, sizeof line, "nota %.0f %.0f %.3f\n", s0, s1, double(e.target));
            body += line;
        }
        std::snprintf(line, sizeof line, "taxa %.0f\nbpm %.6f\ncompasso %.0f\ninicio %.0f\n", sr, a.bpm.load(), a.beatsPerBar.load(), a.bar1Frame.load());
        const std::string head = line;
        if (head + body == lastVoiceSent) return;
        if (voiceId.empty()) {
            std::random_device rd;
            char id[24];
            std::snprintf(id, sizeof id, "%08x%04x", rd(), rd() & 0xFFFF);
            voiceId = id;
            setState("voz", voiceId.c_str());
        }
        const std::string dir = voicesDir();
        const char* h = std::getenv("HOME");
        if (h) { mkdir((std::string(h) + "/.local").c_str(), 0755); mkdir((std::string(h) + "/.local/share").c_str(), 0755); }
        mkdir(dir.c_str(), 0755);
        const std::string path = dir + "/" + voiceId + ".txt", tmp = path + ".tmp";
        FILE* f = std::fopen(tmp.c_str(), "w");
        if (!f) return;
        std::fprintf(f, "H-TUNE-VOZ 1\nid %s\n%s%s", voiceId.c_str(), head.c_str(), body.c_str());
        std::fclose(f);
        if (std::rename(tmp.c_str(), path.c_str()) == 0) {
            if (lastVoiceSent.empty()) toast("Notas desta voz disponíveis no H-Chord (aba \"Harmonizar pela voz\").");
            lastVoiceSent = head + body;
            voiceNotesSent = int(enotes.size());
        }
    }

    // ───────────────────────────── desenho ─────────────────────────────
    void box(float x, float y, float w, float h, float r, uint32_t fillC, uint32_t strokeC = 0, float fa = 1.f)
    {
        beginPath(); roundedRect(x, y, w, h, r); fillColor(hex(fillC, fa)); fill();
        if (strokeC) { strokeColor(hex(strokeC)); strokeWidth(1.f); stroke(); }
    }

    // texto com troca automática para a fonte de símbolos (♯ ♭ ← → − ¢)
    float txt(float x, float y, const std::string& s, float size, uint32_t color, bool bold = false, int align = ALIGN_LEFT, float alpha = 1.f)
    {
        struct Run { std::string t; bool sym; };
        std::vector<Run> runs;
        for (size_t i = 0; i < s.size();) {
            const unsigned char c = (unsigned char)s[i];
            const size_t len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
            const std::string ch = s.substr(i, len);
            const bool sym = ch == "♯" || ch == "♭" || ch == "←" || ch == "→" || ch == "−" || ch == "¢";
            if (runs.empty() || runs.back().sym != sym) runs.push_back({"", sym});
            runs.back().t += ch;
            i += len;
        }
        fontSize(size);
        float total = 0;
        std::vector<float> widths;
        for (const Run& r : runs) {
            fontFaceId(r.sym ? fSym : (bold ? fBold : fReg));
            Rectangle<float> b;
            const float wdt = textBounds(0, 0, r.t.c_str(), nullptr, b);
            widths.push_back(wdt); total += wdt;
        }
        float cx = x;
        if (align & ALIGN_CENTER) cx = x - total / 2;
        else if (align & ALIGN_RIGHT) cx = x - total;
        fillColor(hex(color, alpha));
        textAlign(ALIGN_LEFT | ALIGN_MIDDLE);
        for (size_t i = 0; i < runs.size(); ++i) {
            fontFaceId(runs[i].sym ? fSym : (bold ? fBold : fReg));
            text(cx, y, runs[i].t.c_str(), nullptr);
            cx += widths[i];
        }
        return total;
    }

    void label(float x, float y, const std::string& s) { txt(x, y, s, 10.5f, cMuted, true); }

    void addHit(float x, float y, float w, float h, HitId id, int data = 0) { hits.push_back({x, y, w, h, id, data}); }

    void button(float x, float y, float w, float h, const std::string& s, bool on, HitId id, int data = 0, float fs = 12.f)
    {
        if (on) box(x, y, w, h, 8, cAccent, 0, 0.16f);
        else box(x, y, w, h, 8, cDark);
        beginPath(); roundedRect(x + .5f, y + .5f, w - 1, h - 1, 8); strokeColor(hex(on ? cAccent : cLine)); strokeWidth(1); stroke();
        txt(x + w / 2, y + h / 2, s, fs, on ? cText : cMuted, true, ALIGN_CENTER);
        addHit(x, y, w, h, id, data);
    }

    void drawHeader()
    {
        box(0, 0, BW, 68, 0, cPanel);
        beginPath(); moveTo(0, 67.5f); lineTo(BW, 67.5f); strokeColor(hex(cLine)); stroke();
        // logo
        box(20, 21, 26, 26, 7, cAccent);
        beginPath(); moveTo(27, 27); lineTo(27, 41); moveTo(39, 27); lineTo(39, 41); moveTo(27, 34); lineTo(39, 34);
        strokeColor(hex(cBg)); strokeWidth(2.6f); lineCap(ROUND); stroke();
        txt(54, 34, "H-Tune", 20, cText, true);
        // abas
        box(136, 17, 222, 34, 10, cDark, cLine);
        const bool a = !editorTab;
        box(139, 20, 100, 28, 8, a ? 0x2A2F3A : cDark); txt(189, 34, "Automático", 12.5f, a ? cText : cMuted, true, ALIGN_CENTER);
        addHit(139, 20, 100, 28, hTabAuto);
        box(241, 20, 114, 28, 8, !a ? 0x2A2F3A : cDark); txt(298, 34, "Editor de notas", 12.5f, !a ? cText : cMuted, true, ALIGN_CENTER);
        addHit(241, 20, 114, 28, hTabEditor);
        // preset
        static const char* names[4] = {"Afinado e natural", "Só um toque", "Correção firme", "Efeito robô"};
        txt(612, 34, "Preset", 12, cMuted, false, ALIGN_RIGHT);
        box(622, 16, 166, 36, 9, cDark, cLine);
        txt(634, 34, presetIndex >= 0 ? names[presetIndex] : "Personalizado", 13, cText, false);
        beginPath(); moveTo(770, 31); lineTo(774, 35); lineTo(778, 31); strokeColor(hex(cMuted)); strokeWidth(1.6f); stroke();
        addHit(622, 16, 166, 36, hPreset);
        // ligar / comparar
        const bool orig = values[kListenOriginal] > 0.5f;
        box(800, 14, 40, 40, 10, cDark, cLine);
        beginPath(); arc(820, 35, 7, -1.05f, 4.19f, CW); moveTo(820, 25); lineTo(820, 33);
        strokeColor(hex(orig ? cDim : cAccent)); strokeWidth(1.8f); lineCap(ROUND); stroke();
        addHit(800, 14, 40, 40, hPower);
    }

    void drawSections()
    {
        label(20, 96, "TONS DA MÚSICA · CADA TRECHO COM O SEU");
        // botões à direita
        box(610, 84, 112, 26, 8, cBg, 0);
        beginPath(); roundedRect(610.5f, 84.5f, 111, 25, 8); strokeColor(hex(0x3A3F4C)); strokeWidth(1); stroke();
        txt(666, 97, "Detectar pela gravação", 11, cMuted, false, ALIGN_CENTER);
        addHit(610, 84, 112, 26, hDetect);
        box(728, 84, 132, 26, 8, cPanel, cLine);
        txt(794, 97, "+ Mudança de tom", 11.5f, cText, true, ALIGN_CENTER);
        addHit(728, 84, 132, 26, hAddSection);

        // faixa de trechos: largura proporcional ao número de compassos
        const int n = int(secs.size());
        const int playing = int(values[kOutSection]);
        std::vector<float> span(static_cast<size_t>(n), 0.f);
        float tot = 0;
        for (int i = 0; i < n; ++i) {
            const int len = i + 1 < n ? secs[size_t(i + 1)].bar - secs[size_t(i)].bar : 16;
            span[size_t(i)] = std::max(4.f, std::min(32.f, float(len)));
            tot += span[size_t(i)];
        }
        float x = 20;
        const float avail = 840 - 4 * (n - 1);
        for (int i = 0; i < n; ++i) {
            const float w = avail * span[size_t(i)] / tot;
            const bool on = i == sel;
            if (on) box(x, 118, w, 36, 8, cAccent, 0, 0.16f); else box(x, 118, w, 36, 8, cPanel);
            beginPath(); roundedRect(x + .5f, 118.5f, w - 1, 35, 8); strokeColor(hex(on ? cAccent : cLine)); strokeWidth(1); stroke();
            scissor(x, 118, w - 4, 36);
            const std::string bars = i + 1 < n ? "c. " + std::to_string(secs[size_t(i)].bar) + "–" + std::to_string(secs[size_t(i + 1)].bar - 1)
                                               : "c. " + std::to_string(secs[size_t(i)].bar) + " em diante";
            const float tw = txt(x + 10, 136, sectionName(secs[size_t(i)]), 12, cText, true);
            txt(x + 16 + tw, 136, bars + (i == playing ? " · tocando" : ""), 11.5f, cMuted, false);
            resetScissor();
            addHit(x, 118, w, 36, hSegment, i);
            x += w + 4;
        }
    }

    void drawKeyPanel(float x, float y, float w, float h)
    {
        box(x, y, w, h, 14, cPanel, cLine);
        const Section& s = secs[size_t(sel)];
        label(x + 16, y + 20, "TOM DESTE TRECHO");
        if (sel > 0) {
            const float bx = x + w - 30;
            box(bx, y + 9, 22, 22, 6, cDark, cLine); txt(bx + 11, y + 20, "×", 14, cMuted, false, ALIGN_CENTER);
            addHit(bx, y + 9, 22, 22, hDelete);
        }
        txt(x + 16, y + 50, sectionName(s), 22, cText, true);
        // compasso de início
        txt(x + 16, y + 82, sel == 0 ? "Começa no compasso 1" : "Começa no compasso", 12, cMuted);
        if (sel > 0) {
            box(x + 140, y + 70, 24, 24, 6, cDark, cLine); txt(x + 152, y + 82, "−", 14, cText, false, ALIGN_CENTER);
            addHit(x + 140, y + 70, 24, 24, hBarMinus);
            txt(x + 186, y + 82, std::to_string(s.bar), 14, cText, true, ALIGN_CENTER);
            box(x + 208, y + 70, 24, 24, 6, cDark, cLine); txt(x + 220, y + 82, "+", 14, cText, false, ALIGN_CENTER);
            addHit(x + 208, y + 70, 24, 24, hBarPlus);
        }
        // tons
        const float gx = x + 16, gw = (w - 32 - 18) / 4;
        for (int k = 0; k < 12; ++k) {
            const float bx = gx + float(k % 4) * (gw + 6), by = y + 106 + float(k / 4) * 36;
            button(bx, by, gw, 30, kKeyNames[k], s.key == k, hKey, k);
        }
        // escalas
        const float sw = (w - 32 - 6) / 2;
        for (int k = 0; k < kScaleCount; ++k)
            button(gx + float(k % 2) * (sw + 6), y + 222 + float(k / 2) * 36, sw, 30, kScaleNames[k], s.scale == k, hScale, k);
        fontFaceId(fReg); fontSize(11.5f); fillColor(hex(cDim)); textAlign(ALIGN_LEFT | ALIGN_TOP);
        textBox(gx, y + 306, w - 32, "Passagem fora do tom? Use Cromática no trecho: corrige para o semitom mais próximo, sem forçar escala.", nullptr);
    }

    void drawCenter(float x, float y, float w, float h)
    {
        box(x, y, w, h, 14, cPanel, cLine);
        label(x + 20, y + 22, "VOCÊ CANTOU");
        txt(x + w - 20, y + 22, "VAI SOAR COMO", 10.5f, cMuted, true, ALIGN_RIGHT);
        const bool voiced = values[kOutVoiced] > 0.5f;
        const float det = values[kOutDetected], res = values[kOutResult];
        auto centsText = [](float m) {
            const int c = int(std::lround((m - std::round(m)) * 100));
            if (std::abs(c) < 5) return std::string("afinado");
            return std::to_string(std::abs(c)) + " cents " + (c < 0 ? "abaixo" : "acima");
        };
        if (voiced) {
            const bool off = std::fabs(det - std::round(det)) > 0.05f;
            txt(x + 20, y + 72, noteName(det), 46, off ? cAmber : cAccent, true);
            txt(x + 20, y + 110, centsText(det), 13, off ? cAmber : cAccent);
            txt(x + w - 20, y + 72, noteName(res), 46, cAccent, true, ALIGN_RIGHT);
            txt(x + w - 20, y + 110, centsText(res), 13, cAccent, false, ALIGN_RIGHT);
            beginPath(); moveTo(x + w / 2 - 22, y + 72); lineTo(x + w / 2 + 18, y + 72); moveTo(x + w / 2 + 11, y + 65); lineTo(x + w / 2 + 18, y + 72); lineTo(x + w / 2 + 11, y + 79);
            strokeColor(hex(0x5B6270)); strokeWidth(2); lineCap(ROUND); stroke();
        } else {
            txt(x + w / 2, y + 80, "Cante ou dê play na gravação", 15, cDim, false, ALIGN_CENTER);
        }
        // medidor de cents
        const float my = y + 128, mx = x + 20, mw = w - 40;
        box(mx, my, mw, 28, 8, 0x22262E);
        box(mx + mw * 0.44f, my, mw * 0.12f, 28, 0, cAccent, 0, 0.14f);
        beginPath(); moveTo(mx + mw / 2, my + 4); lineTo(mx + mw / 2, my + 24); strokeColor(hex(cAccent, 0.5f)); strokeWidth(2); stroke();
        if (voiced) {
            auto mark = [&](float m, uint32_t c) {
                const float cents = std::max(-50.f, std::min(50.f, (m - std::round(m)) * 100));
                const float px = mx + mw * (0.5f + cents / 100.f);
                box(px - 2, my - 4, 4, 36, 2, c);
            };
            mark(det, cAmber);
            mark(res, cAccent);
        }
        txt(mx, my + 40, "−50¢ baixo", 10.5f, cDim);
        txt(mx + mw / 2, my + 40, "afinado", 10.5f, cDim, false, ALIGN_CENTER);
        txt(mx + mw, my + 40, "alto +50¢", 10.5f, cDim, false, ALIGN_RIGHT);

        // linha da voz
        const float hy = y + 192, hh = 66;
        txt(x + 20, hy, "Sua voz nos últimos segundos", 11, cMuted);
        box(x + 20, hy + 10, w - 40, hh, 8, 0x171A20);
        drawHistory(x + 20, hy + 10, w - 40, hh);

        // teclado com as notas do trecho tocando
        const int ps = std::min(int(values[kOutSection]), int(secs.size()) - 1);
        const Section& s = secs[size_t(std::max(0, ps))];
        const uint16_t m = scaleMask(s.key, s.scale);
        txt(x + 20, y + 296, "Notas permitidas em " + sectionName(s) + " (trecho tocando)", 11, cMuted);
        const float kw = (w - 40 - 11 * 4) / 12;
        const int hot = voiced ? ((int(std::lround(res)) % 12) + 12) % 12 : -1;
        for (int k = 0; k < 12; ++k) {
            const float kx = x + 20 + float(k) * (kw + 4), ky = y + 308;
            const bool on = (m >> k) & 1;
            box(kx, ky, kw, 52, 6, k == hot ? cAccent : on ? cWhiteKey : cLine);
            if (on || k == hot) {
                std::string nm = kKeyNames[k];
                if (nm.size() > 4) nm = nm.substr(0, nm.size()); // nomes com ♯/♭ cabem pequenos
                txt(kx + kw / 2, ky + 42, nm, 9.5f, k == hot ? cBg : 0x3A3F4C, true, ALIGN_CENTER);
            }
        }
    }

    void drawHistory(float x, float y, float w, float h)
    {
        // escala vertical: ±1,5 semitom em torno da última nota
        float ref = -1;
        for (auto it = history.rbegin(); it != history.rend(); ++it) if (it->det > 0) { ref = std::round(it->res > 0 ? it->res : it->det); break; }
        if (ref < 0) return;
        beginPath(); moveTo(x + 4, y + h / 2); lineTo(x + w - 4, y + h / 2); strokeColor(hex(0x2E333E)); strokeWidth(1); stroke();
        auto plot = [&](bool result, uint32_t c, float wdt) {
            beginPath();
            bool pen = false;
            const size_t n = history.size();
            for (size_t i = 0; i < n; ++i) {
                const float v = result ? history[i].res : history[i].det;
                const float px = x + 4 + (w - 8) * float(i) / 159.f;
                if (v <= 0) { pen = false; continue; }
                const float py = y + h / 2 - std::max(-1.5f, std::min(1.5f, v - ref)) / 1.5f * (h / 2 - 6);
                if (!pen) { moveTo(px, py); pen = true; } else lineTo(px, py);
            }
            strokeColor(hex(c)); strokeWidth(wdt); lineCap(ROUND); lineJoin(ROUND); stroke();
        };
        plot(true, cAccent, 3.f);    // como sai (verde)
        plot(false, cAmber, 1.6f); // como foi cantado (laranja), por cima
    }

    void knob(float x, float y, float w, const char* name, const char* hint, float v, uint32_t color, HitId id)
    {
        box(x, y, w, 92, 14, cPanel, cLine);
        const float cx = x + 44, cy = y + 46, r = 27;
        const float a0 = 0.75f * float(M_PI), a1 = 2.25f * float(M_PI);
        beginPath(); arc(cx, cy, r, a0, a1, CW); strokeColor(hex(cLine)); strokeWidth(6); lineCap(ROUND); stroke();
        if (v > 0.5f) { beginPath(); arc(cx, cy, r, a0, a0 + (a1 - a0) * v / 100.f, CW); strokeColor(hex(color)); strokeWidth(6); stroke(); }
        txt(cx, cy, std::to_string(int(std::lround(v))) + "%", 13, cText, true, ALIGN_CENTER);
        txt(x + 84, y + 32, name, 14, cText, true);
        fontFaceId(fReg); fontSize(11); fillColor(hex(cMuted)); textAlign(ALIGN_LEFT | ALIGN_TOP);
        textBox(x + 84, y + 44, w - 94, hint, nullptr);
        addHit(x, y, w, 92, id);
    }

    void toggle(float x, float y, float w, const char* name, bool on, HitId id)
    {
        box(x, y, w, 44, 12, cPanel, cLine);
        txt(x + 14, y + 22, name, 13, cText);
        box(x + w - 54, y + 11, 40, 22, 11, on ? cAccent : 0x3A3F4C);
        beginPath(); circle(on ? x + w - 25 : x + w - 43, y + 22, 8); fillColor(hex(on ? cBg : cMuted)); fill();
        addHit(x, y, w, 44, id);
    }

    void drawControls(float x, float y, float w, float)
    {
        knob(x, y, w, "Correção", "Quanto puxa para a nota certa", values[kAmount], cAccent, hKnobAmount);
        knob(x, y + 104, w, "Naturalidade", "Mantém os deslizes entre as notas", values[kNaturalness], cAmber, hKnobNat);
        toggle(x, y + 208, w, "Manter vibrato", values[kKeepVibrato] > 0.5f, hToggleVib);
        toggle(x, y + 264, w, "Ouvir o original", values[kListenOriginal] > 0.5f, hToggleOrig);
        fontFaceId(fReg); fontSize(11); fillColor(hex(cDim)); textAlign(ALIGN_LEFT | ALIGN_TOP);
        // timbre da voz (formantes)
        const float ty = y + 320;
        box(x, ty, w, 80, 14, cPanel, cLine);
        const float fv = values[kFormant];
        txt(x + 14, ty + 20, "Timbre da voz", 14, cText, true);
        char fb[32]; std::snprintf(fb, sizeof fb, fv == 0.f ? "natural" : "%+.1f", double(fv));
        txt(x + w - 14, ty + 20, fb, 12.5f, fv == 0.f ? cMuted : cText, true, ALIGN_RIGHT);
        timbreX = x + 18; timbreW = w - 36;
        box(timbreX, ty + 44, timbreW, 6, 3, cLine);
        const float c = timbreX + timbreW / 2, px = timbreX + timbreW * (fv + 6.f) / 12.f;
        box(std::min(c, px), ty + 44, std::fabs(px - c), 6, 3, cAccent);
        beginPath(); moveTo(c, ty + 40); lineTo(c, ty + 54); strokeColor(hex(cDim)); strokeWidth(1); stroke();
        beginPath(); circle(px, ty + 47, 7); fillColor(hex(cText)); fill();
        txt(timbreX, ty + 66, "mais escuro", 10.5f, cDim);
        txt(timbreX + timbreW, ty + 66, "mais claro", 10.5f, cDim, false, ALIGN_RIGHT);
        addHit(x, ty + 30, w, 44, hTimbre);
    }

    void drawFooter()
    {
        beginPath(); moveTo(0, 578.5f); lineTo(BW, 578.5f); strokeColor(hex(cLine)); strokeWidth(1); stroke();
        const bool v = values[kOutVoiced] > 0.5f;
        txt(20, 594, std::string("Mono · ") + (v ? "voz detectada" : "aguardando voz") + " · compasso " + std::to_string(int(values[kOutBar])), 11.5f, cDim);
        txt(860, 594, "Atraso de 33 ms (no editor, 193 ms), compensado pelo Ardour · v0.1 alfa", 11.5f, cDim, false, ALIGN_RIGHT);
    }

    void drawPresetMenu()
    {
        static const char* names[4] = {"Afinado e natural", "Só um toque", "Correção firme", "Efeito robô"};
        static const char* hints[4] = {"Correção 80 · Naturalidade 65", "Correção 50 · Naturalidade 85", "Correção 100 · Naturalidade 35", "Correção 100 · sem vibrato"};
        box(622, 56, 238, 4 * 46 + 8, 10, 0x0E1014, cLine);
        for (int i = 0; i < 4; ++i) {
            const float y = 60 + float(i) * 46;
            if (i == presetIndex) box(626, y, 230, 42, 8, cAccent, 0, 0.14f);
            txt(638, y + 15, names[i], 13, cText, true);
            txt(638, y + 31, hints[i], 11, cMuted);
            addHit(626, y, 230, 42, hPresetItem, i);
        }
    }

    void drawToast()
    {
        fontFaceId(fReg); fontSize(12.5f);
        const float w = std::min(700.f, float(toastText.size()) * 6.4f + 40);
        box(440 - w / 2, 520, w, 36, 10, 0x0E1014, cAccent);
        txt(440, 538, toastText, 12.5f, cText, false, ALIGN_CENTER);
    }

#include "HTuneEditorUI.inc"

    struct HistPoint { float det, res; };

    float values[kParamCount] = {};
    std::vector<Section> secs;
    int sel = 0;
    std::deque<HistPoint> history;
    std::vector<Hit> hits;
    float sc = 1, ox = 0, oy = 0;
    int dragParam = -1;
    float timbreX = 0, timbreW = 1, lastMouseX = 0;
    float dragStartY = 0, dragStartValue = 0;
    bool editorTab = false, presetOpen = false;
    int presetIndex = 0;
    std::string toastText;
    int toastTimer = 0;
    std::string voiceId, lastVoiceSent;
    int voiceTick = 0, voiceNotesSent = 0;
    FontId fReg = -1, fBold = -1, fSym = -1;

    DISTRHO_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR(HTuneUI)
};

UI* createUI()
{
    return new HTuneUI();
}

END_NAMESPACE_DISTRHO
