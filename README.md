# pianish

A sample-free struck-string instrument for VCV Rack 2. One polyphonic module,
**Struck Strings**, models a **grand piano**, **hammered dulcimer**, and
**concert cimbalom** with the same engine. The instrument presets change the
string courses, mallet response, stiffness, and damping—not just the EQ.

This is an early playable model, not a measured recreation of a particular
piano. See [the model notes](docs/model.md) for what's modeled and what's not.

## Play it

1. Install the plugin and restart Rack. Open
   [`examples/Play pianish.vcv`](examples/Play%20pianish.vcv) via **File → Open**.
2. In **AUDIO**, choose your audio driver and your headphones or speakers. Start
   with the module's **LEVEL** turned down.
3. Play the letter keys on the bottom and top rows of a US QWERTY keyboard, or
   select your MIDI device in **MIDI → CV**. The example uses eight voices.
   QWERTY has fixed velocity; use a velocity-sensitive keyboard or sequencer to
   try soft and hard strikes.
4. The example holds the sustain pedal down with VCV Fundamental's **Push**
   patched into **SUS**, so notes ring on. Click **HOLD** on Push to lift the
   pedal; its big button then presses the pedal only while you hold it.
5. To audition without a controller, unplug **GATE** on the Pianish panel and
   click **TRIG**. If **V/OCT** and **VEL** are also unplugged, it plays C4
   at 70% velocity.

When patching from scratch, send **V/OCT**, **GATE**, and **VEL** from a
controller to the matching inputs. Use **L/MONO** alone for mono or connect
**L/MONO** and **R** for stereo.

| Control | What it changes |
| --- | --- |
| **Instrument** | Grand, Dulcimer, or Cimbalom. Existing notes finish with the previous instrument's settings. |
| **Hardness** | Shortens the virtual hammer contact and brings out upper partials. Velocity also affects brightness. |
| **Position** | Moves the strike from nearer the bridge toward the interior of the string, shifting which partials are suppressed. |
| **Decay** | Scales the undamped ringing time from ¼× to 4× the instrument default. The damper still cuts released piano and cimbalom notes short. |
| **Spread** | Detunes the unison strings within a note. Has no effect on the grand's single-string bass. |
| **Body** | Adjusts the soundboard's contribution, including on notes already sounding. |
| **Level** | Adjusts both outputs. The default leaves room for a loud sustained triad on the grand; a soft knee above 5 V limits larger peaks. |
| **Trig** | Auditions a note when the **GATE** input is unpatched; it is held for as long as the button is down. |

The model reads pitch, velocity, instrument, hardness, position, decay, and
spread at each strike. Body and level respond continuously.

- **V/OCT**: 0 V = C4; the pitch spans A0–C8 and can be fractional. Pitch CV
  changes while a gate stays high do not bend a ringing string.
- **GATE**: one note per channel, up to 16, with separate tails for repeated
  notes. A rise to 1 V strikes; the gate must fall to 0.1 V to re-arm.
  Monophonic pitch and velocity CV broadcast to all gate channels.
- **VEL**: 0–10 V maps to 0–100% strike velocity; zero is silent.
- **SUS**: a global sustain gate (first channel only). The grand's high treble
  and the dulcimer ring naturally without it. Rack's MIDI → CV handles a
  standard MIDI pedal by holding note gates high, but patching a separate
  pedal gate into **SUS** also brings in the grand's sympathetic resonance.

## Build and install locally

Install the [VCV Rack 2 SDK](https://vcvrack.com/downloads/) for your OS and CPU
and its [build prerequisites](https://vcvrack.com/manual/Building). The first
build uses SDK 2.6.6. From a shell with the build tools available (the
instructions below use Bash):

```bash
git clone https://github.com/feoh/pianish.git
cd pianish
export RACK_DIR="$HOME/Rack-SDK"  # Change if you unpacked the SDK elsewhere.
make test                       # C++11 compiler only; no Rack SDK needed.
make -j2 install                # Builds the package and copies it into Rack's user folder.
```

To build without installing, run `make -j2 dist`. To install it manually,
copy the `.vcvplugin` from `dist/` into the matching
`plugins-<platform>` folder in Rack's user folder (**Help → Open user
folder**), then restart Rack. An installed build shows up as **pianish Struck
Strings** in the Module Browser. Local SDK builds are for the build machine;
use the [official Rack plugin toolchain](https://github.com/VCVRack/rack-plugin-toolchain)
for redistributable cross-platform binaries. On Linux x64, `make test-rack`
also checks the Rack adapter against the SDK.

## Before submitting to the VCV Library

- Play low, middle, and high registers at multiple velocities. Compare repeated
  notes and sustained chords to an acoustic reference with the output levels
  matched. The automated tests check model behavior, not perceptual fidelity.
- Test the package in stock Rack on Linux, macOS (Intel and Apple Silicon), and
  Windows x64, including patch save/reopen, MIDI polyphony, and audio output.
- Keep the plugin slug `pianish` and module slug `StruckStrings` stable after
  publication. Tag the tested source and follow the
  [VCV Library submission instructions](https://github.com/VCVRack/library/tree/v2#adding-your-open-source-plugin-to-the-vcv-library).

## License

Original pianish code and panel art are [MIT](LICENSE.txt). The free Rack
plugin uses [VCV's non-commercial plugin exception](https://vcvrack.com/manual/PluginLicensing).
Stock controls are provided by the host's VCV Rack Component Library, whose
graphics are © VCV and licensed [CC BY-NC 4.0](https://creativecommons.org/licenses/by-nc/4.0/).
They are not included in this repository or its packages.
