// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include <algorithm>
#include <sstream>
#include "platform.hpp"
#include "ui.hpp"
#include "osc_engine.hpp"
#include <osdialog.h>
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#include "stb_image.h"
#pragma GCC diagnostic pop

inline namespace baseband {


static const char* OSC_RATE[8] = {"Stretch", "Wander", "Sweeps/s", "Glide", "Slide", "Breathe", "b, p", "Sway"};
static const char* OSC_SHAPE[8] = {"Disperse", "Flock", "Bend", "Octaves", "Detune", "One side", "a", "Sparks"};

static const char* DEFAULT_FORMULA = "cos(30x^2 - t) * cos(7x + t/3)";
static const char* OLD_DRAW = "pic(x, p)^(1 + 4a)";  // what the former DRAW mode did
static const struct { const char *name, *text; } EXAMPLES[] = {
	{"Rings", DEFAULT_FORMULA},
	{"Moire", "sin(40x + 2t) * sin((40 + 9a)x - 2t)"},
	{"Walking station", "pulse(x - 0.8sin(t/2), 0.04)"},
	{"Clouds", "noise(9x, t)^4 * 2"},
	{"Sierpinski", "(n/8 & t*12) == 0"},
	{"Weaving", "sq(25x + 3sin(t)) * sq(5t)"},
	{"Rain", "rand(n + 97floor(t*6 + rand(n))) > 0.97 - a/9"},
	{"Heartbeat", "exp(-6frac(t)) * pulse(x, 0.1 + frac(t))"},
	{"Interference", "sin(20abs(x - 0.4) - 3t) + sin(20abs(x + 0.4) - 3t) - 0.6"},
	{"Comb that breathes (bend)", "n % 16 == 0 ; 0.12sin(4x + t)"},
	{"Zoom into itself (bend)", "n % 8 == 0 ; x(exp(-2frac(t/9)) - 1)"},
	{"Picture", OLD_DRAW},
	{"Picture in the wind (bend)", "pic(x, p) ; 0.08sin(6x + 2t)"},
};

/** Fine control near zero, +-20 at the ends. */
struct RateQuantity : ParamQuantity {
	float getDisplayValue() override { float v = getValue(); return 20.f * v * v * v; }
	void setDisplayValue(float d) override { setValue(std::cbrt(d / 20.f)); }
};

struct Osc : KhzModule {
	enum ParamId { CENTER_PARAM, WIDTH_PARAM, STEP_PARAM, RATE_PARAM, SHAPE_PARAM, MODE_PARAM, FINE_PARAM, FM_PARAM, LEVEL_PARAM, PARAMS_LEN };
	enum InputId { CENTER_INPUT, WIDTH_INPUT, STEP_INPUT, RATE_INPUT, SHAPE_INPUT, MODE_INPUT, SYNC_INPUT, FM_INPUT, LEVEL_INPUT, INPUTS_LEN };
	enum OutputId { IQ_OUTPUT, OUTPUTS_LEN };

	iq::FieldOsc osc;
	iq::Quad mover;
	dsp::SchmittTrigger syncTrigger;
	int divider = 0;
	float centerHz = 0.f, level = 1.f;
	std::atomic<iq::Picture*> pending{nullptr}, trash{nullptr};
	iq::Picture* picture;
	std::string path, error;
	std::atomic<iq::Formula*> pendingF{nullptr}, trashF{nullptr};
	iq::Formula* formula;
	std::string text, formulaError;  // UI side
	bool textChanged = true;
	std::atomic<float> shown[5];
	std::atomic<int> shownMode{0};

	Osc() : picture(new iq::Picture) {
		osc.scatter(freshSeed());
		picture->zonePlate();
		osc.picture = picture;
		formula = new iq::Formula;
		text = DEFAULT_FORMULA;
		formula->compile(text);
		osc.formula = formula;
		for (auto& s : shown) s = 0.f;
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, 0);
		configParam<KhzQuantity>(CENTER_PARAM, -150.f, 150.f, 0.f, "Center", " kHz");
		configParam<WidthQuantity>(WIDTH_PARAM, std::log2(100.f), std::log2(300000.f), std::log2(20000.f), "Width", " Hz", 2.f);
		configParam(STEP_PARAM, -8.f, 8.f, 0.f, "Step", " Hz", 2.f, dsp::FREQ_C4);
		configParam<RateQuantity>(RATE_PARAM, -1.f, 1.f, 0.f, "Rate");
		configParam(SHAPE_PARAM, 0.f, 1.f, 0.f, "Shape", "%", 0.f, 100.f);
		configSwitch(MODE_PARAM, 0.f, 7.f, 0.f, "Mode", {"Comb", "Swarm", "Chirp", "Endless glide", "Moire", "Complex FM", "Formula", "Noise"});
		configParam(FINE_PARAM, -2.f, 2.f, 0.f, "Fine center", " kHz");
		configParam(FM_PARAM, -1.f, 1.f, 0.f, "FM depth", " kHz/V", 0.f, 5.f);
		configParam(LEVEL_PARAM, 0.f, 2.f, 1.f, "Level", "%", 0.f, 100.f);
		configInput(CENTER_INPUT, "Center (30 kHz/V)");
		configInput(WIDTH_INPUT, "Width (1 octave/V)");
		configInput(STEP_INPUT, "Step (1 V/octave)");
		configInput(RATE_INPUT, "Rate (5 V = full range)");
		configInput(SHAPE_INPUT, "Shape (10 V = full range)");
		configInput(MODE_INPUT, "Mode (1 V per mode)");
		configInput(SYNC_INPUT, "Restart trigger");
		configInput(FM_INPUT, "FM");
		configInput(LEVEL_INPUT, "Level (0-10 V)");
		configOutput(IQ_OUTPUT, "IQ");
	}
	~Osc() {
		delete pending.load();
		delete trash.load();
		delete picture;
		delete pendingF.load();
		delete trashF.load();
		delete formula;
	}
	/** UI thread. A mistake keeps the last good formula playing. */
	void setFormula(const std::string& t) {
		text = t;
		iq::Formula* f = new iq::Formula;
		if (!f->compile(t)) { formulaError = f->error; delete f; return; }
		formulaError = "";
		delete pendingF.exchange(f);
	}
	void writeFormula(const std::string& t) { setFormula(t); textChanged = true; }
	void load(const std::string& p) {
		int w, h, ch;
		uint8_t* d = stbi_load(p.c_str(), &w, &h, &ch, 3);
		if (!d) { error = "Cannot read this picture"; return; }
		error = "";
		path = p;
		iq::Picture* pic = new iq::Picture;
		pic->w = std::min(w, 512);
		pic->h = std::min(h, 2048);
		pic->px.resize(size_t(pic->w) * pic->h);
		for (int y = 0; y < pic->h; y++) for (int x = 0; x < pic->w; x++) {
			int x0 = int64_t(x) * w / pic->w, x1 = std::max<int64_t>(x0 + 1, int64_t(x + 1) * w / pic->w);
			int y0 = int64_t(y) * h / pic->h, y1 = std::max<int64_t>(y0 + 1, int64_t(y + 1) * h / pic->h);
			double s = 0;
			for (int b = y0; b < y1; b++) for (int a = x0; a < x1; a++) {
				const uint8_t* c = d + (size_t(b) * w + a) * 3;
				s += 0.299 * c[0] + 0.587 * c[1] + 0.114 * c[2];
			}
			pic->px[size_t(y) * pic->w + x] = float(s / 255.0 / (double(x1 - x0) * (y1 - y0)));
		}
		stbi_image_free(d);
		delete pending.exchange(pic);
	}
	void dialog() {
		std::string dir = path.empty() ? asset::user("") : system::getDirectory(path);
		osdialog_filters* f = osdialog_filters_parse("Picture:png,jpg,jpeg,bmp,gif,PNG,JPG,JPEG");
		char* p = osdialog_file(OSDIALOG_OPEN, dir.c_str(), NULL, f);
		osdialog_filters_free(f);
		if (p) { load(p); std::free(p); }
	}
	void readControls() {
		int mode = clamp(int(std::round(params[MODE_PARAM].getValue() + inputs[MODE_INPUT].getVoltage())), 0, 7);
		float w = std::exp2(clamp(params[WIDTH_PARAM].getValue() + inputs[WIDTH_INPUT].getVoltage(), std::log2(20.f), std::log2(768000.f)));
		float s = dsp::FREQ_C4 * std::exp2(clamp(params[STEP_PARAM].getValue() + inputs[STEP_INPUT].getVoltage(), -9.f, 9.f));
		float r = clamp(params[RATE_PARAM].getValue() + inputs[RATE_INPUT].getVoltage() / 5.f, -1.f, 1.f);
		osc.knobB = r;
		r = 20.f * r * r * r;
		float sh = clamp(params[SHAPE_PARAM].getValue() + inputs[SHAPE_INPUT].getVoltage() / 10.f, 0.f, 1.f);
		osc.mode = iq::FieldOsc::Mode(mode);
		osc.width = w; osc.spacing = s; osc.rate = r; osc.shape = sh; osc.center = centerHz;
		shownMode = mode;
		shown[0] = centerHz; shown[1] = w; shown[2] = s; shown[3] = r; shown[4] = sh;
		if (pending.load(std::memory_order_relaxed) && !trash.load()) {
			trash = picture;
			picture = pending.exchange(nullptr);
			osc.picture = picture;
		}
	}
	void swapFormula() {
		if (pendingF.load(std::memory_order_relaxed) && !trashF.load()) {
			trashF = formula;
			formula = pendingF.exchange(nullptr);
			osc.formula = formula;
		}
	}
	void process(const ProcessArgs& args) override {
		if (--divider <= 0) { divider = 16; readControls(); swapFormula(); }
		if (syncTrigger.process(inputs[SYNC_INPUT].getVoltage(), 0.1f, 1.f)) osc.sync();
		centerHz = (params[CENTER_PARAM].getValue() + params[FINE_PARAM].getValue()) * 1000.f + inputs[CENTER_INPUT].getVoltage() * TUNE_HZ_PER_V;
		float hz = centerHz + inputs[FM_INPUT].getVoltage() * params[FM_PARAM].getValue() * 5000.f + osc.sway(args.sampleRate);
		iq::Cx x = iq::mul(osc.step(args.sampleRate), mover.step(hz, args.sampleRate));
		float g = FULL_SCALE * params[LEVEL_PARAM].getValue();
		if (inputs[LEVEL_INPUT].isConnected()) g *= clamp(inputs[LEVEL_INPUT].getVoltage() / 10.f, 0.f, 1.f);
		setIQ(outputs[IQ_OUTPUT], iq::Cx(x.i * g, x.q * g));
	}
	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "picture", json_string(path.c_str()));
		json_object_set_new(root, "formula", json_string(text.c_str()));
		return root;
	}
	void dataFromJson(json_t* root) override {
		json_t* p = json_object_get(root, "picture");
		if (p && json_string_length(p)) load(json_string_value(p));
		json_t* f = json_object_get(root, "formula");
		writeFormula(f && json_is_string(f) ? json_string_value(f) : OLD_DRAW);
	}
};

/** Formulas typed before, like in a terminal. One list for all oscillators, kept between sessions. UI thread only. */
struct FormulaHistory {
	std::vector<std::string> list;  // newest last
	std::string file;
	FormulaHistory() {
		file = asset::user("BasebandField-formulas.txt");
		// the plugin used to be called Spectral Modular: keep what was typed there
		std::string old = asset::user("SpectralModular-formulas.txt");
		std::string from = system::isFile(file) || !system::isFile(old) ? file : old, all, l;
		// not std::ifstream: on Windows it cannot open a path with non-Latin letters
		if (std::FILE* f = iq::sys::openFile(from, false)) {
			char buf[4096];
			while (size_t n = std::fread(buf, 1, sizeof buf, f)) all.append(buf, n);
			std::fclose(f);
		}
		std::istringstream lines(all);
		while (std::getline(lines, l)) {
			if (!l.empty() && l.back() == '\r') l.pop_back();
			if (!l.empty()) list.push_back(l);
		}
		trim();
	}
	static FormulaHistory& get() { static FormulaHistory h; return h; }
	void trim() { if (list.size() > 200) list.erase(list.begin(), list.end() - 200); }
	/** Only formulas that work are worth remembering. A repeated one moves to the end. */
	void add(std::string t) {
		for (char& c : t) if (c == '\n' || c == '\r' || c == '\t') c = ' ';
		size_t a = t.find_first_not_of(' '), b = t.find_last_not_of(' ');
		if (a == std::string::npos) return;
		t = t.substr(a, b - a + 1);
		if (!list.empty() && list.back() == t) return;
		iq::Formula f;
		if (!f.compile(t)) return;
		list.erase(std::remove(list.begin(), list.end(), t), list.end());
		list.push_back(t);
		trim();
		save();
	}
	void clear() { list.clear(); save(); }
	void save() {
		std::FILE* f = iq::sys::openFile(file, true);
		if (!f) return;
		for (const std::string& l : list) std::fprintf(f, "%s\n", l.c_str());
		std::fclose(f);
	}
};

struct FormulaField : app::LedDisplayTextField {
	Osc* m = nullptr;
	int back = 0;         // 0 = the line being written, 1 = the newest remembered one...
	bool walking = false;
	std::string draft;
	FormulaField() {
		multiline = false;
		textOffset = Vec(2, 0);
		color = ui2::PAPER;
	}
	void onChange(const ChangeEvent& e) override {
		if (!walking) back = 0;
		if (m) m->setFormula(text);
	}
	void walk(int dir) {
		std::vector<std::string>& l = FormulaHistory::get().list;
		if (back == 0) draft = text;
		int to = back + dir;
		// what is on screen already would look like a dead key
		while (to >= 1 && to <= int(l.size()) && l[l.size() - to] == text) to += dir;
		if (to < 0 || to > int(l.size())) return;
		back = to;
		walking = true;
		setText(back ? l[l.size() - back] : draft);
		walking = false;
	}
	void remember() {
		FormulaHistory::get().add(text);
		back = 0;
	}
	/** What came with the patch is worth keeping before it gets overwritten. */
	void onSelect(const SelectEvent& e) override {
		remember();
		LedDisplayTextField::onSelect(e);
	}
	void onDeselect(const DeselectEvent& e) override {
		remember();
		LedDisplayTextField::onDeselect(e);
	}
	void step() override {
		setVisible(m && m->shownMode == iq::FieldOsc::FORMULA);
		if (m && m->textChanged) {
			m->textChanged = false;
			std::string t = m->text;
			setText(t);
		}
		LedDisplayTextField::step();
	}
	void draw(const DrawArgs& args) override {
		bool now = APP->event->selectedWidget == this;
		ui2::box(args.vg, 0, 0, box.size.x, box.size.y, now ? nvgRGB(0x2c, 0x3d, 0x46) : nvgRGB(0x24, 0x32, 0x39));
		LedDisplayTextField::draw(args);
	}
	void onSelectKey(const SelectKeyEvent& e) override {
		if ((e.action == GLFW_PRESS || e.action == GLFW_REPEAT) && (e.key == GLFW_KEY_UP || e.key == GLFW_KEY_DOWN)) {
			walk(e.key == GLFW_KEY_UP ? 1 : -1);
			e.consume(this);
			return;
		}
		if (e.action == GLFW_PRESS && (e.key == GLFW_KEY_ENTER || e.key == GLFW_KEY_KP_ENTER || e.key == GLFW_KEY_ESCAPE)) {
			APP->event->setSelectedWidget(NULL);
			e.consume(this);
			return;
		}
		LedDisplayTextField::onSelectKey(e);
	}
};

struct OscScreen : ui2::Graph {
	Osc* m = nullptr;
	void step() override {
		if (m) { delete m->trash.exchange(nullptr); delete m->trashF.exchange(nullptr); }
		Graph::step();
	}
	// live picture of the oscillator's own lines, always filling the width of the screen
	void lines(NVGcontext* vg, float w, float h) {
		using namespace ui2;
		int mode = m ? m->shownMode.load() : 0;
		float width = m ? m->shown[1].load() : 20000.f, step = m ? m->shown[2].load() : 1000.f, shape = m ? m->shown[4].load() : 0.f;
		float base = h - 6;
		line(vg, 0, base, w, base, GRID);
		line(vg, w / 2, base, w / 2, h, PAPER);
		auto x = [&](float f) { return w / 2 + f / width * (w - 16); };
		nvgBeginPath(vg);
		if (mode == iq::FieldOsc::NOISE) {
			for (int n = 0; n < 90; n++) {
				float f = (n / 89.f - 0.5f) * 1.12f * width, e = clamp((0.56f - std::fabs(f) / width) * 14.f, 0.f, 1.f);
				float spark = random::uniform() > 0.9f * shape ? 1.f : 0.15f;
				float y = base - e * spark * (0.45f + 0.5f * random::uniform()) * (base - 5);
				if (n) nvgLineTo(vg, x(f), y); else nvgMoveTo(vg, x(f), y);
			}
		}
		else if (mode == iq::FieldOsc::CFM) {
			float beta = std::max(0.5f * width / step, 0.01f), side = (m && m->shown[3].load() < 0.f) ? -1.f : 1.f;
			float d = std::max(1.f, std::ceil(width / step / 120.f));
			for (float k = -std::ceil(1.3f * beta / d) * d; k <= 1.3f * beta + d; k += d) {
				float u = side * k / beta;
				float both = std::exp(-std::pow(std::fabs(u) / 1.05f, 12.f)) * 0.75f;
				float one = std::exp(-0.5f * (u - 1.f) * (u - 1.f) * beta);
				float v = both * (1.f - shape) + one * shape;
				if (std::fabs(k * step) > 0.55f * width || v < 0.02f) continue;
				nvgMoveTo(vg, x(k * step), base);
				nvgLineTo(vg, x(k * step), base - v * (base - 5));
			}
		}
		else if (m) {
			int count = clamp(m->osc.shownLines, 0, iq::FieldOsc::MAX_LINES);
			float top = 1e-6f;
			for (int n = 0; n < count; n++) top = std::max(top, m->osc.ampNow[n]);
			for (int n = 0; n < count; n++) {
				float v = m->osc.ampNow[n] / top;
				if (v < 0.01f) continue;
				nvgMoveTo(vg, x(m->osc.freq[n]), base);
				nvgLineTo(vg, x(m->osc.freq[n]), base - v * (base - 5));
			}
		}
		else for (int n = -9; n <= 9; n++) { nvgMoveTo(vg, w / 2 + n * 12, base); nvgLineTo(vg, w / 2 + n * 12, 5); }
		nvgStrokeColor(vg, TRACE);
		nvgStrokeWidth(vg, 1.f);
		nvgStroke(vg);
	}
};

struct OscWidget : ui2::Panel {
	OscWidget(Osc* m) {
		using namespace ui2;
		base(m, "Osc", "Field Osc");
		Segments* modes = segments(6, 24, 258, 36, Osc::MODE_PARAM, {"Comb", "Swarm", "Chirp", "Endless", "Moire", "Cplx FM", "Formula", "Noise"}, 4);
		modes->fontSize = 10;
		modes->shown = [=]() { return m ? m->shownMode.load() : 0; };
		OscScreen* g = new OscScreen;
		g->m = m;
		g->box.pos = Vec(6, 65);
		g->box.size = Vec(258, 78);
		g->paint = [=](NVGcontext* vg, float w, float h) {
			bool f = m && m->shownMode == iq::FieldOsc::FORMULA;
			float top = f ? 36.f : 0.f;
			nvgSave(vg);
			nvgTranslate(vg, 0, top);
			g->lines(vg, w, h - top);
			nvgRestore(vg);
			if (f && !m->formulaError.empty()) {
				ui2::box(vg, 0, h - 14, w, 14, nvgRGBA(0x1e, 0x2a, 0x30, 0xe0));
				text(vg, 5, h - 6.5f, m->formulaError, 9.5, SIG_GATE, NVG_ALIGN_LEFT);
			}
		};
		addChild(g);
		FormulaField* ff = new FormulaField;
		ff->box.pos = Vec(8, 67);
		ff->box.size = Vec(254, 34);
		ff->m = m;
		addChild(ff);
		auto mode = [=]() { return m ? m->shownMode.load() : 0; };
		static const char* names[3] = {"Center", "Width", "Step"};
		for (int n = 0; n < 5; n++) {
			float x = 30 + 52.5f * n;
			label(x, 154, [=]() -> std::string {
				if (n == 3) return OSC_RATE[mode()];
				if (n == 4) return OSC_SHAPE[mode()];
				if (n == 2 && mode() == 7) return "Grains";
				if (n == 2 && mode() == 5) return "Modulator";
				return names[n];
			}, 9.5f);
			knob(x, 180, n, 36);
			readout(x - 24, 202, 48, 15, [=]() {
				static const float def[5] = {0.f, 20000.f, 261.6f, 0.f, 0.f};
				float v = m ? m->shown[n].load() : def[n];
				if (n == 0) return string::f("%+.1fk", v / 1000.f);
				if (n == 3) return string::f(std::fabs(v) < 1.f ? "%+.3f" : "%+.1f", v);
				if (n == 4) return string::f("%.0f%%", 100.f * v);
				return hz(v);
			});
			in(x, 235, SIG_CV, n);
		}
		rule(255);
		label(30, 267, "Mode"); in(30, 288, SIG_CV, Osc::MODE_INPUT);
		label(82.5f, 267, "Fine"); knob(82.5f, 288, Osc::FINE_PARAM);
		label(135, 267, "FM"); knob(135, 288, Osc::FM_PARAM);
		label(187.5f, 267, "Level"); knob(187.5f, 288, Osc::LEVEL_PARAM);
		readout(58.5f, 306, 48, 15, [=]() { return string::f("%+.2fk", m ? m->params[Osc::FINE_PARAM].getValue() : 0.f); });
		readout(111, 306, 48, 15, [=]() { return string::f("%+.1fk/V", m ? 5.f * m->params[Osc::FM_PARAM].getValue() : 0.f); }, 9);
		readout(163.5f, 306, 48, 15, [=]() { return string::f("%.0f%%", 100.f * (m ? m->params[Osc::LEVEL_PARAM].getValue() : 1.f)); });
		label(30, 327, "Restart"); in(30, 346, SIG_GATE, Osc::SYNC_INPUT);
		in(135, 340, SIG_CV, Osc::FM_INPUT);
		in(187.5f, 340, SIG_CV, Osc::LEVEL_INPUT);
		label(240, 319, "IQ"); out(240, 340, SIG_IQ, Osc::IQ_OUTPUT);
	}
	void appendContextMenu(Menu* menu) override {
		Osc* m = getModule<Osc>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createSubmenuItem("Formula examples", "", [=](Menu* sub) {
			for (auto& x : EXAMPLES) {
				std::string t = x.text;
				sub->addChild(createMenuItem(x.name, "", [=]() {
					FormulaHistory::get().add(m->text);
					m->writeFormula(t);
					FormulaHistory::get().add(t);
					m->paramQuantities[Osc::MODE_PARAM]->setValue(iq::FieldOsc::FORMULA);
				}));
			}
		}));
		menu->addChild(createSubmenuItem("Formula history", "up / down keys", [=](Menu* sub) {
			const std::vector<std::string>& l = FormulaHistory::get().list;
			if (l.empty()) sub->addChild(createMenuLabel("Empty so far: type a formula and press Enter"));
			for (int k = int(l.size()) - 1; k >= 0 && k >= int(l.size()) - 25; k--) {
				std::string t = l[k];
				sub->addChild(createMenuItem(t, "", [=]() {
					FormulaHistory::get().add(m->text);
					m->writeFormula(t);
					FormulaHistory::get().add(t);
					m->paramQuantities[Osc::MODE_PARAM]->setValue(iq::FieldOsc::FORMULA);
				}));
			}
			if (!l.empty()) {
				sub->addChild(new MenuSeparator);
				sub->addChild(createMenuItem("Forget all", "", []() { FormulaHistory::get().clear(); }));
			}
		}));
		menu->addChild(createSubmenuItem("Formula words", "", [=](Menu* sub) {
			for (const char* l : {"x  place, -1 to 1       f  same in kHz", "n  line number          N  how many lines", "t  seconds", "a  Shape knob, 0 to 1   b  Rate knob, -1 to 1", "p  time driven by Rate  y  the same, -1 to 1 and again",
				"+ - * / % ^   < > <= >= == !=   & |   && || !   ? :", "sin cos tan tanh  sq tri saw", "abs floor ceil round frac sign", "sqrt exp log  min max mod pow", "rand(n)  noise(x, t)  step(edge, x)", "pulse(x, width)  clamp(x, lo, hi)  mix(a, b, k)", "pic(x, p)  the loaded picture",
				"30x and 2sin(t) mean 30*x and 2*sin(t)", "loudness ; bend   after ; lines move by that much"})
				sub->addChild(createMenuLabel(l));
		}));
		menu->addChild(createMenuItem("Load picture for pic()", m->path.empty() ? "" : system::getFilename(m->path), [=]() { m->dialog(); }));
	}
};
Model* modelOsc = createModel<Osc, OscWidget>("Osc");

}  // namespace baseband
