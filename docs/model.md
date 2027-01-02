# Model and calibration

The synthesis core is `src/dsp/Engine.hpp`, independent of Rack. It uses
modal synthesis: each string is a bank of damped sinusoidal modes, each
advanced by a damped complex rotation. The profiles are physically
motivated. The grand's low partials are voiced against acoustic references;
no recorded audio is used for synthesis.

- **Pitch and stiffness.** For a string with stiffness coefficient B,
  partial n is set to f₁ × n × sqrt((1 + B × n²) / (1 + B)). This preserves
  the tuned fundamental but stretches its overtones. See Julius O. Smith,
  [The Stiff String](https://www.dsprelated.com/freebooks/pasp/Stiff_String.html).
  Modes fade as they approach Nyquist and never run above it.
- **Hammer and strike point.** The sine mode shape at the strike point controls
  which modes are excited. Shorter hammer contact increasingly excites high
  modes. Velocity affects contact and energy separately, and a short filtered
  noise transient approximates the mechanical strike.
- **Grand voicing.** At a fifth, the lower key's third partial and the
  upper key's second partial almost coincide. When equally strong they can
  periodically cancel, making a held chord sound hollow. The grand adjusts
  the amplitudes of partials 2–4 per key, not the EQ of the mixed chord.
  `grandVoicing` interpolates hand-tuned dB trims every three semitones
  from C2 to C6, holding the end values beyond that range. Fractional CV
  follows the same curve. The fundamental, tuning and decay are unchanged.
  The guide was the balance of partials in Alexander Holm's Salamander
  Grand Piano, with a cross-check against Zenph Studios' Yamaha Disklavier
  Pro ([FreePats](https://freepats.zenvoid.org/Piano/acoustic-grand-piano.html)).
  These are voicing choices, not a transcription of either instrument.
- **Unison and loss.** The piano has one string in the low bass, two in the
  upper bass, and three above it. Slight detuning and different decay rates
  produce beating and a two-stage decay. Upper partials decay more quickly
  than lower ones. The dulcimer uses paired strings; the cimbalom uses wider
  courses in its upper register.
- **Dampers and body.** String decay and damper decay are distinct. The
  piano's high treble and all of the dulcimer are undamped. Eight resonances
  approximate the soundboard; note register, board radiation, and an uneven
  left/right split of each note's strings and partials provide the stereo
  image. The split cancels in mono, so summing the outputs keeps the same tone. The board can continue to ring after a damper has closed.
  With the sustain jack high, the grand also drives a bank of 88 tuned
  resonances representing the fundamentals of the open strings. This is
  one-way bridge coupling, not a full coupled-string simulation.
- **Real-time bounds.** Up to 16 gate channels share 32 preallocated voices
  (held notes and release tails), with up to 28 partials per string. Pool
  pressure steals the oldest released voice first, with a short output
  fade to reduce clicks. There are no samples or heap allocations in the
  DSP processing path.

Current approximations: equal-tempered fundamentals rather than a measured
stretch-tuning curve, idealized per-register strings, simplified mallet
contact rather than a nonlinear hammer/string interaction, and a fixed
approximate radiating body rather than a measured instrument. No una corda,
half-pedaling, or measured room response. The extra instrument profiles are
extended across the Rack pitch range; the actual acoustic instruments have
smaller ranges.

`make test` checks fundamental tuning across registers and sample rates,
stretched upper partials, strike-position effects, velocity, damping and
sustain, decay, tail-pool exhaustion, sample-rate reset, and stereo/body
response. The grand chord regression tracks the shared partial relative
to the whole chord in overlapping 200 ms windows. It checks for excessive
cancellation, not an exact waveform or a perceptual score. Audition attacks,
repeated notes and sustained chords at matched loudness as well.
