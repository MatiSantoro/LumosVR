// Placement mode: guided scan, dragging markers and the hidden-lamp pocket.
// Members of LumosAR, included inside the struct in lumos_ar.cpp.
    void drawMappingHint() {
        int placed = std::count_if(lights.begin(), lights.end(), [](const Light& l) { return l.placed; });
        if (anchors.pending >= 0)
            panel("Guardando ubicación…", -.21f);
        else if (anchors.restorePending)
            panel("Buscando las ubicaciones guardadas…", -.21f);
        else {
            char text[160];
            snprintf(text, sizeof(text), "%d/%d guardadas · %d localizadas\nCerrá el puño %s para escanear.",
                     anchors.savedCount(), (int)lights.size(), placed, hands.primaryIndex() ? "derecho" : "izquierdo");
            panel(text, -.21f);
        }
    }
    void nextScan() {
        editor.cancel();
        pocket = {};
        modePinch = {};
        scan.advance(t, lights);
        env->CallVoidMethod(activity, identify, scan.index);
    }
    void scanLight(XrTime time) {
        const auto& hand = hands.primary();
        if (scan.phase != LightScan::Saving) {
            if (scan.skip(t, hands.secondary())) {
                nextScan();
                return;
            }
            if (scan.phase != LightScan::First && LightScan::held(t, hand, scan.holdSince)) {
                scan = LightScan{LightScan::First, scan.index};
                env->CallVoidMethod(activity, identify, scan.index);
            }
            if (scan.step(t, hand, head, forward)) {
                saved = scan.index;
                editor.preview = scan.point;
                anchors.place(saved, scan.point, time);
            }
        }
        std::string hint = names[scan.index] + "\n";
        if (scan.phase == LightScan::Saving) {
            hint += "Guardando ubicación…";
        } else if (scan.phase == LightScan::Preview) {
            draw.sprite(scan.point, .026f * (scan.point - head).length(), 0x95ffe1, 1, 2);
            hint += "Pellizcá para guardar o cerrá el puño para repetir.";
        } else {
            bool move = scan.phase == LightScan::Second && scan.baseline(head) < .35f;
            V center = head + forward * 2;
            draw.sprite(center, .028f, move ? 0xffba3d : 0x95ffe1, 1, 2);
            draw.sprite(center, .005f, 0xffffff);
            if (scan.phase == LightScan::First)
                hint += "Centrá la bombita en el aro y pellizcá.";
            else if (move)
                hint += "Movete medio metro hacia un costado.";
            else if (t < scan.retryUntil)
                hint += "Probá desde más al costado. Centrá y pellizcá.";
            else
                hint += "Centrá la misma bombita y volvé a pellizcar.";
        }
        panel(hint, -.17f);
        if (scan.phase != LightScan::Saving && homeStatus == 0 && t >= errorUntil)
            panel(hands.primaryIndex() ? "Puño izquierdo para omitir" : "Puño derecho para omitir", .20f);
    }
