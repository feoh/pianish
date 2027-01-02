#include "dsp/Engine.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>
#include <vector>

namespace {

constexpr int rate = 48000;
constexpr double pi = 3.14159265358979323846;
using struck::Engine;
using struck::Instrument;
using struck::Settings;

float sample(Engine& engine, bool sustain = false, float body = 0.f) {
	const auto frame = engine.process(sustain, body);
	if (!std::isfinite(frame.left) || !std::isfinite(frame.right)) {
		std::cerr << "Non-finite render\n";
		std::exit(1);
	}
	return (frame.left + frame.right) * 0.5f;
}

void require(bool condition, const char* message) {
	if (!condition) {
		std::cerr << "FAIL: " << message << '\n';
		std::exit(1);
	}
}

float volts(float midi) { return (midi - 60.f) / 12.f; }

std::vector<float> render(const Settings& settings, float midi, float velocity, int sampleRate = rate) {
	Engine engine;
	engine.reset(static_cast<float>(sampleRate));
	engine.noteOn(0, volts(midi), velocity, settings);
	std::vector<float> output(sampleRate / 2);
	for (float& y : output)
		y = sample(engine);
	return output;
}

double spectral(const std::vector<float>& input, double frequency, int sampleRate = rate) {
	const double phase = 2.0 * pi * frequency / sampleRate;
	const double c = 2.0 * std::cos(phase);
	double z1 = 0., z2 = 0.;
	for (std::size_t i = 0; i < input.size(); ++i) {
		const double window = 0.5 - 0.5 * std::cos(2.0 * pi * i / input.size());
		const double z = input[i] * window + c * z1 - z2;
		z2 = z1;
		z1 = z;
	}
	return std::sqrt(std::max(0.0, z1 * z1 + z2 * z2 - c * z1 * z2)) / input.size();
}

double rms(Engine& engine, int frames, bool sustain = false, float body = 0.f) {
	double energy = 0.;
	for (int i = 0; i < frames; ++i) {
		const double y = sample(engine, sustain, body);
		energy += y * y;
	}
	return std::sqrt(energy / frames);
}

void pitchAndStiffness() {
	Settings settings;
	settings.spread = 0.f;
	for (const int sr : {22050, 44100, 48000, 96000}) {
		for (const int midi : {21, 60, 69, 108}) {
			const double target = 440. * std::exp2((midi - 69) / 12.);
			const double offset = std::max(4., target * 0.005);
			const auto output = render(settings, static_cast<float>(midi), 0.8f, sr);
			const double center = spectral(output, target, sr);
			require(center > 0.002, "fundamental has measurable energy across the keyboard");
			require(center > 1.6 * spectral(output, target - offset, sr), "fundamental is not too flat");
			require(center > 1.6 * spectral(output, target + offset, sr), "fundamental is not too sharp");
		}
	}
	settings.hardness = 1.f;
	const auto stiff = render(settings, 69.f, 1.f);
	// A4's fifth partial is measurably sharper than an ideal 2200 Hz harmonic.
	const double pitch = (69. - 21.) / 87.;
	const double b = 0.000072 + 0.0021 * pitch * pitch * pitch;
	const double stretched = 2200. * std::sqrt((1. + 25. * b) / (1. + b));
	require(spectral(stiff, stretched) > 3. * spectral(stiff, 2200.), "stiff string stretches upper partials");
}

void excitation() {
	Settings settings;
	settings.spread = 0.f;
	const auto soft = render(settings, 69.f, 0.25f);
	const auto loud = render(settings, 69.f, 0.9f);
	require(spectral(loud, 440.) > 4. * spectral(soft, 440.), "velocity changes amplitude");
	settings.hardness = 0.f;
	const auto felt = render(settings, 69.f, 0.8f);
	settings.hardness = 1.f;
	const auto hard = render(settings, 69.f, 0.8f);
	const double ratio = (spectral(hard, 882.) / spectral(hard, 440.))
		/ (spectral(felt, 882.) / spectral(felt, 440.));
	require(ratio > 1.25, "harder hammer has a brighter relative spectrum");
	settings.position = 0.f;
	const auto bridge = render(settings, 69.f, 0.8f);
	settings.position = 1.f;
	const auto inside = render(settings, 69.f, 0.8f);
	const double fifth = 2200. * std::sqrt((1. + 25. * 0.000425) / (1. + 0.000425));
	require(spectral(bridge, fifth) > 2. * spectral(inside, fifth), "strike position moves modal nulls");

	Engine silent;
	silent.noteOn(0, 0.f, 0.f, settings);
	require(rms(silent, rate / 10) == 0., "zero velocity stays silent");
}

// In a major triad the root's third partial nearly coincides with the
// fifth's second. Track their beating relative to the fading chord, not
// the absolute drop in level. A 200 ms Hann window resolves both together.
double sharedPartialSwing(int root, bool sustain) {
	Engine engine;
	int channel = 0;
	for (int interval : {0, 4, 7})
		engine.noteOn(channel++, volts(root + interval), 0.7f, {});
	std::vector<struck::Stereo> chord(rate * 11 / 10);
	for (auto& frame : chord)
		frame = engine.process(sustain, 0.55f);

	const double frequency = 3. * 440. * std::exp2((root - 69) / 12.);
	std::vector<float> left(rate / 5), right(rate / 5);
	double low = std::numeric_limits<double>::max(), high = 0.;
	for (std::size_t start = 0; start + left.size() <= chord.size(); start += rate / 20) {
		double power = 0.;
		for (std::size_t i = 0; i < left.size(); ++i) {
			left[i] = chord[start + i].left;
			right[i] = chord[start + i].right;
			power += left[i] * left[i] + right[i] * right[i];
		}
		const double l = spectral(left, frequency), r = spectral(right, frequency);
		const double fraction = (l * l + r * r) * left.size() / power;
		require(fraction > 0.0001, "shared partial remains audible throughout the chord");
		low = std::min(low, fraction);
		high = std::max(high, fraction);
	}
	return 10. * std::log10(high / low);
}

void grandVoicing() {
	// The original Grand swung 15–19 dB here. Allow natural beating and
	// some latitude for voicing without letting the partial disappear.
	for (int root : {48, 54, 60, 66, 69})
		require(sharedPartialSwing(root, false) < 12., "grand fifth avoids deep periodic cancellation");
	require(sharedPartialSwing(60, true) < 10., "pedaled C major keeps a stable shared partial");

	// Don't achieve a flatter chord by removing the third partial entirely.
	const auto middleC = render({}, 60.f, 0.7f);
	const double third = spectral(middleC, 785.75) / spectral(middleC, 261.63);
	require(third > 0.09 && third < 0.22, "middle C has a subdued but distinct third partial");
}

void dampersAndTail() {
	for (const auto instrument : {Instrument::Grand, Instrument::Dulcimer, Instrument::Cimbalom}) {
		Settings settings;
		settings.instrument = instrument;
		Engine released, pedal;
		for (Engine* engine : {&released, &pedal}) {
			engine->noteOn(3, 0.f, 0.85f, settings);
			rms(*engine, rate / 10);
			engine->noteOff(3);
		}
		rms(released, rate / 4);
		rms(pedal, rate / 4, true);
		const double dry = rms(released, rate / 10);
		const double open = rms(pedal, rate / 10, true);
		if (instrument == Instrument::Dulcimer)
			require(std::abs(open - dry) < 1e-8 && dry > 0.02, "dulcimer rings without dampers");
		else {
			require(open > 20. * dry, "pedal holds piano and cimbalom tails");
			rms(pedal, rate / 4, false);
			require(rms(pedal, rate / 10) < open / 20., "lifting the pedal damps released strings");
		}
	}
	Engine treble;
	treble.noteOn(0, volts(103.f), 0.9f, {});
	treble.noteOff(0);
	rms(treble, rate / 4);
	require(rms(treble, rate / 10) > 0.01, "grand's high treble has no damper");

	Engine shortTail, longTail;
	Settings settings;
	settings.decay = 0.f;
	shortTail.noteOn(0, 0.f, 0.8f, settings);
	settings.decay = 1.f;
	longTail.noteOn(0, 0.f, 0.8f, settings);
	rms(shortTail, rate);
	rms(longTail, rate);
	require(rms(longTail, rate / 10) > 4. * rms(shortTail, rate / 10), "decay spans a useful range");
}

void instrumentColors() {
	Settings settings;
	settings.spread = 0.f;
	const auto grand = render(settings, 60.f, 0.8f);
	settings.instrument = Instrument::Dulcimer;
	const auto dulcimer = render(settings, 60.f, 0.8f);
	settings.instrument = Instrument::Cimbalom;
	const auto cimbalom = render(settings, 60.f, 0.8f);
	const auto ratio = [](const std::vector<float>& y) {
		return spectral(y, 1047.5) / spectral(y, 261.626);
	};
	require(ratio(cimbalom) > 1.5 * ratio(grand), "cimbalom has a stronger relative fourth partial than grand");
	const double sixthCimbalom = spectral(cimbalom, 1574.65) / spectral(cimbalom, 261.626);
	const double sixthDulcimer = spectral(dulcimer, 1571.57) / spectral(dulcimer, 261.626);
	require(sixthCimbalom > 2.0 * sixthDulcimer, "cimbalom and dulcimer have distinct modal profiles");

	Engine coupled, noPedal;
	for (Engine* engine : {&coupled, &noPedal})
		engine->noteOn(0, 0.f, 0.9f, {});
	float difference = 0.f;
	for (int i = 0; i < rate / 2; ++i)
		difference = std::max(difference, std::abs(sample(coupled, true) - sample(noPedal)));
	require(difference > 0.005f, "pedal opens sympathetic piano strings even while the note is held");
}

void voicesAndControls() {
	Engine repeated, plain;
	for (Engine* engine : {&repeated, &plain}) {
		engine->noteOn(0, 0.f, 0.8f, {});
		rms(*engine, rate / 20, true);
		engine->noteOff(0);
	}
	repeated.noteOn(0, 0.5f, 0.8f, {});
	require(rms(repeated, rate / 20, true) > 0.03 && rms(plain, rate / 20, true) > 0.03,
		"retrigger and previous sustained tails produce audio");

	Settings settings;
	const float nan = std::numeric_limits<float>::quiet_NaN();
	settings.hardness = nan;
	settings.position = -10.f;
	settings.decay = 50.f;
	settings.spread = nan;
	Engine overload;
	overload.reset(nan);
	overload.noteOn(-1, 0.f, 1.f, settings);
	overload.noteOff(16);
	require(rms(overload, 64) == 0., "out-of-range channels are ignored");
	// Overflow the tail pool repeatedly while 15 held voices remain mapped.
	for (int i = 1; i < 16; ++i)
		overload.noteOn(i, nan, 0.8f, settings);
	for (int i = 0; i < 160; ++i) {
		overload.noteOn(0, volts(static_cast<float>(21 + i % 69)), 1.f, settings);
		rms(overload, 121, true, nan);
	}
	for (int i = 0; i < 16; ++i)
		overload.noteOff(i);
	rms(overload, rate, false, 1.f);
	require(rms(overload, 128) < 1e-6, "stealing does not leave stuck held notes");
	overload.noteOn(0, 0.f, 1.f, settings);
	rms(overload, 333);
	overload.reset(44100.f);
	require(rms(overload, 128) == 0., "sample-rate reset clears notes and board history");

	Engine wet, dry;
	for (Engine* engine : {&wet, &dry})
		engine->noteOn(0, volts(54.f), 0.8f, {});
	float difference = 0.f;
	float stereo = 0.f;
	for (int i = 0; i < 9600; ++i) {
		const auto w = wet.process(false, 1.f);
		const auto d = dry.process(false, 0.f);
		difference = std::max(difference, std::abs(w.left - d.left));
		stereo = std::max(stereo, std::abs(w.left - w.right));
	}
	require(difference > 0.01f, "body control changes radiated sound");
	require(stereo > 0.01f, "stereo note image is not two identical channels");

	// Correlation ignores level, so panning alone cannot pass this check.
	for (const auto instrument : {Instrument::Grand, Instrument::Dulcimer, Instrument::Cimbalom}) {
		settings = {};
		settings.instrument = instrument;
		Engine note;
		note.noteOn(0, 0.f, 0.8f, settings);
		double ll = 0., rr = 0., lr = 0.;
		for (int i = 0; i < rate; ++i) {
			const auto y = note.process(false, 0.55f);
			ll += y.left * y.left;
			rr += y.right * y.right;
			lr += y.left * y.right;
		}
		const double correlation = lr / std::sqrt(ll * rr);
		require(correlation > 0.3 && correlation < 0.97, "one note is wide in stereo but still mono-compatible");
	}
}

} // namespace

int main() {
	pitchAndStiffness();
	excitation();
	grandVoicing();
	dampersAndTail();
	instrumentColors();
	voicesAndControls();
	std::cout << "DSP checks passed: tuning, stiffness, excitation, grand voicing, damping, instrument profiles, polyphony, and body\n";
}
