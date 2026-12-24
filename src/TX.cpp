// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"
#include "osc_engine.hpp"

inline namespace baseband {


struct TX : KhzModule {
	enum ParamId { FREQ_PARAM, FINE_PARAM, MODE_PARAM, DEPTH_PARAM, BAND_PARAM, SPREAD_PARAM, LEVEL_PARAM, PARAMS_LEN };
	enum InputId { AUDIO_INPUT, FREQ_INPUT, LEVEL_INPUT, IQ_INPUT, INPUTS_LEN };
	enum OutputId { IQ_OUTPUT, OUTPUTS_LEN };
	iq::Transmitter tx[16];
	float lastBand = -1.f, lastRate = -1.f;
	std::atomic<float> shown{0.f};
	std::atomic<int> stations{1};

	TX() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam<KhzQuantity>(FREQ_PARAM, -150.f, 150.f, 0.f, "Frequency", " kHz");
		configParam(FINE_PARAM, -2.f, 2.f, 0.f, "Fine", " kHz");
		configSwitch(MODE_PARAM, 0.f, 3.f, 0.f, "Mode", {"AM", "FM", "USB", "LSB"});
		configParam(DEPTH_PARAM, 0.f, 1.f, 0.8f, "Modulation depth", "%", 0.f, 100.f);
		configParam(BAND_PARAM, 0.f, std::log10(15.f), std::log10(4.f), "Audio bandwidth", " kHz", 10.f);
		configParam(SPREAD_PARAM, -40.f, 40.f, 12.f, "Spacing of poly stations", " kHz");
		configParam(LEVEL_PARAM, 0.f, 1.f, 0.5f, "Level", "%", 0.f, 100.f);
		configInput(AUDIO_INPUT, "Audio (each poly channel is a station)");
		configInput(FREQ_INPUT, "Frequency (30 kHz/V, poly)");
		configInput(LEVEL_INPUT, "Level (0-10 V, poly)");
		configInput(IQ_INPUT, "IQ chain");
		configOutput(IQ_OUTPUT, "IQ");
		configBypass(IQ_INPUT, IQ_OUTPUT);
	}
	void process(const ProcessArgs& args) override {
		float band = params[BAND_PARAM].getValue();
		if (band != lastBand || args.sampleRate != lastRate) {
			lastBand = band; lastRate = args.sampleRate;
			for (auto& t : tx) t.configure(1000.f * std::pow(10.f, band), args.sampleRate);
		}
		int ch = std::max({1, inputs[AUDIO_INPUT].getChannels(), inputs[FREQ_INPUT].getChannels()});
		int mode = int(std::round(params[MODE_PARAM].getValue()));
		float base = (params[FREQ_PARAM].getValue() + params[FINE_PARAM].getValue()) * 1000.f;
		float spread = params[SPREAD_PARAM].getValue() * 1000.f, depth = params[DEPTH_PARAM].getValue();
		float gain = 2.f * params[LEVEL_PARAM].getValue() * FULL_SCALE;
		bool vca = inputs[LEVEL_INPUT].isConnected();
		iq::Cx sum = getIQ(inputs[IQ_INPUT]);
		for (int c = 0; c < ch; c++) {
			float hz = base + spread * c + inputs[FREQ_INPUT].getPolyVoltage(c) * TUNE_HZ_PER_V;
			if (c == 0) shown.store(hz, std::memory_order_relaxed);
			float a = clamp(inputs[AUDIO_INPUT].getPolyVoltage(c) / 5.f, -2.f, 2.f);
			iq::Cx x = tx[c].step(a, mode, hz, depth);
			if (std::fabs(hz) > 0.49f * args.sampleRate) continue;
			float g = gain * (vca ? clamp(inputs[LEVEL_INPUT].getPolyVoltage(c) / 10.f, 0.f, 1.f) : 1.f);
			sum.i += g * x.i;
			sum.q += g * x.q;
		}
		stations.store(ch, std::memory_order_relaxed);
		setIQ(outputs[IQ_OUTPUT], sum);
	}
};

struct TXWidget : ui2::Panel {
	TXWidget(TX* m) {
		using namespace ui2;
		base(m, "TX", "Transmitter");
		segments(6, 24, 123, 17, TX::MODE_PARAM, {"AM", "FM", "USB", "LSB"}, 4);
		auto f = [=]() { return m ? m->shown.load() : 60000.f; };
		readout(6, 46, 82, 18, [=]() { return khz(f()); }, 11);
		readout(91, 46, 38, 18, [=]() { int n = m ? m->stations.load() : 1; return string::f("%d st.", n); });
		graph(6, 68, 123, 52, [=](NVGcontext* vg, float w, float h) {
			int mode = m ? int(std::round(m->params[TX::MODE_PARAM].getValue())) : 0, n = m ? m->stations.load() : 1;
			float spread = m ? m->params[TX::SPREAD_PARAM].getValue() : 0.f, depth = m ? m->params[TX::DEPTH_PARAM].getValue() : 0.8f;
			float e = m ? edgeKhz() : 160.f;
			ruler(vg, w, h, 1e9f, e);
			for (int k = 0; k < n; k++) {
				float c = w / 2 + (f() / 1000.f + spread * k) / e * w / 2, y = h - 6, t = 8, s = 7;
				if (c < -10 || c > w + 10) continue;
				nvgBeginPath(vg);
				if (mode != 3) { nvgMoveTo(vg, c, y); nvgLineTo(vg, c, y - 22 * depth); nvgLineTo(vg, c + s, y - 12 * depth); nvgLineTo(vg, c + s, y); }
				if (mode != 2) { nvgMoveTo(vg, c, y); nvgLineTo(vg, c, y - 22 * depth); nvgLineTo(vg, c - s, y - 12 * depth); nvgLineTo(vg, c - s, y); }
				nvgFillColor(vg, nvgRGBA(0x6f, 0xf0, 0xd8, 0x80));
				nvgFill(vg);
				if (mode < 2) line(vg, c, y, c, t, TRACE, 1.8f);
			}
		});
		label(38, 132, "Frequency"); knob(38, 160, TX::FREQ_PARAM, 44);
		label(97, 132, "Fine"); knob(97, 156, TX::FINE_PARAM);
		rule(190);
		static const char* names[4] = {"Depth", "Band", "Spread", "Level"};
		static const int ids[4] = {TX::DEPTH_PARAM, TX::BAND_PARAM, TX::SPREAD_PARAM, TX::LEVEL_PARAM};
		for (int n = 0; n < 4; n++) {
			float x = 19.5f + 32 * n;
			label(x, 201, names[n]);
			knob(x, 222, ids[n], 27);
			readout(x - 15, 240, 30, 14, [=]() {
				float v = m ? m->params[ids[n]].getValue() : 0.5f;
				return n == 1 ? string::f("%.1fk", std::pow(10.f, v)) : n == 2 ? string::f("%+.0fk", v) : string::f("%.0f%%", 100.f * v);
			}, 9);
		}
		rule(264);
		label(24, 277, "Audio"); in(24, 295, SIG_AUDIO, TX::AUDIO_INPUT);
		label(67.5f, 277, "Freq"); in(67.5f, 295, SIG_CV, TX::FREQ_INPUT);
		label(111, 277, "Level"); in(111, 295, SIG_CV, TX::LEVEL_INPUT);
		rule(316);
		label(24, 329, "IQ in"); in(24, 348, SIG_IQ, TX::IQ_INPUT);
		label(111, 329, "IQ out"); out(111, 348, SIG_IQ, TX::IQ_OUTPUT);
		wire(35, 348, 100, 348);
	}
};
Model* modelTX = createModel<TX, TXWidget>("TX");

}  // namespace baseband
