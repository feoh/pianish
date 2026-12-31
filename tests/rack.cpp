#include "plugin.hpp"

#include <cmath>
#include <cstdlib>
#include <iostream>
#include <memory>

namespace {

using rack::engine::Module;
constexpr int sampleRate = 48000;
// Saved Rack port/parameter indices; keep stable after release.
enum Input { Pitch, Gate, Velocity, Sustain };
enum Param { Instrument, Strike, Hardness, Position, Decay, Spread, Body, Level };

void require(bool condition, const char* message) {
	if (!condition) {
		std::cerr << "FAIL: " << message << '\n';
		std::exit(1);
	}
}

std::unique_ptr<Module> makeModule(bool stereo = false) {
	std::unique_ptr<Module> module(modelStruckStrings->createModule());
	require(module != nullptr, "Rack model creates a module");
	module->onSampleRateChange({sampleRate, 1.f / sampleRate});
	// Simulate port connection state; no UI or cable graph is needed to clock the module.
	module->outputs[0].channels = 1;
	module->outputs[1].channels = stereo ? 1 : 0;
	return module;
}

double rms(Module& module, int frames, int output = 0) {
	Module::ProcessArgs args{sampleRate, 1.f / sampleRate, 0};
	double sum = 0.;
	for (int i = 0; i < frames; ++i) {
		args.frame = i;
		module.process(args);
		const float v = module.outputs[output].getVoltage();
		require(std::isfinite(v) && std::abs(v) <= 10.f, "finite Rack audio within ±10 V");
		sum += v * v;
	}
	return std::sqrt(sum / frames);
}

void play(Module& module, int port, float volts, int channels = 1, int channel = 0) {
	module.inputs[port].channels = static_cast<uint8_t>(channels);
	module.inputs[port].setVoltage(volts, channel);
}

void audition() {
	auto m = makeModule();
	require(rms(*m, 480) == 0., "module starts silent");
	m->params[Strike].setValue(1.f);
	require(rms(*m, 480) > 0.03, "strike works with no connected inputs");
	m->params[Strike].setValue(0.f);
	rms(*m, sampleRate / 2);
	require(rms(*m, 480) < 0.0025, "release damps the audition note");
}

void polyAndSustain() {
	auto m = makeModule();
	// Only channel 16 strikes, with mono pitch and velocity broadcast to it.
	play(*m, Pitch, -1.f);
	play(*m, Velocity, 8.f);
	play(*m, Gate, 0.2f, 16, 15);
	require(rms(*m, 480) == 0., "gate below 1 V does not strike");
	play(*m, Gate, 1.f, 16, 15);
	require(rms(*m, 480) > 0.03, "polyphonic gate and broadcast velocity strike channel 16");
	play(*m, Gate, 0.2f, 16, 15);
	rms(*m, sampleRate / 3);
	require(rms(*m, 480) > 0.0125, "gate hysteresis keeps the note held");
	play(*m, Sustain, 10.f);
	m->inputs[Gate].setChannels(1);
	rms(*m, sampleRate / 3);
	require(rms(*m, 480) > 0.006, "sustain holds a note after its input channel disappears");
	play(*m, Sustain, 0.f);
	rms(*m, sampleRate / 2);
	require(rms(*m, 480) < 0.0025, "pedal up after channel shrink does not leave a stuck note");
}

void bypass() {
	auto m = makeModule();
	play(*m, Gate, 10.f);
	require(rms(*m, 480) > 0.03, "gate starts an audible note before bypass");
	play(*m, Gate, 0.f);
	m->onUnBypass({});
	require(rms(*m, 480) == 0., "leaving bypass does not resurrect stale notes");
}

void headroom() {
	auto m = makeModule(true);
	play(*m, Sustain, 10.f);
	play(*m, Velocity, 10.f);
	const float triad[] = {0.f, 4.f / 12.f, 7.f / 12.f};
	for (int i = 0; i < 3; ++i) {
		play(*m, Pitch, triad[i], 3, i);
		play(*m, Gate, 10.f, 3, i);
	}
	Module::ProcessArgs args{sampleRate, 1.f / sampleRate, 0};
	float peak = 0.f;
	for (int i = 0; i < 2 * sampleRate; ++i) {
		args.frame = i;
		m->process(args);
		for (int output = 0; output < 2; ++output)
			peak = std::max(peak, std::abs(m->outputs[output].getVoltage()));
	}
	require(peak > 2.5f && peak < 5.f, "default level keeps a loud sustained triad below the soft knee");
}

void monoAndStereo() {
	auto stereo = makeModule(true);
	auto mono = makeModule(false);
	for (auto* m : {stereo.get(), mono.get()}) {
		play(*m, Pitch, -2.f);
		play(*m, Gate, 10.f);
	}
	Module::ProcessArgs args{sampleRate, 1.f / sampleRate, 0};
	float asymmetry = 0.f;
	for (int i = 0; i < 4000; ++i) {
		args.frame = i;
		stereo->process(args);
		mono->process(args);
		const float l = stereo->outputs[0].getVoltage();
		const float r = stereo->outputs[1].getVoltage();
		asymmetry = std::max(asymmetry, std::abs(l - r));
		require(std::abs(mono->outputs[0].getVoltage() - (l + r) * 0.5f) < 0.0001f,
			"L-only output folds down both stereo channels at linear gain");
	}
	require(asymmetry > 0.1f, "panning reaches Rack's stereo outputs");
}

} // namespace

int main() {
	audition();
	polyAndSustain();
	bypass();
	headroom();
	monoAndStereo();
	std::cout << "Rack adapter checks passed: audition, CV, gate/pedal, bypass, headroom, and mono/stereo routing\n";
}
