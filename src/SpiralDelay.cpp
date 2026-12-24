// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"
#include "osc_engine.hpp"

inline namespace baseband {


struct SpiralDelay : Module {
	enum ParamId { TIME_PARAM, SHIFT_PARAM, FB_PARAM, MIX_PARAM, PARAMS_LEN };
	enum InputId { IQ_INPUT, TIME_INPUT, SHIFT_INPUT, FB_INPUT, MIX_INPUT, CLOCK_INPUT, INPUTS_LEN };
	enum OutputId { IQ_OUTPUT, OUTPUTS_LEN };
	static constexpr double LONGEST = 4.0;  // seconds, by the clock; 2 by the knob
	iq::Spiral spiral;
	iq::ClockFollower clock;
	std::atomic<int> shownBeats{-1};  // -1 = no clock
	std::atomic<float> shownTime{0.3f}, shownShift{0.f};
	std::atomic<bool> wrap{false};
	struct ShiftQuantity : ParamQuantity {
		float getDisplayValue() override { float v = getValue(); return 20000.f * v * v * v; }
		void setDisplayValue(float d) override { setValue(std::cbrt(d / 20000.f)); }
	};
	static float place(float v) { return (v - std::log2(0.001f)) / (1.f - std::log2(0.001f)); }
	struct TimeQuantity : ParamQuantity {
		bool clocked() { return module && static_cast<SpiralDelay*>(module)->shownBeats >= 0; }
		std::string getDisplayValueString() override {
			return clocked() ? iq::Beats::name(iq::Beats::pick(place(getValue()), 0.f)) : ParamQuantity::getDisplayValueString();
		}
		std::string getUnit() override { return clocked() ? " of a clock beat" : ParamQuantity::getUnit(); }
	};
	SpiralDelay() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam<TimeQuantity>(TIME_PARAM, std::log2(0.001f), 1.f, std::log2(0.3f), "Time", " s", 2.f);
		configParam<ShiftQuantity>(SHIFT_PARAM, -1.f, 1.f, 0.5f, "Shift per repeat", " Hz");
		configParam(FB_PARAM, 0.f, 1.1f, 0.7f, "Feedback", "%", 0.f, 100.f);
		configParam(MIX_PARAM, 0.f, 1.f, 0.5f, "Dry / wet", "%", 0.f, 100.f);
		configInput(IQ_INPUT, "IQ");
		configInput(TIME_INPUT, "Time (1 octave/V; with a clock 1 step/V)");
		configInput(SHIFT_INPUT, "Shift per repeat (5 V = full range)");
		configInput(FB_INPUT, "Feedback (10 V = 100%)");
		configInput(MIX_INPUT, "Dry / wet (10 V = 100%)");
		configInput(CLOCK_INPUT, "Clock: Time becomes a part of the beat");
		configOutput(IQ_OUTPUT, "IQ");
		configBypass(IQ_INPUT, IQ_OUTPUT);
	}
	void onSampleRateChange(const SampleRateChangeEvent& e) override { spiral.configure(e.sampleRate, LONGEST); }
	void process(const ProcessArgs& args) override {
		if (spiral.fs != args.sampleRate) spiral.configure(args.sampleRate, LONGEST);
		float t = std::exp2(clamp(params[TIME_PARAM].getValue() + inputs[TIME_INPUT].getVoltage(), std::log2(0.001f), 1.f));
		int beats = -1;
		if (inputs[CLOCK_INPUT].isConnected()) {
			clock.step(inputs[CLOCK_INPUT].getVoltage(), args.sampleTime);
			if (clock.period > 0.0) {
				beats = iq::Beats::pick(place(params[TIME_PARAM].getValue()), inputs[TIME_INPUT].getVoltage());
				double d = clock.period * iq::Beats::value(beats);
				while (d > LONGEST) d *= 0.5;  // too long for the memory: still in time
				t = float(std::max(d, 0.001));
			}
		}
		else if (clock.since >= 0.0 || clock.period > 0.0 || clock.high) clock.reset();
		shownBeats.store(beats, std::memory_order_relaxed);
		float s = clamp(params[SHIFT_PARAM].getValue() + inputs[SHIFT_INPUT].getVoltage() / 5.f, -1.f, 1.f);
		s = 20000.f * s * s * s;
		float fb = clamp(params[FB_PARAM].getValue() + inputs[FB_INPUT].getVoltage() / 10.f, 0.f, 1.1f);
		float mix = clamp(params[MIX_PARAM].getValue() + inputs[MIX_INPUT].getVoltage() / 10.f, 0.f, 1.f);
		shownTime.store(t, std::memory_order_relaxed);
		shownShift.store(s, std::memory_order_relaxed);
		spiral.wrap = wrap.load(std::memory_order_relaxed);
		iq::Cx x = getIQ(inputs[IQ_INPUT]);
		if (!std::isfinite(x.i) || !std::isfinite(x.q)) x = iq::Cx();
		x = spiral.step(iq::Cx(x.i / FULL_SCALE, x.q / FULL_SCALE), t, s, fb, mix);
		setIQ(outputs[IQ_OUTPUT], iq::Cx(x.i * FULL_SCALE, x.q * FULL_SCALE));
	}
	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "wrap", json_boolean(wrap));
		return root;
	}
	void dataFromJson(json_t* root) override { wrap = json_is_true(json_object_get(root, "wrap")); }
};

struct SpiralWidget : ui2::Panel {
	SpiralWidget(SpiralDelay* m) {
		using namespace ui2;
		base(m, "Spiral", "Spiral");
		auto t = [=]() { return m ? m->shownTime.load() : 0.3f; };
		auto s = [=]() { return m ? m->shownShift.load() : 2500.f; };
		auto fb = [=]() { return m ? clamp(m->params[SpiralDelay::FB_PARAM].getValue() + m->inputs[SpiralDelay::FB_INPUT].getVoltage() / 10.f, 0.f, 1.1f) : 0.7f; };
		// Time goes right, frequency goes up, fading is loss per repeat. Shift up starts at the floor,
		// shift down starts at the ceiling, so the staircase always has the whole screen.
		graph(6, 24, 108, 92, [=](NVGcontext* vg, float w, float h) {
			float dx = clamp(t() * 40.f, 5.f, 40.f), v = s(), k = std::cbrt(std::fabs(v) / 20000.f);
			bool up = v > 0.f, wrap = m && m->wrap;
			float start = h / 2 + (up ? 1.f : -1.f) * (h / 2 - 11) * std::min(1.f, 4.f * k);
			float dy = (up ? -1.f : 1.f) * k * 26.f, a = 1.f, x = 8, y = start;
			line(vg, 0, start, w, start, GRID);
			for (int n = 0; n < 24 && x < w && a > 0.03f; n++) {
				if (y < -5.f || y > h + 5.f) {
					if (!wrap) break;  // left the band
					y += y < 0.f ? h + 10.f : -h - 10.f;
				}
				NVGcolor c = nvgTransRGBAf(TRACE, std::min(a, 1.f));
				line(vg, x, y - 5, x, y + 5, n ? c : PAPER, 2.5f);
				line(vg, x, y, x + dx, y + dy, nvgTransRGBAf(TRACE, 0.3f * std::min(a, 1.f)));
				x += dx;
				y += dy;
				if (n) a *= fb();
			}
		});
		static const char* names[4] = {"Time", "Shift", "Feedback", "Mix"};
		for (int n = 0; n < 4; n++) {
			float x = (n % 2) ? 88 : 32, y = (n < 2) ? 127 : 218;
			label(x, y, names[n]);
			knob(x - 13, y + 24, n);
			in(x + 15, y + 24, SIG_CV, SpiralDelay::TIME_INPUT + n);
			readout(x - 27, y + 43, 54, 15, [=]() {
				int b = n == 0 && m ? m->shownBeats.load() : -1;
				if (b >= 0) return t() < 1.f ? string::f("%s = %.0f", iq::Beats::name(b), t() * 1000.f) : string::f("%s = %.2f s", iq::Beats::name(b), t());
				if (n == 0) return t() < 1.f ? string::f("%.0f ms", t() * 1000.f) : string::f("%.2f s", t());
				if (n == 1) return std::fabs(s()) < 1000.f ? string::f("%+.1f Hz", s()) : string::f("%+.2f kHz", s() / 1000.f);
				return string::f("%.0f%%", 100.f * (n == 2 ? fb() : m ? m->params[SpiralDelay::MIX_PARAM].getValue() : 0.5f));
			}, 9);
		}
		rule(205);
		rule(296);
		label(24, 316, "IQ"); in(24, 337, SIG_IQ, SpiralDelay::IQ_INPUT);
		label(97, 316, "IQ"); out(97, 337, SIG_IQ, SpiralDelay::IQ_OUTPUT);
		label(60.5, 316, "Clock"); in(60.5, 337, SIG_GATE, SpiralDelay::CLOCK_INPUT);
	}
	void appendContextMenu(Menu* menu) override {
		SpiralDelay* m = getModule<SpiralDelay>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createBoolMenuItem("Repeats wrap around the edges of the band", "",
			[=]() { return m->wrap.load(); }, [=](bool v) { m->wrap = v; }));
	}
};
Model* modelSpiral = createModel<SpiralDelay, SpiralWidget>("Spiral");

}  // namespace baseband
