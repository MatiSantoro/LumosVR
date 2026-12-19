// Placement mode: hiding lamps and the per-frame editor.
// Members of LumosAR, included inside the struct in lumos_ar.cpp.
    void store(int i, bool value) {
        lights[i].hidden = value;
        env->CallVoidMethod(activity, setHidden, i, value);
        saved = value ? -1 : i;
        savedAt = t;
        pocket = {};
        editor.cancel();
    }
    void drawPocket() {
        for (int i = 0; i < (int)pocket.slots.size(); i++) {
            auto slot = pocket.slots[i];
            bool hot = i == pocket.hover;
            bool empty = slot.lamp < 0;
            V p = slot.pos;
            auto axes = facing(p, head);
            draw.quad(p, axes.right * .032f, axes.up * .032f, 0x102033, .82f, 3);
            draw.quad(p, axes.right * .033f, axes.up * .033f,
                      hot     ? 0xffffff
                      : empty ? 0x8dffde
                              : 0x9cadc9,
                      hot ? 1 : .75f, 2);
            if (empty) {
                for (auto axis : {axes.up, axes.right})
                    draw.quad(p, axis * .012f, axes.normal.cross(axis) * .0018f, 0x8dffde, 1, 0);
            } else {
                int rgb = lights[slot.lamp].rgb;
                draw.firefly(p, .011f, rgb > 0 ? rgb : 0xcddfff, 1, i, false);
                if (hot) {
                    int kind = draw.caption(env, activity, label, names[slot.lamp], true);
                    draw.quad(p + axes.up * .046f, axes.right * .074f, axes.up * .016f, 0xffffff, 1, kind);
                }
            }
        }
    }
    void edit(XrTime time) {
        const Hand& hand = hands.primary();
        if (scan.active()) {
            scanLight(time);
            return;
        }
        if (!anchors.restorePending && anchors.pending < 0 && editor.grab < 0 &&
            LightScan::held(t, hand, scan.holdSince)) {
            nextScan();
            return;
        }
        bool dragging = editor.grab >= 0;
        bool wasOver = dragging && pocket.hover >= 0;
        int restore = pocket.step(hand, hands.secondary(), head, lights, dragging, hands.mirror());
        bool over = dragging && pocket.hover >= 0;
        if (restore >= 0 && anchors.pending < 0) {
            modePinch = {};
            store(restore, false);
        } else if (wasOver && !over && (!hand.pinch || pocket.slots.empty()))
            editor.cancel();
        else if (over && !hand.pinch)
            store(editor.grab, true);
        else {
            int drop = editor.step(t, hand, head, lights,
                                  anchors.restorePending || anchors.pending >= 0 || (!dragging && pocket.hover >= 0));
            if (drop >= 0) {
                saved = drop;
                anchors.place(drop, editor.preview, time);
            }
        }
        drawMappingHint();
        for (int i = 0; i < (int)lights.size(); i++) {
            auto& lamp = lights[i];
            if (lamp.hidden)
                continue;
            bool grabbed = editor.grab == i;
            bool pending = anchors.pending == i;
            bool hot = editor.hover == i || grabbed;
            bool fresh = saved == i && t - savedAt < .6f;
            V p = grabbed || pending ? editor.preview : editor.point(i, lights);
            if (grabbed && over)
                p = pocket.slots[pocket.hover].pos;
            Nameplate plate(p, head);
            float scale = plate.scale;
            float alpha = editor.grab >= 0 && !grabbed ? .28f : 1;
            int color = lamp.rgb > 0 ? lamp.rgb : lamp.rgb == -1 ? 0xff796d : 0xcddfff;
            if (lamp.rgb > 0)
                draw.firefly(p, .012f * scale, color, alpha, i, false);
            if (pending || lamp.rgb == -2)
                draw.icon(p, head, .024f * scale, Draw::Pending, 0x95ffe1);
            else if (lamp.rgb == -1)
                draw.icon(p, head, .024f * scale, Draw::Offline, 0xff9268);
            else
                draw.sprite(p, (hot ? .036f : .025f) * scale, hot ? 0x8dffde : color, alpha, 2);
            if (fresh) {
                float k = (t - savedAt) / .6f;
                draw.sprite(p, (.026f + .046f * k) * scale, 0x95ffe1, 1 - k, 2);
            }
            if (hot || fresh) {
                int kind = draw.caption(env, activity, label, names[i], true);
                draw.quad(plate.center, plate.axes.right * (.119f * scale), plate.axes.up * (.026f * scale),
                          0xffffff, alpha, kind);
            }
            if (hot && hand.valid && !over) {
                draw.rayA = hand.tip;
                draw.rayB = p;
                draw.line(hand.tip, p, .002f, 0x89ffdb, grabbed ? .76f : .46f, 6);
            }
        }
        if (pocket.hover < 0 && hand.valid && editor.hover < 0 && editor.grab < 0 && anchors.pending < 0) {
            V cursor = hand.origin + hand.ray * .38f;
            draw.rayA = hand.tip;
            draw.rayB = cursor + hand.ray * .12f;
            draw.line(hand.tip, cursor, .0015f, 0xa7ffeb, .48f, 6);
            draw.sprite(cursor, .009f, 0x94ffde);
        }
        drawPocket();
    }
