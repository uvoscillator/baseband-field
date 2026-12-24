// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Finding, remembering, holding and looking.
#include "ui.hpp"
#include "util_dsp.hpp"

inline namespace baseband {


static const float KHZ_PER_V = TUNE_HZ_PER_V / 1000.f;

// ------------------------------------------------------------------ SCAN
struct ScanModule : KhzModule {
	enum ParamId { MODE_PARAM, FROM_PARAM, TO_PARAM, SPEED_PARAM, HOLD_PARAM, RUN_PARAM, PARAMS_LEN };
	enum InputId { GATE_INPUT, SKIP_INPUT, RUN_INPUT, INPUTS_LEN };
	enum OutputId { TUNE_OUTPUT, HOLD_OUTPUT, FOUND_OUTPUT, OUTPUTS_LEN };
	iq::Scanner scan;
	dsp::SchmittTrigger skip;
	dsp::PulseGenerator found;
	std::atomic<float> shown{-150.f};
	std::atomic<bool> holding{false};
	static const int MARKS = 48;
	std::atomic<float> marks[MARKS];
	int mark = 0;
	ScanModule() {
		scan.rng.s = freshSeed();
		for (auto& k : marks) k = NAN_KHZ;
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configSwitch(MODE_PARAM, 0.f, 2.f, 0.f, "Path", {"One way", "There and back", "Random jumps"});
		configParam<KhzQuantity>(FROM_PARAM, -150.f, 150.f, -150.f, "From", " kHz");
		configParam<KhzQuantity>(TO_PARAM, -150.f, 150.f, 150.f, "To", " kHz");
		configParam(SPEED_PARAM, 0.f, 3.f, 1.7f, "Speed", " kHz/s", 10.f);
		configParam(HOLD_PARAM, 0.f, 30.f, 4.f, "Listen for (0 = until it ends)", " s");
		configSwitch(RUN_PARAM, 0.f, 1.f, 1.f, "Run", {"Stop", "Run"});
		configInput(GATE_INPUT, "Station present (from Detector or Waterfall)");
		configInput(SKIP_INPUT, "Skip trigger");
		configInput(RUN_INPUT, "Run gate");
		configOutput(TUNE_OUTPUT, "Frequency (30 kHz/V)");
		configOutput(HOLD_OUTPUT, "Listening gate");
		configOutput(FOUND_OUTPUT, "Found trigger");
	}
	static constexpr float NAN_KHZ = 9999.f;
	void process(const ProcessArgs& args) override {
		bool run = params[RUN_PARAM].getValue() > 0.5f && (!inputs[RUN_INPUT].isConnected() || inputs[RUN_INPUT].getVoltage() >= 1.f);
		bool s = skip.process(inputs[SKIP_INPUT].getVoltage(), 0.1f, 1.f);
		if (run) scan.step(inputs[GATE_INPUT].getVoltage() >= 1.f, s, iq::Scanner::Mode(int(std::round(params[MODE_PARAM].getValue()))),
			params[FROM_PARAM].getValue(), params[TO_PARAM].getValue(), std::pow(10.f, params[SPEED_PARAM].getValue()), params[HOLD_PARAM].getValue(), args.sampleTime);
		if (run && scan.found) {
			found.trigger(1e-3f);
			marks[mark] = scan.pos;
			mark = (mark + 1) % MARKS;
		}
		shown = scan.pos;
		holding = scan.holding;
		outputs[TUNE_OUTPUT].setVoltage(scan.pos / KHZ_PER_V);
		outputs[HOLD_OUTPUT].setVoltage(scan.holding ? 10.f : 0.f);
		outputs[FOUND_OUTPUT].setVoltage(found.process(args.sampleTime) ? 10.f : 0.f);
	}
};
constexpr float ScanModule::NAN_KHZ;
struct ScanWidget : ui2::Panel {
	ScanWidget(ScanModule* m) {
		using namespace ui2;
		base(m, "Scan", "Scan");
		readout(6, 24, 66, 18, [=]() { return string::f("%+.1f kHz", m ? m->shown.load() : 0.f); }, 11);
		segments(76, 24, 38, 18, ScanModule::RUN_PARAM, {"Run"}, 1);
		graph(6, 46, 108, 46, [=](NVGcontext* vg, float w, float h) {
			float e = m ? edgeKhz() : 160.f;
			auto x = [&](float k) { return w / 2 + clamp(k / e, -1.f, 1.f) * (w / 2 - 3); };
			float a = m ? m->params[ScanModule::FROM_PARAM].getValue() : -150.f, b = m ? m->params[ScanModule::TO_PARAM].getValue() : 150.f;
			ui2::box(vg, x(std::min(a, b)), h - 7, x(std::max(a, b)) - x(std::min(a, b)), 3, GRID);
			if (m) for (auto& k : m->marks) {
				float v = k;
				if (v < ScanModule::NAN_KHZ) line(vg, x(v), h - 24, x(v), h - 8, nvgTransRGBAf(SIG_CV, 0.7f));
			}
			float p = x(m ? m->shown.load() : 0.f);
			line(vg, p, 4, p, h - 4, m && m->holding ? SIG_GATE : TRACE, 2.f);
		});
		segments(6, 97, 108, 17, ScanModule::MODE_PARAM, {"One way", "Both", "Jump"}, 3)->fontSize = 9;
		static const char* names[4] = {"From", "To", "Speed", "Listen"};
		for (int n = 0; n < 4; n++) {
			float x = n % 2 ? 90 : 30, y = 127 + 60 * (n / 2);
			label(x, y, names[n]);
			knob(x, y + 20, ScanModule::FROM_PARAM + n);
			readout(x - 25, y + 37, 50, 14, [=]() {
				static const float def[4] = {-150, 150, 1.7f, 4};
				float v = m ? m->params[ScanModule::FROM_PARAM + n].getValue() : def[n];
				if (n == 2) return string::f("%.0fk/s", std::pow(10.f, v));
				if (n == 3) return v < 0.05f ? std::string("to end") : string::f("%.1f s", v);
				return string::f("%+.0fk", v);
			});
		}
		rule(248);
		label(22, 260, "Gate"); in(22, 279, SIG_GATE, ScanModule::GATE_INPUT);
		label(60, 260, "Skip"); in(60, 279, SIG_GATE, ScanModule::SKIP_INPUT);
		label(98, 260, "Run"); in(98, 279, SIG_GATE, ScanModule::RUN_INPUT);
		rule(302);
		label(22, 316, "Tune"); out(22, 336, SIG_CV, ScanModule::TUNE_OUTPUT);
		label(60, 316, "Listen"); out(60, 336, SIG_GATE, ScanModule::HOLD_OUTPUT);
		label(98, 316, "Found"); out(98, 336, SIG_GATE, ScanModule::FOUND_OUTPUT);
	}
	void appendContextMenu(Menu* menu) override {
		ScanModule* m = getModule<ScanModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("Clear found marks", "", [=]() { for (auto& k : m->marks) k = ScanModule::NAN_KHZ; }));
	}
};
Model* modelScan = createModel<ScanModule, ScanWidget>("Scan");

// ------------------------------------------------------------------ STEPS
struct StepsModule : KhzModule {
	enum ParamId { ENUMS(FREQ_PARAM, 8), ENUMS(STORE_PARAM, 8), LENGTH_PARAM, ORDER_PARAM, GRID_PARAM, PARAMS_LEN };
	enum InputId { CLOCK_INPUT, RST_INPUT, LEARN_INPUT, STORE_INPUT, INPUTS_LEN };
	enum OutputId { TUNE_OUTPUT, GATE_OUTPUT, OUTPUTS_LEN };
	dsp::SchmittTrigger clock, rst, store, button[8];
	dsp::PulseGenerator resetGuard;
	iq::Rng rng;
	std::atomic<int> at{0};
	int dir = 1, writeAt = 0;
	bool fresh = true;
	StepsModule() {
		rng.s = freshSeed();
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		for (int n = 0; n < 8; n++) {
			configParam<KhzQuantity>(FREQ_PARAM + n, -150.f, 150.f, -105.f + 30.f * n, string::f("Station %d", n + 1), " kHz");
			configButton(STORE_PARAM + n, string::f("Store the Learn frequency in %d", n + 1));
		}
		configSwitch(LENGTH_PARAM, 1.f, 8.f, 8.f, "Length", {"1", "2", "3", "4", "5", "6", "7", "8"});
		configSwitch(ORDER_PARAM, 0.f, 2.f, 0.f, "Order", {"Forward", "There and back", "Random"});
		configSwitch(GRID_PARAM, 0.f, 5.f, 0.f, "Grid", {"Off", "1 kHz", "5 kHz", "9 kHz", "10 kHz", "12.5 kHz"});
		configInput(CLOCK_INPUT, "Clock");
		configInput(RST_INPUT, "Reset trigger");
		configInput(LEARN_INPUT, "Learn: frequency to remember (30 kHz/V)");
		configInput(STORE_INPUT, "Store trigger: writes Learn into the next step");
		configOutput(TUNE_OUTPUT, "Frequency (30 kHz/V)");
		configOutput(GATE_OUTPUT, "Clock through");
	}
	void process(const ProcessArgs& args) override {
		int len = clamp(int(std::round(params[LENGTH_PARAM].getValue())), 1, 8), order = int(std::round(params[ORDER_PARAM].getValue())), a = at;
		if (rst.process(inputs[RST_INPUT].getVoltage(), 0.1f, 1.f)) { a = 0; dir = 1; fresh = true; resetGuard.trigger(1e-3f); }
		bool guard = resetGuard.process(args.sampleTime);
		if (clock.process(inputs[CLOCK_INPUT].getVoltage(), 0.1f, 1.f) && !guard) {
			if (fresh) fresh = false;  // the first clock plays step 1
			else if (order == 0) a = (a + 1) % len;
			else if (order == 1) {
				if (a + dir >= len) dir = -1;
				if (a + dir < 0) dir = 1;
				a = clamp(a + dir, 0, len - 1);
			}
			else if (len > 1) { int b = int(rng.uni() * (len - 1)); a = b + (b >= a); }
		}
		if (a >= len) a = 0;
		at = a;
		float learn = clamp(inputs[LEARN_INPUT].getVoltage() * KHZ_PER_V, -edgeKhz(), edgeKhz());
		if (store.process(inputs[STORE_INPUT].getVoltage(), 0.1f, 1.f) && inputs[LEARN_INPUT].isConnected()) {
			if (writeAt >= len) writeAt = 0;
			params[FREQ_PARAM + writeAt].setValue(learn);
			writeAt++;
		}
		for (int n = 0; n < 8; n++)
			if (button[n].process(params[STORE_PARAM + n].getValue()) && inputs[LEARN_INPUT].isConnected()) params[FREQ_PARAM + n].setValue(learn);
		float k = iq::toGrid(params[FREQ_PARAM + a].getValue(), int(std::round(params[GRID_PARAM].getValue())));
		outputs[TUNE_OUTPUT].setVoltage(k / KHZ_PER_V);
		outputs[GATE_OUTPUT].setVoltage(inputs[CLOCK_INPUT].getVoltage() >= 1.f && !guard ? 10.f : 0.f);
	}
};
/** Press-only button. */
struct Push : ui2::Segments {
	void onButton(const ButtonEvent& e) override { ParamWidget::onButton(e); if (e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) e.consume(this); }
	void onDragStart(const DragStartEvent& e) override { if (engine::ParamQuantity* q = getParamQuantity()) if (e.button == GLFW_MOUSE_BUTTON_LEFT) q->setValue(1.f); }
	void onDragEnd(const DragEndEvent& e) override { if (engine::ParamQuantity* q = getParamQuantity()) if (e.button == GLFW_MOUSE_BUTTON_LEFT) q->setValue(0.f); }
};
struct StepsWidget : ui2::Panel {
	StepsWidget(StepsModule* m) {
		using namespace ui2;
		base(m, "Steps", "Steps");
		for (int n = 0; n < 8; n++) {
			float y = 37 + 27.5f * n;
			led(10, y, [=]() { return m ? m->at == n : n == 0; });
			knob(33, y, StepsModule::FREQ_PARAM + n, 26);
			readout(51, y - 8, 56, 16, [=]() {
				if (!m) return string::f("%+.1fk", -105.f + 30.f * n);
				return string::f("%+.1fk", iq::toGrid(m->params[StepsModule::FREQ_PARAM + n].getValue(), int(std::round(m->params[StepsModule::GRID_PARAM].getValue()))));
			}, 10);
			Push* p = new Push;
			p->box.pos = Vec(112, y - 8);
			p->box.size = Vec(32, 16);
			p->labels = {"store"};
			p->fontSize = 9;
			p->module = m;
			p->paramId = StepsModule::STORE_PARAM + n;
			p->initParamQuantity();
			addParam(p);
		}
		rule(248);
		segments(6, 253, 84, 16, StepsModule::ORDER_PARAM, {"Fwd", "Both", "Rnd"}, 3)->fontSize = 9;
		label(100, 261, "Len"); knob(126, 263, StepsModule::LENGTH_PARAM, 24)->snap = true;
		segments(6, 274, 100, 16, StepsModule::GRID_PARAM, {"off", "1", "5", "9", "10", "12.5"}, 6)->fontSize = 8.5f;
		rule(295);
		static const char* names[6] = {"Clock", "Reset", "Learn", "Store", "Tune", "Gate"};
		for (int n = 0; n < 4; n++) {
			label(17 + 38.5f * n, 304, names[n], 9);
			in(17 + 38.5f * n, 320, n == 2 ? SIG_CV : SIG_GATE, n);
		}
		label(66, 347, "Tune", 9); out(94, 347, SIG_CV, StepsModule::TUNE_OUTPUT);
		label(14, 347, "Gate", 9); out(38, 347, SIG_GATE, StepsModule::GATE_OUTPUT);
	}
};
Model* modelSteps = createModel<StepsModule, StepsWidget>("Steps");

// ------------------------------------------------------------------ LOCK
struct LockModule : KhzModule {
	enum ParamId { TUNE_PARAM, RANGE_PARAM, SPEED_PARAM, HOLD_PARAM, PARAMS_LEN };
	enum InputId { IQ_INPUT, TUNE_INPUT, INPUTS_LEN };
	enum OutputId { IQ_OUTPUT, TUNE_OUTPUT, OFFSET_OUTPUT, LOCK_OUTPUT, OUTPUTS_LEN };
	iq::Tracker pll;
	float lastR = -1.f, lastS = -1.f, lastRate = -1.f;
	std::atomic<float> shownOffset{0.f}, shownError{0.f}, shownTune{0.f};
	std::atomic<bool> locked{false};
	LockModule() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam<KhzQuantity>(TUNE_PARAM, -150.f, 150.f, 0.f, "Where to look", " kHz");
		configParam(RANGE_PARAM, 2.f, std::log10(30000.f), std::log10(3000.f), "Range", " Hz", 10.f);
		configParam(SPEED_PARAM, 0.f, 3.f, 1.7f, "Loop bandwidth", " Hz", 10.f);
		configInput(IQ_INPUT, "IQ");
		configInput(TUNE_INPUT, "Where to look (30 kHz/V)");
		configOutput(IQ_OUTPUT, "Station moved to 0 Hz and held there (IQ)");
		configOutput(TUNE_OUTPUT, "Its true frequency (30 kHz/V)");
		configOutput(OFFSET_OUTPUT, "Its offset (10 V = whole range)");
		configOutput(LOCK_OUTPUT, "Locked gate");
	}
	void process(const ProcessArgs& args) override {
		float r = params[RANGE_PARAM].getValue(), s = params[SPEED_PARAM].getValue();
		if (r != lastR || s != lastS || args.sampleRate != lastRate) {
			lastR = r; lastS = s; lastRate = args.sampleRate;
			pll.configure(std::pow(10.f, r), std::pow(10.f, s), args.sampleRate);
		}
		iq::Cx x = getIQ(inputs[IQ_INPUT]);
		if (!std::isfinite(x.i) || !std::isfinite(x.q)) x = iq::Cx();
		float tune = params[TUNE_PARAM].getValue() * 1000.f + inputs[TUNE_INPUT].getVoltage() * TUNE_HZ_PER_V;
		pll.step(iq::Cx(x.i / FULL_SCALE, x.q / FULL_SCALE), tune);
		float off = float(pll.integral);
		setIQ(outputs[IQ_OUTPUT], iq::Cx(pll.out.i * FULL_SCALE, pll.out.q * FULL_SCALE));
		outputs[TUNE_OUTPUT].setVoltage((tune + off) / TUNE_HZ_PER_V);
		outputs[OFFSET_OUTPUT].setVoltage(10.f * off / pll.range);
		outputs[LOCK_OUTPUT].setVoltage(pll.locked ? 10.f : 0.f);
		shownOffset = off; shownError = pll.error; shownTune = tune + off; locked = pll.locked;
	}
};
struct LockWidget : ui2::Panel {
	LockWidget(LockModule* m) {
		using namespace ui2;
		base(m, "Lock", "Lock");
		readout(6, 24, 108, 18, [=]() { return khz(m ? m->shownTune.load() : 0.f); }, 11);
		graph(6, 46, 108, 58, [=](NVGcontext* vg, float w, float h) {
			float c = w / 2, r = m ? m->pll.range : 3000.f, o = (m ? m->shownOffset.load() : 0.f) / r, e = m ? m->shownError.load() : 0.f;
			bool l = m && m->locked;
			line(vg, 5, h - 8, w - 5, h - 8, GRID);
			line(vg, c, h - 13, c, h - 3, GRID);
			float x = c + o * (c - 6);
			line(vg, x, h - 38, x, h - 8, l ? TRACE : SIG_CV, 2.f);
			// phase hand: stands still when locked
			nvgBeginPath(vg);
			nvgCircle(vg, 17, 17, 11);
			nvgStrokeColor(vg, GRID);
			nvgStroke(vg);
			line(vg, 17, 17, 17 + 10 * std::cos(e), 17 - 10 * std::sin(e), l ? TRACE : SIG_CV, 1.5f);
			text(vg, w - 6, 12, l ? "locked" : "searching", 9.5, l ? TRACE : SIG_CV, NVG_ALIGN_RIGHT);
			text(vg, w - 6, 25, string::f("%+.0f Hz", o * r), 9.5, PAPER, NVG_ALIGN_RIGHT);
		});
		label(60, 117, "Look at"); knob(60, 145, LockModule::TUNE_PARAM, 40);
		label(30, 178, "Range"); knob(30, 199, LockModule::RANGE_PARAM);
		label(90, 178, "Loop"); knob(90, 199, LockModule::SPEED_PARAM);
		readout(6, 217, 48, 14, [=]() { return hz(std::pow(10.f, m ? m->params[LockModule::RANGE_PARAM].getValue() : 3.477f)); });
		readout(66, 217, 48, 14, [=]() { return string::f("%.0f Hz", std::pow(10.f, m ? m->params[LockModule::SPEED_PARAM].getValue() : 1.7f)); });
		rule(242);
		label(30, 254, "IQ"); in(30, 273, SIG_IQ, LockModule::IQ_INPUT);
		label(90, 254, "Look at"); in(90, 273, SIG_CV, LockModule::TUNE_INPUT);
		rule(294);
		static const char* names[4] = {"IQ", "Tune", "Offset", "Lock"};
		NVGcolor cs[4] = {SIG_IQ, SIG_CV, SIG_CV, SIG_GATE};
		for (int n = 0; n < 4; n++) { label(17 + 28.7f * n, 311, names[n], 9); out(17 + 28.7f * n, 332, cs[n], n); }
	}
};
Model* modelLock = createModel<LockModule, LockWidget>("Lock");

// ------------------------------------------------------------------ SCOPE
struct ScopeModule : Module {
	enum ParamId { GAIN_PARAM, TIME_PARAM, PARAMS_LEN };
	enum InputId { IQ_INPUT, INPUTS_LEN };
	static const int N = 2048;
	iq::Cx ring[N];
	std::atomic<int> at{0};
	int skip = 0;
	ScopeModule() {
		config(PARAMS_LEN, INPUTS_LEN, 0, 0);
		configParam(GAIN_PARAM, -20.f, 40.f, 0.f, "Gain", " dB");
		configParam(TIME_PARAM, 2.f, 6.f, 4.7f, "Points per second", "", 10.f);
		configInput(IQ_INPUT, "IQ");
	}
	void process(const ProcessArgs& args) override {
		int every = std::max(1, int(args.sampleRate / std::pow(10.f, params[TIME_PARAM].getValue())));
		if (++skip < every) return;
		skip = 0;
		int a = at.load(std::memory_order_relaxed);
		ring[a] = getIQ(inputs[IQ_INPUT]);
		at.store((a + 1) % N, std::memory_order_release);
	}
};
struct ScopeWidget : ui2::Panel {
	ScopeWidget(ScopeModule* m) {
		using namespace ui2;
		base(m, "Scope", "IQ Scope");
		graph(6, 24, 198, 198, [=](NVGcontext* vg, float w, float h) {
			float c = w / 2, r = c - 8;
			line(vg, 0, c, w, c, GRID);
			line(vg, c, 0, c, h, GRID);
			for (float k : {0.5f, 1.f}) {
				nvgBeginPath(vg);
				nvgCircle(vg, c, c, r * k);
				nvgStrokeColor(vg, GRID);
				nvgStrokeWidth(vg, 1.f);
				nvgStroke(vg);
			}
			text(vg, w - 8, c - 8, "I", 9.5, nvgRGB(0x7a, 0x92, 0x9a));
			text(vg, c + 8, 8, "Q", 9.5, nvgRGB(0x7a, 0x92, 0x9a));
			if (!m) return;
			float g = r / FULL_SCALE * std::pow(10.f, m->params[ScopeModule::GAIN_PARAM].getValue() / 20.f);
			int a = m->at.load(std::memory_order_acquire);
			for (int part = 0; part < 4; part++) {  // older points are dimmer
				nvgBeginPath(vg);
				for (int n = part * ScopeModule::N / 4; n < (part + 1) * ScopeModule::N / 4; n++) {
					iq::Cx v = m->ring[(a + n) % ScopeModule::N];
					nvgRect(vg, clamp(c + g * v.i, 0.f, w) - 0.7f, clamp(c - g * v.q, 0.f, h) - 0.7f, 1.4f, 1.4f);
				}
				nvgFillColor(vg, nvgTransRGBAf(TRACE, 0.2f + 0.26f * part));
				nvgFill(vg);
			}
		});
		label(50, 240, "Gain"); knob(50, 263, ScopeModule::GAIN_PARAM, 32);
		readout(24, 283, 52, 14, [=]() { return string::f("%+.0f dB", m ? m->params[ScopeModule::GAIN_PARAM].getValue() : 0.f); });
		label(150, 240, "Points/s"); knob(150, 263, ScopeModule::TIME_PARAM, 32);
		readout(124, 283, 52, 14, [=]() { return string::f("%.1fk", std::pow(10.f, (m ? m->params[ScopeModule::TIME_PARAM].getValue() : 4.7f) - 3.f)); });
		rule(306);
		label(105, 320, "IQ"); in(105, 340, SIG_IQ, ScopeModule::IQ_INPUT);
	}
};
Model* modelScope = createModel<ScopeModule, ScopeWidget>("Scope");

}  // namespace baseband
