#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace struck {

enum class Instrument { Grand, Dulcimer, Cimbalom };

struct Settings {
	Instrument instrument = Instrument::Grand;
	float hardness = 0.70f;
	float position = 0.5f;
	float decay = 0.5f;
	float spread = 0.4f;
};

struct Stereo {
	float left;
	float right;
};

class Engine {
public:
	static constexpr int channels = 16;

	void reset(float sampleRate) {
		sampleRate_ = bound(sampleRate, 8000.f, 768000.f, 48000.f);
		voices_ = {};
		keys_.fill(-1);
		strikes_ = 0;
		attackStep_ = 1.f / (0.00065f * sampleRate_);
		stealFall_ = pole(0.002f);
		bodySlew_ = 1.f - pole(0.015f);
		steal_ = {};
		bodyMix_ = 0.55f;
		// Broad, overlapping board resonances, not a second set of pitched notes.
		const float frequencies[] = {105.f, 186.f, 284.f, 425.f, 637.f, 903.f, 1381.f, 2156.f};
		const float t60[] = {0.30f, 0.27f, 0.23f, 0.18f, 0.15f, 0.13f, 0.10f, 0.08f};
		const float coupling[] = {0.10f, 0.13f, 0.18f, 0.19f, 0.24f, 0.23f, 0.24f, 0.22f};
		for (std::size_t i = 0; i < board_.size(); ++i) {
			BoardMode& mode = board_[i];
			const float r = radius(t60[i]);
			const float phase = 2.f * pi * frequencies[i] / sampleRate_;
			mode = {0.f, 0.f, r * std::cos(phase), r * std::sin(phase), coupling[i] * (1.f - r)};
		}
		pedalFade_ = 0.f;
		pedalFall_ = radius(0.15f);
		for (std::size_t i = 0; i < sympathetic_.size(); ++i) {
			const float midi = 21.f + static_cast<float>(i);
			const float f = 440.f * std::exp2((midi - 69.f) / 12.f);
			const float angle = 2.f * pi * f / sampleRate_;
			const float r = radius(3.8f - 2.6f * (midi - 21.f) / 87.f);
			sympathetic_[i] = {0.f, 0.f, r * std::cos(angle), r * std::sin(angle),
				f < 0.45f * sampleRate_ ? 0.22f * (1.f - r) : 0.f};
		}
	}

	Engine() { reset(48000.f); }

	void noteOn(int channel, float pitchVolts, float velocity, const Settings& settings) {
		if (channel < 0 || channel >= channels)
			return;
		noteOff(channel);
		velocity = unit(velocity, 0.7f);
		if (velocity == 0.f)
			return;
		const float midi = bound(60.f + 12.f * pitchVolts, 21.f, 108.f, 60.f);
		const float frequency = 440.f * std::exp2((midi - 69.f) / 12.f);
		const float hardness = unit(settings.hardness, 0.70f);
		const float position = unit(settings.position, 0.5f);
		const float decay = std::exp2(4.f * (unit(settings.decay, 0.5f) - 0.5f));
		const float spread = unit(settings.spread, 0.4f);
		const Profile p = profile(settings.instrument, midi);

		const int index = allocate();
		Voice& voice = voices_[index];
		voice = {};
		keys_[channel] = index;
		voice.active = true;
		voice.key = channel;
		voice.undamped = p.damperT60 == 0.f;
		voice.grand = settings.instrument == Instrument::Grand;
		voice.damper = 1.f;
		voice.damperFall = voice.undamped ? 1.f : radius(p.damperT60);
		voice.strike = ++strikes_;
		voice.noiseSeed = 0x714ac381u ^ (0x9e3779b9u * static_cast<std::uint32_t>(strikes_));
		if (voice.noiseSeed == 0)
			voice.noiseSeed = 1;
		voice.noiseAmount = p.noise * velocity * (0.3f + 0.7f * hardness);
		voice.noiseFall = pole(p.noiseTime);
		voice.noiseFast = 1.f - pole(1.f / (2.f * pi * (1300.f + 5000.f * hardness)));
		voice.noiseSlow = 1.f - pole(1.f / (2.f * pi * 440.f));
		voice.remaining = static_cast<unsigned>(sampleRate_ * p.t60 * decay * 1.7f);
		const float pan = (midi - 64.5f) / 43.5f * 0.32f;
		voice.panL = std::sqrt(0.5f - pan);
		voice.panR = std::sqrt(0.5f + pan);

		// A finite-width hammer pulse excites a band of modes. Faster blows
		// shorten the contact and transfer relatively more energy up the string.
		const float contact = p.contact * std::exp2(2.2f * (0.53f - hardness))
			* (1.45f - 0.65f * std::sqrt(velocity));
		const float strikePosition = p.position * std::exp2(2.f * (position - 0.5f));
		const float fundamentalCoupling = std::sin(pi * strikePosition);
		const float level = 0.62f * std::pow(velocity, 1.55f) / std::sqrt(static_cast<float>(p.strings));
		std::array<float, 3> voicing{};
		if (voice.grand)
			voicing = grandVoicing(midi);
		const float detune[] = {0.f, -1.f, 0.71f};
		const float stringWeight[] = {1.f, 0.69f, 0.57f};
		const float stringLife[] = {1.f, 0.66f, 0.83f};
		for (int s = 0; s < p.strings; ++s) {
			const float f0 = frequency * std::exp2(detune[s] * p.detuneCents * spread / 480.f);
			for (int n = 1; n <= partials; ++n) {
				// Stiff-string law, normalized so partial 1 has exactly the requested tuning.
				const float harmonic = static_cast<float>(n);
				const float f = f0 * harmonic * std::sqrt((1.f + p.stiffness * harmonic * harmonic) / (1.f + p.stiffness));
				if (f >= 0.47f * sampleRate_)
					break;
				const float nyquistFade = bound((0.47f - f / sampleRate_) / 0.07f, 0.f, 1.f);
				const float aperture = 2.f * pi * f * contact;
				const float hammer = 1.f / (1.f + aperture * aperture);
				const float strike = std::sin(pi * harmonic * strikePosition) / fundamentalCoupling;
				// Approximate bridge radiation: low partials dominate, but the
				// string's boundary velocity carries a substantial upper spectrum.
				const float radiation = std::pow(harmonic, -p.slope);
				float amplitude = level * stringWeight[s] * strike * hammer * radiation * nyquistFade;
				if (voice.grand && n >= 2 && n <= 4)
					amplitude *= voicing[n - 2];
				if (std::abs(amplitude) < 0.000002f)
					continue;
				const int i = voice.count++;
				const float t60 = p.t60 * decay * stringLife[s] / (1.f + p.loss * (harmonic - 1.f));
				const float r = radius(t60);
				const float phase = 2.f * pi * f / sampleRate_;
				voice.x[i] = amplitude;
				// Partials and unison strings radiate unevenly to each side. The
				// offset is added left and subtracted right, so mono is unaffected.
				// A lone string's fundamental stays put to keep the bass anchored.
				const bool leftward = ((n & 2) == 0) == (s == 0);
				voice.side[i] = p.strings == 1 && n == 1 ? 0.f : (leftward ? stereoWidth : -stereoWidth);
				voice.cosine[i] = r * std::cos(phase);
				voice.sine[i] = r * std::sin(phase);
			}
		}
	}

	void noteOff(int channel) {
		if (channel < 0 || channel >= channels || keys_[channel] < 0)
			return;
		voices_[keys_[channel]].key = -1;
		keys_[channel] = -1;
	}

	Stereo process(bool sustain, float body) {
		Stereo dry = steal_;
		float pianoDrive = 0.f;
		steal_.left = killTiny(steal_.left * stealFall_);
		steal_.right = killTiny(steal_.right * stealFall_);
		for (Voice& v : voices_) {
			if (!v.active)
				continue;
			if (v.key < 0 && !sustain && !v.undamped)
				v.damper *= v.damperFall;
			if (v.remaining == 0 || v.damper < 0.00002f) {
				retire(v);
				continue;
			}
			--v.remaining;
			v.attack = std::min(1.f, v.attack + attackStep_);
			float sample = 0.f;
			float side = 0.f;
			for (int i = 0; i < v.count; ++i) {
				const float x = v.x[i];
				const float y = v.y[i];
				v.x[i] = v.cosine[i] * x - v.sine[i] * y;
				v.y[i] = v.sine[i] * x + v.cosine[i] * y;
				sample += v.y[i];
				side += v.side[i] * v.y[i];
			}
			if (v.noiseAmount > 0.000002f) {
				v.noiseSeed ^= v.noiseSeed << 13;
				v.noiseSeed ^= v.noiseSeed >> 17;
				v.noiseSeed ^= v.noiseSeed << 5;
				const float noise = static_cast<float>(v.noiseSeed >> 8) * (1.f / 8388608.f) - 1.f;
				v.fastNoise += v.noiseFast * (noise - v.fastNoise);
				v.slowNoise += v.noiseSlow * (noise - v.slowNoise);
				sample += v.noiseAmount * (v.fastNoise - v.slowNoise);
				v.noiseAmount *= v.noiseFall;
			}
			// Leave residual energy in the board when the string damper closes.
			// The short end fade prevents tiny discontinuities at the CPU cutoff.
			const float endFade = std::min(1.f, static_cast<float>(v.remaining) * attackStep_);
			const float envelope = v.attack * endFade * v.damper;
			v.last = sample * envelope;
			v.lastSide = side * envelope;
			dry.left += v.last * v.panL + v.lastSide;
			dry.right += v.last * v.panR - v.lastSide;
			if (v.grand)
				pianoDrive += v.last;
		}
		// With the pedal down, the grand's open strings pick up bridge vibration.
		// Their fundamentals are modeled here; the return never feeds itself.
		if (sustain || pedalFade_ > 0.f) {
			Stereo ringing{};
			const float excitation = sustain ? pianoDrive : 0.f;
			pedalFade_ = sustain ? 1.f : pedalFade_ * pedalFall_;
			for (std::size_t i = 0; i < sympathetic_.size(); ++i) {
				const float y = resonate(sympathetic_[i], excitation);
				const float pan = 0.10f + 0.80f * static_cast<float>(i) / 87.f;
				ringing.left += (1.f - pan) * y;
				ringing.right += pan * y;
			}
			dry.left += pedalFade_ * ringing.left;
			dry.right += pedalFade_ * ringing.right;
			if (pedalFade_ < 0.0001f) {
				pedalFade_ = 0.f;
				for (auto& mode : sympathetic_)
					mode.x = mode.y = 0.f;
			}
		}
		bodyMix_ += bodySlew_ * (unit(body, 0.55f) - bodyMix_);
		const float drive = (dry.left + dry.right) * 0.5f;
		Stereo wet{};
		for (std::size_t i = 0; i < board_.size(); ++i) {
			const float y = resonate(board_[i], drive);
			wet.left += y * (i % 2 == 0 ? 1.40f : 0.47f);
			wet.right += y * (i % 2 == 0 ? 0.47f : 1.40f);
		}
		return {dry.left + bodyMix_ * wet.left, dry.right + bodyMix_ * wet.right};
	}

private:
	static constexpr float pi = 3.14159265358979323846f;
	static constexpr int partials = 28;
	static constexpr int modes = 3 * partials;
	static constexpr int poolSize = 2 * channels;
	// Below the smallest pan gain (0.42), so no partial flips polarity.
	static constexpr float stereoWidth = 0.40f;

	struct Profile {
		int strings;
		float stiffness, detuneCents, position, contact, slope, t60, loss, damperT60, noise, noiseTime;
	};

	struct Voice {
		std::array<float, modes> x{}, y{}, cosine{}, sine{}, side{};
		float damper = 0.f, damperFall = 0.f, attack = 0.f, panL = 0.f, panR = 0.f, last = 0.f, lastSide = 0.f;
		float noiseAmount = 0.f, noiseFall = 0.f, noiseFast = 0.f, noiseSlow = 0.f, fastNoise = 0.f, slowNoise = 0.f;
		std::uint32_t noiseSeed = 0;
		std::uint64_t strike = 0;
		unsigned remaining = 0;
		int key = -1, count = 0;
		bool active = false, undamped = false, grand = false;
	};

	struct BoardMode { float x, y, c, s, drive; };

	std::array<Voice, poolSize> voices_{};
	std::array<int, channels> keys_{};
	std::array<BoardMode, 8> board_{};
	std::array<BoardMode, 88> sympathetic_{};
	std::uint64_t strikes_ = 0;
	float sampleRate_, attackStep_, stealFall_, bodySlew_, bodyMix_, pedalFall_, pedalFade_;
	Stereo steal_{};

	static float bound(float value, float low, float high, float fallback = 0.f) {
		return std::isnan(value) ? fallback : std::max(low, std::min(value, high));
	}

	static float unit(float value, float fallback) { return bound(value, 0.f, 1.f, fallback); }

	static float killTiny(float value) { return std::abs(value) < 1e-19f ? 0.f : value; }

	static float resonate(BoardMode& mode, float input) {
		const float x = mode.x;
		mode.x = killTiny(mode.c * x - mode.s * mode.y + input * mode.drive);
		mode.y = killTiny(mode.s * x + mode.c * mode.y);
		return mode.x;
	}

	float radius(float t60) const { return std::exp(-6.9077553f / (t60 * sampleRate_)); }

	float pole(float time) const { return std::exp(-1.f / (time * sampleRate_)); }

	// Radiation trims in dB for partials 2, 3 and 4, every minor third
	// from C2 to C6. Interpolate at the actual pitch (including fractional
	// CV), once per strike. A root's third partial should not routinely
	// match the strength of the second partial a fifth above it.
	static std::array<float, 3> grandVoicing(float midi) {
		static constexpr float trims[][3] = {
			{ 1,   0,   0}, { 2,  -1,   0}, { 1,  -3,  -4}, { 0,  -5,  -3}, // C2–A2
			{-1,  -7,  -5}, {-1,  -5,  -3}, { 1,  -6,  -2}, { 2,  -5,  -1}, // C3–A3
			{ 1, -10,  -3}, { 2,  -8,  -2}, { 1,  -9,  -5}, {-1, -10,  -7}, // C4–A4
			{-4, -10,  -9}, {-5, -13,  -8}, {-6, -14, -10}, {-4, -10,  -6}, // C5–A5
			{-2,  -7,  -5} // C6
		};
		constexpr int last = sizeof(trims) / sizeof(trims[0]) - 1;
		const float index = bound((midi - 36.f) / 3.f, 0.f, last);
		const int i = std::min(last - 1, static_cast<int>(index));
		std::array<float, 3> gains{};
		for (std::size_t j = 0; j < gains.size(); ++j) {
			const float db = trims[i][j] + (index - i) * (trims[i + 1][j] - trims[i][j]);
			gains[j] = std::pow(10.f, db / 20.f);
		}
		return gains;
	}

	static Profile profile(Instrument instrument, float midi) {
		const float pitch = (midi - 21.f) / 87.f;
		switch (instrument) {
			case Instrument::Dulcimer:
				return {2, 0.000030f + 0.00018f * pitch * pitch, 3.9f, 0.182f, 0.000069f, 0.83f,
					5.0f - 2.7f * pitch, 0.12f, 0.f, 0.16f, 0.0024f};
			case Instrument::Cimbalom:
				return {midi < 45.f ? 2 : 3, 0.00012f + 0.00029f * pitch * pitch, 2.8f, 0.092f,
					0.000105f, 0.97f, 7.9f - 5.0f * pitch, 0.19f, 0.12f, 0.11f, 0.0035f};
			case Instrument::Grand:
			default: {
				const float bass = std::max(0.f, (48.f - midi) / 27.f);
				const float treble = pitch * pitch * pitch;
				return {midi < 32.f ? 1 : (midi < 48.f ? 2 : 3),
					0.000072f + 0.00042f * bass * bass + 0.0021f * treble, 1.45f,
					0.132f - 0.051f * pitch, 0.000142f - 0.000085f * pitch, 1.16f,
					11.f - 8.5f * pitch, 0.28f, midi >= 90.f ? 0.f : 0.19f - 0.09f * pitch, 0.068f, 0.0030f};
			}
		}
	}

	// Free slots first; then the oldest released voice, then the oldest held one.
	// The old channel mapping must be invalidated before the slot is reused.
	int allocate() {
		int victim = 0;
		for (int i = 0; i < poolSize; ++i) {
			const Voice& v = voices_[i];
			if (!v.active)
				return i;
			const Voice& current = voices_[victim];
			if ((v.key < 0 && current.key >= 0)
				|| ((v.key < 0) == (current.key < 0) && v.strike < current.strike))
				victim = i;
		}
		Voice& stolen = voices_[victim];
		steal_.left += stolen.last * stolen.panL + stolen.lastSide;
		steal_.right += stolen.last * stolen.panR - stolen.lastSide;
		retire(stolen);
		return victim;
	}

	void retire(Voice& v) {
		if (v.key >= 0)
			keys_[v.key] = -1;
		v.active = false;
	}
};

} // namespace struck
