// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"
#include "sink_engine.hpp"
#include <osdialog.h>

inline namespace baseband {


struct SinkModule : Module {
	enum ParamId { TARGET_PARAM, FREQ_PARAM, LEVEL_PARAM, PARAMS_LEN };
	enum InputId { IQ_INPUT, REC_INPUT, INPUTS_LEN };
	iq::SinkEngine engine;
	dsp::SchmittTrigger rec;
	bool recSeen = false;
	std::atomic<int> request{0};  // 1 = start, 2 = stop, handled on the UI thread

	SinkModule() {
		config(PARAMS_LEN, INPUTS_LEN, 0, 0);
		configSwitch(TARGET_PARAM, 0.f, 2.f, 1.f, "Destination", {"WAV file", "FL2000", "Red Pitaya"});
		configParam(FREQ_PARAM, std::log10(0.1f), std::log10(30.f), std::log10(2.1f), "Center frequency", " MHz", 10.f);
		configParam(LEVEL_PARAM, 0.f, 1.f, 0.77f, "Level", "%", 0.f, 100.f);
		configInput(IQ_INPUT, "IQ");
		configInput(REC_INPUT, "Record gate (WAV file only)");
	}
	iq::SinkEngine::Target target() { return iq::SinkEngine::Target(int(std::round(params[TARGET_PARAM].getValue()))); }
	void process(const ProcessArgs& args) override {
		iq::Cx x = getIQ(inputs[IQ_INPUT]);
		if (!std::isfinite(x.i) || !std::isfinite(x.q)) x = iq::Cx();
		engine.engineRate.store(args.sampleRate, std::memory_order_relaxed);
		engine.push(iq::Cx(x.i / FULL_SCALE, x.q / FULL_SCALE));
		// a gate may start a recording, but never a transmission; a gate already high at load is ignored
		float g = inputs[REC_INPUT].getVoltage();
		if (g < 0.1f) recSeen = true;
		if (recSeen && target() == iq::SinkEngine::FILE_WAV) {
			if (rec.process(g, 0.1f, 1.f)) request = 1;
			else if (!rec.isHigh() && engine.active() && inputs[REC_INPUT].isConnected() && gateStarted) request = 2;
		}
	}
	std::atomic<bool> gateStarted{false};
	void begin(bool fromGate) {
		if (engine.active()) return;
		engine.target = target();
		if (engine.target == iq::SinkEngine::FILE_WAV && engine.folder.empty()) {
			if (fromGate) return;
			chooseFolder();
			if (engine.folder.empty()) return;
		}
		gateStarted = fromGate;
		engine.start();
	}
	void chooseFolder() {
		char* p = osdialog_file(OSDIALOG_OPEN_DIR, engine.folder.empty() ? NULL : engine.folder.c_str(), NULL, NULL);
		if (p) { engine.folder = p; std::free(p); }
	}
	/** UI thread, every frame. */
	void service() {
		engine.center = 1e6 * std::pow(10.0, double(params[FREQ_PARAM].getValue()));
		engine.level = params[LEVEL_PARAM].getValue();
		int r = request.exchange(0);
		if (r == 1) begin(true);
		if (r == 2) engine.stop();
		if (engine.active() && engine.target != target()) engine.stop();
	}
	// A patch remembers where to send, but always opens silent.
	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "folder", json_string(engine.folder.c_str()));
		json_object_set_new(root, "host", json_string(engine.host.c_str()));
		json_object_set_new(root, "fileRate", json_integer(engine.fileRate));
		json_object_set_new(root, "outputs", json_integer(engine.outputs));
		json_object_set_new(root, "limiter", json_boolean(engine.limiter));
		return root;
	}
	void dataFromJson(json_t* root) override {
		if (engine.active()) return;
		json_t* j;
		if ((j = json_object_get(root, "folder")) && json_is_string(j)) engine.folder = json_string_value(j);
		if ((j = json_object_get(root, "host")) && json_is_string(j)) engine.host = json_string_value(j);
		if ((j = json_object_get(root, "fileRate"))) engine.fileRate = clamp(int(json_integer_value(j)), 8000, 2000000);
		if ((j = json_object_get(root, "limiter"))) engine.limiter = json_is_true(j);
		if ((j = json_object_get(root, "outputs"))) engine.outputs = clamp(int(json_integer_value(j)), 1, 3);
	}
};

struct SinkGo : ui2::Graph {
	SinkModule* m = nullptr;
	void step() override { if (m) m->service(); Graph::step(); }
};
struct HostField : ui::TextField {
	SinkModule* m = nullptr;
	void onSelectKey(const SelectKeyEvent& e) override {
		if (e.action == GLFW_PRESS && (e.key == GLFW_KEY_ENTER || e.key == GLFW_KEY_KP_ENTER)) {
			if (!m->engine.active()) m->engine.host = string::trim(text);
			if (ui::MenuOverlay* o = getAncestorOfType<ui::MenuOverlay>()) o->requestDelete();
			e.consume(this);
			return;
		}
		ui::TextField::onSelectKey(e);
	}
};

struct SinkWidget : ui2::Panel {
	SinkWidget(SinkModule* m) {
		using namespace ui2;
		typedef iq::SinkEngine E;
		base(m, "Sink", "Sink");
		segments(6, 24, 138, 18, SinkModule::TARGET_PARAM, {"File", "FL2000", "Red Pit."}, 3);
		auto target = [=]() { return m ? int(m->target()) : 1; };
		SinkGo* go = new SinkGo;
		go->m = m;
		go->box.pos = Vec(6, 48);
		go->box.size = Vec(138, 34);
		go->paint = [=](NVGcontext* vg, float w, float h) {
			int s = m ? m->engine.state.load() : 0;
			bool on = s == E::RUNNING, busy = s == E::WAITING || (m && s == E::RUNNING && m->engine.seconds() == 0.0);
			ui2::box(vg, 0, 0, w, h, on ? SIG_GATE : busy ? SIG_CV : SCREEN);
			text(vg, w / 2, h / 2, on ? (target() ? "ON AIR   stop" : "REC   stop") : busy ? "wait..   stop" : (target() ? "Transmit" : "Record"), 13, PAPER);
		};
		go->click = [=](Vec) {
			if (!m) return false;
			if (m->engine.active()) m->engine.stop();
			else m->begin(false);
			return true;
		};
		addChild(go);
		graph(6, 88, 138, 78, [=](NVGcontext* vg, float w, float h) {
			int t = target();
			float fs = m ? m->engine.engineRate.load() : 384000.f, band = std::min(fs, t == 0 ? float(m ? m->engine.fileRate : 333333) : 1e6f) / 2e6f;
			double c = m ? m->engine.center / 1e6 : 2.1;
			std::string msg = m ? m->engine.text() : "";
			double s = m ? m->engine.seconds() : 0.0;
			int64_t drop = m ? m->engine.dropouts.load() : 0;
			text(vg, 6, 11, t == 0 ? string::f("fs %d Hz", m ? m->engine.fileRate : 333333) : string::f("%.3f .. %.3f MHz", c - band, c + band), 9.5, TRACE, NVG_ALIGN_LEFT);
			if (!msg.empty()) {
				// wrap in two lines
				size_t cut = msg.size();
				if (cut > 24) { cut = msg.rfind(' ', 24); if (cut == std::string::npos) cut = 24; }
				text(vg, 6, 28, msg.substr(0, cut), 9.5, SIG_CV, NVG_ALIGN_LEFT);
				if (cut < msg.size()) text(vg, 6, 40, msg.substr(cut + 1), 9.5, SIG_CV, NVG_ALIGN_LEFT);
			}
			else {
				text(vg, 6, 28, string::f("%d:%04.1f", int(s) / 60, std::fmod(s, 60.0)), 11, PAPER, NVG_ALIGN_LEFT);
				if (t == 0) {
					text(vg, w - 6, 28, string::f("%.1f MB", s * (m ? m->engine.fileRate : 0) * 4 / 1e6), 9.5, PAPER, NVG_ALIGN_RIGHT);
					std::string f = m ? m->engine.fileName() : "";
					if (!f.empty()) { f = system::getFilename(f); text(vg, 6, 42, f.substr(0, 24), 8.5, nvgRGB(0x7a, 0x92, 0x9a), NVG_ALIGN_LEFT); }
				}
				else if (t == 2) {
					std::string h = m ? m->engine.host : "";
					text(vg, 6, 42, h.empty() ? "address: automatic" : h, 9, nvgRGB(0x7a, 0x92, 0x9a), NVG_ALIGN_LEFT);
				}
			}
			// what would spoil the signal comes first
			std::string warn;
			if (m && t != 0 && !APP->engine->getMasterModule()) warn = "no audio device: gaps";
			else if (m && fs < 190000.f) warn = string::f("engine %.0f kHz, set 384", fs / 1000.f);
			if (!warn.empty()) text(vg, 6, 55, warn, 9.5, SIG_CV, NVG_ALIGN_LEFT);
			bool run = m && m->engine.active();
			float pk = m ? m->engine.peakDb.load() : -120.f, lim = m ? m->engine.limitDb.load() : 0.f, share = m ? m->engine.clipShare.load() : 0.f;
			std::string s1 = !run || pk < -100.f ? "peak -" : share > 0.0005f ? string::f("CLIP %.1f%%", 100.f * share) : lim < -0.5f ? string::f("limit %.0f dB", lim) : string::f("peak %.0f dB", pk);
			text(vg, 6, 68, s1, 9.5, run && share > 0.0005f ? SIG_GATE : run && lim < -0.5f ? SIG_CV : nvgRGB(0x7a, 0x92, 0x9a), NVG_ALIGN_LEFT);
			text(vg, w - 6, 68, string::f("gaps %d", int(drop)), 9.5, drop ? SIG_GATE : nvgRGB(0x7a, 0x92, 0x9a), NVG_ALIGN_RIGHT);
		});
		label(44, 184, "Center"); knob(44, 212, SinkModule::FREQ_PARAM, 44);
		readout(12, 239, 64, 15, [=]() { return string::f("%.3f MHz", m ? std::pow(10.0, double(m->params[SinkModule::FREQ_PARAM].getValue())) : 2.1); });
		label(112, 184, "Level"); knob(112, 212, SinkModule::LEVEL_PARAM, 36);
		readout(92, 239, 40, 15, [=]() { return string::f("%.0f%%", 100.f * (m ? m->params[SinkModule::LEVEL_PARAM].getValue() : 0.77f)); });
		rule(280);
		label(40, 304, "IQ"); in(40, 325, SIG_IQ, SinkModule::IQ_INPUT);
		label(110, 304, "Rec gate"); in(110, 325, SIG_GATE, SinkModule::REC_INPUT);
	}
	void appendContextMenu(Menu* menu) override {
		SinkModule* m = getModule<SinkModule>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createBoolMenuItem("Limiter", "", [=]() { return m->engine.limiter.load(); }, [=](bool v) { m->engine.limiter = v; }));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("WAV file"));
		menu->addChild(createMenuItem("Folder", m->engine.folder.empty() ? "not set" : system::getFilename(m->engine.folder), [=]() { m->chooseFolder(); }, m->engine.active()));
		for (int r : {192000, 250000, 333333, 500000, 1000000})
			menu->addChild(createCheckMenuItem(string::f("%d Hz", r), "", [=]() { return m->engine.fileRate == r; }, [=]() { m->engine.fileRate = r; }, m->engine.active()));
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuLabel("Red Pitaya: address, Enter to accept (empty = find)"));
		HostField* f = new HostField;
		f->box.size.x = 220;
		f->m = m;
		f->placeholder = "192.168.2.2";
		f->setText(m->engine.host);
		menu->addChild(f);
		static const char* outs[3] = {"OUT1", "OUT2", "OUT1 and OUT2"};
		for (int n = 1; n <= 3; n++)
			menu->addChild(createCheckMenuItem(outs[n - 1], "", [=]() { return m->engine.outputs == n; }, [=]() { m->engine.outputs = n; }, m->engine.active()));
	}
};
Model* modelSink = createModel<SinkModule, SinkWidget>("Sink");

}  // namespace baseband
