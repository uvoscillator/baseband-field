// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"

inline namespace baseband {


struct Mix : KhzModule {
	enum ParamId { ENUMS(LEVEL_PARAM, 4), ENUMS(SHIFT_PARAM, 4), MASTER_PARAM, PARAMS_LEN };
	enum InputId { ENUMS(IQ_INPUT, 4), ENUMS(LEVEL_INPUT, 4), ENUMS(SHIFT_INPUT, 4), INPUTS_LEN };
	enum OutputId { IQ_OUTPUT, OUTPUTS_LEN };
	enum LightId { OVER_LIGHT, LIGHTS_LEN };
	iq::Quad lo[4];
	std::atomic<float> meter[5];
	Mix() {
		for (auto& m : meter) m = 0.f;
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		for (int n = 0; n < 4; n++) {
			configParam(LEVEL_PARAM + n, 0.f, 2.f, 1.f, string::f("Level %d", n + 1), "%", 0.f, 100.f);
			configParam<KhzQuantity>(SHIFT_PARAM + n, -150.f, 150.f, 0.f, string::f("Shift %d", n + 1), " kHz");
			configInput(IQ_INPUT + n, string::f("IQ %d", n + 1));
			configInput(LEVEL_INPUT + n, string::f("Level %d (0-10 V)", n + 1));
			configInput(SHIFT_INPUT + n, string::f("Shift %d (30 kHz/V)", n + 1));
		}
		configParam(MASTER_PARAM, 0.f, 2.f, 1.f, "Master level", "%", 0.f, 100.f);
		configLight(OVER_LIGHT, "Above full scale");
		configOutput(IQ_OUTPUT, "IQ");
	}
	void peak(int n, float v, float dt) {
		float p = meter[n].load(std::memory_order_relaxed);
		meter[n].store(v > p ? v : p - p * 4.f * dt, std::memory_order_relaxed);
	}
	void process(const ProcessArgs& args) override {
		iq::Cx sum;
		for (int n = 0; n < 4; n++) {
			if (!inputs[IQ_INPUT + n].isConnected()) { meter[n].store(0.f, std::memory_order_relaxed); continue; }
			iq::Cx x = getIQ(inputs[IQ_INPUT + n]);
			float hz = params[SHIFT_PARAM + n].getValue() * 1000.f + inputs[SHIFT_INPUT + n].getVoltage() * TUNE_HZ_PER_V;
			if (hz != 0.f) x = iq::mul(x, lo[n].step(hz, args.sampleRate));
			float g = params[LEVEL_PARAM + n].getValue();
			if (inputs[LEVEL_INPUT + n].isConnected()) g *= clamp(inputs[LEVEL_INPUT + n].getVoltage() / 10.f, 0.f, 1.f);
			peak(n, g * std::max(std::fabs(x.i), std::fabs(x.q)), args.sampleTime);
			sum.i += g * x.i;
			sum.q += g * x.q;
		}
		float m = params[MASTER_PARAM].getValue();
		sum.i *= m;
		sum.q *= m;
		peak(4, std::max(std::fabs(sum.i), std::fabs(sum.q)), args.sampleTime);
		bool over = std::fabs(sum.i) > FULL_SCALE || std::fabs(sum.q) > FULL_SCALE;
		lights[OVER_LIGHT].setBrightnessSmooth(over, args.sampleTime, 5.f);
		setIQ(outputs[IQ_OUTPUT], sum);
	}
};

struct MixWidget : ui2::Panel {
	void meterBar(Mix* m, float x, float y, float w, int n) {
		graph(x, y, w, 9, [=](NVGcontext* vg, float w, float h) {
			float v = m ? m->meter[n].load() : 0.f;
			float t = clamp(1.f + 20.f * std::log10(v / FULL_SCALE + 1e-6f) / 60.f, 0.f, 1.1f) / 1.1f;
			ui2::box(vg, 1, 2, (w - 2) * t, h - 4, v > FULL_SCALE ? ui2::SIG_GATE : ui2::TRACE);
			ui2::line(vg, 1 + (w - 2) / 1.1f, 0, 1 + (w - 2) / 1.1f, h, ui2::PAPER);
		});
	}
	MixWidget(Mix* m) {
		using namespace ui2;
		base(m, "Mix", "Mixer");
		label(18, 28, "IQ"); label(44, 28, "Level"); label(142, 28, "Shift");
		for (int n = 0; n < 4; n++) {
			float y = 52 + 66 * n;
			in(18, y, SIG_IQ, Mix::IQ_INPUT + n);
			in(44, y, SIG_CV, Mix::LEVEL_INPUT + n);
			knob(76, y, Mix::LEVEL_PARAM + n);
			knob(128, y, Mix::SHIFT_PARAM + n);
			in(160, y, SIG_CV, Mix::SHIFT_INPUT + n);
			readout(60, y + 18, 32, 14, [=]() { return string::f("%.0f%%", 100.f * (m ? m->params[Mix::LEVEL_PARAM + n].getValue() : 1.f)); });
			readout(103, y + 18, 50, 14, [=]() { return string::f("%+.1fk", m ? m->params[Mix::SHIFT_PARAM + n].getValue() : 0.f); });
			meterBar(m, 8, y + 20.5f, 46, n);
			rule(y + 39);
		}
		label(26, 304, "Master"); knob(26, 336, Mix::MASTER_PARAM, 40);
		meterBar(m, 56, 331, 82, 4);
		label(160, 314, "IQ"); out(160, 335, SIG_IQ, Mix::IQ_OUTPUT);
	}
};
Model* modelMix = createModel<Mix, MixWidget>("Mix");

}  // namespace baseband
