// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Flat interface kit: everything is drawn, nothing is a picture of hardware.
#pragma once
#include "plugin.hpp"
#include <array>
#include <functional>

namespace ui2 { inline namespace baseband {

static const NVGcolor INK = nvgRGB(0x1b, 0x22, 0x26);
static const NVGcolor SCREEN = nvgRGB(0x1e, 0x2a, 0x30);
static const NVGcolor GRID = nvgRGB(0x35, 0x46, 0x4e);
static const NVGcolor TRACE = nvgRGB(0x6f, 0xf0, 0xd8);
static const NVGcolor PAPER = nvgRGB(0xf1, 0xf0, 0xe8);
static const NVGcolor SIG_IQ = nvgRGB(0x12, 0xc9, 0xc0);
static const NVGcolor SIG_CV = nvgRGB(0xf5, 0x9a, 0x1f);
static const NVGcolor SIG_AUDIO = nvgRGB(0xff, 0xff, 0xff);
static const NVGcolor SIG_GATE = nvgRGB(0xe5, 0x4b, 0x86);

inline void text(NVGcontext* vg, float x, float y, const std::string& s, float size = 10.f, NVGcolor c = INK, int align = NVG_ALIGN_CENTER) {
	std::shared_ptr<window::Font> f = APP->window->loadFont(asset::system("res/fonts/DejaVuSans.ttf"));
	if (!f) return;
	nvgFontFaceId(vg, f->handle);
	nvgFontSize(vg, size);
	nvgTextLetterSpacing(vg, 0.f);
	nvgFillColor(vg, c);
	nvgTextAlign(vg, align | NVG_ALIGN_MIDDLE);
	nvgText(vg, x, y, s.c_str(), NULL);
}
inline void box(NVGcontext* vg, float x, float y, float w, float h, NVGcolor c, bool outline = false) {
	nvgBeginPath(vg);
	nvgRect(vg, x, y, w, h);
	nvgFillColor(vg, c);
	nvgFill(vg);
	if (outline) {
		nvgStrokeColor(vg, INK);
		nvgStrokeWidth(vg, 1.f);
		nvgStroke(vg);
	}
}
inline void line(NVGcontext* vg, float x0, float y0, float x1, float y1, NVGcolor c, float w = 1.f) {
	nvgBeginPath(vg);
	nvgMoveTo(vg, x0, y0);
	nvgLineTo(vg, x1, y1);
	nvgStrokeColor(vg, c);
	nvgStrokeWidth(vg, w);
	nvgStroke(vg);
}

struct FlatKnob : app::Knob {
	FlatKnob() {
		box.size = Vec(28, 28);
		minAngle = -0.76f * M_PI;
		maxAngle = 0.76f * M_PI;
	}
	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		float v = 0.5f, zero = 0.f;
		if (engine::ParamQuantity* q = getParamQuantity()) {
			v = q->getScaledValue();
			if (q->getMinValue() < 0.f && q->getMaxValue() > 0.f && q->getMaxValue() == -q->getMinValue()) zero = 0.5f;
		}
		Vec c = box.size.div(2);
		float r = c.x - 1.5f;
		auto ang = [&](float t) { return minAngle + t * (maxAngle - minAngle) - 0.5f * float(M_PI); };
		nvgLineCap(vg, NVG_BUTT);
		nvgBeginPath(vg);
		nvgArc(vg, c.x, c.y, r, ang(0), ang(1), NVG_CW);
		nvgStrokeColor(vg, nvgRGBA(0x1b, 0x22, 0x26, 0x48));
		nvgStrokeWidth(vg, 2.5f);
		nvgStroke(vg);
		if (std::fabs(v - zero) > 1e-3f) {
			nvgBeginPath(vg);
			nvgArc(vg, c.x, c.y, r, ang(std::min(v, zero)), ang(std::max(v, zero)), NVG_CW);
			nvgStrokeColor(vg, INK);
			nvgStroke(vg);
		}
		nvgBeginPath(vg);
		nvgCircle(vg, c.x, c.y, r - 3.5f);
		nvgFillColor(vg, PAPER);
		nvgFill(vg);
		nvgStrokeColor(vg, INK);
		nvgStrokeWidth(vg, 1.f);
		nvgStroke(vg);
		float a = ang(v);
		line(vg, c.x + std::cos(a) * r * 0.15f, c.y + std::sin(a) * r * 0.15f, c.x + std::cos(a) * (r - 4.5f), c.y + std::sin(a) * (r - 4.5f), INK, 1.8f);
	}
};

/** Inputs are round, outputs are square, colour tells the kind of signal. */
struct FlatPort : app::PortWidget {
	NVGcolor color = SIG_CV;
	bool byHand = false;             // the drag began on the jack itself, not in its menu, where a colour is picked on purpose
	app::CableWidget* fresh = NULL;  // new cable being dragged from here; only compared, never followed
	FlatPort() { box.size = Vec(20, 20); }
	void onButton(const ButtonEvent& e) override {
		byHand = e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT;
		PortWidget::onButton(e);
	}
	/** A new cable takes the colour of its jack. Cables that are moved or cloned keep theirs. */
	void onDragStart(const DragStartEvent& e) override {
		app::RackWidget* rack = APP->scene->rack;
		int next = rack->getNextCableColorId();
		PortWidget::onDragStart(e);
		fresh = NULL;
		if (e.button != GLFW_MOUSE_BUTTON_LEFT || !byHand || !jackColours()) return;
		byHand = false;
		for (app::CableWidget* cw : rack->getIncompleteCables())
			if (cw->getPort(type) == this) {
				cw->color = color;
				fresh = cw;
				rack->setNextCableColorId(next);  // Rack's own palette did not lose a turn
			}
	}
	void onDragEnd(const DragEndEvent& e) override {
		PortWidget::onDragEnd(e);
		fresh = NULL;
	}
	/** Patched backwards, from an input to one of our outputs: the source tells the colour. */
	void onDragDrop(const DragDropEvent& e) override {
		FlatPort* from = dynamic_cast<FlatPort*>(e.origin);
		if (e.button == GLFW_MOUSE_BUTTON_LEFT && type == engine::Port::OUTPUT && from && from->fresh)
			for (app::CableWidget* cw : APP->scene->rack->getIncompleteCables())
				if (cw == from->fresh) cw->color = color;
		PortWidget::onDragDrop(e);
	}
	void appendContextMenu(ui::Menu* menu) override {
		menu->addChild(new ui::MenuSeparator);
		menu->addChild(createBoolPtrMenuItem("Baseband Field: new cables take the colour of the jack", "", &jackColours()));
	}
	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		Vec c = box.size.div(2);
		nvgBeginPath(vg);
		if (type == engine::Port::OUTPUT) nvgRect(vg, 1.5f, 1.5f, 17, 17);
		else nvgCircle(vg, c.x, c.y, 8.7f);
		nvgFillColor(vg, color);
		nvgFill(vg);
		nvgStrokeColor(vg, INK);
		nvgStrokeWidth(vg, 1.2f);
		nvgStroke(vg);
		nvgBeginPath(vg);
		nvgCircle(vg, c.x, c.y, 4.2f);
		nvgFillColor(vg, INK);
		nvgFill(vg);
	}
};

/** A row (or grid) of labelled buttons for a switch; one label makes a toggle. */
struct Segments : app::ParamWidget {
	std::vector<std::string> labels;
	int cols = 1;
	std::function<bool()> lit;  // overrides the toggle state
	std::function<int()> shown;  // what is really selected, CV included
	float fontSize = 9.5f;
	int current() {
		engine::ParamQuantity* q = getParamQuantity();
		return q ? int(std::round(q->getValue())) : 0;
	}
	void draw(const DrawArgs& args) override {
		int rows = (int(labels.size()) + cols - 1) / cols;
		float w = box.size.x / cols, h = box.size.y / rows;
		for (int n = 0; n < int(labels.size()); n++) {
			bool on = labels.size() == 1 ? (lit ? lit() : current() == 1) : (shown ? shown() : current()) == n;
			float x = (n % cols) * w, y = (n / cols) * h;
			ui2::box(args.vg, x + 0.5f, y + 0.5f, w - 1.f, h - 1.f, on ? INK : nvgRGBA(0xff, 0xff, 0xff, 0x70), true);
			text(args.vg, x + w / 2, y + h / 2 + 0.5f, labels[n], fontSize, on ? TRACE : INK);
		}
	}
	void onButton(const ButtonEvent& e) override {
		engine::ParamQuantity* q = getParamQuantity();
		if (q && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && !(e.mods & RACK_MOD_MASK)) {
			e.consume(this);
			int rows = (int(labels.size()) + cols - 1) / cols;
			int n = clamp(int(e.pos.x / box.size.x * cols), 0, cols - 1) + cols * clamp(int(e.pos.y / box.size.y * rows), 0, rows - 1);
			float old = q->getValue();
			float now = labels.size() == 1 ? 1.f - std::round(old) : float(std::min(n, int(labels.size()) - 1));
			if (now == old) return;
			q->setValue(now);
			history::ParamChange* h = new history::ParamChange;
			h->name = "change " + q->getLabel();
			h->moduleId = module->id;
			h->paramId = paramId;
			h->oldValue = old;
			h->newValue = now;
			APP->history->push(h);
			return;
		}
		ParamWidget::onButton(e);
	}
	void onDoubleClick(const DoubleClickEvent& e) override {}
};

/** Number in a dark box. */
struct Readout : TransparentWidget {
	std::function<std::string()> value;
	float fontSize = 9.5f;
	void draw(const DrawArgs& args) override { ui2::box(args.vg, 0, 0, box.size.x, box.size.y, SCREEN); }
	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1 && value) text(args.vg, box.size.x / 2, box.size.y / 2 + 0.5f, value(), fontSize, PAPER);
		TransparentWidget::drawLayer(args, layer);
	}
};

/** Small dark screen with a drawing. */
struct Graph : OpaqueWidget {
	std::function<void(NVGcontext*, float, float)> paint;
	std::function<bool(Vec)> click;
	void draw(const DrawArgs& args) override { ui2::box(args.vg, 0, 0, box.size.x, box.size.y, SCREEN); }
	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1 && paint) {
			nvgSave(args.vg);
			nvgScissor(args.vg, 0, 0, box.size.x, box.size.y);
			paint(args.vg, box.size.x, box.size.y);
			nvgRestore(args.vg);
		}
		OpaqueWidget::drawLayer(args, layer);
	}
	void onButton(const ButtonEvent& e) override {
		if (click && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT && click(e.pos)) { e.consume(this); return; }
		OpaqueWidget::onButton(e);
	}
};

struct Led : TransparentWidget {
	std::function<bool()> on;
	NVGcolor color = nvgRGB(0x7d, 0xf0, 0x5c);
	Led() { box.size = Vec(9, 9); }
	void draw(const DrawArgs& args) override { ui2::box(args.vg, 0.5f, 0.5f, 8, 8, nvgRGB(0x3a, 0x42, 0x44), true); }
	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1 && on && on()) ui2::box(args.vg, 1, 1, 7, 7, color);
		TransparentWidget::drawLayer(args, layer);
	}
};

/** Labels and rules. Labels may change while running. */
struct Sheet : TransparentWidget {
	struct Item { float x, y, size; int align; std::function<std::string()> s; };
	std::vector<Item> items;
	std::vector<float> rules;
	std::vector<std::array<float, 4>> wires;
	std::string title;
	void draw(const DrawArgs& args) override {
		NVGcontext* vg = args.vg;
		ui2::box(vg, 0, 0, box.size.x, 18, nvgRGBA(0x1b, 0x22, 0x26, 0x2c));
		nvgBeginPath(vg);
		nvgMoveTo(vg, 5, 6); nvgLineTo(vg, 13, 6); nvgLineTo(vg, 9, 12.5f);
		nvgClosePath(vg);
		nvgFillColor(vg, INK);
		nvgFill(vg);
		text(vg, 17, 9.5f, title, 11, INK, NVG_ALIGN_LEFT);
		for (float y : rules) line(vg, 0, y, box.size.x, y, nvgRGBA(0x1b, 0x22, 0x26, 0x40));
		for (auto& w : wires) line(vg, w[0], w[1], w[2], w[3], nvgRGBA(0x1b, 0x22, 0x26, 0xa0));
		// relief: light top-left, dark bottom-right, as in old desktop software
		line(vg, 0.5f, 0, 0.5f, box.size.y, nvgRGBA(255, 255, 255, 0x90));
		line(vg, 0, 0.5f, box.size.x, 0.5f, nvgRGBA(255, 255, 255, 0x90));
		line(vg, box.size.x - 0.5f, 0, box.size.x - 0.5f, box.size.y, nvgRGBA(0, 0, 0, 0x70));
		for (Item& i : items) text(vg, i.x, i.y, i.s(), i.size, INK, i.align);
	}
};

struct Panel : ModuleWidget {
	Sheet* sheet = nullptr;
	void base(Module* m, std::string svg, std::string title) {
		setModule(m);
		setPanel(createPanel(asset::plugin(pluginInstance, "res/" + svg + ".svg")));
		sheet = new Sheet;
		sheet->box.size = box.size;
		sheet->title = title;
		addChild(sheet);
	}
	void label(float x, float y, std::string s, float size = 9.5f, int align = NVG_ALIGN_CENTER) {
		sheet->items.push_back({x, y, size, align, [=]() { return s; }});
	}
	void label(float x, float y, std::function<std::string()> f, float size = 9.5f) {
		sheet->items.push_back({x, y, size, NVG_ALIGN_CENTER, f});
	}
	void rule(float y) { sheet->rules.push_back(y); }
	void wire(float x0, float y0, float x1, float y1) { sheet->wires.push_back({{x0, y0, x1, y1}}); }
	FlatKnob* knob(float x, float y, int id, float size = 28.f) {
		FlatKnob* k = new FlatKnob;
		k->box.size = Vec(size, size);
		k->box.pos = Vec(x - size / 2, y - size / 2);
		k->module = module;
		k->paramId = id;
		k->initParamQuantity();
		addParam(k);
		return k;
	}
	Segments* segments(float x, float y, float w, float h, int id, std::vector<std::string> labels, int cols) {
		Segments* s = new Segments;
		s->box.pos = Vec(x, y);
		s->box.size = Vec(w, h);
		s->labels = labels;
		s->cols = cols;
		s->module = module;
		s->paramId = id;
		s->initParamQuantity();
		addParam(s);
		return s;
	}
	void in(float x, float y, NVGcolor c, int id) {
		FlatPort* p = createInputCentered<FlatPort>(Vec(x, y), module, id);
		p->color = c;
		addInput(p);
	}
	void out(float x, float y, NVGcolor c, int id) {
		FlatPort* p = createOutputCentered<FlatPort>(Vec(x, y), module, id);
		p->color = c;
		addOutput(p);
	}
	Readout* readout(float x, float y, float w, float h, std::function<std::string()> f, float size = 9.5f) {
		Readout* r = new Readout;
		r->box.pos = Vec(x, y);
		r->box.size = Vec(w, h);
		r->value = f;
		r->fontSize = size;
		addChild(r);
		return r;
	}
	Graph* graph(float x, float y, float w, float h, std::function<void(NVGcontext*, float, float)> f) {
		Graph* g = new Graph;
		g->box.pos = Vec(x, y);
		g->box.size = Vec(w, h);
		g->paint = f;
		addChild(g);
		return g;
	}
	void led(float x, float y, std::function<bool()> f) {
		Led* l = new Led;
		l->box.pos = Vec(x - 4.5f, y - 4.5f);
		l->on = f;
		addChild(l);
	}
};

inline std::string hz(float f) {
	float a = std::fabs(f);
	return a < 100.f ? string::f("%.2f", f) : a < 1000.f ? string::f("%.0f Hz", f) : a < 10000.f ? string::f("%.2fk", f / 1000.f) : string::f("%.1fk", f / 1000.f);
}
inline std::string khz(float f) { return string::f("%+.2f kHz", f / 1000.f); }

/** Ruler of the whole ether from edge to edge (kHz), with a mark. */
inline void ruler(NVGcontext* vg, float w, float h, float hzPos, float edge) {
	auto x = [&](float k) { return w / 2 + k / edge * w / 2; };
	line(vg, 0, h - 5, w, h - 5, GRID);
	int step = edge > 250.f ? 100 : edge > 100.f ? 50 : edge > 40.f ? 20 : 10;
	for (int k = -int(edge) / step * step; k <= edge; k += step) line(vg, x(k), h - (k ? 9 : 13), x(k), h - 5, k ? GRID : nvgRGB(0x7a, 0x92, 0x9a));
	if (std::fabs(hzPos) > 1e8f) return;
	float m = clamp(x(hzPos / 1000.f), 1.f, w - 1.f);
	line(vg, m, 3, m, h - 5, TRACE, 2.f);
}

}}  // namespace ui2::baseband
