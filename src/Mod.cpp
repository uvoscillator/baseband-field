// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Small helpers. They speak kilohertz: 1 V = 30 kHz everywhere.
#include "ui.hpp"
#include "osc_engine.hpp"
#include "util_dsp.hpp"

inline namespace baseband {


static const float KHZ_PER_V = TUNE_HZ_PER_V / 1000.f;

/** Shows a cubic knob in real units. */
template <int MAX> struct CubicQuantity : ParamQuantity {
	float getDisplayValue() override { float v = getValue(); return MAX * v * v * v; }
	void setDisplayValue(float d) override { setValue(std::cbrt(d / MAX)); }
};

// ------------------------------------------------------------------ ORBIT
struct OrbitModule : KhzModule {
	enum ParamId { RATE_PARAM, SPAN_PARAM, SHAPE_PARAM, PARAMS_LEN };
	enum InputId { RATE_INPUT, SPAN_INPUT, RST_INPUT, INPUTS_LEN };
	enum OutputId { COS_OUTPUT, SIN_OUTPUT, IQ_OUTPUT, RND_OUTPUT, OUTPUTS_LEN };
	iq::Orbit orbit;
	dsp::SchmittTrigger rst;
	std::atomic<float> x{1.f}, y{0.f}, shape{0.f}, rate{0.f}, span{30.f};
	OrbitModule() {
		orbit.rng.s = freshSeed();
		orbit.b = orbit.rng.bi();
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam<CubicQuantity<20>>(RATE_PARAM, -1.f, 1.f, 0.3f, "Rate", " Hz");
		configParam<KhzQuantity>(SPAN_PARAM, 0.f, 150.f, 30.f, "Span", " kHz");
		configParam(SHAPE_PARAM, 0.f, 1.f, 0.f, "Petals", "%", 0.f, 100.f);
		configInput(RATE_INPUT, "Rate (5 V = full range)");
		configInput(SPAN_INPUT, "Span (10 V = 100%)");
		configInput(RST_INPUT, "Restart trigger");
		configOutput(COS_OUTPUT, "Cosine (30 kHz/V)");
		configOutput(SIN_OUTPUT, "Sine (30 kHz/V)");
		configOutput(IQ_OUTPUT, "Slow IQ, full scale");
		configOutput(RND_OUTPUT, "Smooth random (30 kHz/V)");
	}
	void process(const ProcessArgs& args) override {
		float r = clamp(params[RATE_PARAM].getValue() + inputs[RATE_INPUT].getVoltage() / 5.f, -1.f, 1.f);
		r = 20.f * r * r * r;
		float s = params[SPAN_PARAM].getValue();
		if (inputs[SPAN_INPUT].isConnected()) s *= clamp(inputs[SPAN_INPUT].getVoltage() / 10.f, 0.f, 1.f);
		if (rst.process(inputs[RST_INPUT].getVoltage(), 0.1f, 1.f)) orbit.reset();
		orbit.step(r, params[SHAPE_PARAM].getValue(), args.sampleTime);
		x = orbit.x; y = orbit.y; shape = params[SHAPE_PARAM].getValue(); rate = r; span = s;
		float v = s / KHZ_PER_V;
		outputs[COS_OUTPUT].setVoltage(v * orbit.x);
		outputs[SIN_OUTPUT].setVoltage(v * orbit.y);
		setIQ(outputs[IQ_OUTPUT], iq::Cx(orbit.x * FULL_SCALE, orbit.y * FULL_SCALE));
		outputs[RND_OUTPUT].setVoltage(v * orbit.rnd);
	}
};
struct OrbitWidget : ui2::Panel {
	OrbitWidget(OrbitModule* m) {
		using namespace ui2;
		base(m, "Orbit", "Orbit");
		graph(6, 24, 78, 78, [=](NVGcontext* vg, float w, float h) {
			float c = w / 2, r = w / 2 - 7;
			line(vg, 0, c, w, c, GRID);
			line(vg, c, 0, c, h, GRID);
			nvgBeginPath(vg);
			for (int n = 0; n <= 96; n++) {
				float px, py;
				iq::Orbit::curve(n / 96.f, m ? m->shape.load() : 0.f, px, py);
				if (n) nvgLineTo(vg, c + r * px, c - r * py); else nvgMoveTo(vg, c + r * px, c - r * py);
			}
			nvgStrokeColor(vg, nvgTransRGBAf(TRACE, 0.5f));
			nvgStrokeWidth(vg, 1.f);
			nvgStroke(vg);
			nvgBeginPath(vg);
			nvgCircle(vg, c + r * (m ? m->x.load() : 1.f), c - r * (m ? m->y.load() : 0.f), 3.2f);
			nvgFillColor(vg, PAPER);
			nvgFill(vg);
		});
		label(24, 114, "Rate"); knob(24, 135, OrbitModule::RATE_PARAM);
		label(66, 114, "Span"); knob(66, 135, OrbitModule::SPAN_PARAM);
		readout(4, 153, 40, 14, [=]() { float r = m ? m->rate.load() : 0.54f; return string::f(std::fabs(r) < 1.f ? "%+.3f" : "%+.2f", r); });
		readout(46, 153, 40, 14, [=]() { return string::f("%.1fk", m ? m->span.load() : 30.f); });
		in(24, 183, SIG_CV, OrbitModule::RATE_INPUT);
		in(66, 183, SIG_CV, OrbitModule::SPAN_INPUT);
		rule(200);
		label(24, 212, "Petals"); knob(24, 233, OrbitModule::SHAPE_PARAM);
		label(66, 212, "Restart"); in(66, 233, SIG_GATE, OrbitModule::RST_INPUT);
		rule(258);
		label(24, 271, "Cos"); out(24, 290, SIG_CV, OrbitModule::COS_OUTPUT);
		label(66, 271, "Sin"); out(66, 290, SIG_CV, OrbitModule::SIN_OUTPUT);
		label(24, 321, "Random"); out(24, 340, SIG_CV, OrbitModule::RND_OUTPUT);
		label(66, 321, "IQ"); out(66, 340, SIG_IQ, OrbitModule::IQ_OUTPUT);
	}
};
Model* modelOrbit = createModel<OrbitModule, OrbitWidget>("Orbit");

// ------------------------------------------------------------------ VCA
struct VcaModule : Module {
	enum ParamId { LEVEL_PARAM, PHASE_PARAM, CURVE_PARAM, PARAMS_LEN };
	enum InputId { MAIN_INPUT, LEVEL_INPUT, PHASE_INPUT, INPUTS_LEN };
	enum OutputId { MAIN_OUTPUT, OUTPUTS_LEN };
	std::atomic<float> shownGain{1.f}, shownPhase{0.f};
	VcaModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam(LEVEL_PARAM, 0.f, 2.f, 1.f, "Level", "%", 0.f, 100.f);
		configParam(PHASE_PARAM, -0.5f, 0.5f, 0.f, "Phase (IQ only)", " deg", 0.f, 360.f);
		configSwitch(CURVE_PARAM, 0.f, 1.f, 0.f, "Response", {"Linear", "Decibels"});
		configInput(MAIN_INPUT, "IQ or audio (poly)");
		configInput(LEVEL_INPUT, "Level (0-10 V, poly)");
		configInput(PHASE_INPUT, "Phase (10 V = one turn)");
		configOutput(MAIN_OUTPUT, "Same kind of signal as the input");
		configBypass(MAIN_INPUT, MAIN_OUTPUT);
	}
	float curve(float v) {
		v = clamp(v / 10.f, 0.f, 1.f);
		return params[CURVE_PARAM].getValue() < 0.5f ? v : v <= 0.f ? 0.f : std::pow(10.f, 3.f * (v - 1.f)) * std::min(1.f, v * 20.f);
	}
	void process(const ProcessArgs& args) override {
		int ch = std::max(1, inputs[MAIN_INPUT].getChannels());
		float k = params[LEVEL_PARAM].getValue();
		bool cv = inputs[LEVEL_INPUT].isConnected();
		outputs[MAIN_OUTPUT].setChannels(ch);
		float turn = params[PHASE_PARAM].getValue() + inputs[PHASE_INPUT].getVoltage() / 10.f;
		if (ch == 2) {  // two channels are always an IQ pair here: one gain, one rotation
			float g = k * (cv ? curve(inputs[LEVEL_INPUT].getVoltage()) : 1.f), c, s;
			iq::fastCis(turn - std::floor(turn + 0.5f), c, s);
			iq::Cx x = iq::mul(getIQ(inputs[MAIN_INPUT]), iq::Cx(g * c, g * s));
			setIQ(outputs[MAIN_OUTPUT], x);
			shownGain = g;
		}
		else for (int n = 0; n < ch; n++) {
			float g = k * (cv ? curve(inputs[LEVEL_INPUT].getPolyVoltage(n)) : 1.f);
			outputs[MAIN_OUTPUT].setVoltage(g * inputs[MAIN_INPUT].getVoltage(n), n);
			if (n == 0) shownGain = g;
		}
		shownPhase = turn;
	}
};
struct VcaWidget : ui2::Panel {
	VcaWidget(VcaModule* m) {
		using namespace ui2;
		base(m, "VCA", "VCA");
		graph(6, 24, 63, 63, [=](NVGcontext* vg, float w, float h) {
			float c = w / 2, r = w / 2 - 4, g = m ? m->shownGain.load() : 1.f, a = 2 * M_PI * (m ? m->shownPhase.load() : 0.f);
			line(vg, 0, c, w, c, GRID);
			line(vg, c, 0, c, h, GRID);
			nvgBeginPath(vg);
			nvgCircle(vg, c, c, r / 2);
			nvgStrokeColor(vg, GRID);
			nvgStroke(vg);
			line(vg, c, c, c + 0.5f * r * g * std::cos(a), c - 0.5f * r * g * std::sin(a), TRACE, 2.f);
		});
		label(37.5f, 99, "Level"); knob(37.5f, 122, VcaModule::LEVEL_PARAM, 34);
		readout(15, 143, 45, 14, [=]() { float g = m ? m->shownGain.load() : 1.f; return g < 1e-4f ? std::string("-inf") : string::f("%.1f dB", 20.f * std::log10(g)); });
		segments(6, 164, 63, 17, VcaModule::CURVE_PARAM, {"Lin", "dB"}, 2);
		label(37.5f, 198, "Phase"); knob(37.5f, 219, VcaModule::PHASE_PARAM);
		rule(242);
		label(20, 254, "Level"); in(20, 272, SIG_CV, VcaModule::LEVEL_INPUT);
		label(55, 254, "Phase"); in(55, 272, SIG_CV, VcaModule::PHASE_INPUT);
		rule(294);
		label(20, 312, "In"); in(20, 332, SIG_IQ, VcaModule::MAIN_INPUT);
		label(55, 312, "Out"); out(55, 332, SIG_IQ, VcaModule::MAIN_OUTPUT);
		wire(31, 332, 44, 332);
	}
};
Model* modelVCA = createModel<VcaModule, VcaWidget>("VCA");

// ------------------------------------------------------------------ GLIDE
struct GlideModule : Module {
	enum ParamId { UP_PARAM, DOWN_PARAM, MODE_PARAM, DRIFT_PARAM, PARAMS_LEN };
	enum InputId { MAIN_INPUT, INPUTS_LEN };
	enum OutputId { MAIN_OUTPUT, MOVE_OUTPUT, OUTPUTS_LEN };
	iq::Glide glide[16];
	iq::Drift drift[16];
	bool first = true;
	std::atomic<float> shown{0.f};
	std::atomic<bool> moving{false};
	GlideModule() {
		for (int n = 0; n < 16; n++) drift[n].rng.s = freshSeed();
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam(UP_PARAM, -1.f, 5.f, 2.f, "Speed up", " kHz/s", 10.f);
		configParam(DOWN_PARAM, -1.f, 5.f, 2.f, "Speed down", " kHz/s", 10.f);
		configSwitch(MODE_PARAM, 0.f, 1.f, 0.f, "Movement", {"Even", "Soft landing"});
		configParam(DRIFT_PARAM, 0.f, 1.f, 0.f, "Drift of an old oscillator", " kHz", 0.f, 5.f);
		configInput(MAIN_INPUT, "Frequency (30 kHz/V, poly)");
		configOutput(MAIN_OUTPUT, "Frequency (30 kHz/V, poly)");
		configOutput(MOVE_OUTPUT, "Moving gate");
		configBypass(MAIN_INPUT, MAIN_OUTPUT);
	}
	void process(const ProcessArgs& args) override {
		int ch = std::max(1, inputs[MAIN_INPUT].getChannels());
		float up = std::pow(10.f, params[UP_PARAM].getValue()), down = std::pow(10.f, params[DOWN_PARAM].getValue());
		bool soft = params[MODE_PARAM].getValue() > 0.5f, any = false;
		float d = 5.f * params[DRIFT_PARAM].getValue();
		outputs[MAIN_OUTPUT].setChannels(ch);
		for (int n = 0; n < ch; n++) {
			float x = inputs[MAIN_INPUT].getVoltage(n) * KHZ_PER_V;
			if (first) glide[n].y = x;
			any |= glide[n].step(x, up, down, soft, args.sampleTime);
			float y = glide[n].y + d * drift[n].step(args.sampleTime);
			outputs[MAIN_OUTPUT].setVoltage(y / KHZ_PER_V, n);
			if (n == 0) shown = y;
		}
		first = false;
		moving = any;
		outputs[MOVE_OUTPUT].setVoltage(any ? 10.f : 0.f);
	}
};
struct GlideWidget : ui2::Panel {
	GlideWidget(GlideModule* m) {
		using namespace ui2;
		base(m, "Glide", "Glide");
		readout(5, 24, 65, 18, [=]() { return string::f("%+.2fk", m ? m->shown.load() : 0.f); }, 11);
		segments(6, 47, 63, 17, GlideModule::MODE_PARAM, {"Even", "Soft"}, 2);
		auto speed = [=](int id) { return [=]() { float v = std::pow(10.f, m ? m->params[id].getValue() : 2.f); return v < 1000.f ? string::f(v < 10.f ? "%.1fk/s" : "%.0fk/s", v) : string::f("%.1fM/s", v / 1000.f); }; };
		label(37.5f, 80, "Up"); knob(37.5f, 101, GlideModule::UP_PARAM);
		readout(12, 119, 51, 14, speed(GlideModule::UP_PARAM));
		label(37.5f, 147, "Down"); knob(37.5f, 168, GlideModule::DOWN_PARAM);
		readout(12, 186, 51, 14, speed(GlideModule::DOWN_PARAM));
		label(37.5f, 214, "Drift"); knob(37.5f, 235, GlideModule::DRIFT_PARAM);
		rule(260);
		label(55, 272, "Moving"); out(55, 291, SIG_GATE, GlideModule::MOVE_OUTPUT);
		led(26, 291, [=]() { return m && m->moving; });
		label(20, 321, "In"); in(20, 340, SIG_CV, GlideModule::MAIN_INPUT);
		label(55, 321, "Out"); out(55, 340, SIG_CV, GlideModule::MAIN_OUTPUT);
	}
};
Model* modelGlide = createModel<GlideModule, GlideWidget>("Glide");

// ------------------------------------------------------------------ ENV
struct EnvModule : KhzModule {
	enum ParamId { A_PARAM, D_PARAM, S_PARAM, R_PARAM, SWEEP_PARAM, PARAMS_LEN };
	enum InputId { GATE_INPUT, RETRIG_INPUT, INPUTS_LEN };
	enum OutputId { ENV_OUTPUT, SWEEP_OUTPUT, END_OUTPUT, OUTPUTS_LEN };
	iq::Adsr env;
	dsp::SchmittTrigger retrig;
	dsp::PulseGenerator endPulse;
	std::atomic<float> shown{0.f};
	EnvModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam(A_PARAM, -3.f, 1.f, -2.f, "Attack", " s", 10.f);
		configParam(D_PARAM, -3.f, 1.f, -0.5f, "Decay", " s", 10.f);
		configParam(S_PARAM, 0.f, 1.f, 0.7f, "Sustain", "%", 0.f, 100.f);
		configParam(R_PARAM, -3.f, 1.f, -0.3f, "Release", " s", 10.f);
		configParam<KhzQuantity>(SWEEP_PARAM, -150.f, 150.f, 20.f, "Sweep", " kHz");
		configInput(GATE_INPUT, "Gate");
		configInput(RETRIG_INPUT, "Retrigger");
		configOutput(ENV_OUTPUT, "Envelope (0-10 V)");
		configOutput(SWEEP_OUTPUT, "Sweep (30 kHz/V)");
		configOutput(END_OUTPUT, "End trigger");
	}
	void process(const ProcessArgs& args) override {
		auto t = [&](int id) { return std::pow(10.f, params[id].getValue()); };
		if (env.ended) { endPulse.trigger(1e-3f); env.ended = false; }
		float v = env.step(inputs[GATE_INPUT].getVoltage() >= 1.f, retrig.process(inputs[RETRIG_INPUT].getVoltage(), 0.1f, 1.f),
			t(A_PARAM), t(D_PARAM), params[S_PARAM].getValue(), t(R_PARAM), args.sampleTime);
		shown = v;
		outputs[ENV_OUTPUT].setVoltage(10.f * v);
		outputs[SWEEP_OUTPUT].setVoltage(v * params[SWEEP_PARAM].getValue() / KHZ_PER_V);
		outputs[END_OUTPUT].setVoltage(endPulse.process(args.sampleTime) ? 10.f : 0.f);
	}
};
struct EnvWidget : ui2::Panel {
	EnvWidget(EnvModule* m) {
		using namespace ui2;
		base(m, "Env", "Envelope");
		graph(6, 24, 93, 58, [=](NVGcontext* vg, float w, float h) {
			auto v = [=](int id, float d) { return m ? m->params[id].getValue() : d; };
			float a = 3 + 6 * (v(0, -2) + 3), d = 3 + 6 * (v(1, -.5f) + 3), r = 3 + 6 * (v(3, -.3f) + 3), s = v(2, .7f), b = h - 5, t = b - (h - 12) * s;
			nvgBeginPath(vg);
			nvgMoveTo(vg, 4, b); nvgLineTo(vg, 4 + a, 7); nvgLineTo(vg, 4 + a + d, t); nvgLineTo(vg, w - 5 - r, t); nvgLineTo(vg, w - 5, b);
			nvgStrokeColor(vg, TRACE);
			nvgStrokeWidth(vg, 1.4f);
			nvgStroke(vg);
			float y = b - (h - 12) * (m ? m->shown.load() : 0.f);
			line(vg, 0, y, w, y, nvgTransRGBAf(SIG_CV, 0.8f));
		});
		static const char* names[4] = {"Attack", "Decay", "Sustain", "Release"};
		for (int n = 0; n < 4; n++) {
			float x = n % 2 ? 77 : 28, y = 95 + 58 * (n / 2);
			label(x, y, names[n]);
			knob(x, y + 20, n);
			readout(x - 20, y + 36, 40, 14, [=]() {
				float v = m ? m->params[n].getValue() : 0.f;
				if (n == 2) return string::f("%.0f%%", 100.f * v);
				v = std::pow(10.f, v);
				return v < 1.f ? string::f("%.0f ms", 1000.f * v) : string::f("%.1f s", v);
			}, 9);
		}
		rule(210);
		label(28, 222, "Sweep"); knob(28, 243, EnvModule::SWEEP_PARAM);
		readout(48, 236, 51, 14, [=]() { return string::f("%+.1fk", m ? m->params[EnvModule::SWEEP_PARAM].getValue() : 20.f); });
		rule(266);
		label(20, 278, "Gate"); in(20, 296, SIG_GATE, EnvModule::GATE_INPUT);
		label(52.5f, 278, "Retrig"); in(52.5f, 296, SIG_GATE, EnvModule::RETRIG_INPUT);
		label(85, 278, "End"); out(85, 296, SIG_GATE, EnvModule::END_OUTPUT);
		label(28, 325, "Env"); out(28, 344, SIG_CV, EnvModule::ENV_OUTPUT);
		label(77, 325, "Sweep"); out(77, 344, SIG_CV, EnvModule::SWEEP_OUTPUT);
	}
};
Model* modelEnv = createModel<EnvModule, EnvWidget>("Env");

// ------------------------------------------------------------------ CAL
struct CalModule : KhzModule {
	enum ParamId { GAIN_PARAM, OFFSET_PARAM, GRID_PARAM, PARAMS_LEN };
	enum InputId { MAIN_INPUT, INPUTS_LEN };
	enum OutputId { MAIN_OUTPUT, OUTPUTS_LEN };
	std::atomic<float> shown{0.f};
	CalModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam(GAIN_PARAM, -2.f, 2.f, 1.f, "Scale", "x");
		configParam<KhzQuantity>(OFFSET_PARAM, -150.f, 150.f, 0.f, "Offset", " kHz");
		configSwitch(GRID_PARAM, 0.f, 5.f, 0.f, "Grid", {"Off", "1 kHz", "5 kHz", "9 kHz", "10 kHz", "12.5 kHz"});
		configInput(MAIN_INPUT, "Frequency (30 kHz/V, poly)");
		configOutput(MAIN_OUTPUT, "Frequency (30 kHz/V, poly)");
		configBypass(MAIN_INPUT, MAIN_OUTPUT);
	}
	void process(const ProcessArgs& args) override {
		int ch = std::max(1, inputs[MAIN_INPUT].getChannels());
		outputs[MAIN_OUTPUT].setChannels(ch);
		for (int n = 0; n < ch; n++) {
			float k = inputs[MAIN_INPUT].getVoltage(n) * KHZ_PER_V * params[GAIN_PARAM].getValue() + params[OFFSET_PARAM].getValue();
			k = iq::toGrid(k, int(std::round(params[GRID_PARAM].getValue())));
			outputs[MAIN_OUTPUT].setVoltage(k / KHZ_PER_V, n);
			if (n == 0) shown = k;
		}
	}
};
struct CalWidget : ui2::Panel {
	CalWidget(CalModule* m) {
		using namespace ui2;
		base(m, "Cal", "Cal");
		readout(4, 24, 52, 18, [=]() { return string::f("%+.1fk", m ? m->shown.load() : 0.f); }, 10.5f);
		label(30, 60, "Scale"); knob(30, 81, CalModule::GAIN_PARAM);
		readout(8, 99, 44, 14, [=]() { return string::f("x%.2f", m ? m->params[CalModule::GAIN_PARAM].getValue() : 1.f); });
		label(30, 130, "Offset"); knob(30, 151, CalModule::OFFSET_PARAM);
		readout(8, 169, 44, 14, [=]() { return string::f("%+.1fk", m ? m->params[CalModule::OFFSET_PARAM].getValue() : 0.f); });
		label(30, 200, "Grid, kHz");
		segments(5, 208, 50, 54, CalModule::GRID_PARAM, {"off", "1", "5", "9", "10", "12.5"}, 2)->fontSize = 9;
		rule(272);
		label(30, 283, "In"); in(30, 301, SIG_CV, CalModule::MAIN_INPUT);
		label(30, 326, "Out"); out(30, 345, SIG_CV, CalModule::MAIN_OUTPUT);
	}
};
Model* modelCal = createModel<CalModule, CalWidget>("Cal");

}  // namespace baseband
