# Model and calibration

The synthesis core is `src/dsp/Engine.hpp`, independent of Rack. It uses
modal synthesis: each string is a bank of damped sinusoidal modes, each
advanced by a damped complex rotation. The profiles are physically
motivated and voiced by parameter choice, not fitted to a recording.

- **Pitch and stiffness.** For a string with stiffness coefficient B,
  partial n is set to f₁ × n × sqrt((1 + B × n²) / (1 + B)). This preserves
  the tuned fundamental but stretches its overtones. See Julius O. Smith,
  [The Stiff String](https://www.dsprelated.com/freebooks/pasp/Stiff_String.html).
  Modes fade as they approach Nyquist and never run above it.
- **Hammer and strike point.** The sine mode shape at the strike point controls
  which modes are excited. Shorter hammer contact increasingly excites high
  modes. Velocity affects contact and energy separately, and a short filtered
  noise transient approximates the mechanical strike.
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
response. Human listening is the next calibration step: test attacks and the
decay of repeated notes and sustained chords against the target instrument
before treating this as a realistic piano replacement.
