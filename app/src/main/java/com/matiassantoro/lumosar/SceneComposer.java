package com.matiassantoro.lumosar;

import java.text.Normalizer;
import java.util.*;
import java.util.regex.Pattern;

/** Local example-based regression from Spanish descriptions to a three-stop spatial gradient.
 * Each example pairs a bag of terms with left, middle and right colors and a light level.
 * Squared cosine weights let a request combine motifs. Unmatched requests produce no plan.
 */
final class SceneComposer {
    private record Example(String scene, String terms, int left, int center, int right, int level) {}
    private static final Example[] EXAMPLES = {
        new Example("forest", "bosque selva plantas naturaleza hoja tropical", 0x05ff85,0x038847,0xffc446,65),
        new Example("magic", "magia encantado encantada magico magica hada fantasia",0x326cff,0xb23aff,0x14ffab,58),
        new Example("mystery", "misterioso misteriosa misterio bruma niebla",0x1634ff,0x7920ff,0x08acbf,31),
        new Example("sunset", "atardecer ocaso crepusculo puesta naranja",0xff4309,0xff8061,0x8e37ff,76),
        new Example("sunrise", "amanecer alba manana temprano despertar",0xff9d49,0xffd6ac,0xff83ba,72),
        new Example("jazz", "bar cafe jazz nocturno taberna",0xff7635,0xffab54,0x991739,52),
        new Example("rain", "lluvia tormenta tormentoso lluvioso",0x295eff,0x379fc6,0x606dbb,48),
        new Example("ocean", "mar playa oceano agua submarino piscina",0x1548ff,0x0bebff,0x19ffad,69),
        new Example("galaxy", "noche luna estrellas cielo galaxia espacio",0x0f23ff,0x7441ff,0x1c96ff,33),
        new Example("aurora", "aurora boreal polar norte",0x00ff9b,0x14d7ff,0x991fff,65),
        new Example("fire", "fuego fogata chimenea velas calido calida",0xff3506,0xffad22,0xff6008,60),
        new Example("neon", "tokio tokyo neon cyberpunk futurista ciudad",0xff008a,0x6a12ff,0x00ceff,82),
        new Example("cinema", "cine pelicula peliculas series teatro",0x260eff,0x6027ff,0xff3223,27),
        new Example("horror", "terror miedo halloween suspenso oscuro",0xe20808,0x6304ff,0xff3700,24),
        new Example("romance", "cena romantica romantico amor cita",0xff145d,0xff633b,0xff9742,48),
        new Example("party", "fiesta bailar musica boliche disco",0xff00bc,0x00ddff,0xb2ff00,94),
        new Example("sleep", "relax relajante tranquilo tranquila descanso dormir spa",0xff9168,0xffb987,0xab62ff,35),
        new Example("reading", "leer lectura libro biblioteca estudio",0xffcea2,0xffdfa9,0xffdfb3,85),
        new Example("work", "trabajo trabajar concentracion oficina dia blanco blanca",0xdcefff,0xffffff,0xfff2da,97),
        new Example("winter", "hielo invierno frio fria nieve",0x6c9fff,0xc6edff,0x2ddfff,80),
        new Example("pink", "rosa rosado rosas",0xff429a,0xff79bc,0xff4278,76),
        new Example("red", "rojo roja rojas",0xff0b04,0xff1500,0xff0821,80),
        new Example("blue", "azul azules",0x112aff,0x1364ff,0x0922ff,80),
        new Example("green", "verde verdes",0x08ff51,0x2fff17,0x05ff80,80),
        new Example("violet", "violeta morado purpura lila",0x7316ff,0xab33ff,0x9410ff,75),
        new Example("yellow", "amarillo dorado sol",0xffb300,0xffd632,0xffac13,85)
    };
    // Only accept the exact bounded format emitted by the native grammar.
    private static final Pattern PLAN = Pattern.compile(
        "\\{\"scene\":\"(forest|ocean|fire|magic|sunset|sunrise|galaxy|aurora|neon|horror|cinema|romance|party|sleep|reading|work|winter|rain|jazz|colors|edit|cancel)\","
        + "\"mood\":\"(warm|cool|dark|bright|soft|vivid|natural)\",\"zone\":\"(bedroom|garden|all)\"\\}");
    static boolean valid(String plan) {
        return plan != null && PLAN.matcher(plan).matches();
    }

    private static final Pattern MARKS = Pattern.compile("\\p{M}+");
    private static String clean(String text) {
        return MARKS.matcher(Normalizer.normalize(text.toLowerCase(Locale.ROOT), Normalizer.Form.NFD))
            .replaceAll("").replaceAll("[^a-z0-9 ]", " ").trim().replaceAll(" +", " ");
    }
    private static int scale(int color, int percent) {
        int peak = Math.max(color>>16, Math.max((color>>8)&255, color&255));
        double factor = 2.55 * Math.max(5,Math.min(100,percent)) / Math.max(1,peak);
        int out = 0;
        for (int shift = 0; shift <= 16; shift += 8)
            out |= (int)Math.round(((color>>shift)&255)*factor)<<shift;
        return out;
    }

    private static final Pattern REDUCE = Pattern.compile(
        "\\b(?:menos|sin)(?: tanto| tanta)? (verde|rojo|azul|violeta|morado|purpura)\\b");

    private static int reduceColor(int color, String term) {
        int r = color >> 16, g = (color >> 8) & 255, b = color & 255;
        switch (term) {
            case "rojo" -> r /= 4;
            case "verde" -> g /= 4;
            case "azul" -> b /= 4;
            default -> {
                if (r > g && b > g) {
                    if (r > b) b = g;
                    else r = g;
                }
            }
        }
        return r << 16 | g << 8 | b;
    }

    private static final Pattern HEX = Pattern.compile("\"#([0-9a-fA-F]{6})\"");
    private static final Pattern LEVEL = Pattern.compile("\"level\"\\s*:\\s*(\\d{1,3})");

    static boolean validCloud(String reply) {
        return reply != null && HEX.matcher(reply).results().count() >= 3 && LEVEL.matcher(reply).find();
    }

    private static boolean has(Set<String> words, String... terms) {
        return Arrays.stream(terms).anyMatch(words::contains);
    }

    private static boolean named(String name, boolean bedroom, boolean garden) {
        if (name.isEmpty()) return false;
        if (!bedroom && !garden) return true;
        return (bedroom && name.matches(".*(cuarto|habitacion|dormitorio).*")) ||
               (garden && name.matches(".*(farol|jardin|patio).*"));
    }

    // Colors come from the cloud model; the room still comes from the spoken words.
    static int[] composeCloud(String speech, String reply, String[] names, int[] previous) {
        if (!validCloud(reply)) return null;
        Set<String> words = new HashSet<>(Arrays.asList(clean(speech).split(" ")));
        if (has(words, "cancelar", "cancela", "apagar", "apaga")) return null;
        int[] stops = HEX.matcher(reply).results().limit(3)
            .mapToInt(m -> Integer.parseInt(m.group(1), 16)).toArray();
        var found = LEVEL.matcher(reply);
        found.find();
        int level = Integer.parseInt(found.group(1));
        boolean bedroom = has(words, "cuarto", "habitacion", "dormitorio");
        boolean garden = has(words, "jardin", "faroles", "patio");
        // A short "warmer" or "less green" adjusts the lamps of the last scene, not the whole home.
        boolean adjusting = previous != null && !bedroom && !garden && !has(words, "todo", "todas")
            && has(words, "mas", "menos") && words.size() <= 6;
        List<Integer> targets = new ArrayList<>();
        for (int i = 0; i < names.length; i++) {
            if (adjusting && (i >= previous.length || previous[i] <= 0)) continue;
            if (named(clean(names[i]), bedroom, garden)) targets.add(i);
        }
        if (targets.isEmpty()) return null;
        int[] plan = new int[names.length];
        for (int n = 0; n < targets.size(); n++)
            // With three lamps or fewer a blend would drop or dilute the main colors.
            plan[targets.get(n)] = scale(targets.size() <= 3 ? stops[n] : gradient(stops, n, targets.size()), level);
        return plan;
    }

    private static int gradient(int[] stops, int n, int count) {
        double x = count == 1 ? .5 : (double)n / (count-1);
        return x < .5 ? HueColor.mixOklab(stops[0], stops[1], 2*x)
                      : HueColor.mixOklab(stops[1], stops[2], 2*x-1);
    }

    // Input order follows the bulbs from left to right. Zero in a plan always means skip.
    static int[] compose(String speech, String proposal, String[] names, int[] previous) {
        if (!valid(proposal)) return null;
        var parsed = PLAN.matcher(proposal);
        if (!parsed.matches()) return null;
        String intent = parsed.group(1), mood = parsed.group(2), zone = parsed.group(3);
        if (intent.equals("cancel")) return null;
        String text = clean(speech).replace("una tardecer", "un atardecer");
        if (text.isEmpty()) return null;
        var reduction = REDUCE.matcher(text);
        List<String> reduce = new ArrayList<>();
        while (reduction.find()) reduce.add(reduction.group(1));
        text = reduction.replaceAll(" ").trim().replaceFirst("^y ", "");
        Set<String> words = new HashSet<>(Arrays.asList(text.split(" ")));
        boolean bedroom = words.contains("cuarto") || words.contains("habitacion") || words.contains("dormitorio");
        boolean garden = words.contains("jardin") || words.contains("faroles") || words.contains("patio");
        // Explicit room names take priority over the model. An unavailable room never broadens to all.
        if (!bedroom && !garden && !words.contains("todas") && !words.contains("todo")) {
            bedroom = zone.equals("bedroom");
            garden = zone.equals("garden");
        }
        if (words.contains("cancelar") || words.contains("cancela") || words.contains("no") ||
                words.contains("apagar") || words.contains("apaga") || words.contains("sin") ||
                (words.contains("menos") && !text.contains("menos luz"))) return null;
        int[] stops = new int[3];
        double weight = 0, level = 0;
        boolean explicit = Arrays.stream(EXAMPLES).anyMatch(e ->
            Arrays.stream(e.terms.split(" ")).anyMatch(words::contains));
        for (Example example : EXAMPLES) {
            String[] terms = example.terms.split(" ");
            int matched = 0;
            for (String term : terms) if (words.contains(term)) matched++;
            boolean inferred = example.scene.equals(intent);
            if (matched == 0 && (!inferred || explicit)) continue;
            double w = (double)matched*matched / terms.length + (inferred ? .28 : 0);
            double mix = w / (weight + w);
            stops[0] = HueColor.mixOklab(stops[0], example.left, mix);
            stops[1] = HueColor.mixOklab(stops[1], example.center, mix);
            stops[2] = HueColor.mixOklab(stops[2], example.right, mix);
            level += mix * (example.level - level);
            weight += w;
        }
        boolean brighter = text.contains("mas luz") || text.contains("mas brillante") || words.contains("intenso");
        boolean softer = text.contains("menos luz") || words.contains("tenue") || words.contains("suave");
        boolean warmer = text.contains("mas calid");
        boolean cooler = text.contains("mas fri");
        boolean refine = previous != null && (intent.equals("edit") ||
            ((brighter || softer || warmer || cooler || !reduce.isEmpty()) &&
             (!explicit || text.startsWith("mas ") || text.startsWith("menos "))));
        if (!brighter && !softer && !warmer && !cooler) {
            switch (mood) {
                case "dark" -> level = Math.min(level, 32);
                case "bright" -> brighter = true;
                case "soft" -> softer = true;
                case "warm" -> warmer = true;
                case "cool" -> cooler = true;
                case "vivid" -> level = Math.max(level, 80);
            }
        }
        if (!refine && weight == 0) return null;
        List<Integer> targets = new ArrayList<>();
        for (int i = 0; i < names.length; i++) {
            String name = clean(names[i]);
            if (name.isEmpty() || (refine && (i >= previous.length || previous[i] <= 0))) continue;
            if (bedroom || garden) {
                if (!(bedroom && name.matches(".*(cuarto|habitacion|dormitorio).*")) &&
                    !(garden && name.matches(".*(farol|jardin|patio).*"))) continue;
            }
            targets.add(i);
        }
        if (targets.isEmpty()) return null;
        int[] plan = new int[names.length];
        for (int n = 0; n < targets.size(); n++) {
            int i = targets.get(n);
            int color = gradient(stops, n, targets.size());
            int brightness = (int)Math.round(level);
            if (refine) {
                color = previous[i];
                brightness = (int)Math.round(Math.max(color>>16, Math.max((color>>8)&255,color&255))/2.55);
            }
            if (warmer || cooler) color = HueColor.mixOklab(color, warmer ? 0xff8a24 : 0x409aff, .33);
            for (String term : reduce) color = reduceColor(color, term);
            plan[i] = scale(color, brightness + (brighter ? 20 : softer ? -20 : 0));
        }
        return plan;
    }
}
