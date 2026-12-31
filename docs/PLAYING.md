# Play Three on the disting NT

Three plays one note at a time. Choose [Vector for bass](#vector), [Halyard for slow swells](#halyard) or [Strata for chimes](#strata).

- **First note:** [Install](#install-three) · [Load a sound](#load-a-sound) · [MIDI](#play-with-midi) · [CV and gate](#play-with-cv-and-gate)
- **Make it yours:** [Explore the controls](#shape-your-sound) · [Connect two controls](#connect-two-controls) · [Save](#save-your-sound)
- **Need help?** [Solve a problem](#solve-a-problem)

## Install Three

You need a disting NT with **firmware 1.15.0 or later**, its microSD card and a way to send notes. Three has no built-in sequencer. It waits for you to play.

1. Look for `three_synth.zip` on [GitHub Releases](https://github.com/thorinside/three_synth/releases). If there's no release yet, use the [build download below](#get-a-build-before-the-first-release).
2. Switch off the rack. Put the card in your computer and back it up.
3. Unzip `three_synth.zip`. Copy the **contents** to the top level of the card. Merge the folders with any existing ones. Don't replace your own folders.
4. Check for `programs/plug-ins/three_synth.o` and six `.json` files in `presets/Three/`. There should be no extra `three_synth` folder around them.
5. Eject the card, put it back in the NT and switch on. The NT looks for plug-ins when it starts.

### Get a build before the first release

Sign in to GitHub and open [successful main builds](https://github.com/thorinside/three_synth/actions/workflows/release.yml?query=branch%3Amain+event%3Apush+is%3Asuccess). Choose the newest run. Under **Artifacts**, download **three-synth-package**. Unzip that download to find `three_synth.zip`. Continue with step 2 above.

## Load a sound

The NT has three **knobs** that stop at each end and two **encoders** that turn all the way around. These steps use the default button and encoder settings.

Press **button 1** (far left) to open or close the menu. Turn the **left encoder** to highlight an item and press it to select. Button 2 takes you back one menu level.

> [!IMPORTANT]
> [Save your current setup](#save-your-sound) first. Loading a preset replaces the whole setup, including other instruments and connections.

1. Turn your listening level down. Connect **Outputs 1 and 2** to the left and right inputs of your Eurorack mixer or output module.
2. Choose **Presets → Load preset**. In `presets`, open **Three** and choose `vector_copper_bass.json`. The NT loads Three for you.
3. Leave the menu. In the list of instruments and effects, highlight **Three** and press the left encoder to see its settings.

**Keep your current setup instead:** Choose **Algorithms → Add algorithm**. Find **Three** after the built-in choices. If you see **Load**, select it first. Then select **Add**. This starts you with a plain Halyard sound, not the Berlin Relay preset.

### Find a setting

- Turn the **left knob** to choose a page, such as **Main** or **Routing**.
- Turn the **centre knob** to choose a setting on that page.
- Turn the **right knob** to change its value. For small adjustments, turn the **right encoder**.

Try **Main → Engine**. The pages change with the instrument. Each instrument remembers your edits while you switch. All three share **Volume** (starts at 70%) and **Routing** (your connections).

## Play with MIDI

1. Connect the NT to your computer by USB. In your music app, send MIDI notes to the disting NT. You can also use a keyboard through a compatible MIDI breakout.
2. On **Routing**, set **Gate CV** and **Pitch CV** to **None**. Leave **MIDI channel** at **Omni** to listen on all channels.
3. Play a key and slowly raise your listening level. Release the key. The note should fade. Play two keys together and you'll hear the last one you pressed.

## Play with CV and gate

Use two cables from a Eurorack keyboard or sequencer. **CV** means control voltage. The pitch cable tells Three *which note* to play. The gate cable tells it *when* to play.

1. Connect the pitch output (1 volt per octave) to **Input 1**. Set **Routing → Pitch CV** to **Input 1**.
2. Connect the gate output to **Input 2**. Set **Routing → Gate CV** to **Input 2**.
3. Play a few notes. Raise your listening level slowly. The pitch should follow the notes and the sound should fade when the gate closes.
4. Optional: connect an accent output to **Input 3** and set **Accent/Vel CV** to **Input 3**. Notes get extra emphasis at 2.5 volts or more by default.

**Switching back to MIDI?** Set **Gate CV** to **None**. Unplugging the cable alone won't work. Set **Pitch CV** to **None** too, unless you want the voltage to shift your MIDI notes up or down.

**Loading another starter preset?** All six start with the CV inputs set to **None**. Set them again after loading, then [save your setup](#save-your-sound).

## Shape your sound

The pictures show the **original browser instruments**, not the NT screen. Select a picture for a closer look. You don't need a browser to play Three. Each example uses a preset from `presets/Three`.

On the NT, the letters `V:`, `H:` and `S:` identify the instrument. The presets keep the sounds without the browser patterns. Echoes repeat at a fixed interval rather than following changes in tempo.

<details>
<summary>Already have the original browser instruments? Play them on your computer</summary>

These are separate HTML files, not part of the NT download. If you have access to the original Substrate workspace, look in **Artifacts** for `Vector-16.html`, `halyard-synth.html` or `Strata-16.html`.

1. Open the file in your browser. Choose the preset in the picture's caption. Leave playback stopped.
2. Click the piano keys or press **A**, **S** or **D** on your computer. Use **Z** and **X** to move down or up an octave. Drag a knob up or down. Hold **Shift** for small changes.
3. To connect two controls, tap an output and then an input. In Vector, tap the cable to adjust its strength. In Halyard, use the slider under the cables. In Strata, select the connection and change **Depth**.

**Keep your edits:** Vector loses edits when you switch presets, so note your changes first. In Halyard, open **Patch data** and copy the text to a file. In Strata, **Save slot** keeps one snapshot and **Recall** brings it back. If your browser blocks storage, the snapshot lasts only for this session.

</details>

### Vector

[![Vector's two rows of knobs, with the oscillator levels and filter above the glide, envelope and echo controls. Four cables cross the patchbay on the right.](images/vector.png)](images/vector.png)

*Vector–16 · Copper Bass. The cable from Env to Cutoff makes each note start bright and then mellow.*

**Make the bass bite.** Load `vector_copper_bass.json` and play short, low notes.

1. Turn **Main → V: Cutoff** up from about 335 Hz. Listen for a brighter edge. Turn it back down to soften the sound.
2. Raise **V: Drive** for more grit.
3. To slide between notes, raise **Osc → V: Glide**. Hold one key while pressing the next, or change pitch without closing the gate. Compare that with playing separate notes.

**Try next:** `vector_acid_relay.json` for a sharper, more nasal sound.

### Halyard

[![Halyard's two sound sources and mixer sit above separate filter and volume controls. Three cables on the right each have a slider.](images/halyard.png)](images/halyard.png)

*Halyard · Berlin Relay. LFO 1 slowly changes the pulse shape of VCO 1, the first sound source.*

**Turn a short note into a swell.** Load `halyard_berlin_relay.json`.

1. On **Envelopes**, raise **H: E2 Attack** to about half a second. Hold a key. The volume now rises gradually.
2. Raise **H: E2 Release** to about a second. Let go and listen to the fade. **E2** shapes volume. **E1** shapes brightness instead.
3. On **FX**, lower **H: Delay Mix** for quieter echoes. Raise **H: Reverb Mix** for a roomier sound.

**Reading the picture:** The browser shows how far each cable moves a control. The NT shows the strength you set: 75%, 50% and 50% for the first three connections. The NT preset also shows 40% for VCO 1 width rather than 41%, and has no LFO sync switch.

In this preset, the browser's **step mod** cable controls brightness. On the NT, **Vel/Mod** takes its place. Try moving the keyboard's modulation wheel. With the wheel at zero, Three uses how hard you play. You can also assign **Vel/Mod CV** to a separate input.

**Try next:** `halyard_bell_foundry.json` for a metallic ring.

### Strata

[![Strata's Mix and Tune B controls are at the upper left. The patchbay on the right shows LFO connected to Cutoff, with Depth at +14%.](images/strata.png)](images/strata.png)

*Strata 16 · Copper Current. The cable from LFO to Cutoff makes the brightness rise and fall.*

**Blend two tones.** Load `strata_copper_current.json`.

1. Hold a note. On **Osc**, turn **S: Mix A/B** from 0% (A) to 100% (B). Set it near the middle to hear both together.
2. Slowly change **S: Tune B** near zero. Listen for a gentle pulsing as the pitches move apart.
3. Play a few notes with pauses. Raise **Echo → S: Echo Mix** to hear louder repeats, or **S: Echo Regen** to make them last longer.

**Reading the picture:** The browser's **Master** is at 66%. The NT starts at 70% **Volume** and also lets you set the time between repeats with **Echo → S: Echo Time** (388 milliseconds here).

**Try next:** `strata_glass_orchard.json` for a glassy pluck.

## Connect two controls

A cable in the pictures lets one control change another. On the NT, each instrument has eight connections on **Patch 1-4** and **Patch 5-8**. These are for shaping sound. Use **Routing** for physical cables.

**Try a gentle pitch wobble in Strata:**

1. Load `strata_copper_current.json`. On **Env & LFO**, set **S: LFO Rate** to about 5 Hz. An LFO repeats a movement, here five times a second. This also speeds up the existing sweep in brightness.
2. On **Patch 1-4**, use the empty fourth connection. Set **S: R4 Dst** (what changes) to **Pitch** and **S: R4 Src** (what moves it) to **LFO**.
3. Hold a note. Raise **S: R4 Amt** (how much) from 0% to +6%. Set **S: R4 Src** to **Off** to remove the connection.

## Save your sound

**On the NT**, save a preset to keep both your sound and your cable settings.

1. Open **Presets → Name preset**. Give your setup a new name so you keep the original. Turn the left encoder to move the cursor and the right encoder to change each letter. Press the left encoder to accept the name.
2. Choose **Set save location** in the Presets menu and select a folder on the card.
3. Choose **Save preset**. To play it again, use **Presets → Load preset** and open that folder.

## Solve a problem

| What happened? | What to check |
|---|---|
| Three isn't in the list. | Check firmware and the card paths. Restart with the card inserted. Look under **Misc → Plug-ins → View info**. |
| No sound at all. | Send a note. Check **Main → Volume** and that **Routing → Output L** and **Output R** match your mixer connections. Check that Three isn't bypassed. |
| MIDI stopped working. | Set **Gate CV** to **None** and **MIDI channel** to **Omni**. Check the MIDI output in your app. |
| CV notes don't start or stop. | Check the input assignments. The gate must rise above 1.5 V to start a note and fall below 1 V to release it. |
| CV pitch is an octave off. | On **Routing**, adjust **0V Note** by 12. From 48, try 60 if the sound is too low or 36 if it's too high. |
| A note won't stop. | Release the sustain pedal or lower the gate. MIDI Stop won't release a note held by a gate. For immediate silence, send MIDI **All Sound Off** (CC 120). Lower the gate before playing again. |

More detail: [Three parameter reference](../README.md#parameter-reference) · [Expert Sleepers firmware and manuals](https://www.expert-sleepers.co.uk/distingNTfirmwareupdates.html)
