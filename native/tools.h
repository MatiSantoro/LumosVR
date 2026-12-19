// The color dropper and the voice scene preview.
// Members of LumosAR, included inside the struct in lumos_ar.cpp.
    bool dropper(const Hand& hand) {
        bool available = hand.valid && !hand.fist && !gesture.fusion.holding() && !gesture.stretch.active &&
                         !gesture.palette.nearby && !flight.receiving(t) && (sampling || !hand.pinch);
        V center = head + forward * .79f;
        bool fresh = sampling && patch[side * side / 2] > 0 && t - cameraRead < .1f;
        auto step = pipette.step(t, hand, available, fresh);
        if (step == DropperGesture::None) return false;
        if (step != DropperGesture::Sampling) {
            if (step == DropperGesture::Capture) {
                gesture.pickSample(t, hand, head, center, patch[side * side / 2]);
                // The shutter pinch must not start a brush stroke or a mode toggle.
                gesture.pinching = true;
                modePinch = {};
            }
            stopSample();
            return true;
        }
        if (!sampling) {
            // A color already in the hand stays there until a new one is taken.
            gesture.brush = {};
            gesture.dimmer = {};
            gesture.target = -1;
            modePinch = {};
            aimArc = {};
            sampling = true;
        }
        if (t - cameraRead >= .045f) {
            cameraRead = t;
            auto pixels = (jintArray)env->CallObjectMethod(activity, sample, JNI_TRUE);
            patch[side * side / 2] = 0;
            if (pixels) {
                if (env->GetArrayLength(pixels) == side * side)
                    env->GetIntArrayRegion(pixels, 0, side * side, patch);
                env->DeleteLocalRef(pixels);
            }
        }
        int color = patch[side * side / 2];
        if (!color) {
            draw.icon(center, head, .023f, Draw::Pending, 0x8dffde);
            return true;
        }
        // Show the actual camera crop so camera-to-eye parallax cannot move the sampled pixel.
        constexpr int half = side / 2;
        constexpr float cell = .153f / side;
        for (int y = -half; y <= half; y++)
            for (int x = -half; x <= half; x++)
                if (x*x + y*y <= half * half)
                    draw.quad(center + right * (cell*x) - up * (cell*y), right * (cell*.51f),
                              up * (cell*.51f), patch[(y+half)*side+x+half], 1, 0);
        draw.sprite(center, .088f, color, 1, 2);
        draw.sprite(center, .010f, 0x101320, 1, 2);
        draw.sprite(center, .008f, 0xffffff, 1, 2);
        draw.sprite(center - up * .104f, .021f, color, 1, 3);
        draw.firefly(hand.tip + up * .035f, .012f, color, 1, t);
        panel("Juntá pulgar e índice para tomar el color", -.19f);
        return true;
    }
    void endScene(bool apply) {
        if (apply) {
            for (int i = 0; i < (int)scene.colors.size(); ++i)
                if (scene.colors[i] > 0) sendColor({i}, scene.colors[i]);
        }
        env->CallIntMethod(activity, listen, apply ? -2 : -1);
        scene = {};
        scene.latched = true;
        modePinch = {};
        gesture.pinching = hands.primary().pinch;
    }

    bool sceneMode() {
        const auto& h = hands.primary();
        bool empty = !gesture.held && gesture.phase == Gesture::Idle && !gesture.stretch.active &&
                     !sampling && !h.lshape && !h.pinch && !h.fist && !flight.receiving(t);
        if (!scene.running) {
            if (!scene.start(t, hands, head, empty)) return false;
            scene.running = env->CallIntMethod(activity, listen, 1) > 0;
            if (!scene.running) return false;
            gesture.reset();
            modePinch = {};
            aimArc = {};
        }
        int status = env->CallIntMethod(activity, listen, 0);
        if (!status) {
            endScene(false);
            return true;
        }
        if (status == 3 && scene.preview < 0) {
            std::vector<jint> order;
            for (int i = 0; i < (int)lights.size(); i++)
                if (SceneGesture::available(lights[i])) order.push_back(i);
            std::stable_sort(order.begin(), order.end(), [&](int a, int b) {
                return lights[a].pos.dot(right) < lights[b].pos.dot(right);
            });
            auto indices = env->NewIntArray(order.size());
            if (!order.empty()) env->SetIntArrayRegion(indices, 0, order.size(), order.data());
            auto colors = (jintArray)env->CallObjectMethod(activity, plan, indices);
            env->DeleteLocalRef(indices);
            if (colors && env->GetArrayLength(colors) == (int)lights.size()) {
                scene.colors.resize(lights.size());
                env->GetIntArrayRegion(colors, 0, lights.size(), scene.colors.data());
                scene.preview = t;
            }
            if (colors) env->DeleteLocalRef(colors);
            if (scene.preview < 0) {
                endScene(false);
                return true;
            }
        }
        auto choice = scene.choose(t, hands, head, lights);
        if (choice != SceneGesture::Wait) {
            endScene(choice == SceneGesture::Confirm);
            return true;
        }
        if (status != 3) {
            const char* message = status == 1 ? "Preparando la voz…" :
                                  status == 2 ? "Te escucho… Pedí un ambiente." :
                                  status == 4 ? "Transcribiendo…" : "Creando el ambiente…";
            panel(message, -.16f);
            return true;
        }
        int n = 0;
        for (int color : scene.colors) if (color > 0) ++n;
        int slot = 0;
        for (int i = 0; i < (int)lights.size(); i++) {
            int color = scene.colors[i];
            if (color <= 0) continue;
            V p = lights[i].pos;
            float width = std::clamp((p-head).length()*.033f, .035f, .15f);
            draw.sprite(p, width * 1.35f, color, 1, 2);
            draw.firefly(p, width*.43f, color, 1, i*1.3f);
            V swatch = head + forward*.86f - up*.07f + right*((slot++ - (n-1)*.5f)*std::min(.042f,.50f/n));
            draw.sprite(swatch, std::min(.018f,.22f/n), color, 1, 3);
        }
        std::string info = std::to_string(n) + (n == 1 ? " luz" : " luces") + " · Uní pulgar e índice\n";
        panel(info + (hands.primaryIndex() ? "Derecha para aplicar · Izquierda para cancelar"
                                          : "Izquierda para aplicar · Derecha para cancelar"), -.17f);
        return true;
    }
