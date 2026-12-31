#include "plugin.hpp"
#include "dsp/Engine.hpp"

#include <algorithm>
#include <array>
#include <cmath>

using namespace rack;

namespace {

constexpr int maxChannels = struck::Engine::channels;
constexpr float defaultVelocity = 0.70f;
constexpr float defaultLevel = 0.70f;
// Volts per engine unit at full level. At the default level, a sustained
// full-velocity grand triad stays below the output's 5 V soft knee.
constexpr float fullLevelGain = 1.5f;
constexpr float velocityFullScale = 10.f;
constexpr std::array<const char*, 3> instrumentNames = {"Grand", "Dulcimer", "Cimbalom"};
constexpr std::array<struck::Instrument, 3> instruments = {
	struck::Instrument::Grand, struck::Instrument::Dulcimer, struck::Instrument::Cimbalom
};

int instrumentIndex(float value) {
	return value >= 1.5f ? 2 : value >= 0.5f ? 1 : 0;
}

float finiteOr(float value, float fallback = 0.f) {
	return std::isfinite(value) ? value : fallback;
}

bool gateHigh(float voltage, bool wasHigh) {
	voltage = finiteOr(voltage);
	return wasHigh ? voltage > 0.1f : voltage >= 1.f;
}

float audioVoltage(float sample, float gain) {
	const float voltage = finiteOr(sample * gain);
	const float magnitude = std::fabs(voltage);
	// Linear through 5 V, with a continuous soft knee toward 10 V.
	return magnitude <= 5.f ? voltage : std::copysign(10.f - 25.f / magnitude, voltage);
}

struct StruckStrings : Module {
	enum ParamId {
		INSTRUMENT_PARAM, TRIG_PARAM, HARDNESS_PARAM, POSITION_PARAM, DECAY_PARAM,
		SPREAD_PARAM, BODY_PARAM, LEVEL_PARAM, PARAMS_LEN
	};
	enum InputId { PITCH_INPUT, GATE_INPUT, VELOCITY_INPUT, SUSTAIN_INPUT, INPUTS_LEN };
	enum OutputId { LEFT_OUTPUT, RIGHT_OUTPUT, OUTPUTS_LEN };

	struck::Engine engine;
	std::array<bool, maxChannels> gateStates{};
	int previousGateChannels = 0;
	bool previousButtonHigh = false;
	bool auditionActive = false;
	bool sustainHigh = false;
	float sampleRate = 44100.f;
	float smoothedLevel = defaultLevel;
	float levelCoefficient = 0.f;

	StruckStrings() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN);
		configSwitch(INSTRUMENT_PARAM, 0.f, 2.f, 0.f, "Instrument",
			{instrumentNames.begin(), instrumentNames.end()})->description = "Selects the instrument for new strikes.";
		configButton(TRIG_PARAM, "Audition strike")->description =
			"Plays while GATE is unpatched. Defaults to C4 and 70% velocity without pitch or velocity CV.";
		configParam(HARDNESS_PARAM, 0.f, 1.f, 0.70f, "Mallet hardness", "%", 0.f, 100.f)->description =
			"Brighter attack at higher settings. Applies to new strikes.";
		configParam(POSITION_PARAM, 0.f, 1.f, 0.50f, "Strike position", "%", 0.f, 100.f)->description =
			"Changes where the string is struck and which harmonics ring. Applies to new strikes.";
		configParam(DECAY_PARAM, 0.f, 1.f, 0.50f, "String decay", "%", 0.f, 100.f)->description =
			"Controls how long undamped strings ring. Applies to new strikes.";
		configParam(SPREAD_PARAM, 0.f, 1.f, 0.40f, "Unison spread", "%", 0.f, 100.f)->description =
			"Sets the tuning spread of the unison strings for new strikes.";
		configParam(BODY_PARAM, 0.f, 1.f, 0.55f, "Body resonance", "%", 0.f, 100.f)->description =
			"Adjusts the amount of body resonance, including for notes already ringing.";
		configParam(LEVEL_PARAM, 0.f, 1.f, defaultLevel, "Output level", "%", 0.f, 100.f)->description =
			"Sets the level of both audio outputs.";
		configInput(PITCH_INPUT, "Pitch (1 V/oct)")->description =
			"Pitch sampled at each strike. 0 V is C4. Mono CV is shared by all voices.";
		configInput(GATE_INPUT, "Note gate")->description =
			"Sets the voice count (up to 16). Rises at 1 V, releases at 0.1 V.";
		configInput(VELOCITY_INPUT, "Strike velocity")->description =
			"0–10 V maps to 0–100%. Mono CV is shared by all voices. Defaults to 70% when unpatched.";
		configInput(SUSTAIN_INPUT, "Sustain pedal")->description =
			"A high gate lifts the dampers for all voices. Uses channel 1.";
		configOutput(LEFT_OUTPUT, "Left / mono")->description =
			"Left stereo channel, or the average of left and right when R is unpatched.";
		configOutput(RIGHT_OUTPUT, "Right")->description = "Right stereo channel.";
	}

	void resetAudio() {
		engine.reset(sampleRate);
		gateStates.fill(false);
		previousGateChannels = 0;
		previousButtonHigh = false;
		auditionActive = false;
		sustainHigh = false;
		smoothedLevel = finiteOr(params[LEVEL_PARAM].getValue(), defaultLevel);
		levelCoefficient = -std::expm1(-1.f / (0.015f * sampleRate));
	}

	void onSampleRateChange(const SampleRateChangeEvent& event) override {
		sampleRate = event.sampleRate;
		resetAudio();
	}

	void onReset(const ResetEvent& event) override {
		Module::onReset(event);
		resetAudio();
	}

	void onUnBypass(const UnBypassEvent&) override {
		resetAudio();
	}

	void strike(int channel) {
		struck::Settings settings;
		settings.instrument = instruments[instrumentIndex(params[INSTRUMENT_PARAM].getValue())];
		settings.hardness = params[HARDNESS_PARAM].getValue();
		settings.position = params[POSITION_PARAM].getValue();
		settings.decay = params[DECAY_PARAM].getValue();
		settings.spread = params[SPREAD_PARAM].getValue();
		const float pitch = finiteOr(inputs[PITCH_INPUT].getNormalPolyVoltage(0.f, channel));
		const float velocity = finiteOr(inputs[VELOCITY_INPUT].getNormalPolyVoltage(velocityFullScale * defaultVelocity, channel),
			velocityFullScale * defaultVelocity);
		engine.noteOn(channel, pitch, clamp(velocity / velocityFullScale, 0.f, 1.f), settings);
	}

	void process(const ProcessArgs&) override {
		const int gateChannels = std::min(inputs[GATE_INPUT].getChannels(), maxChannels);
		const bool buttonHigh = params[TRIG_PARAM].getValue() >= 0.5f;
		const float body = params[BODY_PARAM].getValue();

		// Audition uses voice zero only while the external gate input is unpatched.
		if (auditionActive && (gateChannels > 0 || !buttonHigh)) {
			engine.noteOff(0);
			auditionActive = false;
		}
		for (int channel = gateChannels; channel < previousGateChannels; ++channel) {
			if (gateStates[channel])
				engine.noteOff(channel);
			gateStates[channel] = false;
		}
		for (int channel = 0; channel < gateChannels; ++channel) {
			const bool wasHigh = gateStates[channel];
			gateStates[channel] = gateHigh(inputs[GATE_INPUT].getVoltage(channel), wasHigh);
			if (gateStates[channel] && !wasHigh)
				strike(channel);
			else if (!gateStates[channel] && wasHigh)
				engine.noteOff(channel);
		}
		if (gateChannels == 0 && buttonHigh && !previousButtonHigh) {
			strike(0);
			auditionActive = true;
		}
		previousGateChannels = gateChannels;
		previousButtonHigh = buttonHigh;

		sustainHigh = gateHigh(inputs[SUSTAIN_INPUT].getNormalVoltage(0.f), sustainHigh);
		const struck::Stereo audio = engine.process(sustainHigh, body);
		smoothedLevel += levelCoefficient * (finiteOr(params[LEVEL_PARAM].getValue(), defaultLevel) - smoothedLevel);
		const float gain = fullLevelGain * smoothedLevel;
		const float left = outputs[RIGHT_OUTPUT].isConnected() ? audio.left : 0.5f * audio.left + 0.5f * audio.right;
		outputs[LEFT_OUTPUT].setChannels(1);
		outputs[RIGHT_OUTPUT].setChannels(1);
		outputs[LEFT_OUTPUT].setVoltage(audioVoltage(left, gain));
		outputs[RIGHT_OUTPUT].setVoltage(audioVoltage(audio.right, gain));
	}
};

struct InstrumentReadout : TransparentWidget {
	StruckStrings* module = nullptr;

	void draw(const DrawArgs& args) override {
		const auto font = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
		if (!font)
			return;
		const int index = module ? instrumentIndex(module->params[StruckStrings::INSTRUMENT_PARAM].getValue()) : 0;
		nvgFontFaceId(args.vg, font->handle);
		nvgFontSize(args.vg, 13.f);
		nvgTextAlign(args.vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
		nvgFillColor(args.vg, nvgRGB(247, 228, 197));
		nvgText(args.vg, box.size.x / 2.f, box.size.y / 2.f, instrumentNames[index], nullptr);
	}
};

struct StruckStringsWidget : ModuleWidget {
	StruckStringsWidget(StruckStrings* module) {
		setModule(module);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/StruckStrings.svg")));

		addChild(createWidgetCentered<ScrewBlack>(Vec(15.f, 7.5f)));
		addChild(createWidgetCentered<ScrewBlack>(Vec(285.f, 7.5f)));
		addChild(createWidgetCentered<ScrewBlack>(Vec(15.f, 372.5f)));
		addChild(createWidgetCentered<ScrewBlack>(Vec(285.f, 372.5f)));

		auto* readout = createWidget<InstrumentReadout>(Vec(27.f, 108.f));
		readout->box.size = Vec(113.f, 28.f);
		readout->module = module;
		addChild(readout);
		addParam(createParamCentered<CKSSThreeHorizontal>(Vec(168.f, 122.f), module, StruckStrings::INSTRUMENT_PARAM));
		addParam(createParamCentered<VCVButton>(Vec(243.f, 121.f), module, StruckStrings::TRIG_PARAM));

		addParam(createParamCentered<RoundBlackKnob>(Vec(57.f, 183.f), module, StruckStrings::HARDNESS_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(Vec(150.f, 183.f), module, StruckStrings::POSITION_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(Vec(243.f, 183.f), module, StruckStrings::DECAY_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(Vec(57.f, 250.f), module, StruckStrings::SPREAD_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(Vec(150.f, 250.f), module, StruckStrings::BODY_PARAM));
		addParam(createParamCentered<RoundBlackKnob>(Vec(243.f, 250.f), module, StruckStrings::LEVEL_PARAM));

		addInput(createInputCentered<PJ301MPort>(Vec(39.f, 329.f), module, StruckStrings::PITCH_INPUT));
		addInput(createInputCentered<PJ301MPort>(Vec(82.f, 329.f), module, StruckStrings::GATE_INPUT));
		addInput(createInputCentered<PJ301MPort>(Vec(125.f, 329.f), module, StruckStrings::VELOCITY_INPUT));
		addInput(createInputCentered<PJ301MPort>(Vec(168.f, 329.f), module, StruckStrings::SUSTAIN_INPUT));
		addOutput(createOutputCentered<PJ301MPort>(Vec(224.f, 329.f), module, StruckStrings::LEFT_OUTPUT));
		addOutput(createOutputCentered<PJ301MPort>(Vec(262.f, 329.f), module, StruckStrings::RIGHT_OUTPUT));
	}
};

} // namespace

Model* modelStruckStrings = createModel<StruckStrings, StruckStringsWidget>("StruckStrings");
