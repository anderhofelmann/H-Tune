// H-Tune — tela do Editor de notas (incluída dentro da classe HTuneUI).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Desenhada em "pontos lógicos" (pixels ÷ escala da tela): numa janela maior
// aparecem mais compassos e os painéis laterais, não só tudo maior.

    // ───────────────────────────── dados do editor ─────────────────────────────
    std::vector<EditNote> enotes;
    std::vector<std::vector<EditNote>> undoStack;
    int esel = -1;
    float gCenter = 0.f, gOsc = 0.f;     // Afinar tudo: centro e oscilação (0..1)
    int64_t viewStart = 0;
    double viewLen = 0;                  // amostras visíveis
    uint32_t seenVersion = 0xffffffffu;
    int seenCount = -1, segTimer = 0;
    bool wasRecording = false, confirmReanalyze = false, followPlayhead = true;
    int etool = 0;                       // 0 = selecionar, 1 = dividir, 2 = tempo
    bool quantOpen = false;
    int qGrid = 1;                       // 0 = semínima, 1 = colcheia, 2 = semicolcheia
    float qStrength = 1.f;
    int hoverNote = -1;
    enum { dNone, dNote, dVolume, dOverview, dCenter, dOsc, dInsTune, dInsVib, dInsGain, dPan, dTime, dQuant, dInsFormant };
    int edrag = dNone, dragNote = -1;
    float dragX0 = 0, dragY0 = 0, dragV0 = 0;
    int64_t dragT0 = 0;
    bool dragMoved = false;
    float es = 1, Lw = 880, Lh = 610;    // escala e tamanho lógico do editor
    // geometria calculada no desenho
    float rollX = 0, rollY = 0, rollW = 0, rollH = 0, volY = 0, volH = 0, ovX = 0, ovY = 0, ovW = 0, ovH = 0;
    float pitchHi = 72, rowH = 20;
    int nRows = 13;
    struct Slider { float x, y, w; };
    float quantX = 0;
    Slider slCenter{}, slOsc{}, slTune{}, slVib{}, slGain{}, slQuant{}, slFormant{};

    HTunePlugin* plug() { return static_cast<HTunePlugin*>(getPluginInstancePointer()); }
    double sampleRate() { HTunePlugin* p = plug(); return p ? p->getAnalysis().sampleRate.load() : 48000.0; }

    // ───────────────────────────── conversões ─────────────────────────────
    float tToX(int64_t t) const { return rollX + float(double(t - viewStart) / viewLen) * rollW; }
    int64_t xToT(float x) const { return viewStart + int64_t(double(x - rollX) / rollW * viewLen); }
    float mToY(float m) const { return rollY + (pitchHi - m + 0.5f) * rowH; }
    int64_t shiftOf(const EditNote& e) { return int64_t(double(e.timeShift) * sampleRate()); }
    int64_t dStart(const EditNote& e) { return e.start + shiftOf(e); }
    int64_t dEnd(const EditNote& e) { return int64_t(warpToDst(enotes.data(), int(enotes.size()), double(e.end), sampleRate())); }
    int64_t toDst(int64_t t) { return int64_t(warpToDst(enotes.data(), int(enotes.size()), double(t), sampleRate())); }

    uint16_t maskAtTime(int64_t t)
    {
        HTunePlugin* p = plug();
        const int bar = p ? int(std::floor(p->getAnalysis().barAt(t))) : 1;
        int idx = 0;
        for (size_t i = 0; i < secs.size(); ++i) if (secs[i].bar <= bar) idx = int(i);
        return scaleMask(secs[size_t(idx)].key, secs[size_t(idx)].scale);
    }

    void pushUndo()
    {
        undoStack.push_back(enotes);
        if (undoStack.size() > 60) undoStack.erase(undoStack.begin());
    }
    void pushNotes() { setState("notes", notesToString(enotes).c_str()); }

    // Afinar tudo: notas sem edição manual e não mantidas
    void applyGlobals()
    {
        for (EditNote& n : enotes) {
            if (n.flags & kNoteManual) continue;
            if (n.flags & kNoteKept) { n.target = n.center; n.vibrato = 1.f; continue; }
            const float snap = snapToScale(n.center, maskAtTime(n.start));
            n.target = n.center + (snap - n.center) * gCenter;
            n.vibrato = 1.f - gOsc;
        }
    }

    void fitView()
    {
        HTunePlugin* p = plug();
        if (!p) return;
        const Analysis& a = p->getAnalysis();
        const int n = a.size();
        const double sr = a.sampleRate.load();
        if (n < 2) { viewStart = 0; viewLen = sr * 8; return; }
        viewStart = a[0].t - int64_t(sr * 0.5);
        viewLen = std::max(sr * 2, double(a[n - 1].t - a[0].t) + sr);
    }

    // chamada no uiIdle: acompanha a gravação e o cursor de reprodução
    void editorIdle()
    {
        HTunePlugin* p = plug();
        if (!p) return;
        const Analysis& a = p->getAnalysis();
        const double sr = a.sampleRate.load();
        if (viewLen <= 0) viewLen = sr * 8;
        const bool rec = values[kAnalyze] > 0.5f;
        const uint32_t ver = a.version.load();
        const int cnt = a.size();
        if (rec) {
            // durante a análise: refaz as notas de tempos em tempos
            if (cnt != seenCount && ++segTimer >= 10) {
                segTimer = 0; seenCount = cnt;
                enotes = segmentNotes(a, sr);
                applyGlobals();
            }
        } else if (wasRecording) {
            // terminou a análise: notas definitivas, enviadas ao áudio
            enotes = segmentNotes(a, sr);
            applyGlobals();
            pushNotes();
            undoStack.clear();
            esel = -1;
            fitView();
            followPlayhead = false; // mostra a música inteira (o "Ajustar" volta a seguir o cursor)
            toast(enotes.empty() ? "Nenhuma nota encontrada. Dê play na faixa com a voz e analise de novo."
                                 : std::to_string(enotes.size()) + " notas encontradas. Arraste um bloco para mudar a nota.");
        } else if (ver != seenVersion && cnt > 0 && enotes.empty()) {
            // sessão aberta com análise mas sem notas salvas
            enotes = segmentNotes(a, sr);
            applyGlobals();
            fitView();
        }
        if (ver != seenVersion) { seenVersion = ver; if (!rec) fitView(); }
        wasRecording = rec;

        // acompanha o cursor de reprodução
        if (followPlayhead && p->getIsPlaying() && edrag == dNone) {
            const int64_t ph = p->getPlayhead();
            if (ph < viewStart || ph > viewStart + int64_t(viewLen * 0.92))
                viewStart = ph - int64_t(viewLen * 0.08);
        }
    }

    // ───────────────────────────── desenho ─────────────────────────────
    void sliderDraw(const Slider& s, float v01, uint32_t color)
    {
        box(s.x, s.y - 3, s.w, 6, 3, cLine);
        box(s.x, s.y - 3, std::max(6.f, s.w * v01), 6, 3, color);
        beginPath(); circle(s.x + s.w * v01, s.y, 7); fillColor(hex(cText)); fill();
    }

    void drawEditor()
    {
        HTunePlugin* p = plug();
        const float W = float(getWidth()), H = float(getHeight());
        es = float(getScaleFactor()) * 1.1f;
        Lw = W / es; Lh = H / es;
        if (Lw < 880 || Lh < 600) { es = std::min(W / 880.f, H / 600.f); Lw = W / es; Lh = H / es; }
        hits.clear();
        beginPath(); rect(0, 0, W, H); fillColor(hex(cBg)); fill();
        save();
        scale(es, es);

        drawEditorHeader();
        if (!p) {
            txt(Lw / 2, Lh / 2, "Este programa não permite que a tela leia a análise da voz.", 15, cMuted, false, ALIGN_CENTER);
            txt(Lw / 2, Lh / 2 + 24, "O editor funciona no Ardour. Use o modo Automático aqui.", 13, cDim, false, ALIGN_CENTER);
            restore();
            return;
        }
        drawEditorToolbar();

        const bool wide = Lw >= 1350;
        const float top = 128, side = wide ? 260 : 0, insW = wide ? 300 : 0, bottomIns = wide ? 0 : 112;
        const float cx = 20 + side, cw = Lw - 40 - side - insW - (wide ? 16 : 0);
        if (wide) { drawSidePanel(20, top, 244, Lh - top - 20); }
        drawRollArea(cx, top, cw, Lh - top - 20 - bottomIns);
        if (wide) drawInspectorTall(Lw - 20 - insW, top, insW, Lh - top - 20);
        else drawInspectorBar(20, Lh - 20 - 100, Lw - 40, 100);
        if (quantOpen) drawQuantPopover();
        if (confirmReanalyze) drawConfirm();
        if (toastTimer > 0) {
            fontFaceId(fReg); fontSize(12.5f);
            const float w = std::min(760.f, float(toastText.size()) * 6.4f + 40);
            box(rollX + rollW / 2 - w / 2, rollY + 10, w, 36, 10, 0x0E1014, cAccent);
            txt(rollX + rollW / 2, rollY + 28, toastText, 12.5f, cText, false, ALIGN_CENTER);
        }
        restore();
    }

    void drawEditorHeader()
    {
        box(0, 0, Lw, 60, 0, cPanel);
        beginPath(); moveTo(0, 59.5f); lineTo(Lw, 59.5f); strokeColor(hex(cLine)); strokeWidth(1); stroke();
        box(20, 17, 26, 26, 7, cAccent);
        beginPath(); moveTo(27, 23); lineTo(27, 37); moveTo(39, 23); lineTo(39, 37); moveTo(27, 30); lineTo(39, 30);
        strokeColor(hex(cBg)); strokeWidth(2.6f); lineCap(ROUND); stroke();
        txt(54, 30, "H-Tune", 20, cText, true);
        box(136, 13, 222, 34, 10, cDark, cLine);
        box(139, 16, 100, 28, 8, cDark); txt(189, 30, "Automático", 12.5f, cMuted, true, ALIGN_CENTER);
        addHit(139, 16, 100, 28, hTabAuto);
        box(241, 16, 114, 28, 8, 0x2A2F3A); txt(298, 30, "Editor de notas", 12.5f, cText, true, ALIGN_CENTER);
        addHit(241, 16, 114, 28, hTabEditor);
        // desfazer
        box(Lw - 60, 10, 40, 40, 10, cDark, cLine);
        beginPath(); moveTo(Lw - 46, 24); lineTo(Lw - 50, 28); lineTo(Lw - 46, 32); moveTo(Lw - 50, 28); lineTo(Lw - 38, 28);
        bezierTo(Lw - 31, 28, Lw - 31, 38, Lw - 38, 38); lineTo(Lw - 42, 38);
        strokeColor(hex(undoStack.empty() ? cDim : cMuted)); strokeWidth(1.7f); lineCap(ROUND); stroke();
        addHit(Lw - 60, 10, 40, 40, eUndo);
        txt(Lw - 72, 30, "Tom: por trecho (defina no modo Automático)", 12, cDim, false, ALIGN_RIGHT);
    }

    void drawEditorToolbar()
    {
        const bool rec = values[kAnalyze] > 0.5f;
        float x = 20;
        const float y = 72;
        // analisar
        const float aw = 140;
        if (rec) box(x, y, aw, 40, 10, 0xE5484D, 0, 0.9f); else box(x, y, aw, 40, 10, cAccent);
        beginPath(); circle(x + 20, y + 20, 6); fillColor(hex(rec ? cText : cBg)); fill();
        txt(x + 34, y + 20, rec ? "Parar análise" : "Analisar a voz", 13, rec ? cText : cBg, true);
        addHit(x, y, aw, 40, eAnalyze);
        x += aw + 12;
        // afinar tudo
        const float gw = 380;
        box(x, y, gw, 40, 10, cDark, cLine);
        txt(x + 14, y + 20, "Afinar tudo", 13, cText, true);
        txt(x + 102, y + 20, "Centro", 11.5f, cMuted);
        slCenter = Slider{x + 146, y + 20, 70};
        sliderDraw(slCenter, gCenter, cAccent);
        addHit(x + 138, y + 6, 86, 28, eCenter);
        txt(x + 238, y + 20, "Oscilação", 11.5f, cMuted);
        slOsc = Slider{x + 298, y + 20, 70};
        sliderDraw(slOsc, gOsc, cAmber);
        addHit(x + 290, y + 6, 86, 28, eOsc);
        x += gw + 12;
        // ferramentas
        static const char* tools[3] = {"Selecionar", "Dividir", "Tempo"};
        box(x, y, 258, 40, 10, cDark, cLine);
        for (int k = 0; k < 3; ++k) {
            const float bx = x + 3 + float(k) * 84;
            box(bx, y + 3, 82, 34, 8, etool == k ? 0x2A2F3A : cDark);
            txt(bx + 41, y + 20, tools[k], 12.5f, etool == k ? cText : cMuted, true, ALIGN_CENTER);
            addHit(bx, y + 3, 82, 34, k == 0 ? eToolSel : k == 1 ? eToolSplit : eToolTime);
        }
        x += 270;
        // quantizar
        box(x, y, 110, 40, 10, quantOpen ? 0x2A2F3A : cDark, cLine);
        txt(x + 50, y + 20, "Quantizar", 12.5f, cText, true, ALIGN_CENTER);
        beginPath(); moveTo(x + 94, y + 18); lineTo(x + 98, y + 22); lineTo(x + 102, y + 18); strokeColor(hex(cMuted)); strokeWidth(1.5f); stroke();
        addHit(x, y, 110, 40, eQuant);
        quantX = x;
        x += 122;
        // zoom
        if (x + 196 < Lw - 20) {
            box(x, y, 196, 40, 10, cDark, cLine);
            txt(x + 20, y + 20, "−", 17, cText, false, ALIGN_CENTER); addHit(x + 4, y + 4, 32, 32, eZoomOut);
            const double sr = sampleRate();
            txt(x + 62, y + 20, std::to_string(int(std::lround(viewLen / sr))) + " s", 12, cMuted, false, ALIGN_CENTER);
            txt(x + 102, y + 20, "+", 17, cText, false, ALIGN_CENTER); addHit(x + 86, y + 4, 32, 32, eZoomIn);
            box(x + 122, y + 5, 70, 30, 7, 0x2A2F3A); txt(x + 157, y + 20, "Ajustar", 12, cText, true, ALIGN_CENTER);
            addHit(x + 122, y + 5, 70, 30, eFit);
        }
    }

    void drawQuantPopover()
    {
        const float w = 300, h = 176, y = 116;
        const float x = std::max(20.f, std::min(quantX, Lw - 20.f - w));
        box(x, y, w, h, 12, 0x0E1014, cLine);
        txt(x + 16, y + 22, "Quantizar: colocar as notas no tempo", 13, cText, true);
        txt(x + 16, y + 46, "Grade", 11.5f, cMuted);
        static const char* gn[3] = {"Semínima", "Colcheia", "Semicolch."};
        for (int k = 0; k < 3; ++k) button(x + 16 + float(k) * 92, y + 56, 86, 28, gn[k], qGrid == k, eQuantGrid, k, 11.5f);
        txt(x + 16, y + 104, "Força", 11.5f, cMuted);
        txt(x + w - 16, y + 104, std::to_string(int(std::lround(qStrength * 100))) + "%", 11.5f, cText, true, ALIGN_RIGHT);
        slQuant = Slider{x + 70, y + 104, w - 130};
        sliderDraw(slQuant, qStrength, cAccent);
        addHit(x + 62, y + 92, w - 114, 24, eQuantStrength);
        box(x + 16, y + 128, 128, 32, 9, cAccent); txt(x + 80, y + 144, "Aplicar", 12.5f, cBg, true, ALIGN_CENTER);
        addHit(x + 16, y + 128, 128, 32, eQuantApply);
        box(x + 152, y + 128, 132, 32, 9, cDark, cLine); txt(x + 218, y + 144, "Zerar tempos", 12.5f, cText, true, ALIGN_CENTER);
        addHit(x + 152, y + 128, 132, 32, eQuantReset);
    }

    void drawSidePanel(float x, float y, float w, float h)
    {
        box(x, y, w, h, 14, cPanel, cLine);
        label(x + 14, y + 20, "TRECHOS E TONS");
        float yy = y + 36;
        HTunePlugin* p = plug();
        for (size_t i = 0; i < secs.size() && yy < y + h * 0.55f; ++i) {
            const int b0 = secs[i].bar, b1 = i + 1 < secs.size() ? secs[i + 1].bar - 1 : -1;
            box(x + 12, yy, w - 24, 44, 9, cDark, cLine);
            txt(x + 24, yy + 15, sectionName(secs[i]), 13, cText, true);
            txt(x + 24, yy + 31, b1 > 0 ? "compassos " + std::to_string(b0) + "–" + std::to_string(b1) : "compasso " + std::to_string(b0) + " em diante", 11, cMuted);
            if (p) addHit(x + 12, yy, w - 24, 44, eSectionJump, int(i));
            yy += 50;
        }
        txt(x + 14, yy + 8, "Clique para ir ao trecho.", 11, cDim);
        float ay = y + h * 0.58f;
        label(x + 14, ay, "ATALHOS");
        static const char* sk[9][2] = {{"Subir/descer meio tom", "↑ ↓"}, {"Ajuste fino (5 cents)", "Ctrl + ↑ ↓"}, {"Volume da nota", "Shift + ↑ ↓"},
                                      {"Nota anterior/próxima", "← →"}, {"Afinar a nota", "A"}, {"Desfazer", "Ctrl + Z"},
                                      {"Zoom", "Ctrl + roda"}, {"Rolar a música", "roda do mouse"}, {"Mover no tempo", "Alt + ← →"}};
        for (int i = 0; i < 9; ++i) {
            ay += 24;
            txt(x + 14, ay, sk[i][0], 11.5f, 0xC3C9D4);
            txt(x + w - 14, ay, sk[i][1], 11, cText, true, ALIGN_RIGHT);
        }
        if (voiceNotesSent > 0 && ay + 40 < y + h) {
            txt(x + 14, y + h - 30, "Enviado ao H-Chord", 11.5f, cAccent, true);
            txt(x + 14, y + h - 14, std::to_string(voiceNotesSent) + " notas · aba Harmonizar pela voz", 10.5f, cMuted);
        }
    }

    void drawRollArea(float x, float y, float w, float h)
    {
        HTunePlugin* p = plug();
        const Analysis& a = p->getAnalysis();
        const double sr = a.sampleRate.load();
        const int n = a.size();
        const float keysW = 56;

        // visão geral da música
        ovX = x + keysW; ovY = y; ovW = w - keysW; ovH = 30;
        box(ovX, ovY, ovW, ovH, 8, 0x171A20, cLine);
        int64_t s0 = n ? a[0].t : 0, s1 = n ? a[n - 1].t : int64_t(sr * 8);
        s0 = std::min<int64_t>(s0, viewStart); s1 = std::max<int64_t>(s1, viewStart + int64_t(viewLen));
        const double span = std::max(1.0, double(s1 - s0));
        if (n) {
            beginPath();
            bool pen = false;
            const int stepI = std::max(1, n / 600);
            float lo = 1e9f, hi = -1e9f;
            for (int i = 0; i < n; i += stepI) if (a[i].midi > 0) { lo = std::min(lo, a[i].midi); hi = std::max(hi, a[i].midi); }
            for (int i = 0; i < n; i += stepI) {
                if (a[i].midi <= 0) { pen = false; continue; }
                const float px = ovX + float(double(a[i].t - s0) / span) * ovW;
                const float py = ovY + ovH - 6 - (a[i].midi - lo) / std::max(1.f, hi - lo) * (ovH - 12);
                if (!pen) { moveTo(px, py); pen = true; } else lineTo(px, py);
            }
            strokeColor(hex(0x5B6270)); strokeWidth(1.2f); stroke();
        }
        const float vx = ovX + float(double(viewStart - s0) / span) * ovW, vw = std::max(8.f, float(viewLen / span) * ovW);
        box(vx, ovY + 2, vw, ovH - 4, 6, cAccent, 0, 0.12f);
        beginPath(); roundedRect(vx, ovY + 2, vw, ovH - 4, 6); strokeColor(hex(cAccent)); strokeWidth(1.4f); stroke();
        if (!n) txt(ovX + 10, ovY + 15, "Música inteira (aparece depois da análise)", 11, cDim);
        addHit(ovX, ovY, ovW, ovH, eOverview);

        // régua de compassos e faixa de tons
        rollX = x + keysW; rollW = w - keysW;
        const float rulerY = y + 38, laneY = y + 60;
        rollY = laneY + 32;
        volH = std::min(90.f, h * 0.16f);
        rollH = h - (rollY - y) - volH - 10;
        volY = rollY + rollH + 10;

        // faixa de notas visível
        float lo = 1e9f, hi = -1e9f;
        for (const EditNote& e : enotes) { lo = std::min(lo, std::min(e.center, e.target)); hi = std::max(hi, std::max(e.center, e.target)); }
        if (lo > hi) { lo = 55; hi = 72; }
        lo = std::floor(lo) - 2; hi = std::ceil(hi) + 2;
        if (hi - lo < 14) { const float m = (hi + lo) / 2; lo = std::floor(m - 7); hi = lo + 14; }
        nRows = int(hi - lo) + 1;
        rowH = rollH / float(nRows);
        if (rowH < 12) { // muitas linhas: centraliza na nota selecionada ou no meio
            const int fitRows = int(rollH / 12);
            const float mid = esel >= 0 && esel < int(enotes.size()) ? enotes[size_t(esel)].target : (lo + hi) / 2;
            lo = std::floor(mid - fitRows / 2.f); hi = lo + float(fitRows) - 1; nRows = fitRows; rowH = rollH / float(nRows);
        }
        pitchHi = hi;

        // compassos
        const double barLen = std::max(1.0, double(a.timeOfBar(2) - a.timeOfBar(1)));
        const double pxPerBar = barLen / viewLen * rollW;
        const int barStep = pxPerBar < 26 ? 8 : pxPerBar < 50 ? 4 : pxPerBar < 90 ? 2 : 1;
        const int firstBar = std::max(1, int(std::floor(a.barAt(viewStart))));
        const int lastBar = int(std::ceil(a.barAt(viewStart + int64_t(viewLen))));

        // tons por trecho
        scissor(rollX, laneY, rollW, 28);
        for (size_t i = 0; i < secs.size(); ++i) {
            const int64_t t0 = a.timeOfBar(secs[i].bar), t1 = i + 1 < secs.size() ? a.timeOfBar(secs[i + 1].bar) : viewStart + int64_t(viewLen) + int64_t(sr);
            const float x0 = std::max(rollX, tToX(t0)), x1 = std::min(rollX + rollW, tToX(t1));
            if (x1 <= x0 + 2) continue;
            box(x0 + 1, laneY, x1 - x0 - 3, 26, 7, cPanel, cLine);
            txt(x0 + 10, laneY + 13, sectionName(secs[i]), 11.5f, cText, true);
        }
        resetScissor();
        txt(x, laneY + 13, "TONS", 10, cDim, true);

        // teclas
        for (int r = 0; r < nRows; ++r) {
            const int m = int(pitchHi) - r;
            const int pc = ((m % 12) + 12) % 12;
            const bool black = pc == 1 || pc == 3 || pc == 6 || pc == 8 || pc == 10;
            const float ry = rollY + float(r) * rowH;
            box(x, ry, keysW - 2, rowH - 1, 4, black ? cLine : cWhiteKey);
            if (rowH >= 12) txt(x + keysW - 8, ry + rowH / 2, noteName(float(m)), std::min(11.f, rowH * 0.6f), black ? cDim : 0x3A3F4C, !black, ALIGN_RIGHT);
        }

        // fundo da grade: notas do tom de cada trecho mais claras
        box(rollX, rollY, rollW, rollH, 0, 0x171A20);
        scissor(rollX, rollY, rollW, rollH);
        for (size_t i = 0; i < secs.size(); ++i) {
            const int64_t t0 = a.timeOfBar(secs[i].bar), t1 = i + 1 < secs.size() ? a.timeOfBar(secs[i + 1].bar) : viewStart + int64_t(viewLen) + int64_t(sr);
            const float x0 = std::max(rollX, tToX(t0)), x1 = std::min(rollX + rollW, tToX(t1));
            if (x1 <= x0) continue;
            const uint16_t m = scaleMask(secs[i].key, secs[i].scale);
            for (int r = 0; r < nRows; ++r) {
                const int pc = (((int(pitchHi) - r) % 12) + 12) % 12;
                if ((m >> pc) & 1) box(x0, rollY + float(r) * rowH, x1 - x0, rowH - 1, 0, i % 2 ? 0x1D2129 : 0x1B1F26);
            }
        }
        // linhas dos compassos
        for (int b = firstBar - (firstBar % barStep) + 1; b <= lastBar; b += barStep) {
            const float bx = tToX(a.timeOfBar(b));
            if (bx < rollX || bx > rollX + rollW) continue;
            beginPath(); moveTo(bx, rollY); lineTo(bx, rollY + rollH); strokeColor(hex(0x2E333E)); strokeWidth(1); stroke();
        }
        resetScissor();
        for (int b = firstBar - (firstBar % barStep) + 1; b <= lastBar; b += barStep) {
            const float bx = tToX(a.timeOfBar(b));
            if (bx < rollX - 1 || bx > rollX + rollW - 20) continue;
            txt(bx + 3, rulerY + 8, b == firstBar ? "Compasso " + std::to_string(b) : std::to_string(b), 11, cDim);
        }

        // marcador do cursor de reprodução na régua
        {
            const float px = tToX(p->getPlayhead());
            if (px >= rollX && px <= rollX + rollW) {
                beginPath(); moveTo(px - 6, rulerY - 2); lineTo(px + 6, rulerY - 2); lineTo(px, rulerY + 8); closePath();
                fillColor(hex(cAccent)); fill();
            }
        }
        scissor(rollX, rollY, rollW, rollH);
        // blocos das notas
        float maxLv = 1e-6f;
        for (const EditNote& e : enotes) maxLv = std::max(maxLv, e.level);
        for (size_t i = 0; i < enotes.size(); ++i) {
            const EditNote& e = enotes[i];
            const float x0 = tToX(dStart(e)), x1 = tToX(dEnd(e));
            if (x1 < rollX || x0 > rollX + rollW) continue;
            if (std::fabs(x0 - tToX(e.start)) > 1.f || std::fabs(x1 - tToX(e.end)) > 1.f) { // onde a nota estava no tempo
                const float ox0 = tToX(e.start), ox1 = tToX(e.end), cy0 = mToY(e.target);
                beginPath(); roundedRect(ox0 + 1, cy0 - rowH * 0.3f, std::max(3.f, ox1 - ox0 - 2), rowH * 0.6f, rowH * 0.3f);
                strokeColor(hex(cDim, 0.7f)); strokeWidth(1); stroke();
            }
            const float lv = std::sqrt(e.level / maxLv) * std::pow(10.f, e.gainDb / 40.f);
            const float th = std::max(6.f, std::min(rowH * 0.95f, rowH * (0.35f + 0.6f * lv)));
            const float cy = mToY(e.target);
            const bool kept = e.flags & kNoteKept;
            const bool off = !kept && std::fabs(e.target - std::round(e.target)) > 0.1f;
            const uint32_t col = kept ? 0x9DB9E0 : off ? cAmber : cAccent;
            if (std::fabs(e.target - e.center) > 0.2f) { // onde a nota estava (tracejado)
                const float oy = mToY(e.center);
                for (float dx = x0; dx < x1; dx += 8) { beginPath(); moveTo(dx, oy); lineTo(std::min(dx + 4, x1), oy); strokeColor(hex(cAmber, 0.6f)); strokeWidth(1.2f); stroke(); }
            }
            box(x0 + 1, cy - th / 2, std::max(3.f, x1 - x0 - 2), th, th / 2, col, 0, kept ? 0.10f : int(i) == hoverNote ? 0.38f : 0.24f);
            beginPath(); roundedRect(x0 + 1, cy - th / 2, std::max(3.f, x1 - x0 - 2), th, th / 2);
            strokeColor(hex(int(i) == esel ? cText : col)); strokeWidth(int(i) == esel ? 2.f : int(i) == hoverNote ? 1.8f : 1.4f); stroke();
            if (e.formant != 0.f && x1 - x0 > 30) { // marca de timbre alterado
                txt(x1 - 6, cy - th / 2 - 7, e.formant > 0 ? "claro" : "escuro", 9.5f, cMuted, false, ALIGN_RIGHT);
            }
        }
        // linha da voz: cantada (cinza) e como vai sair (branca)
        if (n) {
            int i0 = 0, hiI = n - 1;
            while (i0 < hiI) { const int mid = (i0 + hiI) / 2; if (a[mid].t < viewStart) i0 = mid + 1; else hiI = mid; }
            const int64_t vEnd = viewStart + int64_t(viewLen);
            const double samplesPerPx = viewLen / rollW;
            for (int pass = 0; pass < 2; ++pass) {
                beginPath();
                bool pen = false; int64_t lastT = -1; float lastX = -1e9f;
                for (int i = std::max(0, i0 - 1); i < n && a[i].t <= vEnd; ++i) {
                    const AFrame& f = a[i];
                    if (f.midi <= 0 || (lastT >= 0 && f.t - lastT > int64_t(sr * 0.03))) { pen = false; lastT = f.t; if (f.midi <= 0) continue; }
                    lastT = f.t;
                    float m = f.midi;
                    int64_t ft = f.t;
                    if (pass == 1) {
                        const int k = findNote(enotes.data(), int(enotes.size()), f.t);
                        if (k >= 0) { const EditNote& e = enotes[size_t(k)]; m += (e.target - e.center) + (1.f - e.vibrato) * std::max(-1.5f, std::min(1.5f, e.center - f.midi)); (void)e; }
                        ft = toDst(f.t);
                    }
                    const float px = tToX(ft);
                    if (pen && px - lastX < 0.5f && samplesPerPx > 40) continue;
                    lastX = px;
                    if (!pen) { moveTo(px, mToY(m)); pen = true; } else lineTo(px, mToY(m));
                }
                strokeColor(hex(pass ? cText : 0x6B7282, pass ? 0.9f : 0.7f)); strokeWidth(pass ? 1.8f : 1.2f); lineCap(ROUND); lineJoin(ROUND); stroke();
            }
        } else {
            txt(rollX + rollW / 2, rollY + rollH / 2 - 12, values[kAnalyze] > 0.5f ? "Analisando… dê play na faixa com a voz" : "Clique em \"Analisar a voz\" e dê play na faixa", 15, cMuted, false, ALIGN_CENTER);
            txt(rollX + rollW / 2, rollY + rollH / 2 + 12, "As notas aparecem aqui como blocos. Depois, é só arrastar para corrigir.", 12.5f, cDim, false, ALIGN_CENTER);
        }
        // cursor de reprodução
        const int64_t ph = p->getPlayhead();
        const float phx = tToX(ph);
        if (phx >= rollX && phx <= rollX + rollW) { beginPath(); moveTo(phx, rollY); lineTo(phx, rollY + rollH); strokeColor(hex(cAccent, 0.8f)); strokeWidth(1.5f); stroke(); }
        resetScissor();
        addHit(rollX, rollY, rollW, rollH, eRoll);

        // faixa de volume
        box(rollX, volY, rollW, volH, 8, 0x171A20);
        txt(x, volY + 10, "VOLUME", 10, cDim, true);
        beginPath(); moveTo(rollX, volY + volH * 0.5f); lineTo(rollX + rollW, volY + volH * 0.5f); strokeColor(hex(0x2E333E)); strokeWidth(1); stroke();
        scissor(rollX, volY, rollW, volH);
        for (size_t i = 0; i < enotes.size(); ++i) {
            const EditNote& e = enotes[i];
            const float x0 = tToX(dStart(e)), x1 = tToX(dEnd(e));
            if (x1 < rollX || x0 > rollX + rollW) continue;
            const float hgt = std::max(3.f, std::min(volH - 6, (volH * 0.5f) * std::pow(10.f, e.gainDb / 20.f)));
            const bool off = !(e.flags & kNoteKept) && std::fabs(e.target - std::round(e.target)) > 0.1f;
            box(x0 + 1, volY + volH - 3 - hgt, std::max(3.f, x1 - x0 - 2), hgt, 4, off ? cAmber : cAccent, 0, int(i) == esel ? 0.55f : 0.28f);
            if (int(i) == esel && x1 - x0 > 46) {
                char b[24]; std::snprintf(b, sizeof b, "%+.1f dB", e.gainDb);
                txt((x0 + x1) / 2, volY + volH - 10 - hgt, b, 10.5f, cText, true, ALIGN_CENTER);
            }
        }
        resetScissor();
        addHit(rollX, volY, rollW, volH, eVolLane);
    }

    std::string centsStr(float d)
    {
        const int c = int(std::lround(d * 100));
        return c == 0 ? std::string("0¢") : (c > 0 ? "+" : "−") + std::to_string(std::abs(c)) + "¢";
    }

    // nota de destino: a da escala, ou a nota para onde ela foi arrastada
    float tuneBase(const EditNote& e)
    {
        return std::fabs(e.target - e.center) >= 0.5f ? std::round(e.target) : snapToScale(e.center, maskAtTime(e.start));
    }
    // afinação: 0 = desafinada como foi cantada, 1 = exatamente na nota de destino
    float noteTune01(const EditNote& e)
    {
        const float base = tuneBase(e), dev0 = e.center - std::round(e.center);
        if (std::fabs(dev0) < 0.005f) return 1.f;
        return std::max(0.f, std::min(1.f, 1.f - std::fabs(e.target - base) / std::fabs(dev0)));
    }

    void drawInspectorTall(float x, float y, float w, float h)
    {
        box(x, y, w, h, 14, cPanel, cLine);
        label(x + 18, y + 22, "NOTA SELECIONADA");
        if (esel < 0 || esel >= int(enotes.size())) {
            fontFaceId(fReg); fontSize(12.5f); fillColor(hex(cMuted)); textAlign(ALIGN_LEFT | ALIGN_TOP);
            textBox(x + 18, y + 44, w - 36, "Clique numa nota para ajustar. Arraste para cima ou para baixo para mudar a nota; na faixa de volume, arraste para mudar o volume.", nullptr);
            return;
        }
        const EditNote& e = enotes[size_t(esel)];
        float tw = txt(x + 18, y + 58, noteName(e.center), 30, cText, true);
        tw += txt(x + 24 + tw, y + 58, "→", 22, 0x5B6270);
        txt(x + 34 + tw, y + 58, noteName(e.target), 30, cAccent, true);
        txt(x + 18, y + 86, "cantada " + centsStr(e.center - std::round(e.center)) + " · vai sair " + centsStr(e.target - std::round(e.target)), 12, cMuted);
        float yy = y + 116;
        auto row = [&](const char* nm, const std::string& val) {
            beginPath(); moveTo(x + 18, yy - 10); lineTo(x + w - 18, yy - 10); strokeColor(hex(cLine)); strokeWidth(1); stroke();
            txt(x + 18, yy + 6, nm, 13, 0xC3C9D4);
            txt(x + w - 18, yy + 6, val, 13, cText, true, ALIGN_RIGHT);
        };
        const float tune = noteTune01(e);
        row("Afinação", std::to_string(int(std::lround(tune * 100))) + "%");
        slTune = Slider{x + 18, yy + 30, w - 36}; sliderDraw(slTune, tune, cAccent); addHit(x + 10, yy + 18, w - 20, 24, eInsTune);
        yy += 56;
        row("Vibrato (oscilação)", e.vibrato >= 0.995f ? "Manter" : std::to_string(int(std::lround(e.vibrato * 100))) + "%");
        slVib = Slider{x + 18, yy + 30, w - 36}; sliderDraw(slVib, e.vibrato, cAmber); addHit(x + 10, yy + 18, w - 20, 24, eInsVib);
        yy += 56;
        char gb[24]; std::snprintf(gb, sizeof gb, "%+.1f dB", e.gainDb);
        row("Volume", gb);
        box(x + 18, yy + 20, 24, 24, 6, cDark, cLine); txt(x + 30, yy + 32, "−", 14, cText, false, ALIGN_CENTER); addHit(x + 18, yy + 20, 24, 24, eInsGainMinus);
        slGain = Slider{x + 52, yy + 32, w - 104}; sliderDraw(slGain, (e.gainDb + 24.f) / 36.f, cAccent); addHit(x + 46, yy + 20, w - 92, 24, eInsGain);
        box(x + w - 42, yy + 20, 24, 24, 6, cDark, cLine); txt(x + w - 30, yy + 32, "+", 14, cText, false, ALIGN_CENTER); addHit(x + w - 42, yy + 20, 24, 24, eInsGainPlus);
        yy += 56;
        char fbuf[32]; std::snprintf(fbuf, sizeof fbuf, e.formant == 0.f ? "natural" : "%+.1f", double(e.formant));
        row("Timbre", fbuf);
        slFormant = Slider{x + 18, yy + 30, w - 36}; sliderDraw(slFormant, (e.formant + 6.f) / 12.f, cAccent); addHit(x + 10, yy + 18, w - 20, 24, eInsFormant);
        yy += 56;
        char tbuf[32]; std::snprintf(tbuf, sizeof tbuf, e.timeShift == 0.f ? "no lugar" : "%+.0f ms", double(e.timeShift) * 1000.0);
        row("Tempo", tbuf);
        box(x + 18, yy + 20, 60, 26, 7, cDark, cLine); txt(x + 48, yy + 33, "− 10 ms", 11.5f, cText, false, ALIGN_CENTER); addHit(x + 18, yy + 20, 60, 26, eInsTimeMinus);
        box(x + 84, yy + 20, 60, 26, 7, cDark, cLine); txt(x + 114, yy + 33, "+ 10 ms", 11.5f, cText, false, ALIGN_CENTER); addHit(x + 84, yy + 20, 60, 26, eInsTimePlus);
        txt(x + 154, yy + 33, "ou a ferramenta Tempo", 10.5f, cDim);
        yy += 56;
        row("Transição", "");
        static const char* tn[3] = {"Suave", "Média", "Rápida"};
        static const float tv[3] = {0.08f, 0.03f, 0.008f};
        const float bw = (w - 36 - 12) / 3;
        for (int k = 0; k < 3; ++k) {
            const bool on = std::fabs(e.transition - tv[k]) < 0.004f;
            button(x + 18 + float(k) * (bw + 6), yy + 18, bw, 28, tn[k], on, eInsTrans, k);
        }
        yy += 56;
        const bool kept = e.flags & kNoteKept;
        beginPath(); moveTo(x + 18, yy - 10); lineTo(x + w - 18, yy - 10); strokeColor(hex(cLine)); strokeWidth(1); stroke();
        txt(x + 18, yy + 6, "Mantida (passagem)", 13, 0xC3C9D4);
        box(x + w - 58, yy - 5, 40, 22, 11, kept ? cAccent : 0x3A3F4C);
        beginPath(); circle(kept ? x + w - 29 : x + w - 47, yy + 6, 8); fillColor(hex(kept ? cBg : cMuted)); fill();
        addHit(x + 10, yy - 8, w - 20, 28, eInsKept);
        fontFaceId(fReg); fontSize(11); fillColor(hex(cDim)); textAlign(ALIGN_LEFT | ALIGN_TOP);
        textBox(x + 18, yy + 22, w - 36, "O \"Afinar tudo\" não mexe nesta nota: bom para passagens fora do tom de propósito.", nullptr);
        box(x + 18, y + h - 58, w - 36, 40, 10, cDark, cLine);
        txt(x + w / 2, y + h - 38, "Voltar ao original", 13, cText, true, ALIGN_CENTER);
        addHit(x + 18, y + h - 58, w - 36, 40, eInsReset);
    }

    void drawInspectorBar(float x, float y, float w, float h)
    {
        box(x, y, w, h, 12, cPanel, cLine);
        if (esel < 0 || esel >= int(enotes.size())) {
            txt(x + 18, y + 30, "Clique numa nota para ajustar.", 13, cText, true);
            txt(x + 18, y + 54, "Arraste para cima/baixo para mudar a nota · ferramenta Tempo: arraste para os lados · faixa de volume: arraste o bloco", 12, cMuted);
            txt(x + 18, y + 76, "Atalhos: ↑↓ meio tom · Ctrl+↑↓ 5 cents · Shift+↑↓ volume · ← → nota vizinha · A afina a nota · Ctrl+Z desfaz", 11.5f, cDim);
            return;
        }
        const EditNote& e = enotes[size_t(esel)];
        label(x + 16, y + 18, "NOTA");
        float tw = txt(x + 16, y + 44, noteName(e.center), 19, cText, true);
        tw += txt(x + 21 + tw, y + 44, "→", 15, 0x5B6270);
        txt(x + 28 + tw, y + 44, noteName(e.target), 19, cAccent, true);
        txt(x + 16, y + 70, "cantada " + centsStr(e.center - std::round(e.center)), 11, cDim);
        float cx = x + 170;
        auto sep = [&](float yy0, float yy1) { beginPath(); moveTo(cx - 10, yy0); lineTo(cx - 10, yy1); strokeColor(hex(cLine)); strokeWidth(1); stroke(); };
        // linha 1: afinação, vibrato, timbre
        const float r1 = y + 12, r2 = y + 56;
        sep(r1, y + h - 12);
        txt(cx, r1 + 8, "Afinação " + std::to_string(int(std::lround(noteTune01(e) * 100))) + "%", 11.5f, cMuted);
        slTune = Slider{cx, r1 + 28, 120}; sliderDraw(slTune, noteTune01(e), cAccent); addHit(cx - 6, r1 + 16, 132, 24, eInsTune);
        txt(cx + 150, r1 + 8, std::string("Vibrato ") + (e.vibrato >= 0.995f ? "mantido" : std::to_string(int(std::lround(e.vibrato * 100))) + "%"), 11.5f, cMuted);
        slVib = Slider{cx + 150, r1 + 28, 120}; sliderDraw(slVib, e.vibrato, cAmber); addHit(cx + 144, r1 + 16, 132, 24, eInsVib);
        char fbuf[32]; std::snprintf(fbuf, sizeof fbuf, e.formant == 0.f ? "Timbre natural" : "Timbre %+.1f", double(e.formant));
        txt(cx + 300, r1 + 8, fbuf, 11.5f, cMuted);
        slFormant = Slider{cx + 300, r1 + 28, 120}; sliderDraw(slFormant, (e.formant + 6.f) / 12.f, cAccent); addHit(cx + 294, r1 + 16, 132, 24, eInsFormant);
        // linha 2: volume, tempo, transição, mantida
        char gb[24]; std::snprintf(gb, sizeof gb, "Volume %+.1f dB", e.gainDb);
        txt(cx, r2 + 8, gb, 11.5f, cMuted);
        box(cx, r2 + 18, 24, 24, 6, cDark, cLine); txt(cx + 12, r2 + 30, "−", 14, cText, false, ALIGN_CENTER); addHit(cx, r2 + 18, 24, 24, eInsGainMinus);
        box(cx + 30, r2 + 18, 24, 24, 6, cDark, cLine); txt(cx + 42, r2 + 30, "+", 14, cText, false, ALIGN_CENTER); addHit(cx + 30, r2 + 18, 24, 24, eInsGainPlus);
        char tb[32]; std::snprintf(tb, sizeof tb, e.timeShift == 0.f ? "Tempo: no lugar" : "Tempo %+.0f ms", double(e.timeShift) * 1000.0);
        txt(cx + 150, r2 + 8, tb, 11.5f, cMuted);
        box(cx + 150, r2 + 18, 56, 24, 6, cDark, cLine); txt(cx + 178, r2 + 30, "−10 ms", 11, cText, false, ALIGN_CENTER); addHit(cx + 150, r2 + 18, 56, 24, eInsTimeMinus);
        box(cx + 212, r2 + 18, 56, 24, 6, cDark, cLine); txt(cx + 240, r2 + 30, "+10 ms", 11, cText, false, ALIGN_CENTER); addHit(cx + 212, r2 + 18, 56, 24, eInsTimePlus);
        txt(cx + 300, r2 + 8, "Transição", 11.5f, cMuted);
        static const char* tn[3] = {"Suave", "Média", "Rápida"};
        static const float tv[3] = {0.08f, 0.03f, 0.008f};
        for (int k = 0; k < 3; ++k) button(cx + 300 + float(k) * 50, r2 + 18, 46, 24, tn[k], std::fabs(e.transition - tv[k]) < 0.004f, eInsTrans, k, 10.5f);
        float rx = cx + 470;
        if (rx + 60 < x + w) {
            sep(r1, y + h - 12);
            const bool kept = e.flags & kNoteKept;
            txt(rx, r1 + 8, "Mantida", 11.5f, cMuted);
            box(rx, r1 + 19, 40, 22, 11, kept ? cAccent : 0x3A3F4C);
            beginPath(); circle(kept ? rx + 29 : rx + 11, r1 + 30, 8); fillColor(hex(kept ? cBg : cMuted)); fill();
            addHit(rx - 4, r1 + 14, 50, 32, eInsKept);
        }
        if (x + w - 150 > rx + 60) {
            box(x + w - 150, r2 + 12, 134, 32, 9, cDark, cLine); txt(x + w - 83, r2 + 28, "Voltar ao original", 12, cText, true, ALIGN_CENTER);
            addHit(x + w - 150, r2 + 12, 134, 32, eInsReset);
        }
    }

    void drawConfirm()
    {
        box(0, 0, Lw, Lh, 0, 0x000000, 0, 0.55f);
        const float w = 460, h = 170, x = (Lw - w) / 2, y = (Lh - h) / 2;
        box(x, y, w, h, 14, cPanel, cLine);
        txt(x + 24, y + 34, "Analisar de novo?", 17, cText, true);
        fontFaceId(fReg); fontSize(13); fillColor(hex(cMuted)); textAlign(ALIGN_LEFT | ALIGN_TOP);
        textBox(x + 24, y + 54, w - 48, "A análise atual e as notas editadas serão substituídas. Isto não pode ser desfeito com Ctrl+Z.", nullptr);
        box(x + w - 260, y + h - 54, 112, 36, 9, cDark, cLine); txt(x + w - 204, y + h - 36, "Cancelar", 13, cText, true, ALIGN_CENTER);
        addHit(x + w - 260, y + h - 54, 112, 36, eConfirmNo);
        box(x + w - 136, y + h - 54, 112, 36, 9, cAccent); txt(x + w - 80, y + h - 36, "Analisar", 13, cBg, true, ALIGN_CENTER);
        addHit(x + w - 136, y + h - 54, 112, 36, eConfirmYes);
    }

    // ───────────────────────────── ações ─────────────────────────────
    void startAnalysis()
    {
        enotes.clear(); esel = -1; undoStack.clear();
        pushNotes();
        setParam(kAnalyze, 1.f, true);
        toast("Analisando: dê play na faixa da voz do começo ao fim e depois clique em \"Parar análise\".");
    }

    // anda a nota no tempo até onde as vizinhas deixam
    void nudgeTime(int idx, float d)
    {
        if (idx < 0 || idx >= int(enotes.size())) return;
        pushUndo();
        const float before = enotes[size_t(idx)].timeShift;
        const float got = setShift(enotes, idx, before + d, sampleRate());
        if (std::fabs(got - before) < 1e-5f) toast("A nota já está no limite: as vizinhas não podem encurtar mais.");
        pushNotes();
    }

    void changeNote(int idx, const std::function<void(EditNote&)>& fn, bool undo = true)
    {
        if (idx < 0 || idx >= int(enotes.size())) return;
        if (undo) pushUndo();
        fn(enotes[size_t(idx)]);
        pushNotes();
    }

    void sliderSet(int which, float x)
    {
        auto v01 = [&](const Slider& s) { return std::max(0.f, std::min(1.f, (x - s.x) / s.w)); };
        if (which == dQuant) { qStrength = std::round(v01(slQuant) * 20.f) / 20.f; return; }
        if (which == dInsFormant) {
            if (esel < 0 || esel >= int(enotes.size())) return;
            float v = std::round((v01(slFormant) * 12.f - 6.f) * 2.f) / 2.f;
            if (std::fabs(v) < 0.26f) v = 0.f;
            enotes[size_t(esel)].formant = v;
            return;
        }
        if (which == dCenter || which == dOsc) {
            (which == dCenter ? gCenter : gOsc) = v01(which == dCenter ? slCenter : slOsc);
            applyGlobals();
            return; // envia ao soltar
        }
        if (esel < 0 || esel >= int(enotes.size())) return;
        EditNote& e = enotes[size_t(esel)];
        if (which == dInsTune) {
            const float base = tuneBase(e), dev0 = e.center - std::round(e.center);
            e.target = base + dev0 * (1.f - v01(slTune));
            e.flags |= kNoteManual;
        }
        else if (which == dInsVib) { e.vibrato = v01(slVib); e.flags |= kNoteManual; }
        else if (which == dInsGain) { e.gainDb = std::round((v01(slGain) * 36.f - 24.f) * 2.f) / 2.f; }
    }

    bool editorMouse(const MouseEvent& ev)
    {
        const float x = float(ev.pos.getX()) / es, y = float(ev.pos.getY()) / es;
        if (!ev.press) {
            if (edrag != dNone) {
                if (edrag == dCenter || edrag == dOsc) { pushNotes(); }
                else if (edrag == dNote || edrag == dVolume || edrag == dInsTune || edrag == dInsVib || edrag == dInsGain || edrag == dTime || edrag == dInsFormant) { if (dragMoved) pushNotes(); }
                edrag = dNone; repaint();
            }
            return false;
        }
        if (ev.button != 1) return false;
        const Hit* h = nullptr;
        for (auto it = hits.rbegin(); it != hits.rend(); ++it)
            if (x >= it->x && x <= it->x + it->w && y >= it->y && y <= it->y + it->h) { h = &*it; break; }
        if (confirmReanalyze && (!h || (h->id != eConfirmYes && h->id != eConfirmNo))) return true;
        if (quantOpen && (!h || (h->id != eQuant && h->id != eQuantGrid && h->id != eQuantApply && h->id != eQuantReset && h->id != eQuantStrength))) {
            quantOpen = false; repaint();
            if (!h) return true;
        }
        if (!h) return false;
        HTunePlugin* p = plug();
        switch (h->id) {
        case hTabAuto: editorTab = false; setParam(kEditorMode, 0.f, true); break;
        case hTabEditor: break;
        case eUndo: if (!undoStack.empty()) { enotes = undoStack.back(); undoStack.pop_back(); esel = std::min(esel, int(enotes.size()) - 1); pushNotes(); } break;
        case eAnalyze:
            if (values[kAnalyze] > 0.5f) setParam(kAnalyze, 0.f, true);
            else if (!enotes.empty()) confirmReanalyze = true;
            else startAnalysis();
            break;
        case eConfirmYes: confirmReanalyze = false; startAnalysis(); break;
        case eConfirmNo: confirmReanalyze = false; break;
        case eCenter: case eOsc:
            pushUndo();
            edrag = h->id == eCenter ? dCenter : dOsc; sliderSet(edrag, x); break;
        case eToolSel: etool = 0; break;
        case eToolTime: etool = 2; toast("Tempo: arraste uma nota para os lados (até 150 ms); a nota vizinha estica ou encurta junto."); break;
        case eQuant: quantOpen = !quantOpen; break;
        case eQuantGrid: qGrid = h->data; break;
        case eQuantStrength: edrag = dQuant; sliderSet(dQuant, x); break;
        case eQuantApply:
            if (p && !enotes.empty()) {
                pushUndo();
                static const double grids[3] = {1.0, 0.5, 0.25};
                const int moved = quantizeNotes(enotes, p->getAnalysis(), grids[qGrid], qStrength);
                pushNotes();
                toast(std::to_string(moved) + " notas movidas para a grade." + (p->getAnalysis().tempoFromHost.load() ? "" : " (Sem andamento do Ardour: usando 120 bpm.)"));
            }
            quantOpen = false;
            break;
        case eQuantReset:
            pushUndo();
            for (EditNote& n : enotes) n.timeShift = 0.f;
            pushNotes();
            quantOpen = false;
            toast("Todas as notas voltaram ao tempo cantado.");
            break;
        case eInsFormant: pushUndo(); edrag = dInsFormant; dragMoved = true; sliderSet(dInsFormant, x); break;
        case eInsTimeMinus: nudgeTime(esel, -0.01f); break;
        case eInsTimePlus: nudgeTime(esel, 0.01f); break;
        case eToolSplit: etool = 1; toast("Dividir nota: clique numa nota no ponto onde quer cortar."); break;
        case eZoomIn: { const int64_t c = viewStart + int64_t(viewLen / 2); viewLen = std::max(sampleRate() * 1.0, viewLen / 1.5); viewStart = c - int64_t(viewLen / 2); followPlayhead = false; break; }
        case eZoomOut: { const int64_t c = viewStart + int64_t(viewLen / 2); viewLen = std::min(sampleRate() * 1200.0, viewLen * 1.5); viewStart = c - int64_t(viewLen / 2); break; }
        case eFit: fitView(); followPlayhead = true; break;
        case eOverview: edrag = dOverview; dragX0 = x; dragT0 = viewStart; {
                // clique fora do quadro: centraliza ali
                const Analysis& a = p->getAnalysis(); const int n = a.size();
                int64_t s0 = n ? a[0].t : 0, s1 = n ? a[n - 1].t : int64_t(sampleRate() * 8);
                s0 = std::min<int64_t>(s0, viewStart); s1 = std::max<int64_t>(s1, viewStart + int64_t(viewLen));
                const int64_t t = s0 + int64_t(double(x - ovX) / ovW * double(s1 - s0));
                if (t < viewStart || t > viewStart + int64_t(viewLen)) { viewStart = t - int64_t(viewLen / 2); dragT0 = viewStart; }
                followPlayhead = false;
            } break;
        case eSectionJump: if (p) { viewStart = p->getAnalysis().timeOfBar(secs[size_t(h->data)].bar) - int64_t(sampleRate() * 0.3); followPlayhead = false; } break;
        case eRoll: {
            const int64_t t = xToT(x);
            int hit = -1;
            for (size_t i = 0; i < enotes.size(); ++i) {
                const EditNote& e = enotes[i];
                if (t >= dStart(e) && t < dEnd(e) && std::fabs(y - mToY(e.target)) <= std::max(8.f, rowH * 0.6f)) { hit = int(i); break; }
            }
            if (etool == 1 && hit >= 0 && p) {
                pushUndo();
                if (splitNote(enotes, size_t(hit), t, p->getAnalysis())) { esel = hit; pushNotes(); toast("Nota dividida em duas."); }
                else undoStack.pop_back();
                etool = 0;
                break;
            }
            esel = hit;
            if (hit >= 0 && etool == 2) { pushUndo(); edrag = dTime; dragNote = hit; dragX0 = x; dragV0 = enotes[size_t(hit)].timeShift; dragMoved = false; break; }
            if (hit >= 0) { pushUndo(); edrag = dNote; dragNote = hit; dragY0 = y; dragV0 = enotes[size_t(hit)].target; dragMoved = false; }
            else { edrag = dPan; dragX0 = x; dragT0 = viewStart; followPlayhead = false; }
            break;
        }
        case eVolLane: {
            const int64_t t = xToT(x);
            for (size_t i = 0; i < enotes.size(); ++i)
                if (t >= dStart(enotes[i]) && t < dEnd(enotes[i])) { esel = int(i); pushUndo(); edrag = dVolume; dragY0 = y; dragV0 = enotes[i].gainDb; dragMoved = false; break; }
            break;
        }
        case eInsTune: case eInsVib: case eInsGain:
            pushUndo(); edrag = h->id == eInsTune ? dInsTune : h->id == eInsVib ? dInsVib : dInsGain; dragMoved = true; sliderSet(edrag, x); break;
        case eInsGainMinus: changeNote(esel, [](EditNote& e) { e.gainDb = std::max(-24.f, e.gainDb - 1.f); }); break;
        case eInsGainPlus: changeNote(esel, [](EditNote& e) { e.gainDb = std::min(12.f, e.gainDb + 1.f); }); break;
        case eInsTrans: { static const float tv[3] = {0.08f, 0.03f, 0.008f}; const float v = tv[h->data]; changeNote(esel, [v](EditNote& e) { e.transition = v; }); break; }
        case eInsKept: changeNote(esel, [](EditNote& e) { e.flags ^= kNoteKept; if (e.flags & kNoteKept) { e.target = e.center; e.vibrato = 1.f; e.flags &= ~uint32_t(kNoteManual); } }); break;
        case eInsReset: changeNote(esel, [](EditNote& e) { e.target = e.center; e.gainDb = 0; e.vibrato = 1; e.transition = 0.03f; e.flags = 0; e.timeShift = 0; e.formant = 0; }); break;
        default: break;
        }
        repaint();
        return true;
    }

    bool editorMotion(const MotionEvent& ev)
    {
        const float x = float(ev.pos.getX()) / es, y = float(ev.pos.getY()) / es;
        switch (edrag) {
        case dNote: {
            if (dragNote < 0 || dragNote >= int(enotes.size())) break;
            const float d = (dragY0 - y) / rowH;
            if (std::fabs(d) > 0.15f) dragMoved = true;
            if (!dragMoved) break;
            EditNote& e = enotes[size_t(dragNote)];
            // solta nas notas inteiras (o centro da nota cai exatamente no semitom)
            e.target = std::round(dragV0 + d);
            if ((ev.mod & kModifierControl) != 0) e.target = std::round((dragV0 + d) * 20.f) / 20.f; // fino: 5 cents
            e.flags |= kNoteManual;
            break;
        }
        case dVolume: {
            EditNote* e = esel >= 0 && esel < int(enotes.size()) ? &enotes[size_t(esel)] : nullptr;
            if (!e) break;
            dragMoved = true;
            e->gainDb = std::max(-24.f, std::min(12.f, std::round((dragV0 + (dragY0 - y) / volH * 24.f) * 2.f) / 2.f));
            break;
        }
        case dOverview: {
            HTunePlugin* p = plug(); if (!p) break;
            const Analysis& a = p->getAnalysis(); const int n = a.size();
            int64_t s0 = n ? a[0].t : 0, s1 = n ? a[n - 1].t : int64_t(sampleRate() * 8);
            s0 = std::min<int64_t>(s0, viewStart); s1 = std::max<int64_t>(s1, viewStart + int64_t(viewLen));
            viewStart = dragT0 + int64_t(double(x - dragX0) / ovW * double(s1 - s0));
            break;
        }
        case dTime: {
            if (dragNote < 0 || dragNote >= int(enotes.size())) break;
            const double secs = double(x - dragX0) / rollW * viewLen / sampleRate();
            if (std::fabs(x - dragX0) > 2) dragMoved = true;
            setShift(enotes, dragNote, float(std::round((double(dragV0) + secs) * 200.0) / 200.0), sampleRate()); // passos de 5 ms
            break;
        }
        case dQuant: case dInsFormant: sliderSet(edrag, x); break;
        case dPan: viewStart = dragT0 - int64_t(double(x - dragX0) / rollW * viewLen); break;
        case dCenter: case dOsc: case dInsTune: case dInsVib: case dInsGain: sliderSet(edrag, x); break;
        default: {
            // destaque da nota sob o mouse
            int hv = -1;
            if (x >= rollX && x <= rollX + rollW && y >= rollY && y <= rollY + rollH) {
                const int64_t t = xToT(x);
                for (size_t i = 0; i < enotes.size(); ++i)
                    if (t >= dStart(enotes[i]) && t < dEnd(enotes[i]) && std::fabs(y - mToY(enotes[i].target)) <= std::max(8.f, rowH * 0.6f)) { hv = int(i); break; }
            }
            if (hv != hoverNote) { hoverNote = hv; repaint(); }
            return false;
        }
        }
        repaint();
        return true;
    }

    bool editorScroll(const ScrollEvent& ev)
    {
        const float x = float(ev.pos.getX()) / es;
        const double dy = ev.delta.getY(), dx = ev.delta.getX();
        followPlayhead = false;
        if ((ev.mod & kModifierControl) != 0) { // zoom em volta do mouse
            const int64_t anchor = xToT(x);
            const double f = dy > 0 ? 1 / 1.25 : 1.25;
            const double nl = std::max(sampleRate() * 1.0, std::min(sampleRate() * 1200.0, viewLen * f));
            viewStart = anchor - int64_t(double(anchor - viewStart) * nl / viewLen);
            viewLen = nl;
        } else {
            viewStart -= int64_t((dy + dx) * viewLen * 0.08);
        }
        repaint();
        return true;
    }

    bool editorKey(const KeyboardEvent& ev)
    {
        if (!ev.press) return false;
        const bool ctrl = ev.mod & kModifierControl, shift = ev.mod & kModifierShift;
        if (ctrl && (ev.key == 'z' || ev.key == 'Z')) {
            if (!undoStack.empty()) { enotes = undoStack.back(); undoStack.pop_back(); esel = std::min(esel, int(enotes.size()) - 1); pushNotes(); repaint(); }
            return true;
        }
        if (enotes.empty()) return false;
        if ((ev.key == kKeyLeft || ev.key == kKeyRight) && (ev.mod & kModifierAlt) != 0 && esel >= 0) {
            const float d = ev.key == kKeyRight ? 0.01f : -0.01f;
            nudgeTime(esel, d);
            repaint();
            return true;
        }
        if (ev.key == kKeyLeft || ev.key == kKeyRight) {
            esel = esel < 0 ? 0 : std::max(0, std::min(int(enotes.size()) - 1, esel + (ev.key == kKeyRight ? 1 : -1)));
            const EditNote& e = enotes[size_t(esel)];
            (void)e;
            if (tToX(e.start) < rollX || tToX(e.end) > rollX + rollW) viewStart = e.start - int64_t(viewLen * 0.2);
            followPlayhead = false;
            repaint();
            return true;
        }
        if (esel < 0) return false;
        if (ev.key == kKeyUp || ev.key == kKeyDown) {
            const float dir = ev.key == kKeyUp ? 1.f : -1.f;
            if (shift) changeNote(esel, [dir](EditNote& e) { e.gainDb = std::max(-24.f, std::min(12.f, e.gainDb + dir)); });
            else if (ctrl) changeNote(esel, [dir](EditNote& e) { e.target += 0.05f * dir; e.flags |= kNoteManual; });
            else changeNote(esel, [dir](EditNote& e) { e.target = std::round(e.target) + dir; e.flags |= kNoteManual; });
            repaint();
            return true;
        }
        if (ev.key == 'a' || ev.key == 'A') {
            const uint16_t m = maskAtTime(enotes[size_t(esel)].start);
            changeNote(esel, [m](EditNote& e) { e.target = snapToScale(e.center, m); e.flags |= kNoteManual; });
            repaint();
            return true;
        }
        return false;
    }
