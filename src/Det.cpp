// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"

inline namespace baseband {


struct Det : Module {
	enum ParamId { MODE_PARAM, BW_PARAM, SQL_PARAM, VOL_PARAM, SHIFT_PARAM, LOW_PARAM, HIGH_PARAM, PARAMS_LEN };
	enum InputId { IQ_INPUT, MODE_INPUT, BW_INPUT, SHIFT_INPUT, LOW_INPUT, HIGH_INPUT, SQL_INPUT, VOL_INPUT, INPUTS_LEN };
	enum OutputId { WIN_OUTPUT, ENV_OUTPUT, GATE_OUTPUT, AUDIO_OUTPUT, OUTPUTS_LEN };
	enum LightId { OPEN_LIGHT, LIGHTS_LEN };
	iq::Detector det;
	int divider = 0;
	float bw = 10000.f, shift = 0.f, low = 20.f, high = 15000.f, sql = -60.f, vol = 1.f;
	float last[6] = {-1.f};
	std::atomic<int> shownMode{0};
	std::atomic<float> shown[6];  // width, shift, low, high, squelch, volume with CV
	std::atomic<float> shownDb{-120.f};

	Det() {
		for (auto& v : shown) v = 0.f;
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configSwitch(MODE_PARAM, 0.f, 3.f, 0.f, "Mode", {"AM", "FM", "USB", "LSB"});
		configParam(BW_PARAM, 0.f, 2.f, 1.f, "Window width", " kHz", 10.f, 1.f);
		configParam(SQL_PARAM, -80.f, 0.f, -60.f, "Squelch (fully left = always open)", " dB");
		configParam(VOL_PARAM, 0.f, 2.f, 1.f, "Volume", "%", 0.f, 100.f);
		configParam(SHIFT_PARAM, -20.f, 20.f, 0.f, "Window shift", " kHz");
		configParam(LOW_PARAM, std::log2(20.f), std::log2(5000.f), std::log2(20.f), "Low cut of the sound", " Hz", 2.f);
		configParam(HIGH_PARAM, std::log2(200.f), std::log2(15000.f), std::log2(15000.f), "High cut of the sound", " Hz", 2.f);
		configInput(IQ_INPUT, "IQ");
		configInput(MODE_INPUT, "Mode (1 V per mode)");
		configInput(BW_INPUT, "Window width (1 octave/V)");
		configInput(SHIFT_INPUT, "Window shift (30 kHz/V)");
		configInput(LOW_INPUT, "Low cut (1 octave/V)");
		configInput(HIGH_INPUT, "High cut (1 octave/V)");
		configInput(SQL_INPUT, "Squelch (8 dB/V, same scale as Level)");
		configInput(VOL_INPUT, "Volume (0-10 V)");
		configOutput(WIN_OUTPUT, "Window: filtered IQ");
		configOutput(ENV_OUTPUT, "Level in the window (0-10 V = -80..0 dB)");
		configOutput(GATE_OUTPUT, "Station present gate");
		configOutput(AUDIO_OUTPUT, "Audio");
	}
	void readControls(float fs) {
		int mode = clamp(int(std::round(params[MODE_PARAM].getValue() + inputs[MODE_INPUT].getVoltage())), 0, 3);
		bw = clamp(1000.f * std::pow(10.f, params[BW_PARAM].getValue()) * std::exp2(inputs[BW_INPUT].getVoltage()), 100.f, 200000.f);
		shift = clamp(params[SHIFT_PARAM].getValue() * 1000.f + inputs[SHIFT_INPUT].getVoltage() * TUNE_HZ_PER_V, -0.5f * fs, 0.5f * fs);
		low = std::exp2(clamp(params[LOW_PARAM].getValue() + inputs[LOW_INPUT].getVoltage(), std::log2(20.f), std::log2(15000.f)));
		high = std::exp2(clamp(params[HIGH_PARAM].getValue() + inputs[HIGH_INPUT].getVoltage(), std::log2(50.f), std::log2(15000.f)));
		sql = clamp(params[SQL_PARAM].getValue() + 8.f * inputs[SQL_INPUT].getVoltage(), -80.f, 0.f);
		vol = params[VOL_PARAM].getValue() * (inputs[VOL_INPUT].isConnected() ? clamp(inputs[VOL_INPUT].getVoltage() / 10.f, 0.f, 1.f) : 1.f);
		float now[6] = {float(mode), bw, shift, low, high, fs};
		if (memcmp(now, last, sizeof now)) {
			memcpy(last, now, sizeof now);
			det.configure(iq::Detector::Mode(mode), bw, fs, shift, low, high);
		}
		shownMode = mode;
		float all[6] = {bw, shift, low, high, sql, vol};
		for (int n = 0; n < 6; n++) shown[n].store(all[n], std::memory_order_relaxed);
	}
	void process(const ProcessArgs& args) override {
		if (--divider <= 0) { divider = 16; readControls(args.sampleRate); }
		iq::Cx x = getIQ(inputs[IQ_INPUT]);
		if (!std::isfinite(x.i) || !std::isfinite(x.q)) x = iq::Cx();
		det.step(iq::Cx(x.i / FULL_SCALE, x.q / FULL_SCALE), sql <= -79.9f ? -200.f : sql);
		shownDb.store(det.levelDb, std::memory_order_relaxed);
		setIQ(outputs[WIN_OUTPUT], iq::Cx(det.window.i * FULL_SCALE, det.window.q * FULL_SCALE));
		outputs[ENV_OUTPUT].setVoltage(clamp((det.levelDb + 80.f) / 8.f, 0.f, 10.f));
		outputs[GATE_OUTPUT].setVoltage(det.open ? 10.f : 0.f);
		outputs[AUDIO_OUTPUT].setVoltage(clamp(det.audio * FULL_SCALE * vol, -10.f, 10.f));
		lights[OPEN_LIGHT].setBrightness(det.open);
	}
};

struct DetWidget : ui2::Panel {
	DetWidget(Det* m) {
		using namespace ui2;
		base(m, "Det", "Detector");
		segments(6, 23, 108, 16, Det::MODE_PARAM, {"AM", "FM", "USB", "LSB"}, 4)->shown = [=]() { return m ? m->shownMode.load() : 0; };
		auto v = [=](int n) {
			static const float def[6] = {10000.f, 0.f, 20.f, 15000.f, -60.f, 1.f};
			return m ? m->shown[n].load() : def[n];
		};
		// window around the tuned frequency, level inside it, squelch line
		graph(6, 42, 108, 56, [=](NVGcontext* vg, float w, float h) {
			int mode = m ? m->shownMode.load() : 0;
			float db = m ? m->shownDb.load() : -20.f, bw = v(0), sh = v(1);
			auto y = [&](float d) { return 5 + (h - 12) * clamp(-d / 80.f, 0.f, 1.f); };
			// signed logarithm: 200 Hz and 100 kHz fit on one screen
			auto x = [&](float f) { return w / 2 + (f < 0 ? -1.f : 1.f) * std::log2(1.f + std::fabs(f) / 1000.f) / std::log2(101.f) * (w / 2 - 6); };
			float lo = -0.5f * bw, hi = 0.5f * bw;
			if (mode == 2) { lo = 150.f; hi = bw + 150.f; }
			if (mode == 3) { hi = -150.f; lo = -bw - 150.f; }
			float x0 = x(lo + sh), x1 = std::max(x(hi + sh), x0 + 2.f);
			bool open = m ? m->det.open : true;
			ui2::box(vg, x0, y(db), x1 - x0, h - 7 - y(db), open ? nvgRGBA(0x6f, 0xf0, 0xd8, 0x70) : nvgRGBA(0x9a, 0xa8, 0xac, 0x50));
			nvgBeginPath(vg);
			nvgMoveTo(vg, 0, h - 7); nvgLineTo(vg, x0 - 2, h - 7); nvgLineTo(vg, x0, 5); nvgLineTo(vg, x1, 5); nvgLineTo(vg, x1 + 2, h - 7); nvgLineTo(vg, w, h - 7);
			nvgStrokeColor(vg, TRACE);
			nvgStrokeWidth(vg, 1.3f);
			nvgStroke(vg);
			line(vg, w / 2, h - 7, w / 2, h - 1, PAPER);
			line(vg, 0, y(v(4)), w, y(v(4)), SIG_CV);
		});
		static const char* names[6] = {"Width", "Shift", "Squelch", "Low cut", "High cut", "Volume"};
		static const int ids[6] = {Det::BW_PARAM, Det::SHIFT_PARAM, Det::SQL_PARAM, Det::LOW_PARAM, Det::HIGH_PARAM, Det::VOL_PARAM};
		static const int ins[6] = {Det::BW_INPUT, Det::SHIFT_INPUT, Det::SQL_INPUT, Det::LOW_INPUT, Det::HIGH_INPUT, Det::VOL_INPUT};
		static const int val[6] = {0, 1, 4, 2, 3, 5};
		for (int n = 0; n < 6; n++) {
			float x = 22 + 38 * (n % 3), y = 107 + 76 * (n / 3);
			label(x, y, names[n], 9);
			knob(x, y + 19, ids[n], 26);
			readout(x - 18, y + 33, 36, 13, [=]() {
				float f = v(val[n]);
				if (n == 1) return string::f("%+.1fk", f / 1000.f);
				if (n == 2) return f <= -79.9f ? std::string("off") : string::f("%.0f dB", f);
				if (n == 3 && f <= 20.5f) return std::string("off");
				if (n == 4 && f >= 14900.f) return std::string("off");
				if (n == 5) return string::f("%.0f%%", 100.f * f);
				return hz(f);
			}, 9);
			in(x, y + 58, SIG_CV, ins[n]);
		}
		rule(254);
		label(22, 264, "IQ", 9); in(22, 281, SIG_IQ, Det::IQ_INPUT);
		label(60, 264, "Mode", 9); in(60, 281, SIG_CV, Det::MODE_INPUT);
		label(98, 264, "Window", 9); out(98, 281, SIG_IQ, Det::WIN_OUTPUT);
		rule(300);
		label(22, 312, "Level", 9); out(22, 330, SIG_CV, Det::ENV_OUTPUT);
		label(60, 312, "Gate", 9); out(60, 330, SIG_GATE, Det::GATE_OUTPUT);
		led(60, 350, [=]() { return m && m->det.open; });
		label(98, 312, "Audio", 9); out(98, 330, SIG_AUDIO, Det::AUDIO_OUTPUT);
	}
};
Model* modelDet = createModel<Det, DetWidget>("Det");

}  // namespace baseband
