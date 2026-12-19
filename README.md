# Lumos AR

Move light between lamps with your hands on Meta Quest 3. Place a marker on each lamp, rob its light, then send it to another lamp.

![A hand pulls purple light from a floor lamp and throws it into a lamp above the sofa.](docs/light-transfer.gif)

Lumos controls Philips Hue lights through a Bridge and WiZ lights directly over Wi-Fi. Choose a provider when the app opens. A demo provider is available for trying the gestures without physical lights.

This is an independent continuation based on [Ardov’s original Lumos AR project](https://github.com/ardov/lumos-ar). It adds Hue control, spatial tools and voice features. New contributions are licensed under Apache-2.0. The original project’s MIT notice is preserved in [THIRD_PARTY_NOTICES/ARDOV_LUMOS_AR_MIT_LICENSE.txt](THIRD_PARTY_NOTICES/ARDOV_LUMOS_AR_MIT_LICENSE.txt).

## Build and run

On macOS or Linux, install the following tools.

- JDK 17 or 21
- Android SDK Platform 35, Build Tools 35.0.0 and Platform Tools
- Android NDK 27.3.13750724 and CMake 3.22.1

Set `JAVA_HOME` and `ANDROID_HOME`. Add `adb` to your `PATH`. The first build needs internet access to download dependencies.

Enable developer mode and hand tracking on your Quest 3. Connect the headset by USB and allow USB debugging. Run this command from the project directory to build, install and start the app.

```sh
./install.sh
```

You can also run each step separately.

```sh
./build.sh
adb -d install -r app/build/outputs/apk/debug/app-debug.apk
adb -d shell am start -n com.matiassantoro.lumosar/.ProviderActivity
```

To open the app again, go to **Library → Unknown Sources → Lumos AR**. The app uses passthrough and boundaryless mode. Use a clear, well-lit space.

## Choose your main hand

Your right hand controls the light by default. Your other hand opens the palette.

Pinch and release twice with **either hand** to enter or leave placement mode. The hand that made the double pinch now opens the palette. The other hand controls the light and moves markers. The app saves this choice on the headset.

To switch hands and stay in the same mode, toggle placement twice with the same hand. Pinch away from markers and colors. For left-handed use, double-pinch with your right hand and aim with your left. The steps below assume right-handed use.

## Guided placement on Quest

Double-pinch with your left hand to enter placement, then hold your right fist closed for about a second. This starts a scan of all visible lights, including those with existing positions. The headset calculates each position from two lines of sight. It does not import Hue SpatialAware data or require a Bridge Pro.

1. Check the light name and look for the brief identification pulse requested from Hue. Center the actual bulb in the ring by moving your head. Touch your right thumb and index finger together once and release.
2. Move sideways about half a meter in a clear area. Center the same point on the bulb and pinch again. For distant lights, increase the sideways distance if prompted.
3. Check the ring from another angle. Pinch once more to save and advance. Hold your right fist closed to restart the current measurement.
4. Hold your left fist closed to skip a light and keep its previous position. Double-pinch with your left hand to exit. For left-handed use, reverse the hands throughout.

The headset keeps the existing position until the new anchor is saved. A saved anchor may take time to locate when you return to a space. The placement display reports both counts. You can still drag individual markers outside the guided scan.

## Move light between two lamps

1. **Enter placement mode.** Pinch and release twice with your left thumb and index finger. Lamp markers appear.
2. **Place the lamps.** Point your right hand at *Floor lamp*. Pinch, move the marker and release. A ring shows that the app saved the position. Repeat for *Desk lamp*. Double-pinch with your left hand to hide the markers.
3. **Rob the light.** Aim the knuckles of your empty right hand at a lit lamp. When the colored arc appears, make a fist and keep aiming for 0.7 seconds. The ring shrinks as you hold. Opening early or losing the target cancels the hold. Once the lamp turns off, the light travels to your fist. Open your hand to reveal the orb.
4. **Send the light.** Make a new fist and aim at *Desk lamp*. When the arc points to it, open your hand.
5. **Check the result.** Enter placement mode again. A solid dot means the lamp is on. An empty ring means it is off.

The headset saves lamp positions as local spatial anchors. Simulated lights reset to their initial colors and power states when the app restarts. The pointing margin grows with distance to make far lamps easier to select.

If the hand pose itself becomes unstable, try the garden in shade or indirect light and avoid direct sunlight on the headset. Meta notes that lighting affects hand tracking and warns that direct sunlight can damage the headset lenses. [Meta hand tracking lighting guidance](https://developers.meta.com/vr/design/hands-limitations-mitigations/)

## Change the color

Turn your left palm toward you to open the palette. Move your hand in a circle to spin it. Pinch a color with your right hand. Close that hand into a fist, aim until the arc points at a lamp, then open your hand to apply the color.

To apply the color to all placed RGB lamps, hold the orb above your right palm. Pinch it with your left hand and move your hands about 50 cm apart until the orb bursts. Start with an empty palm to turn off all placed lamps. Both gestures skip hidden lamps. A color burst attempts each placed color lamp even when its power state is unknown. Release the pinch early to cancel.

## Fuse two colors

Hold one color orb in your main hand. Keep the palette open with your other hand and pinch a second palette orb with your main hand, the one holding the first orb; the second orb appears over your other palm and the palette closes. Bring the two orbs within about 22 cm. The in-headset prompt changes when the preview is ready; pinch with both hands to confirm. The orbs then spiral together in a 1.2-second animation before the merged orb replaces the main-hand orb. It can be sent to a lamp with the same aim-and-open gesture. Moving apart cancels the preview; losing tracking briefly pauses it, while a longer loss discards the second orb. The default mixture uses OKLab interpolation.

## Camera, dimmer, brush and voice

Use the main hand for the first three gestures. Keep the other hand away from the palette. Reverse right and left if you changed the dominant hand.

| Goal | Gesture | Feedback |
| --- | --- | --- |
| Sample a real object | With or without an orb in the hand, make an **L** with thumb and index, other fingers folded, and hold it briefly. Move your head until the object fills the center ring in the loupe. Close the L into a pinch. Open your hand instead to cancel. | The loupe shows a crop from the left passthrough camera. The center sample becomes an orb. No light turns off. Ambient lighting and camera exposure affect the color. |
| Adjust a lit lamp | Aim your empty hand until the arc appears. Hold thumb and **index finger** together and **turn your wrist** like a volume knob: clockwise is brighter. Release to finish. | A dial appears where you pinched. About 60 degrees of turn covers the range of 1–100%, and reversing at either end acts at once. The target stays fixed. |
| Paint multiple lamps | With an orb already in hand, hold thumb and **index finger** together for 0.38 seconds. Sweep your knuckles across the lamps and pause briefly on each one. | A colored ray appears. Each available RGB lamp receives one command per stroke, even when initially off. Release to keep the orb. |
| Generate a scene | With both hands empty, hold your **other hand closed below your mouth**, like a microphone. A brief touch of the pose starts listening; you can lower your hand right away. Wait for “Te escucho” and speak in Spanish. | Preview the colors on the mapped bulbs. Touch thumb to **index** on the main hand to confirm or on the other hand, after opening it, to cancel. The preview expires after 12 seconds. |

Allow the headset camera and microphone on first use, then repeat the relevant gesture. The camera and microphone are only requested for their respective features. Frames and audio stay on the headset. Lumos stores neither recordings nor transcripts; only timings are written to the headset log (tag `LumosVoice`).

Try “Un bosque encantado en el jardín”, “Una película de terror en el cuarto” or “Un bar de Tokio después de la lluvia, sin tanto violeta”. After confirming a scene, try “Más cálido” or “Menos verde”. The previous scene is kept for the current session. Local voice timing is logged without the transcript. Room selection uses bulb names such as Cuarto and Farol. An unscoped scene can affect all mapped, visible, reachable RGB lamps. Check the preview before confirming.

### Colors from Amazon Bedrock

With a Bedrock API key on the headset, the transcript (not the audio) is sent to Amazon Bedrock in `us-east-1`, which picks the colors. Create the key in the Bedrock console, connect the headset by USB and run `./set-bedrock-key.sh`. Without a key, the bundled model below is used.

### Smaller APK

`./gradlew assembleDebug -PcloudOnly` leaves out the local scene model and saves about 1.2 GB. Voice scenes then need a Bedrock key; transcription still runs on the headset.

### Offline inference

The build downloads versioned sources and model weights with SHA-256 checks. The APK bundles multilingual Whisper Small Q5_1 and Qwen3 1.7B Q4_K_M. Allow about 1.5 GB for the APK and another 1.5 GB for the private model files unpacked on first voice use. The app runs CPU inference on a background worker with three threads, one model at a time. No Bedrock credentials, server or runtime model download are needed.

Whisper decodes up to nine seconds of speech. Qwen classifies scene, mood and zone with a constrained output grammar. The app validates that output, checks explicit room and color terms and blends spatial palettes in OKLab. The vocabulary of scenes is bounded. The app cannot answer arbitrary questions or run commands returned by the model. Voice timing is logged with the same tag. The offline native test target `voice_check` accepts Whisper and Qwen model paths followed by mono 16 kHz signed 16-bit little-endian PCM files.

## Build settings

Edit [native/config.h](native/config.h) and rebuild the app.

| Setting | Default | Effect |
| --- | --- | --- |
| `dominantHand` | `HandSide::Right` | Sets the main hand until the first double pinch. Saved choices take priority. |
| `stretchDistance` | `0.48` | Distance in meters for a burst. |
| `pullHoldSeconds` | `0.70` | Time to hold a closed fist aimed at one lit lamp. |
| `fusionDistance` | `0.22` | Maximum orb-center distance in meters for a fusion preview. |
| `fusionPreviewSeconds` | `0.08` | Time the orbs must stay close before the preview can be confirmed. |
| `fusionAnimationSeconds` | `1.2` | Duration of the visible color merge after confirmation. |
| `fusionMix` | `Oklab` | Choose `Srgb`, `LinearRgb` or `Oklab` color interpolation. |
| `paletteScale` | `1.0` | Scales the color orbs, their spacing and their selection areas. |
| `aimTolerance` | `1.0` | Increase to allow a wider palm angle when aiming. |
| `paletteColors` | Nine RGB values | Use `0xRRGGBB`. Zero means off. |
| `soundEnabled` | `true` | Enables the stretch and burst sounds. |

## How it works

The app uses OpenXR and OpenGL ES in C++17. Java connects the XR code to the light provider.

As you hold your fist closed, particles move toward your knuckles. Lumos reads the selected lamp's current color immediately before sending the off command. The final pulse travels to your hand once the lamp reads as off. An unreachable lamp or failed verification cancels the catch. The resulting orb can be cast, combined with a palette color or stretched into a burst.

| Code | Purpose |
| --- | --- |
| [Frame loop](native/lumos_ar.cpp) | Read hand poses and draw each frame. |
| [Gestures](native/gesture.h) and [palette](native/fireflies.h) | Select lamps, pick colors and move the orb. |
| [Placement](native/editor.h) and [anchors](native/anchors.h) | Place lamps and restore their positions. |
| [Hand mask](native/hand_mask.h) and [renderer](native/draw.h) | Draw the light effects and hide parts behind the hands. |
| [Audio](native/stretch_audio.h) | Change the pitch as the orb stretches. |
| [Light control](app/src/main/java/com/matiassantoro/lumosar/Home.java) | Send commands, check replies and read lamp states. |

## Connect your own lights

Implement [LightProvider](app/src/main/java/com/matiassantoro/lumosar/LightProvider.java) and register its connection flow in [LightProviderRegistry](app/src/main/java/com/matiassantoro/lumosar/LightProviderRegistry.java). Use [DemoLights](app/src/main/java/com/matiassantoro/lumosar/DemoLights.java) as a provider example. The registry makes the provider available in the launch chooser.

| Method | What to return |
| --- | --- |
| `discover()` | A list of lamps. Each lamp needs a stable, unique ID, a name and a flag for color support. The list stays fixed for the session. |
| `read(id)` | `UNKNOWN` if unavailable, `OFF` if off, or a positive `0xRRGGBB` value if on. Use `WHITE` for a lamp that only supports on and off. |
| `apply(ids, rgb)` | The IDs of lamps for which the provider confirmed the command. Use zero to turn lamps off. A positive value turns them on and sets the color where supported. |

Calls can run in parallel on background threads. For a network provider, add the Android `INTERNET` permission, use HTTPS and set request timeouts. Keep credentials out of the source code.

For example, a [Home Assistant REST API](https://developers.home-assistant.io/docs/api/rest/) provider could use these requests.

- List lamps with `GET /api/states` and keep entities whose IDs start with `light.`.
- Read a lamp with `GET /api/states/<entity_id>`.
- Send commands with `POST /api/services/light/turn_on` and `POST /api/services/light/turn_off`.

### Choose a light provider

At launch, select **Philips Hue**, **WiZ** or **Demo**. The provider list and connection flows live in [LightProviderRegistry](app/src/main/java/com/matiassantoro/lumosar/LightProviderRegistry.java). Providers implement [LightProvider](app/src/main/java/com/matiassantoro/lumosar/LightProvider.java); adding another brand means implementing discovery, state reads and commands for that brand's API, then registering its setup flow. Smart lights do not share one universal discovery or pairing protocol.

Lumos opens as a regular panel where you pick the provider, pair the Hue Bridge or name WiZ lights, and then switches to the room view. Later launches connect to the saved provider after a moment; the panel also offers any missing camera or microphone permission. WiZ does not share the names set in its app; include Cuarto, Habitación, Farol, Patio or Jardín in a name to target it by voice.

### Philips Hue

Lumos automatically searches the local network for a Hue Bridge using mDNS (`_hue._tcp`). After you press the Bridge’s physical button to pair, it reads the Bridge’s individual light resources through Hue CLIP v2. Color control is available for lights that report Hue’s `xy` color capability; other discovered lights can be represented as white/on/off lights.

For setup, connect the Hue Bridge to the router by Ethernet and power it on. Connect Quest to the same local network, choose Philips Hue in Lumos, and press the Bridge’s round button when asked. Avoid guest Wi-Fi, client isolation or VLANs that block local discovery or HTTPS traffic. If several Bridges are found, Lumos currently tries the first one; it does not show a Bridge picker.

After pairing, Lumos opens the room view and loads the Hue lights. If the router gives the Bridge a new address, Lumos finds it again by its ID; the panel can also pair it from scratch. It encrypts the Bridge app key with Android Keystore on the headset. The Quest sends commands over HTTPS, and the Bridge communicates with its paired bulbs.

### WiZ without a Bridge

WiZ bulbs join Wi-Fi directly, so they do not need a Hue Bridge or another hub. Set up each bulb in the WiZ app first, then enable **Allow local communication** under the app’s security settings. Connect the Quest and bulbs to the same local network and choose WiZ in Lumos. Lumos broadcasts a local discovery request over UDP and controls the discovered bulbs on the LAN. WiZ documents its local control API; local device communication uses UDP ports 38899 and 38900. [WiZ local control API](https://gitlab.com/wizlighting/wiz-local-control) · [WiZ network requirements](https://assets.wizconnected.com/manuals/WiZ-Network-Configuration-v2-01162024.pdf).

Guest networks, device isolation, VLANs or router rules that block local UDP broadcast can prevent discovery. If Lumos finds no lights, check the WiZ app’s local communication setting and network first. WiZ camera products do not expose this local light API. Lumos identifies color-capable WiZ bulbs from their reported model; white-only models can be switched and dimmed.

### Map lights in the room

Hue and WiZ discovery finds lights on the network, but neither protocol gives Lumos their exact positions in your room. After connecting, use the guided spatial scan in placement mode. Identify each bulb by its brief pulse, measure it from two viewpoints and save the position. The headset stores these spatial positions separately from the light provider.

`HueBridgeProvider` validates the leaf certificate chain against the Hue root CAs and checks that the certificate common name matches the discovered Bridge ID. The root certificate bundle is from the [Hue application design guidance](https://developers.meethue.com/develop/application-design-guidance/using-https/). The discovery approach follows Hue's recommendation to use mDNS rather than deprecated UPnP discovery ([Hue API update](https://developers.meethue.com/new-hue-api/)).

## Run tests

Run `./tests/check.sh` on a computer with a C++17 compiler and JDK 17 or 21. The tests use simulated hand poses and lights. They check gestures, placement, hand masks, group commands and how the app handles delayed or missing replies.

## License

New contributions to Lumos AR are available under the [Apache License 2.0](LICENSE). Original Lumos AR material remains subject to its retained [MIT license and copyright notice](THIRD_PARTY_NOTICES/ARDOV_LUMOS_AR_MIT_LICENSE.txt). Additional third-party notices are in [NOTICE](NOTICE).
