// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"

inline namespace baseband {


static void drawLabel(NVGcontext* vg, float x, float y, const std::string& s, float size, NVGcolor c, int align = NVG_ALIGN_CENTER) {
	ui2::text(vg, x, y, s, size - 0.5f, c, align);
}

struct Fall : KhzModule {
	enum ParamId { CURSOR_PARAM, CENTER_PARAM, ZOOM_PARAM, SPEED_PARAM, FLOOR_PARAM, RANGE_PARAM, THR_PARAM, FREEZE_PARAM, PARAMS_LEN };
	enum InputId { IQ_INPUT, CURSOR_INPUT, FREEZE_INPUT, INPUTS_LEN };
	enum OutputId { TUNE_OUTPUT, LEVEL_OUTPUT, GATE_OUTPUT, OUTPUTS_LEN };
	enum LightId { FREEZE_LIGHT, GATE_LIGHT, LIGHTS_LEN };

	// The audio thread only writes samples here; spectra are computed on the UI thread.
	static const int RING = 1 << 18;
	std::vector<iq::Cx> ring;
	std::atomic<int64_t> written{0};
	std::atomic<float> cursorHz{0.f}, levelDb{-120.f}, rate{48000.f}, probeWidth{5000.f};
	std::atomic<bool> frozen{false};
	iq::Probe probe;
	float lastWidth = 0.f, lastRate = 0.f;

	Fall() : ring(RING) {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configParam<KhzQuantity>(CURSOR_PARAM, -150.f, 150.f, 0.f, "Cursor", " kHz");
		configParam<KhzQuantity>(CENTER_PARAM, -150.f, 150.f, 0.f, "View center", " kHz");
		configParam(ZOOM_PARAM, 0.f, 7.f, 0.f, "Zoom", "x", 2.f, 1.f);
		configParam(SPEED_PARAM, 5.f, 60.f, 30.f, "Speed", " rows/s");
		configParam(FLOOR_PARAM, -140.f, -30.f, -90.f, "Black level", " dB");
		configParam(RANGE_PARAM, 15.f, 120.f, 70.f, "Range from black to white", " dB");
		configParam(THR_PARAM, -100.f, 0.f, -40.f, "Gate threshold", " dB");
		configSwitch(FREEZE_PARAM, 0.f, 1.f, 0.f, "Freeze", {"Off", "On"});
		configInput(IQ_INPUT, "IQ");
		configInput(CURSOR_INPUT, "Cursor (30 kHz/V)");
		configInput(FREEZE_INPUT, "Freeze gate");
		configOutput(TUNE_OUTPUT, "Cursor frequency (30 kHz/V), patch to QLO TUNE");
		configOutput(LEVEL_OUTPUT, "Level under the cursor (0-10 V = -80..0 dB)");
		configOutput(GATE_OUTPUT, "Something is under the cursor");
	}
	void process(const ProcessArgs& args) override {
		float width = probeWidth.load(std::memory_order_relaxed);
		if (width != lastWidth || args.sampleRate != lastRate) {
			lastWidth = width; lastRate = args.sampleRate;
			probe.configure(width, args.sampleRate);
			rate = args.sampleRate;
		}
		iq::Cx x = getIQ(inputs[IQ_INPUT]);
		if (!std::isfinite(x.i) || !std::isfinite(x.q)) x = iq::Cx();
		x.i /= FULL_SCALE;
		x.q /= FULL_SCALE;
		int64_t w = written.load(std::memory_order_relaxed);
		ring[w & (RING - 1)] = x;
		written.store(w + 1, std::memory_order_release);

		float hz = clamp(params[CURSOR_PARAM].getValue() * 1000.f + inputs[CURSOR_INPUT].getVoltage() * TUNE_HZ_PER_V, -0.5f * args.sampleRate, 0.5f * args.sampleRate);
		probe.step(x, hz, params[THR_PARAM].getValue());
		cursorHz.store(hz, std::memory_order_relaxed);
		levelDb.store(probe.levelDb, std::memory_order_relaxed);
		bool fz = params[FREEZE_PARAM].getValue() > 0.5f || inputs[FREEZE_INPUT].getVoltage() >= 1.f;
		frozen.store(fz, std::memory_order_relaxed);
		outputs[TUNE_OUTPUT].setVoltage(hz / TUNE_HZ_PER_V);
		outputs[LEVEL_OUTPUT].setVoltage(clamp((probe.levelDb + 80.f) / 8.f, 0.f, 10.f));
		outputs[GATE_OUTPUT].setVoltage(probe.open ? 10.f : 0.f);
		lights[FREEZE_LIGHT].setBrightness(fz);
		lights[GATE_LIGHT].setBrightness(probe.open);
	}
	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "probeWidth", json_real(probeWidth));
		return root;
	}
	void dataFromJson(json_t* root) override {
		json_t* w = json_object_get(root, "probeWidth");
		if (w) probeWidth = clamp(float(json_number_value(w)), 100.f, 100000.f);
	}
};

struct FallDisplay : Display {
	static const int W = 640, H = 240;
	static const int SPEC_H = 50, AXIS_H = 15;
	struct Row { float lo = 0.f, hi = 0.f; std::vector<float> db; };

	Fall* module = nullptr;
	std::vector<Row> rows;
	int head = 0;               // newest row
	int64_t nextRow = 0;
	iq::Spectrum spectrum;
	std::vector<float> power;
	std::vector<uint8_t> pixels;
	uint8_t palette[256][4];
	int image = -1;
	float dragX = 0.f;

	FallDisplay() : rows(H), pixels(W * H * 4, 0) {
		static const float stops[6][4] = {{0.f, 6, 10, 14}, {.25f, 12, 38, 66}, {.5f, 24, 128, 140}, {.72f, 116, 214, 150}, {.88f, 246, 214, 96}, {1.f, 255, 250, 235}};
		for (int n = 0; n < 256; n++) {
			float v = n / 255.f;
			int s = 0;
			while (s < 4 && v > stops[s + 1][0]) s++;
			float t = (v - stops[s][0]) / (stops[s + 1][0] - stops[s][0]);
			for (int c = 0; c < 3; c++) palette[n][c] = uint8_t(stops[s][c + 1] + t * (stops[s + 1][c + 1] - stops[s][c + 1]));
			palette[n][3] = 255;
		}
	}
	~FallDisplay() { if (image >= 0) nvgDeleteImage(APP->window->vg, image); }
	void onContextDestroy(const ContextDestroyEvent& e) override {
		if (image >= 0) nvgDeleteImage(e.vg, image);
		image = -1;
		Display::onContextDestroy(e);
	}

	void view(float& lo, float& hi) {
		float fs = module->rate;
		float span = fs / std::pow(2.f, module->params[Fall::ZOOM_PARAM].getValue());
		float c = module->params[Fall::CENTER_PARAM].getValue() * 1000.f;
		c = clamp(c, -0.5f * (fs - span), 0.5f * (fs - span));
		lo = c - 0.5f * span;
		hi = c + 0.5f * span;
	}

	void addRow(int64_t end, int rowLen, float lo, float hi) {
		float fs = module->rate;
		int n = 2048;
		while (n < 65536 && fs / n > (hi - lo) / W) n *= 2;
		spectrum.setSize(n);
		power.assign(n, 0.f);
		int count = clamp(rowLen / n, 1, 8);
		for (int s = 0; s < count; s++) {
			int64_t start = std::max<int64_t>(end - n - int64_t(rowLen) * s / count, 0);
			for (int k = 0; k < n; k++) spectrum.load(k, module->ring[(start + k) & (Fall::RING - 1)]);
			spectrum.add(power, 1.f / count);
		}
		head = (head + H - 1) % H;
		Row& r = rows[head];
		r.lo = lo; r.hi = hi;
		r.db.resize(W);
		// strongest bin wins, so narrow stations never vanish between pixels
		double bin = (hi - lo) / W * n / fs, b0 = (lo / fs + 0.5) * n;
		for (int px = 0; px < W; px++) {
			int a = clamp(int(std::floor(b0 + px * bin + 0.5)), 0, n - 1);
			int b = clamp(int(std::floor(b0 + (px + 1) * bin + 0.5)), a + 1, n);
			float p = 0.f;
			for (int k = a; k < b; k++) p = std::max(p, power[k]);
			r.db[px] = 10.f * std::log10(p + 1e-16f);
		}
	}

	void step() override {
		if (module) {
			float fs = module->rate;
			int rowLen = std::max(1, int(fs / module->params[Fall::SPEED_PARAM].getValue()));
			int64_t now = module->written.load(std::memory_order_acquire);
			if (module->frozen || now < nextRow - 2 * rowLen) nextRow = now + rowLen;
			// after a stall skip ahead instead of catching up
			if (now - nextRow > 4 * int64_t(rowLen)) nextRow = now;
			float lo, hi;
			view(lo, hi);
			while (nextRow <= now) {
				if (now >= 2048) addRow(nextRow, std::min(rowLen, 100000), lo, hi);
				nextRow += rowLen;
			}
		}
		Display::step();
	}

	/** Old rows are redrawn in the current view, so history follows zoom and center. */
	void paint(float lo, float hi) {
		float floorDb = module->params[Fall::FLOOR_PARAM].getValue();
		float scale = 255.f / module->params[Fall::RANGE_PARAM].getValue();
		for (int y = 0; y < H; y++) {
			const Row& r = rows[(head + y) % H];
			uint8_t* out = &pixels[y * W * 4];
			bool empty = r.db.empty();
			float m = empty ? 0.f : (hi - lo) / (r.hi - r.lo);
			float o = empty ? 0.f : (lo - r.lo) / (r.hi - r.lo) * W + 0.5f * m;
			for (int px = 0; px < W; px++) {
				float v = -200.f;
				float a = o + px * m;
				if (!empty && a >= 0.f && a < W) {
					int k = int(a), k1 = std::min(W, int(a + std::max(1.f, m)));
					v = r.db[k];
					for (int j = k + 1; j < k1; j++) v = std::max(v, r.db[j]);
				}
				int c = clamp(int((v - floorDb) * scale), 0, 255);
				memcpy(out + px * 4, palette[c], 4);
			}
		}
	}

	float xOf(float hz, float lo, float hi) { return (hz - lo) / (hi - lo) * box.size.x; }

	void drawLit(NVGcontext* vg) override {
		float w = box.size.x, h = box.size.y, top = SPEC_H + AXIS_H;
		if (!module) {
			drawLabel(vg, w / 2, h / 2, "WATERFALL", 16, nvgRGB(0x8a, 0x9c, 0xa2));
			return;
		}
		float lo, hi;
		view(lo, hi);
		paint(lo, hi);
		if (image < 0) image = nvgCreateImageRGBA(vg, W, H, 0, pixels.data());
		else nvgUpdateImage(vg, image, pixels.data());
		nvgBeginPath(vg);
		nvgRect(vg, 0, top, w, h - top);
		nvgFillPaint(vg, nvgImagePattern(vg, 0, top, w, h - top, 0, image, 1.f));
		nvgFill(vg);

		float floorDb = module->params[Fall::FLOOR_PARAM].getValue();
		float range = module->params[Fall::RANGE_PARAM].getValue();
		auto yOf = [&](float db) { return SPEC_H - 2.f - clamp((db - floorDb) / range, 0.f, 1.f) * (SPEC_H - 6.f); };
		const Row& r = rows[head];
		if (!r.db.empty()) {
			nvgBeginPath(vg);
			for (int px = 0; px < W; px++) {
				float x = xOf(r.lo + (px + 0.5f) / W * (r.hi - r.lo), lo, hi), y = yOf(r.db[px]);
				if (px) nvgLineTo(vg, x, y); else nvgMoveTo(vg, x, y);
			}
			nvgStrokeColor(vg, ui2::TRACE);
			nvgStrokeWidth(vg, 1.f);
			nvgStroke(vg);
		}
		// frequency axis: 1-2-5 steps, 5 to 12 labels
		float span = hi - lo, stepHz = 100.f;
		static const float mult[3] = {2.f, 2.5f, 2.f};
		for (int n = 0; span / stepHz > 9.f; n++) stepHz *= mult[n % 3];
		for (float f = std::ceil(lo / stepHz) * stepHz; f <= hi; f += stepHz) {
			float x = xOf(f, lo, hi);
			nvgBeginPath(vg);
			nvgRect(vg, x - 0.5f, SPEC_H, 1, 3);
			nvgFillColor(vg, nvgRGB(0x8a, 0x9c, 0xa2));
			nvgFill(vg);
			if (x > 14 && x < w - 14)
				drawLabel(vg, x, SPEC_H + 9, string::f(stepHz < 1000.f ? "%.1f" : "%.0f", f / 1000.f + 0.f), 9.5, nvgRGB(0x8a, 0x9c, 0xa2));
		}
		// cursor, its window and the gate threshold
		float hz = module->cursorHz, half = module->probeWidth / 2;
		float x = xOf(hz, lo, hi), x0 = xOf(hz - half, lo, hi), x1 = xOf(hz + half, lo, hi);
		nvgBeginPath(vg);
		nvgRect(vg, x0, 0, x1 - x0, h);
		nvgFillColor(vg, nvgRGBA(0xe8, 0xa3, 0x3d, 0x24));
		nvgFill(vg);
		nvgBeginPath(vg);
		nvgRect(vg, x - 0.5f, 0, 1, h);
		nvgFillColor(vg, ui2::SIG_CV);
		nvgFill(vg);
		float yt = yOf(module->params[Fall::THR_PARAM].getValue());
		nvgBeginPath(vg);
		nvgRect(vg, x - std::max(10.f, x - x0), yt - 0.5f, 2 * std::max(10.f, x - x0), 1.2f);
		nvgFillColor(vg, ui2::SIG_CV);
		nvgFill(vg);
		bool left = x > w - 80;
		drawLabel(vg, x + (left ? -5 : 5), 8, string::f("%+.2f", hz / 1000.f), 12, ui2::SIG_CV, left ? NVG_ALIGN_RIGHT : NVG_ALIGN_LEFT);
		if (module->frozen) drawLabel(vg, w - 6, h - 8, "FROZEN", 11, ui2::PAPER, NVG_ALIGN_RIGHT);
	}

	void setCursor(float x) {
		float lo, hi;
		view(lo, hi);
		float hz = lo + x / box.size.x * (hi - lo);
		// the CV input stays in force, so subtract it to land under the mouse
		hz -= module->cursorHz - module->params[Fall::CURSOR_PARAM].getValue() * 1000.f;
		module->paramQuantities[Fall::CURSOR_PARAM]->setValue(hz / 1000.f);
	}
	void onButton(const ButtonEvent& e) override {
		if (module && e.action == GLFW_PRESS && e.button == GLFW_MOUSE_BUTTON_LEFT) {
			e.consume(this);
			dragX = e.pos.x;
			setCursor(dragX);
			return;
		}
		Display::onButton(e);
	}
	void onDragMove(const DragMoveEvent& e) override {
		if (!module || e.button != GLFW_MOUSE_BUTTON_LEFT) return;
		dragX += e.mouseDelta.x / getAbsoluteZoom();
		setCursor(clamp(dragX, 0.f, box.size.x));
	}
	/** Double click: jump to the strongest signal nearby. */
	void onDoubleClick(const DoubleClickEvent& e) override {
		if (!module || rows[head].db.empty()) return;
		int at = clamp(int(dragX / box.size.x * W), 0, W - 1), best = at;
		std::vector<float> sum(W, 0.f);
		for (int y = 0; y < 16; y++) {
			const Row& r = rows[(head + y) % H];
			if (r.db.size() != size_t(W) || r.lo != rows[head].lo || r.hi != rows[head].hi) break;
			for (int px = 0; px < W; px++) sum[px] += std::pow(10.f, r.db[px] / 10.f);
		}
		for (int px = std::max(0, at - 24); px <= std::min(W - 1, at + 24); px++)
			if (sum[px] > sum[best]) best = px;
		setCursor((best + 0.5f) / W * box.size.x);
	}
	/** Wheel: zoom around the mouse. */
	void onHoverScroll(const HoverScrollEvent& e) override {
		if (!module || (APP->window->getMods() & RACK_MOD_MASK)) { Display::onHoverScroll(e); return; }
		e.consume(this);
		float lo, hi;
		view(lo, hi);
		float rel = e.pos.x / box.size.x, hz = lo + rel * (hi - lo);
		ParamQuantity* z = module->paramQuantities[Fall::ZOOM_PARAM];
		z->setValue(z->getValue() + e.scrollDelta.y * 0.006f);
		float span = module->rate / std::pow(2.f, z->getValue());
		module->paramQuantities[Fall::CENTER_PARAM]->setValue((hz + (0.5f - rel) * span) / 1000.f);
	}
};

struct FallWidget : ui2::Panel {
	FallWidget(Fall* m) {
		using namespace ui2;
		base(m, "Fall", "Waterfall");
		FallDisplay* d = createWidget<FallDisplay>(Vec(6, 24));
		d->box.size = Vec(438, 226);
		d->module = m;
		addChild(d);
		static const char* names[7] = {"Cursor", "Center", "Zoom", "Speed", "Black", "Range", "Threshold"};
		static const char* fmt[7] = {"%+.2fk", "%+.1fk", "%.1fx", "%.0f/s", "%.0f dB", "%.0f dB", "%.0f dB"};
		for (int n = 0; n < 7; n++) {
			float x = 36 + 63 * n;
			label(x, 260, names[n]);
			knob(x, 281, Fall::CURSOR_PARAM + n);
			readout(x - 25, 298, 50, 14, [=]() {
				static const float def[7] = {0, 0, 0, 30, -90, 70, -40};
				float v = m ? m->params[Fall::CURSOR_PARAM + n].getValue() : def[n];
				if (n == 0 && m) v = m->cursorHz / 1000.f;
				return string::f(fmt[n], n == 2 ? std::pow(2.f, v) : v);
			});
		}
		rule(319);
		label(36, 330, "IQ"); in(36, 348, SIG_IQ, Fall::IQ_INPUT);
		label(99, 330, "Cursor"); in(99, 348, SIG_CV, Fall::CURSOR_INPUT);
		label(162, 330, "Freeze"); in(162, 348, SIG_GATE, Fall::FREEZE_INPUT);
		segments(182, 339, 52, 18, Fall::FREEZE_PARAM, {"Freeze"}, 1)->lit = [=]() { return m && m->frozen; };
		label(288, 330, "Tune"); out(288, 348, SIG_CV, Fall::TUNE_OUTPUT);
		label(351, 330, "Level"); out(351, 348, SIG_CV, Fall::LEVEL_OUTPUT);
		label(414, 330, "Gate"); out(414, 348, SIG_GATE, Fall::GATE_OUTPUT);
		led(393, 348, [=]() { return m && m->probe.open; });
	}
	void appendContextMenu(Menu* menu) override {
		Fall* m = getModule<Fall>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Cursor window (LEVEL and GATE)"));
		for (float k : {1.f, 3.f, 5.f, 10.f, 20.f})
			menu->addChild(createCheckMenuItem(string::f("%g kHz", k), "",
				[=]() { return m->probeWidth == k * 1000.f; }, [=]() { m->probeWidth = k * 1000.f; }));
	}
};
Model* modelFall = createModel<Fall, FallWidget>("Fall");

}  // namespace baseband
