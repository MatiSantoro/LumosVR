#include "../native/editor.h"
#include "../native/scene.h"
#include "../native/light_scan.h"
#include "../native/hand_mask.h"
#include "../native/orb.h"
#include <cassert>
#include <cstdio>

static void testHandRoles(Hand open) {
    Hands hands{{open, open}};
    ModePinch mode;
    auto frame = [&](float t, int mask, bool busy = false) {
        hands.pose[0].pinch = mask & 1;
        hands.pose[1].pinch = mask & 2;
        return mode.step(t, hands, busy);
    };
    HandSide initial = hands.dominant;
    assert(!frame(0, 0) && !frame(.1f, 1) && !frame(.2f, 0));
    assert(!frame(.3f, 2) && !frame(.4f, 0));
    assert(!frame(.5f, 2, true) && !frame(.6f, 0));
    assert(!frame(.7f, 3) && !frame(.8f, 0) && !frame(.9f, 3) && !frame(1, 0));
    assert(hands.dominant == initial);

    V front{0, 0, -1}, back{0, 0, 1};
    std::vector<Light> lights = {{{0, 0, -2}, colors[0], true, false, true}};
    for (int secondary : {0, 1, 1, 0}) {
        int primary = 1 - secondary;
        int mask = 1 << secondary;
        hands.pose[0] = hands.pose[1] = open;
        assert(!frame(0, 0) && !frame(.1f, mask) && !frame(.2f, 0));
        assert(!frame(.3f, mask) && frame(.4f, 0));
        assert(&hands.primary() == &hands.pose[primary] && &hands.secondary() == &hands.pose[secondary]);
        auto& main = hands.pose[primary];
        auto& other = hands.pose[secondary];
        float side = primary ? 1.f : -1.f;
        main.pos = {0, 0, -.5f};
        other = {};
        Gesture g;
        auto step = [&](float t) { return g.step(t, hands, {}, front, lights); };
        main.knuckles = front;
        step(0);
        main.open = false;
        main.fist = true;
        step(.12f);
        assert(g.phase == Gesture::Pull);
        auto off = step(.83f);
        assert(off.index == 0 && off.value == 0);

        g.reset();
        main = {};
        other = open;
        other.pos = {-.22f * side, 0, -.45f};
        other.normal = back;
        step(1);
        step(1.5f);
        assert(g.palette.visible && (g.palette.position[3].x - other.pos.x) * side > 0);
        main = open;
        main.tip = main.pos = g.palette.position[3];
        main.normal = back;
        main.pinch = true;
        step(1.52f);
        assert(g.held == colors[3]);
        main.pinch = false;
        main.open = false;
        main.fist = true;
        main.pos = {0, 0, -.45f};
        main.normal = front;
        step(1.66f);
        main.fist = false;
        main.open = true;
        assert(step(1.7f).index == 0);

        Pocket pocket;
        pocket.step(main, other, {}, lights, false, hands.mirror());
        assert(pocket.slots.size() == 1 && (pocket.slots[0].pos.x - other.pos.x) * side > 0);
    }
}

static void testFistPull() {
    V front{0, 0, -1};
    for (auto side : {HandSide::Left, HandSide::Right}) {
        for (int hz : {72, 90, 120}) {
            Hands pair;
            pair.dominant = side;
            Hand& hand = pair.pose[pair.primaryIndex()];
            hand.valid = hand.open = true;
            hand.normal = hand.ray = {1, 0, 0};
            hand.knuckles = front;
            hand.pos = front * .55f;
            std::vector<Light> lamps = {{{.6f, 0, -2}, 0x30ee10, true}, {{0, 0, -2}, 0x2277ee, true}};
            Gesture g;
            auto sample = [&](float t, bool receiving = false) {
                return g.step(t, pair, {}, front, lamps, receiving);
            };
            assert(sample(-1).index < 0 && g.target == 1);
            hand.pos = front * .35f; // Moving toward the chest no longer triggers a catch.
            hand.normal = vertical;
            assert(sample(-.2f).index < 0 && g.phase == Gesture::Idle);
            hand.open = false;
            hand.fist = true;
            ParticleFlow flow;
            float speed = 0;
            int commands = 0;
            for (int i = 0; i <= 2 * hz; ++i) {
                float t = float(i) / hz;
                Action cmd = sample(t, commands && t < 1.4f);
                if (cmd.index >= 0) {
                    assert(t >= .70f && t < .70f + 1.01f / hz);
                    assert(cmd.index == 1 && cmd.value == 0 && g.held == 0x2277ee);
                    ++commands;
                    hand.knuckles = (lamps[0].pos - hand.pos).unit();
                }
                if (t < .70f) {
                    assert(g.phase == Gesture::Pull && g.target == 1);
                    float prev = flow.phase;
                    float next = (flow.advance(t, g.attraction) - prev) * hz;
                    assert(next + .001f >= speed);
                    speed = next;
                } else {
                    assert(g.phase == Gesture::Held && g.orb.visibility() == 0);
                }
            }
            assert(commands == 1 && speed > 2);
            hand.open = true;
            hand.fist = false;
            assert(sample(2.01f).index < 0 && g.held && g.phase == Gesture::Held);
            assert(sample(2.25f).index < 0 && g.orb.visibility() > .9f);
            hand.open = false;
            hand.fist = true;
            assert(sample(2.3f).index < 0 && g.phase == Gesture::Armed);
            assert(sample(2.4f).index < 0 && g.target == 0);
            hand.open = true;
            hand.fist = false;
            Action send = sample(2.45f);
            assert(send.index == 0 && send.value == 0x2277ee && !g.held);

            hand.open = false;
            hand.fist = true;
            hand.knuckles = front;
            Hand aimed = hand;
            for (int cancel = 0; cancel < 10; ++cancel) {
                g.reset();
                hand = aimed;
                lamps[1] = {{0, 0, -2}, 0x2277ee, true};
                assert(sample(0).index < 0 && g.phase == Gesture::Pull);
                g.gather(0, hand, {}, {});
                assert(sample(.65f).index < 0 && g.attraction > .9f);
                g.gather(.65f, hand, {}, {});
                assert(g.orb.gathering.glow > 0);
                switch (cancel) {
                    case 0: hand.open = true; hand.fist = false; break;
                    case 1: hand.valid = false; break;
                    case 2: hand.pinch = true; break;
                    case 3: hand.knuckles = vertical; break;
                    case 4: lamps[1].rgb = 0; break;
                    case 5: lamps[1].rgb = -1; break;
                    case 6: lamps[1].rgb = -2; break;
                    case 7: lamps[1].hidden = true; break;
                    case 8: lamps[1].placed = false; break;
                    case 9: hand.knuckles = {}; break;
                }
                assert(sample(.69f).index < 0 && g.phase == Gesture::Idle && g.attraction == 0);
                assert(sample(.76f).index < 0 && !g.held);
                for (int i = 0; i <= hz / 4; ++i)
                    g.gather(.76f + float(i) / hz, hand, {}, {});
                assert(!g.orb.gathering.color && !g.orb.gathering.glow);
            }
            g.reset();
            hand = aimed;
            assert(sample(0).index < 0 && g.target == 1);
            hand.knuckles = (lamps[0].pos - hand.pos).unit();
            assert(sample(.65f).index < 0 && g.target == 0 && g.attraction == 0);
            assert(sample(.75f).index < 0 && !g.held);
            assert(sample(1.36f).index == 0 && g.held == lamps[0].rgb);
            Gesture failed = g;
            failed.cancelCatch();
            assert(failed.step(1.6f, pair, {}, front, lamps).index < 0);
            assert(failed.step(2.4f, pair, {}, front, lamps).index < 0 && !failed.held);
            hand.open = true;
            hand.fist = false;
            assert(failed.step(2.5f, pair, {}, front, lamps).index < 0 && !failed.waitForOpen);
            assert(sample(1.55f, true).index < 0);
            assert(sample(2.3f).index < 0 && g.phase == Gesture::Held && !g.waitForOpen);
        }
    }
}

static void testLightScan() {
    LightScan scan;
    std::vector<Light> lights(3);
    lights[1].hidden = true;
    assert(scan.advance(0, lights) && scan.index == 0);
    V lamp{.35f, 1.f, -3.f}, other{.6f, 0, 0};
    Hand hand;
    hand.valid = true;
    auto pinch = [&](float t, V head, V aim) {
        hand.pinch = false;
        assert(!scan.step(t, hand, head, aim));
        hand.pinch = true;
        return scan.step(t + .06f, hand, head, aim);
    };
    assert(!pinch(1, {}, lamp.unit()) && scan.phase == LightScan::Second);
    assert(!pinch(2, {}, lamp.unit()) && scan.phase == LightScan::Second);
    assert(!pinch(3, other, lamp.unit()) && scan.phase == LightScan::Second);
    assert(!pinch(4, other, (lamp - other).unit()) && scan.phase == LightScan::Preview);
    assert((scan.point - lamp).length() < .001f);
    assert(!scan.step(5, hand, other, lamp.unit()));
    assert(pinch(6, other, lamp.unit()) && scan.phase == LightScan::Saving);
    assert(scan.advance(7, lights) && scan.index == 2);
    assert(!scan.advance(8, lights) && !scan.active());
}

static void testDimmer() {
    Gesture g;
    Hands hands;
    auto& h = hands.pose[hands.primaryIndex()];
    h.valid = h.open = true;
    h.knuckles = {0, 0, -1};
    h.normal = {0, -1, 0};
    std::vector<Light> lamps = {{{0,0,-2}, 0xff1000, true, false, true, 50},
                                {{1,0,-2}, 0x1111ff, true, false, true, 50}};
    auto step = [&](float t) { return g.step(t, hands, {}, {0,0,-1}, lamps); };
    // Degrees turned like a volume knob, clockwise as the wearer sees it.
    auto turn = [&](float degrees) {
        float a = degrees * 3.14159265f / 180;
        h.normal = {-sinf(a), -cosf(a), 0};
    };
    step(0);
    h.pinch = true;
    assert(step(.1f).index == -1 && g.dimmer.lamp == 0);
    // Raising the hand no longer changes anything.
    h.pos.y = h.tip.y = .2f;
    assert(step(.35f).index == -1 && !g.dimmer.active);
    turn(24);
    h.knuckles = (lamps[1].pos - h.pos).unit();
    auto a = step(.4f);
    assert(a.index == Action::Dim && a.lamp == 0 && a.value == 76);
    assert(g.dimmer.at.y == 0);
    // Past the top, turning back answers at once: there is no slack to unwind.
    turn(90);
    step(.45f);
    assert(g.dimmer.value == 100);
    turn(70);
    step(.46f);
    assert(g.dimmer.value == 67);
    // A comfortable turn of about 70 degrees covers the whole range.
    for (float d = 50; d >= -10; d -= 20) {
        turn(d);
        step(.47f + (70 - d) * .001f);
    }
    assert(g.dimmer.value == 1);
    turn(-40);
    step(.56f);
    turn(-20);
    step(.57f);
    assert(g.dimmer.value == 34);
    turn(-60);
    step(.58f);
    turn(-200);
    step(.6f);
    turn(-190);
    step(.62f);
    assert(g.dimmer.value == 18);  // ten degrees back up from the bottom
    h.pinch = false;
    step(.64f);
    assert(g.dimmer.lamp < 0);
    h.pinch = true;
    step(.8f);
    h.valid = false;
    assert(step(.9f).index == -1 && g.dimmer.lamp < 0);
}

static void testSecondColorWithOrbHand() {
    Gesture g;
    Hands pair;
    auto& main = pair.pose[pair.primaryIndex()];
    auto& other = pair.pose[1 - pair.primaryIndex()];
    V head{0, 1.6f, 0};
    main.valid = main.open = true;
    main.pos = main.tip = {.3f, 1.1f, -.35f};
    other.valid = other.open = true;
    other.pos = {-.15f, 1.25f, -.35f};
    other.normal = {0, 1, 0};
    g.pickSample(0, main, head, main.pos, 0xff0000);
    float t = .02f;
    for (; t < 2; t += .011f)
        g.step(t, pair, head, {0, 0, -1}, {});
    assert(g.phase == Gesture::Held && g.palette.visible);
    main.tip = main.pos = g.palette.position[4];
    g.step(t += .011f, pair, head, {0, 0, -1}, {});
    main.pinch = true;
    main.open = false;
    g.step(t += .011f, pair, head, {0, 0, -1}, {});
    assert(g.held == 0xff0000 && g.fusion.secondaryColor == colors[g.palette.hover < 0 ? 4 : g.palette.hover]);
}

static void testBrush() {
    Gesture g;
    Hands pair;
    auto& h = pair.pose[pair.primaryIndex()];
    h.open = h.valid = true;
    h.knuckles = {0,0,-1};
    std::vector<Light> l = {{{0,0,-2}, 0, true, false, true}, {{1,0,-2}, 0x22ff11, true, false, true}};
    auto step = [&](float t) { return g.step(t, pair, {}, {0,0,-1}, l); };
    g.pickSample(0, h, {}, {0,0,-1}, 0xff4411);
    h.pinch = true;
    assert(step(.2f).index == -1 && step(.5f).index == -1);
    auto a = step(.61f);
    assert(a.index == Action::Paint && a.lamp == 0 && a.value == 0xff4411);
    assert(step(.8f).index == -1);
    h.knuckles = l[1].pos.unit();
    assert(step(.9f).index == -1 && step(.96f).index == -1);
    a = step(1.03f);
    assert(a.index == Action::Paint && a.lamp == 1 && g.held == a.value);
    h.knuckles = l[0].pos.unit();
    assert(step(1.1f).index == -1 && step(1.3f).index == -1);
    h.pinch = false;
    assert(step(1.4f).index == -1 && g.held && !g.brush.active(1.4f));
    for (int mode = 0; mode < 4; mode++) {
        l[0] = {{0,0,-2}, mode == 0 ? -1 : 0, mode != 1, mode == 2, mode != 3};
        h.pinch = true;
        step(2+mode);
        assert(step(2.5f+mode).index == -1);
        h.pinch = false;
        step(2.6f+mode);
    }
}

static void testScene() {
    Hands hands;
    auto& h = hands.pose[hands.primaryIndex()];
    auto& other = hands.pose[1 - hands.primaryIndex()];
    V head{0, 1.6f, 0};
    other.valid = other.fist = true;
    other.knuckles = {0, 1, 0};
    other.pos = {0, 1.0f, -.3f};
    h.valid = h.pinch = true;
    SceneGesture s;
    // A fist away from the mouth does nothing.
    assert(!s.start(0, hands, head, true) && !s.start(1, hands, head, true));
    other.pos = {0, 1.43f, -.08f};
    // A brief touch of the pose is enough.
    assert(!s.start(2, hands, head, true));
    assert(s.start(2.16f, hands, head, true));
    assert(!s.start(3, hands, head, true));
    std::vector<Light> lamps = {{{0,0,-1},0,true,false,true}};
    s.preview = 1;
    s.colors = {0x3333ff};
    // The microphone hand may read as a pinch; that must not cancel while it is at the mouth.
    other.pinch = true;
    other.fist = false;
    other.curl = .8f;
    assert(s.choose(1.5f, hands, head, lamps) == SceneGesture::Wait);
    other.pinch = false;
    h.pinch = false;
    assert(s.choose(1.6f, hands, head, lamps) == SceneGesture::Wait);
    h.pinch = true;
    assert(s.choose(1.7f, hands, head, lamps) == SceneGesture::Confirm);
    // Lowering the hand passes through a pinch; only a pinch after opening it cancels.
    other.pos = {-.2f, 1.1f, -.35f};
    other.curl = 0;
    other.pinch = true;
    assert(s.choose(1.7f, hands, head, lamps) != SceneGesture::Cancel);
    other.pinch = false;
    other.open = true;
    s.choose(1.7f, hands, head, lamps);
    other.open = false;
    other.pinch = true;
    assert(s.choose(1.7f, hands, head, lamps) == SceneGesture::Cancel);
    other.pinch = false;
    assert(s.choose(14, hands, head, lamps) == SceneGesture::Cancel);
    lamps[0].rgb = -1;
    assert(s.choose(2, hands, head, lamps) == SceneGesture::Cancel);
}

static void testDropperPose() {
    V joints[26]{};
    joints[7].x = .036f;
    joints[22].x = -.036f;
    joints[10] = {.036f, .135f, 0};
    for (int i : {15, 20, 25})
        joints[i].y = .045f;
    joints[5] = {.11f, .03f, 0};
    auto shape = recognize(joints, {0, 0, -1}, false);
    assert(shape.lshape && !shape.pinch && !shape.fist);
    joints[5] = {.03f, .04f, 0};  // thumb tucked: pointing, not an L
    assert(!recognize(joints, {0, 0, -1}, false).lshape);
    joints[5] = {.11f, .03f, 0};
    for (int i : {15, 20, 25})
        joints[i].y = .135f;  // open hand
    assert(!recognize(joints, {0, 0, -1}, false).lshape);

    DropperGesture d;
    Hand h;
    h.valid = h.lshape = true;
    using D = DropperGesture;
    assert(d.step(0, h, true, false) == D::None && d.step(.2f, h, true, false) == D::None);
    assert(d.step(.3f, h, true, false) == D::Sampling);
    // Closing the L into a pinch passes through unrecognized frames.
    h.lshape = false;
    assert(d.step(.4f, h, true, true) == D::Sampling);
    h.pinch = true;
    assert(d.step(.5f, h, true, false) == D::Sampling);  // camera not ready
    assert(d.step(.55f, h, true, true) == D::Capture && !d.active);
    // Dropping the pose cancels without taking a color.
    h.pinch = false;
    h.lshape = true;
    d.step(1, h, true, false);
    assert(d.step(1.3f, h, true, true) == D::Sampling);
    h.lshape = false;
    assert(d.step(1.4f, h, true, true) == D::Sampling);
    assert(d.step(2.1f, h, true, true) == D::Cancel && !d.active);
    h.lshape = true;
    d.step(3, h, true, false);
    d.step(3.3f, h, true, false);
    assert(d.step(3.4f, h, false, true) == D::Cancel);
}

int main() {
    testScene();
    testDropperPose();
    testBrush();
    testSecondColorWithOrbHand();
    testDimmer();
    testFistPull();
    testLightScan();
    {
        Gesture aim;
        Hand fist;
        fist.valid=true;
        fist.ray={0,0,-1};
        fist.origin={0,0,0};
        fist.normal={1,0,0};
        std::vector<Light> offLamp={{{0,0,-1},0,true}};
        assert(aim.choose(fist,{},V{1,0,0},offLamp,true)==0);
        fist.fist=true;
        fist.pos={0,0,0};
        fist.knuckles={0,0,-1};
        fist.ray={1,0,0};
        assert(aim.choose(fist,{},V{1,0,0},offLamp,true)==0);
    }
    {
        ColorFusion fusion;
        fusion.secondaryColor=0x0000ff;
        Hand left{}, right{}; left.valid=right.valid=true;
        int merged=0;
        V a{0,0,0}, b{.14f,0,0};
        assert(!fusion.step(0,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged));
        assert(!fusion.preview);
        assert(!fusion.step(.04f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged));
        assert(!fusion.preview);
        assert(!fusion.step(.09f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged));
        assert(fusion.preview && fusion.holding());
        right.pinch=left.pinch=true;
        assert(!fusion.step(.10f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged));
        assert(fusion.holding() && fusion.merging);
        assert(!fusion.step(.70f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged));
        assert(fusion.progress(.70f) > .49f && fusion.progress(.70f) < .51f);
        assert(fusion.step(1.31f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged));
        assert(!fusion.holding() && merged != 0);
        assert(((merged>>16)&255)>70 && (merged&255)>70);
        assert(ColorFusion::mixSrgb(0x000000,0xffffff)==0x808080);
        assert(ColorFusion::mixLinearRgb(0x000000,0xffffff)!=ColorFusion::mixSrgb(0x000000,0xffffff));
        assert(ColorFusion::mix(0xff0000,0x0000ff,FusionMix::Oklab)==ColorFusion::mixOklab(0xff0000,0x0000ff));
        fusion.secondaryColor=0x00ff00;
        left.valid=false;
        fusion.step(.3f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged);
        assert(fusion.holding());
        fusion.step(2.5f,0xff0000,right,left,a,b,.16f,.08f,1.2f,merged);
        assert(!fusion.holding());
    }
    {
        Gesture g;
        g.phase=Gesture::Held; g.held=0xff0000; g.fusion.secondaryColor=0x0000ff;
        g.palette.visible=true;
        Hands pair{{Hand{},Hand{}}};
        pair.pose[0].valid=pair.pose[0].open=true;
        pair.pose[1].valid=pair.pose[1].open=true;
        g.step(.1f,pair,{},V{0,0,-1},{});
        assert(!g.palette.visible);
    }
    V joints[26]{};
    joints[7].x = .036f;
    joints[22].x = -.036f;
    for (int i : {10, 15, 20, 25})
        joints[i].y = .135f;
    V front{0, 0, -1}, back{0, 0, 1};
    auto open = recognize(joints, front, false);
    testHandRoles(open);
    assert(open.open && !open.pinch && !open.fist);
    joints[5].y = .12f;
    assert(recognize(joints, front, false).pinch);
    for (int i : {10, 15, 20, 25})
        joints[i].y = .045f;
    auto closed = recognize(joints, front, false);
    assert(closed.fist && !closed.open && !closed.pinch);
    joints[10].y = .145f;
    joints[5].y = .05f;
    auto pointing = recognize(joints, front, false);
    assert(!pointing.fist && !pointing.pinch && !pointing.open);
    Hands hands{{open, {}}, HandSide::Left};
    Hand& left = hands.pose[0];
    left.pos.z = -.55f;
    std::vector<Light> lights = {
        {{.35f, 0, -2}, 0xff5533, true}, {{-.8f, 0, -2}, 0x3355ff, true}, {{0, 0, -1}, 0, true}};
    Gesture g;
    auto step = [&](float t) { return g.step(t, hands, {}, front, lights); };
    left.knuckles = (lights[0].pos - left.pos).unit();
    step(-.5f);
    assert(g.target == 0);
    left.fist = true;
    left.open = false;
    assert(step(-.31f).index < 0 && g.phase == Gesture::Pull);
    assert(step(.38f).index < 0 && g.attraction > .99f && g.target == 0);
    auto off = step(.4f);
    assert(off.index == 0 && off.value == 0 && g.held == 0xff5533);
    assert(g.orb.openness == 0 && g.waitForOpen);
    for (int hz : {72, 90, 120}) {
        for (int reply : {-1, 0, 380, 1600}) {
            Gesture catchLight;
            Flight flight;
            Hands pair{{open, {}}, HandSide::Left};
            auto& h = pair.pose[0];
            h.pos.z = -.55f;
            float peak = 0, previous = 0;
            bool preview = false, arrived = false;
            for (int i = 0; i <= 4 * hz; ++i) {
                float t = float(i) / hz;
                h.knuckles = (lights[0].pos - h.pos).unit();
                h.fist = t >= .25f && t < 1.25f;
                h.open = !h.fist;
                float delay = reply < 0 ? .4f : reply * .001f;
                if (flight.waiting() && flight.failedAt < 0 && t - flight.time >= delay)
                    flight.signal(t, reply < 0 ? -1 : 0);
                Action command = catchLight.step(t, pair, {}, front, lights, flight.receiving(t));
                if (command.index >= 0) {
                    assert(preview && flight.index < 0 && command.value == 0);
                    flight = {t, lights[0].pos, catchLight.held, 0, false, 1};
                }
                catchLight.gather(t, h, {}, flight);
                auto& seed = catchLight.orb.gathering;
                float size = seed.core;
                if (!catchLight.held || flight.receiving(t))
                    assert(size == 0);
                if (catchLight.phase == Gesture::Idle)
                    assert(!seed.color);
                if (catchLight.phase == Gesture::Pull) {
                    assert(!catchLight.held && seed.color == lights[0].rgb);
                    preview |= seed.glow > .2f;
                }
                if (flight.failedAt >= 0) {
                    if (t - flight.failedAt >= .15f) {
                        assert(!seed.color && seed.glow == 0);
                        break;
                    }
                } else if (flight.waiting()) {
                    assert(seed.glow > .25f && seed.glow < .65f);
                } else if (flight.index >= 0) {
                    if (!seed.color)
                        size = 1;
                    if (!arrived && flight.progress(t) >= 1) {
                        assert(seed.glow > .85f && size < .05f);
                        arrived = true;
                    }
                    if (flight.progress(t) > 1.5f)
                        assert(size > .95f);
                    peak = std::max(peak, size);
                }
                assert(fabsf(size - previous) < .14f);
                previous = size;
            }
            if (reply >= 0)
                assert(arrived && peak > 1.015f && peak < 1.07f && previous == 1);
            else
                assert(flight.failedAt >= 0 && !arrived);
        }
    }
    Flight pull{.4f, lights[0].pos, g.held, 0, false, 1.f};
    Gesture pending = g;
    pull.signal(.60f, 380);
    assert(pull.waiting() && pull.tension == 1);
    Flight earlyReply = pull;
    earlyReply.signal(.78f, 0);
    assert(!earlyReply.waiting() && earlyReply.progress(.78f) == 0 && !earlyReply.receiving(1.34f));
    pull.signal(6.96f, 380);
    assert(pull.tension == 1 && pull.progress(6.96f) < 0);
    assert(pending.step(6.96f, hands, {}, front, lights, pull.receiving(6.96f)).index == -1);
    assert(pending.phase == Gesture::Held && pending.held == g.held);
    Flight failed = pull;
    failed.signal(7, -1);
    assert(failed.failedAt == 7 && failed.progress(7) < 0);
    pull.signal(7, 0);
    assert(!pull.waiting() && pull.progress(7) == 0 && pull.receiving(7.54f) && !pull.receiving(7.56f));
    Flight give{0, {}, g.held, 0, true};
    assert(!give.receiving(.1f) && give.progress(.52f) == 1);
    left = open;
    left.normal = back;
    left.pos.z = -.4f;
    step(.7f);
    assert(g.phase == Gesture::Held);
    left = closed;
    left.normal = back;
    left.pos.z = -.4f;
    step(.9f);
    assert(g.phase == Gesture::Armed);
    left.normal = front;
    assert(step(1.05f).index == -1 && g.target == 2 && g.held);
    left.fist = false;
    left.open = true;
    auto on = step(1.1f);
    assert(on.index == 2 && on.value == 0xff5533 && !g.held);
    hands.pose[1] = open;
    hands.pose[1].normal = back;
    hands.pose[1].pos = {.22f, 0, -.45f};
    left = {};
    step(2);
    assert(g.palette.visible && g.palette.glow[0] == 0);
    step(2.15f);
    assert(g.palette.glow[1] != g.palette.glow[2]);
    step(2.5f);
    for (int i = 0; i < paletteSize; i++) {
        assert(g.palette.glow[i] > .99f);
        for (int j = 0; j < i; j++)
            assert((g.palette.position[i] - g.palette.position[j]).length() > .05f);
    }
    for (int hz : {72, 90, 120}) {
        Hand moving = hands.pose[1];
        Palette cloud = g.palette;
        PalmLight palm;
        for (int n = 0; n <= hz; ++n)
            palm.step(1.5f + float(n) / hz, moving, {});
        V a = cloud.position[6], b = palm.pos;
        moving.pos.x += .04f;
        cloud.step(2.5f + 1.f / hz, {}, moving, {}, true);
        palm.step(2.5f + 1.f / hz, moving, {});
        assert((cloud.position[6] - a).length() < .01f && (palm.pos - b).length() < .01f);
        for (int n = 2; n <= hz / 2; ++n) {
            cloud.step(2.5f + float(n) / hz, {}, moving, {}, true);
            palm.step(2.5f + float(n) / hz, moving, {});
        }
        float shift = cloud.position[6].x - a.x;
        assert(shift > .015f && shift < .03f && palm.pos.x > b.x + .03f);
        Palette sweep = g.palette;
        for (int n = 1; n <= hz; ++n)
            sweep.step(2.5f + float(n) / hz, {}, hands.pose[1], {}, true);
        Palette before = sweep;
        Hand jump = hands.pose[1];
        jump.pos.x += .30f;
        for (int n = 1; n <= hz / 6; ++n)
            sweep.step(3.5f + float(n) / hz, {}, jump, {}, true);
        float slow = 1, fast = 0;
        for (int i = 0; i < paletteSize; ++i) {
            float moved = (sweep.position[i] - before.position[i]).length();
            slow = std::min(slow, moved);
            fast = std::max(fast, moved);
        }
        assert(fast < .20f && fast - slow > .04f);
        for (int n = 1; n <= hz; ++n) {
            jump.pos = hands.pose[1].pos - V{.35f * smooth(float(n) / hz * 4), 0, 0};
            sweep.step(3.7f + float(n) / hz, {}, jump, {}, true);
            for (int i = 0; i < paletteSize; ++i)
                for (int j = 0; j < i; ++j)
                    assert((sweep.position[i] - sweep.position[j]).length() > .032f);
        }
        moving.curl = .65f;
        moving.openness = .94f;
        for (int n = 1; n <= hz / 8; ++n)
            palm.step(3.f + float(n) / hz, moving, {});
        assert(palm.visibility() > .9f);
        moving.openness = .35f;
        moving.open = false;
        moving.curl = .8f;
        moving.knuckles = vertical;
        for (int n = 1; n <= hz / 8; ++n)
            palm.step(3.125f + float(n) / hz, moving, {});
        assert(palm.visibility() == 0 && palm.pos.y > moving.pos.y + .015f);
        moving.curl = 0;
        moving.open = true;
        moving.openness = 1;
        moving.pos.x -= .08f;
        Hand picking = open;
        picking.tip = picking.pos = cloud.position[6];
        picking.pinch = true;
        assert(cloud.step(3.f + 1.f / hz, picking, moving, {}, true) == 6);
        moving.pos.x += .4f;
        palm.step(3.4f, moving, {});
        assert(fabsf(palm.pos.x - moving.pos.x) < .006f);
    }
    for (bool pick : {false, true}) {
        Palette cloud = g.palette;
        Hand hand = hands.pose[1], selecting{};
        if (pick) {
            selecting = open;
            selecting.pinch = true;
            selecting.tip = cloud.position[2];
        } else
            hand.open = false;
        assert(cloud.step(2.51f, selecting, hand, {}, true) == (pick ? 2 : -1));
        assert(!cloud.visible && !cloud.nearby);
        V start = cloud.position[0];
        hand.pos.x += .05f;
        cloud.step(2.665f, {}, hand, {}, true);
        V palm = hand.pos + hand.normal * .025f;
        assert((cloud.position[0] - mix(start, palm, .5f)).length() < .001f);
        assert(cloud.glow[0] > 0 && cloud.glow[0] < 1);
        assert(cloud.scale[0] > cloud.glow[0] && cloud.scale[0] < 1);
        if (pick)
            assert(cloud.glow[2] == 0);
        cloud.step(2.71f, {}, {}, {}, true);
        for (int i = 0; i < paletteSize; ++i)
            assert(cloud.glow[i] == 0 && (cloud.position[i] - palm).length() > .001f);
    }
    V base = g.palette.position[6];
    step(2.85f);
    assert(fabsf(g.palette.position[6].z - base.z) > .0001f);
    left = open;
    left.tip = g.palette.position[6];
    left.pos = left.tip;
    step(2.86f);
    assert(g.palette.hover == 6);
    left.pinch = true;
    step(2.9f);
    assert(g.held == colors[6]);
    left.fist = true;
    left.pinch = false;
    left.open = false;
    left.normal = back;
    step(3.f);
    assert(g.phase == Gesture::Armed);
    left.valid = false;
    step(3.05f);
    assert(g.phase != Gesture::Armed);
    step(6.1f);
    assert(!g.held);
    hands.pose[1] = {};
    left = open;
    left.pos.z = -.5f;
    step(7);
    step(7.2f);
    left = closed;
    left.pos.z = -.5f;
    step(7.3f);
    left.valid = false;
    step(7.4f);
    assert(g.phase == Gesture::Idle);
    left = open;
    left.pos.z = -.5f;
    lights[0].rgb = -1;
    left.knuckles = (lights[1].pos - left.pos).unit();
    step(8);
    assert(g.target == 1);
    g.reset();
    left = {};
    hands.pose[1] = open;
    hands.pose[1].pos.z = -.55f;
    lights[0].rgb = 0xff8811;
    step(9);
    step(9.2f);
    assert(g.target == -1);
    hands.pose[1] = closed;
    hands.pose[1].pos.z = -.55f;
    step(9.3f);
    hands.pose[1].pos.z = -.35f;
    assert(step(9.5f).index == -1 && !g.held);

    V right{1, 0, 0}, up{0, 1, 0};
    // A fast throw can reach a single light even when the hand points 50 degrees off target.
    lights = {{{0, 0, -2}, 0, true}};
    g.reset();
    left = {};
    hands.pose[1] = open;
    hands.pose[1].pos = {.22f, 0, -.45f};
    hands.pose[1].normal = back;
    step(10);
    step(10.5f);
    left = open;
    left.tip = left.pos = g.palette.position[4];
    left.normal = back;
    step(10.52f);
    int color = g.palette.hover;
    assert(color == 4);
    left.fist = true;
    left.open = false;
    step(10.54f);
    assert(g.held == colors[color] && g.phase == Gesture::Armed);
    left.normal = V{.76f, 0, -.64f}.unit();
    left.pos = {0, 0, -.47f};
    assert(step(10.63f).index == -1 && g.target == 0);
    left.fist = false;
    left.open = true;
    auto fast = step(10.65f);
    assert(fast.index == 0 && fast.value == colors[color]);
    assert(step(10.7f).index == -1);
    hands.pose[1] = {};
    auto tryCast = [&](V normal, V push) {
        g.reset();
        left = closed;
        left.normal = back;
        left.pos = {0, 0, -.4f};
        g.held = 0x4411ff;
        g.arm(11, left);
        left.normal = normal;
        left.pos = left.pos + push;
        assert(step(11.13f).index == -1);
        assert(step(14.f).index == -1);
        left.fist = false;
        left.open = true;
        return step(14.03f);
    };
    assert(tryCast(back, {}).index == -1);
    assert(tryCast(right, {}).index == -1);
    assert(tryCast(V{.99f, 0, -.1f}.unit(), front * .12f).index == 0);
    lights.push_back({{-.5f, 0, -2}, 0, true});
    assert(tryCast({.76f, 0, -.64f}, {}).index == -1);
    assert(tryCast(front, {}).index == 0);
    lights = {{{0, 0, -2}, -1, true}};
    assert(tryCast(front, {}).index == 0);
    left.valid = false;
    step(11.2f);
    lights[0].rgb = 0;
    left.valid = true;
    assert(step(11.3f).index == -1);
    lights = {{{0, 0, -2}, 0xff4433, true}};
    g.reset();
    left = open;
    left.pos.z = -.48f;
    left.normal = {.82f, 0, -.57f};
    left.knuckles = front;
    step(16);
    assert(g.target == 0);
    lights[0].hidden = true;
    step(16.1f);
    assert(g.target == -1);
    assert(tryCast(front, {}).index == -1);
    lights.push_back({{0, 0, -2}, 0, true});
    Pocket pocket;
    Hand palm = open;
    palm.pos = {.16f, 0, -.5f};
    palm.normal = back;
    left = open;
    pocket.step(left, palm, {}, lights, false);
    assert(pocket.slots.size() == 2);
    left.tip = pocket.slots[0].pos;
    left.pinch = true;
    pocket.step(left, palm, {}, lights, true);
    assert(pocket.hover == 0 && pocket.slots[0].lamp == -1);
    left.pinch = false;
    left.tip = pocket.slots[1].pos;
    pocket.step(left, palm, {}, lights, false);
    left.pinch = true;
    assert(pocket.step(left, palm, {}, lights, false) == 0);
    assert(pocket.step(left, palm, {}, lights, false) == -1);
    pocket.step(left, {}, {}, lights, false);
    assert(pocket.slots.empty());
    // Closing the hand reverses the fade before it finishes.
    PalmLight orb;
    left = closed;
    left.pos.z = -.42f;
    orb.step(0, left, {});
    left.open = true;
    left.fist = false;
    left.normal = back;
    orb.step(.015f, left, {});
    float early = orb.openness;
    assert(early > 0 && early < .4f);
    orb.step(.13f, left, {});
    assert(orb.openness > early && orb.openness < 1);
    float rising = orb.openness;
    left.fist = true;
    orb.step(.15f, left, {});
    assert(orb.openness < rising && orb.openness > 0);
    assert(sphereMesh().size() == 384);
    for (auto p : sphereMesh())
        assert(fabsf(p.length() - 1) < 1e-5f);

    // The label and its hit area follow head position, independent of head tilt.
    V lamp{.42f, .6f, -1.7f};
    Nameplate tag(lamp, {});
    assert(fabsf(tag.axes.right.y) < .00001f);
    assert(tag.axes.normal.dot((V{} - tag.center).unit()) > .9999f);
    assert(tag.axes.up.y > 0);
    assert(Nameplate(lamp, {1, 0, 0}).axes.right.dot(tag.axes.right) < .95f);
    assert(facing({0, 2, 0}, {}).right.length() > .99f);
    Hand aim;
    aim.origin = {-.11f, -.2f, -.36f};
    aim.ray = (tag.center + tag.axes.right * (tag.scale * .106f) - aim.origin).unit();
    assert(tag.miss(aim) < .001f);
    assert(Editor{}.pick(aim, {}, {{lamp, 0, true}}) == 0);
    {
        Gesture glow;
        glow.phase = Gesture::Held;
        glow.held = colors[4];
        Hands pair{{open, open}, HandSide::Left};
        pair.pose[0].pos = {-.25f, -.2f, -.46f};
        pair.pose[0].normal = vertical;
        pair.pose[1].pos = {.18f, -.15f, -.46f};
        auto& pinch = pair.pose[1];
        std::vector<Light> room = {
            {{0, 0, -1}, 0, true, false, true}, {{0, 1, -1}, 0xff0011, true, false, true},
            {{}, 0, true, true, true},          {{}, 0, false, false, true},
            {{}, -1, true, false, true},        {{}, -2, true, false, true},
            {{}, 0, true, false, false}};
        assert(std::count_if(room.begin(), room.end(), Stretch::eligible) == 3);
        float now = 0;
        auto frame = [&](float distance, bool closed) {
            pinch.tip = glow.orb.pos + V{distance, 0, 0};
            pinch.pinch = closed;
            now += 1.f / 90;
            return glow.step(now, pair, {}, front, room);
        };
        for (int i = 0; i < 30; i++)
            frame(.25f, false);
        frame(.25f, true);
        frame(.01f, true);
        assert(!glow.stretch.active);
        frame(.03f, false);
        frame(.03f, true);
        assert(glow.stretch.active);
        for (int i = 0; i < 35; i++)
            assert(frame(.32f, true).index == -1);
        assert(glow.stretch.radius() > .11f && glow.stretch.radius() < .15f);
        assert((glow.stretch.center - glow.orb.pos - V{.16f, 0, 0}).length() < .005f);
        frame(.32f, false);
        assert(!glow.stretch.active && glow.held == colors[4]);
        for (int i = 0; i < 20; i++)
            frame(.02f, false);
        frame(.02f, true);
        pinch.valid = false;
        assert(frame(.65f, true).index == -1 && !glow.stretch.active);
        pinch.valid = true;
        frame(.02f, true);
        assert(!glow.stretch.active && glow.held);
        frame(.02f, false);
        frame(.02f, true);
        assert(frame(.65f, true).index == -1);
        for (int i = 0; i < 34; i++)
            assert(frame(.36f, true).index == -1);
        int bursts = 0;
        for (int i = 0; i < 70; i++) {
            Action result = frame(.54f, true);
            if (result.index == Action::Burst) {
                bursts++;
                assert(result.value == colors[4] && fabsf(result.origin.x - .02f) < .015f);
            } else
                assert(result.index == -1);
        }
        assert(bursts == 1 && !glow.held && !glow.stretch.active);
    }
    {
        Hands pair{{open, open}, HandSide::Left};
        pair.pose[0].pos = {-.1f, 0, -.45f};
        pair.pose[1].pos = {.10f, 0, -.45f};
        pair.pose[0].normal = pair.pose[1].normal = back;
        Gesture hole;
        std::vector<Light> room = {{{0, 0, -1}, 0xffaa44, true, false, false},
                                   {{}, 0, true, false, true},
                                   {{}, 0xffffff, true, true, true},
                                   {{}, 0xffffff, false},
                                   {{}, -2, true}};
        assert(std::count_if(room.begin(), room.end(), Stretch::lit) == 1);
        auto frame = [&](float t) { return hole.step(t, pair, {}, front, room); };
        frame(0);
        frame(.65f);
        static_assert(paletteSize == 9);
        for (int color : colors)
            assert(color != blackHole);
        pair.pose[1].tip = pair.pose[1].pos;
        pair.pose[1].pinch = true;
        frame(.66f);
        pair.pose[1].tip = pair.pose[0].pos;
        frame(.70f);
        assert(!hole.stretch.active);
        pair.pose[1].pinch = false;
        frame(1.10f);
        pair.pose[1].pinch = true;
        frame(1.11f);
        assert(hole.stretch.active && hole.stretch.absorbing && hole.stretch.radius() == 0);
        pair.pose[1].tip.x += .06f;
        assert(frame(1.13f).index == -1 && hole.stretch.radius() == 0);
        pair.pose[1].tip.x += .19f;
        assert(frame(1.15f).index == -1 && hole.stretch.radius() > 0);
        pair.pose[1].pinch = false;
        assert(frame(1.16f).index == -1 && !hole.held && !hole.stretch.active);
        pair.pose[1].tip = pair.pose[0].pos;
        pair.pose[1].pinch = true;
        frame(1.17f);
        pair.pose[1].tip.x += .56f;
        int pops = 0;
        for (int i = 1; i <= 60; ++i) {
            Action act = frame(1.17f + .01f * i);
            if (act.index == -1)
                continue;
            assert(act.index == Action::Burst && act.value == blackHole);
            ++pops;
        }
        assert(pops == 1 && !hole.held);
    }
    for (int hz : {72, 90, 120}) {
        Gesture shake;
        shake.phase = Gesture::Held;
        shake.held = colors[1];
        Hands pair{{open, {}}, HandSide::Left};
        pair.pose[0].pos = {0, 0, -.45f};
        pair.pose[0].normal = vertical;
        for (int n = 0; n <= hz; n++) {
            pair.pose[0].pos.x = float(n) / hz * .4f;
            assert(shake.step(float(n) / hz, pair, {}, front, lights).index == -1);
        }
        Afterglow tail;
        int drops = 0;
        for (int n = 1; n <= hz / 6; n++) {
            pair.pose[0].pos.x += 2.2f / hz;
            V prior = shake.orb.pos, v = shake.orb.velocity;
            Action act = shake.step(1 + float(n) / hz, pair, {}, front, lights);
            if (act.index == -1)
                continue;
            assert(act.index == Action::Shed && act.value == colors[1]);
            assert((act.origin - prior).length() < .0001f);
            tail = {act.origin, v, act.value, 0, 0};
            ++drops;
        }
        assert(drops == 1 && !shake.held);
        V start = tail.position;
        for (int n = 1; n <= hz / 4; ++n)
            tail.step(float(n) / hz, pair.pose[0]);
        assert(tail.position.x > start.x + .05f && tail.position.x < pair.pose[0].pos.x);
        assert(tail.step(.6f, pair.pose[0]) == 0);
    }
    {
        Gesture aim;
        Hands pair{{open, open}, HandSide::Left};
        pair.pose[0].normal = front;
        pair.pose[0].knuckles = front;
        pair.pose[1].normal = back;
        pair.pose[1].pos = {.12f, 0, -.5f};
        pair.pose[0].pos = pair.pose[0].tip = {0, 0, -.75f};
        std::vector<Light> room = {{{0, 0, -2}, colors[0], true}};
        auto sample = [&](float t) { return aim.step(t, pair, {}, front, room); };
        sample(0);
        sample(.55f);
        assert(aim.target == 0);
        pair.pose[0].tip = aim.palette.position[4] + front * .09f;
        sample(.56f);
        assert(aim.palette.nearby && aim.palette.hover < 0 && aim.target < 0);
        pair.pose[0].tip = aim.palette.position[4] + front * .14f;
        sample(.57f);
        assert(aim.target < 0);
        pair.pose[0].tip = pair.pose[0].pos;
        sample(.58f);
        assert(aim.target == 0);
        pair.pose[0].tip = aim.palette.position[4];
        pair.pose[0].pinch = true;
        assert(sample(.59f).index == -1 && aim.held == colors[4] && aim.target < 0);
    }
    for (bool outbound : {false, true}) {
        AimArc arc;
        arc.step(1, 0, {0, 0, -2}, 0xff0000, outbound);
        assert(arc.growth(1) == 0);
        float seed = arc.seed;
        arc.step(1.02f, 1, {1, 0, -2}, 0x0000ff, outbound);
        assert(arc.end.x == 0 && arc.color == 0xff0000);
        arc.step(1.09f, 1, {1, 0, -2}, 0x0000ff, outbound);
        assert(arc.end.x > .4f && arc.end.x < .6f && (arc.color & 255) > 100);
        V midway = arc.end;
        arc.step(1.1f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        assert((arc.end - midway).length() < .001f);
        arc.step(1.18f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        arc.step(1.24f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        assert(arc.growth(1.24f) > .5f);
        for (int i = 25; i <= 50; ++i)
            arc.step(1 + i * .01f, 2, {-1, 0, -2}, 0x00ff00, outbound);
        arc.step(1.51f, 3, {1, 0, -2}, 0xff0000, outbound);
        assert(arc.growth(1.51f) == 1);
        assert(arc.seed == seed && fabsf(arc.end.x + 1) < .0001f && arc.color == 0x00ff00);
    }
    for (V normal : {front, vertical, V{}}) {
        ArcPath path(front * 2, {}, right * .5f, vertical * .2f, normal);
        float previous = 0;
        for (int i = 1; i <= 50; ++i) {
            float tip = path.reveal(i / 50.f);
            assert(tip > previous && tip <= 1);
            previous = tip;
        }
        assert(previous == 1);
    }
    ArcPath facingHand(front * 2, {}, right * .5f, vertical * .2f, front);
    ArcPath raisedHand(front * 2, {}, right * .5f, vertical * .2f, vertical);
    assert((facingHand.point(.25f) - raisedHand.point(.25f)).length() < .01f);
    assert((facingHand.point(.8f) - raisedHand.point(.8f)).length() > .1f);
    for (int hz : {72, 90, 120}) {
        for (float mirror : {1.f, -1.f}) {
            for (int direction : {-1, 0, 1}) {
                Hand stirring = open;
                stirring.normal = back;
                Palette cloud;
                float travel = 0, previousAngle = 0;
                for (int n = 0; n <= hz * 2; ++n) {
                    float t = float(n) / hz;
                    float angle = tau * t;
                    stirring.pos = {.08f * cosf(angle), .08f * direction * sinf(angle), -.5f};
                    cloud.step(t, {}, stirring, {}, true, mirror);
                    V axis = cloud.position[8] - cloud.position[3];
                    float current = atan2f(axis.y, axis.x);
                    if (n > hz)
                        travel += remainderf(current - previousAngle, tau);
                    previousAngle = current;
                }
                if (direction)
                    assert(travel * direction > .35f * tau);
                if (!direction)
                    assert(fabsf(cloud.swirl) < .001f);
                else
                    assert(cloud.swirl * direction > .35f);
                float atStop = cloud.swirl;
                float backwards = 0;
                for (int n = 1; n <= hz * 2; ++n) {
                    float before = cloud.swirl;
                    cloud.step(2 + float(n) / hz, {}, stirring, {}, true, mirror);
                    assert((cloud.swirl - before) * direction >= 0);
                    V axis = cloud.position[8] - cloud.position[3];
                    float current = atan2f(axis.y, axis.x);
                    backwards += std::max(0.f, -direction * remainderf(current - previousAngle, tau));
                    previousAngle = current;
                }
                assert(backwards < .12f);
                assert(fabsf(cloud.spin) < .01f);
                if (direction)
                    assert((cloud.swirl - atStop) * direction > .1f);
            }
        }
    }
    for (float distance : {.35f, 1.5f, 4.f}) {
        V lamp = front * distance;
        for (int i = 0; i <= 16; ++i) {
            float angle = tau * i / 64;
            V normal = front * cosf(angle) + vertical * sinf(angle);
            ArcPath path(lamp, {}, right * .05f, vertical * .1f, normal);
            assert((path.point(0) - lamp).length() < .0001f && path.point(1).length() < .0001f);
            V entry = path.point(path.split, right * .026f);
            assert(fabsf(entry.length() - std::min(.14f, distance * .16f)) < .0001f);
            assert(entry.unit().dot(normal) > .9999f);
            V before = entry - path.point(path.split - .001f);
            V after = path.point(path.split + .001f) - entry;
            assert((before - after).length() < after.length() * .02f);
            assert(path.spread(path.split) == 0);
        }
        ArcPath other(lamp, {}, right * .05f, vertical * .1f, {});
        assert((other.point(.5f) - (lamp * .5f + (right * .05f + vertical * .1f) * .375f)).length() < .0001f);
    }
    for (int hz : {72, 90, 120}) {
        PalmBend bend;
        bend.step(0, {}, front);
        V end{.1f, 0, 0};
        for (int frame = 1; frame <= hz; ++frame) {
            float t = float(frame) / hz;
            bend.step(t, end, vertical);
            ArcPath path(front * 2, end, {}, {}, vertical, &bend);
            assert((path.point(1) - end).length() < .0001f);
            V entry = (path.point(.999f) - end).unit();
            assert(entry.dot(bend.normal.unit()) > .999f);
            assert((path.point(path.split) - end).unit().dot(entry) > .999f);
            if (frame == 1) {
                assert(entry.dot(front) > .99f);
                assert(bend.position.x < .005f && bend.normal.y < .04f);
                assert(path.point(.5f).y < .015f);
            }
            if (frame == hz / 6)
                assert(entry.y > .65f && entry.y < .90f);
            if (frame == hz / 2)
                assert(entry.y > .999f);
        }
        assert((bend.position - end).length() < .001f && bend.normal.y > .999f);
        bend.step(2, {}, front);
        assert(bend.position.length() == 0 && bend.normal.dot(front) == 1);
    }
    DoublePinch mode;
    auto sample = [&](float t, bool pinch, bool valid = true, bool busy = false) {
        Hand h = open;
        h.pinch = pinch;
        h.valid = valid;
        return mode.step(t, h, busy);
    };
    assert(!sample(0, false));
    assert(!sample(.1f, true) && !sample(.2f, false));
    assert(!sample(.36f, true) && sample(.45f, false));
    assert(!sample(.48f, false) && !sample(.57f, true) && !sample(.67f, false));
    assert(!sample(1.3f, true) && !sample(1.4f, false));
    assert(!sample(1.5f, true) && !sample(2.1f, true) && !sample(2.2f, false));
    assert(!sample(2.3f, true) && !sample(2.4f, false));
    assert(!sample(2.45f, false, false) && !sample(2.56f, true) && !sample(2.65f, false));
    assert(!sample(2.8f, true, true, true) && !sample(2.9f, false));
    assert(!sample(3.f, true) && !sample(3.1f, false));
    assert(!sample(3.2f, true) && sample(3.3f, false));
    Editor editor;
    std::vector<Light> items(7);
    editor.open({}, front, right, up, items.size());
    auto move = [&](float t) { return editor.step(t, left, {}, items, false); };
    left = open;
    left.pos = left.origin = {0, 0, -.4f};
    V initial = editor.slots[1];
    assert(initial.length() < 1);
    left.ray = (initial - left.pos).unit();
    move(1);
    assert(editor.hover == 1);
    left.pinch = true;
    left.ray = front;
    move(1.05f);
    assert(editor.grab == 1 && (editor.preview - initial).length() < .001f);
    move(1.1f);
    move(1.2f);
    left.pinch = false;
    assert(move(1.3f) == -1);
    items[1] = {V{0, 0, -3.3f}, 0, true};
    move(2);
    left.pinch = true;
    move(2.04f);
    move(2.16f);
    assert(editor.grab == 1 && (editor.preview - items[1].pos).length() < .001f);
    left.ray = V{.4f, .55f, -1}.unit();
    move(2.25f);
    assert(editor.preview.y > .1f);
    left.valid = false;
    assert(move(2.3f) == -1 && editor.grab == -1);
    left.valid = true;
    move(2.4f);
    assert(editor.grab == -1);
    left.pinch = false;
    left.ray = front;
    move(3);
    left.pinch = true;
    move(3.05f);
    left.pos.z = -.6f;
    for (int i = 0; i < 20; i++)
        move(3.15f + i * .015f);
    left.pinch = false;
    assert(move(3.5f) == 1 && editor.preview.z < -4);
    assert(move(3.6f) == -1);
    HandMask mask;
    float radii[26] = {};
    mask.add(joints, radii, front);
    assert(mask.vertices.empty());
    radii[7] = radii[8] = .01f;
    mask.add(joints, radii, front);
    assert(!mask.vertices.empty());
    puts("Gesture, placement and hand mask replay passed");
}
