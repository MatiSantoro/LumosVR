package com.matiassantoro.lumosar;

import java.io.IOException;
import java.util.List;
import java.util.Set;
import java.util.concurrent.CountDownLatch;
import java.util.function.BooleanSupplier;
import static com.matiassantoro.lumosar.LightProvider.*;

public class LightsTest {
    private static void await(BooleanSupplier condition) throws Exception {
        long start = System.nanoTime();
        while (!condition.getAsBoolean()) {
            if (System.nanoTime() - start > 4_000_000_000L) throw new AssertionError("Timed out");
            Thread.sleep(10);
        }
    }

    private static void demo() throws Exception {
        DemoLights provider = new DemoLights();
        try (Home home = new Home(provider)) {
            home.active = true;
            await(() -> home.lamps != null && home.state(0) > 0 && home.state(1) == OFF && home.state(2) == WHITE);
            int previous = home.state(0);
            for (int level = 20; level <= 75; level++) home.dim(0, level);
            home.dim(1, 45);
            await(() -> provider.level("demo.floor") == 75);
            assert home.state(0) == previous && provider.level("demo.desk") == 100;
            home.change(new int[]{0, 2}, OFF);
            await(() -> home.state(0) == OFF && home.state(2) == OFF);
            home.change(new int[]{0, 1, 2}, 0x2266ff);
            await(() -> home.state(0) == 0x2266ff && home.state(1) == 0x2266ff && home.state(2) == WHITE);
            assert home.notice() == 0;
            home.active = false;
            home.change(new int[]{0}, OFF);
            assert home.state(0) == 0x2266ff;
        }
    }

    private static class TestLights implements LightProvider {
        final CountDownLatch reply = new CountDownLatch(1);
        final CountDownLatch verify = new CountDownLatch(1);
        volatile boolean sent;
        volatile int color = WHITE;
        boolean loseReply;
        boolean unreachable;
        public boolean unreachable(String id) { return unreachable; }

        public List<Light> discover() { return List.of(new Light("a", "Test", true)); }

        public int read(String id) throws InterruptedException {
            if (!sent) return color;
            verify.await();
            return OFF;
        }

        public Set<String> apply(List<String> ids, int rgb) throws Exception {
            assert ids.equals(List.of("a")) && rgb == OFF;
            sent = true;
            reply.await();
            if (unreachable) return Set.of();
            if (loseReply) throw new IOException("No reply");
            return Set.copyOf(ids);
        }
    }

    private static void release(boolean loseReply) throws Exception {
        TestLights lights = new TestLights();
        lights.loseReply = loseReply;
        try (Home home = new Home(lights)) {
            home.active = true;
            await(() -> home.lamps != null && home.state(0) == WHITE);
            lights.color = 0x44ccff;
            assert home.pull(0);
            assert !home.pull(0);
            assert home.pullResult(0) == Home.PENDING;
            await(() -> lights.sent);
            lights.reply.countDown();
            assert home.state(0) == Home.PENDING;
            lights.verify.countDown();
            await(() -> home.state(0) == OFF);
            assert home.pullResult(0) == 0x44ccff;
            assert !home.pull(0);
            assert home.notice() == 0; // A lost reply is not a failure when a fresh read confirms the requested state.
        }
    }

    public static void main(String[] args) throws Exception {
        colorMath();
        // The headset camera delivers full-range YUV: shadows and highlights keep their detail.
        assert ColorSample.rgb(255, 128, 128) == 0xffffff;
        assert ColorSample.rgb(235, 128, 128) == 0xebebeb;
        assert ColorSample.rgb(10, 128, 128) == 0x0a0a0a;
        assert ColorSample.rgb(0, 128, 128) > 0;
        java.nio.ByteBuffer y = java.nio.ByteBuffer.allocate(320 * 240);
        java.nio.ByteBuffer uv = java.nio.ByteBuffer.allocate(320 * 120);
        java.util.Arrays.fill(y.array(), (byte)76);
        for (int i = 0; i < uv.capacity(); i += 2) uv.put(i,(byte)85).put(i+1,(byte)255);
        int[] sample = ColorSample.loupe(new ColorSample.Plane(y, 320, 1),
            new ColorSample.Plane(uv, 320, 2), new ColorSample.Plane(uv.duplicate().position(1), 320, 2), 320, 240);
        assert sample.length == 65 * 65 && sample[2112] >> 16 >= 250 && (sample[2112] & 0xffff) < 2;
        String gardenPlan = "{\"scene\":\"forest\",\"mood\":\"warm\",\"zone\":\"garden\"}";
        String sunsetPlan = "{\"scene\":\"sunset\",\"mood\":\"natural\",\"zone\":\"garden\"}";
        String nightPlan = "{\"scene\":\"rain\",\"mood\":\"warm\",\"zone\":\"all\"}";
        assert !SceneComposer.valid("{}") && !SceneComposer.valid(null);
        assert !SceneComposer.valid(nightPlan + "extra");
        assert !SceneComposer.valid(nightPlan.replace("rain","send"));
        String[] names = {"Farol 1", "Cuarto 1", "Farol 2", "Cuarto 2", "Farol 3"};
        int[] forest = SceneComposer.compose("quiero un bosque encantado en el jardín", gardenPlan, names, null);
        assert forest[0] > 0 && forest[1] == 0 && forest[2] > 0 && forest[3] == 0 && forest[4] != forest[0];
        int[] warmer = SceneComposer.compose("más cálido", gardenPlan, names, forest);
        assert warmer[1] == 0 && warmer[3] == 0 && warmer[0] != forest[0];
        int[] sunset = SceneComposer.compose("atardecer en mi habitación", sunsetPlan, names, null);
        assert sunset[0] == 0 && sunset[1] != sunset[3] && sunset[2] == 0 && sunset[4] == 0;
        assert SceneComposer.compose("no quiero cine", nightPlan, names, null) == null;
        assert SceneComposer.compose("bosque en el jardín", gardenPlan, new String[]{"Cuarto 1"}, null) == null;
        assert SceneComposer.compose("ruido desconocido", nightPlan.replace("rain","cancel"), names, null) == null;
        int[] inferred = SceneComposer.compose("que parezca que estoy entre árboles", gardenPlan, names, null);
        assert inferred[0] > 0 && inferred[1] == 0;
        int[] corrected = SceneComposer.compose("Una tardecer en mi habitación", gardenPlan, names, null);
        assert corrected[0] == 0 && corrected[1] > 0 && corrected[1] != corrected[3];
        int[] refined = SceneComposer.compose("menos verde y más cálido", gardenPlan, names, forest);
        assert refined[0] > 0 && refined[1] == 0 && ((refined[0]>>8)&255) < ((forest[0]>>8)&255);
        int[] bar = SceneComposer.compose("un bar de tokio después de la lluvia sin tanto violeta", nightPlan, names, null);
        for (int color : bar) {
            int r = color>>16, g = (color>>8)&255, b = color&255;
            assert r <= g || b <= g;
        }
        String doom = "Here you go:\n```json\n{\"colors\": [\"#004B23\",\"#008F4C\",\"#DCE6F2\"], \"level\": 55}\n```";
        int[] cloud = SceneComposer.composeCloud("como Doctor Doom en mi habitación", doom, names, null);
        assert cloud[0] == 0 && cloud[2] == 0 && cloud[4] == 0 && cloud[1] > 0 && cloud[3] > 0;
        // Colors arrive by importance: two lamps take the first two, never the two ends.
        String iron = "{\"colors\":[\"#FF0000\",\"#FFB300\",\"#0000FF\"],\"level\":100}";
        int[] pair = SceneComposer.composeCloud("Iron Man en mi cuarto", iron, names, null);
        assert pair[1] == 0xff0000 && pair[3] == 0xffb300;
        assert SceneComposer.composeCloud("Iron Man", iron, new String[]{"Cuarto"}, null)[0] == 0xff0000;
        int[] five = SceneComposer.composeCloud("Iron Man", iron, names, null);
        assert five[0] == 0xff0000 && five[2] == 0xffb300 && five[4] == 0x0000ff;
        int[] everywhere = SceneComposer.composeCloud("sin tanto violeta, como Hulk", doom, names, null);
        for (int color : everywhere) assert color > 0;
        assert SceneComposer.composeCloud("cancelar", doom, names, null) == null;
        assert SceneComposer.composeCloud("como Hulk", "no sé", names, null) == null;
        assert SceneComposer.composeCloud("como Hulk", doom.replace("55", "900"), names, null) != null;
        assert !SceneComposer.validCloud(null) && SceneComposer.validCloud(doom);
        // Adjusting a scene keeps to the lamps it was applied to, unless a room is named.
        int[] bedroomScene = SceneComposer.composeCloud("Iron Man en mi cuarto", iron, names, null);
        int[] adjusted = SceneComposer.composeCloud("más cálido", iron, names, bedroomScene);
        assert adjusted[0] == 0 && adjusted[1] > 0 && adjusted[2] == 0 && adjusted[3] > 0 && adjusted[4] == 0;
        assert SceneComposer.composeCloud("más cálido en el jardín", iron, names, bedroomScene)[0] > 0;
        assert SceneComposer.composeCloud("todo más cálido", iron, names, bedroomScene)[0] > 0;
        assert SceneComposer.composeCloud("como Hulk", iron, names, bedroomScene)[0] > 0;
        assert WizRules.name("a1b2c3d4eeff", "ESP01_SHRGB1C_31", " Cuarto ").equals("Cuarto");
        assert WizRules.name("a1b2c3d4eeff", "ESP01_SHRGB1C_31", "").equals("WiZ EEFF · ESP01_SHRGB1C_31");
        assert WizRules.name("ab", "", null).equals("WiZ AB");
        assert WizRules.colorable("ESP01_SHRGB1C_31") && !WizRules.colorable("ESP56_SHTW1C_01");
        eventsGetTheirOwnThread();
        demo();
        release(false);
        release(true);
        TestLights stale = new TestLights();
        try (Home home = new Home(stale)) {
            home.active = true;
            await(() -> home.lamps != null && home.state(0) == WHITE);
            stale.color = OFF;
            assert home.pull(0);
            await(() -> home.pullResult(0) == UNKNOWN);
            assert !stale.sent && home.state(0) == OFF;
        }
        TestLights offline = new TestLights();
        offline.unreachable = true;
        try (Home home = new Home(offline)) {
            home.active = true;
            await(() -> home.lamps != null && home.state(0) == WHITE);
            home.change(new int[]{0}, OFF);
            offline.reply.countDown();
            offline.verify.countDown();
            await(() -> home.state(0) == UNKNOWN);
            // A lamp that cannot be reached shows as offline, with no message over the room.
            assert home.notice() == 0 && home.noticeMessage().isEmpty();
        }
        System.out.println("Light provider and release timing passed");
    }

    // A provider's event stream blocks for good, so it must not hold a command thread.
    private static void eventsGetTheirOwnThread() throws Exception {
        var thread = new java.util.concurrent.atomic.AtomicReference<String>();
        var stopped = new java.util.concurrent.CountDownLatch(1);
        TestLights listening = new TestLights() {
            @Override public void observe(java.util.function.Consumer<String> changed) throws Exception {
                thread.set(Thread.currentThread().getName());
                try { Thread.sleep(60_000); } finally { stopped.countDown(); }
            }
        };
        try (Home home = new Home(listening)) {
            home.active = true;
            await(() -> thread.get() != null);
            assert thread.get().equals("lights-observer");
        }
        assert stopped.await(2, java.util.concurrent.TimeUnit.SECONDS);
    }

    private static void colorMath() {
        HueColor.XY red = HueColor.rgbToXy(0xff0000, HueColor.DEFAULT_GAMUT);
        assert red.x() > .64 && red.x() < .68 && red.y() > .30 && red.y() < .34;
        int purple = HueColor.mixOklab(0x0000ff, 0xff0000, .5);
        assert ((purple >> 16) & 255) > 120 && (purple & 255) > 120;
        assert HueColor.mixSrgb(0x123456, 0xabcdef, 0) == 0x123456;
        assert HueColor.mixLinearRgb(0x123456, 0xabcdef, 1) == 0xabcdef;
    }
}
