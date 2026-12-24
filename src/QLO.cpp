// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"

inline namespace baseband {


struct QLO : KhzModule {
	enum ParamId { FREQ_PARAM, FINE_PARAM, FM_PARAM, PARAMS_LEN };
	enum InputId { TUNE_INPUT, FM_INPUT, INPUTS_LEN };
	enum OutputId { LO_OUTPUT, OUTPUTS_LEN };
	iq::Quad osc;
	std::atomic<float> shown{0.f};

	QLO() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam<KhzQuantity>(FREQ_PARAM, -150.f, 150.f, 0.f, "Frequency", " kHz");
		configParam(FINE_PARAM, -2.f, 2.f, 0.f, "Fine", " kHz");
		configParam(FM_PARAM, -1.f, 1.f, 0.f, "FM depth", " kHz/V", 0.f, 2.f);
		configInput(TUNE_INPUT, "Tune (30 kHz/V)");
		configInput(FM_INPUT, "FM");
		configOutput(LO_OUTPUT, "Quadrature LO (IQ)");
	}
	void process(const ProcessArgs& args) override {
		float hz = (params[FREQ_PARAM].getValue() + params[FINE_PARAM].getValue()) * 1000.f
			+ inputs[TUNE_INPUT].getVoltage() * TUNE_HZ_PER_V;
		shown.store(hz, std::memory_order_relaxed);
		hz += inputs[FM_INPUT].getVoltage() * params[FM_PARAM].getValue() * 2000.f;
		iq::Cx x = osc.step(hz, args.sampleRate);
		setIQ(outputs[LO_OUTPUT], iq::Cx(x.i * FULL_SCALE, x.q * FULL_SCALE));
	}
};

struct QLOWidget : ui2::Panel {
	QLOWidget(QLO* m) {
		using namespace ui2;
		base(m, "QLO", "QLO");
		auto f = [=]() { return m ? m->shown.load() : 40000.f; };
		auto over = [=]() { return m && std::fabs(f()) > 0.5f * APP->engine->getSampleRate(); };
		readout(6, 24, 78, 18, [=]() { return over() ? std::string("rate too low") : khz(f()); }, 11);
		// the rotating pair: cosine across, sine down; the arrow shows the sense of rotation
		graph(6, 46, 78, 62, [=](NVGcontext* vg, float w, float h) {
			float cx = w / 2, cy = h / 2 - 5, r = 19;
			line(vg, cx - 26, cy, cx + 26, cy, GRID);
			line(vg, cx, cy - 23, cx, cy + 23, GRID);
			nvgBeginPath(vg);
			nvgCircle(vg, cx, cy, r);
			nvgStrokeColor(vg, GRID);
			nvgStrokeWidth(vg, 1.f);
			nvgStroke(vg);
			float hzv = f();
			// real speed is far too fast to see, so show its logarithm
			float speed = (hzv < 0 ? -1.f : 1.f) * std::log2(1.f + std::fabs(hzv) / 50.f) * 0.09f;
			float a = float(-2.0 * M_PI * std::fmod(speed * system::getTime(), 1.0));
			for (int n = 0; n < 14; n++) {
				float b = a + (hzv < 0 ? -1.f : 1.f) * n * 0.11f;
				nvgBeginPath(vg);
				nvgCircle(vg, cx + r * std::cos(b), cy + r * std::sin(b), n ? 1.3f : 3.f);
				nvgFillColor(vg, nvgTransRGBAf(TRACE, 1.f - n / 15.f));
				nvgFill(vg);
				if (hzv == 0.f) break;
			}
			nvgSave(vg);
			nvgTranslate(vg, 0, h - 14);
			ruler(vg, w, 16, hzv, m ? edgeKhz() : 160.f);
			nvgRestore(vg);
		});
		label(45, 119, "Frequency");
		knob(45, 148, QLO::FREQ_PARAM, 44);
		rule(180);
		label(24, 191, "Fine"); knob(24, 212, QLO::FINE_PARAM);
		label(66, 191, "FM"); knob(66, 212, QLO::FM_PARAM);
		readout(6, 231, 36, 14, [=]() { return m ? string::f("%+.2f", m->params[QLO::FINE_PARAM].getValue()) : "+0.00"; });
		readout(48, 231, 36, 14, [=]() { return m ? string::f("%+.1f", m->params[QLO::FM_PARAM].getValue() * 2.f) : "+0.0"; });
		rule(254);
		label(24, 267, "Tune"); in(24, 285, SIG_CV, QLO::TUNE_INPUT);
		label(66, 267, "FM"); in(66, 285, SIG_CV, QLO::FM_INPUT);
		rule(308);
		label(45, 325, "LO"); out(45, 345, SIG_IQ, QLO::LO_OUTPUT);
	}
};
Model* modelQLO = createModel<QLO, QLOWidget>("QLO");

}  // namespace baseband
