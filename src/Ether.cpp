// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"
#include "wav.hpp"
#include <osdialog.h>
#include <patch.hpp>

inline namespace baseband {


struct Ether : Module {
	enum ParamId { PLAY_PARAM, FLIP_PARAM, LEVEL_PARAM, PARAMS_LEN };
	enum InputId { RST_INPUT, INPUTS_LEN };
	enum OutputId { IQ_OUTPUT, OUTPUTS_LEN };
	enum LightId { PLAY_LIGHT, FLIP_LIGHT, LIGHTS_LEN };

	// Files are opened and deleted on the UI thread; the audio thread only swaps pointers.
	std::atomic<WavFile*> pending{nullptr}, trash{nullptr};
	WavFile* wav = nullptr;
	std::atomic<double> seekTo{-1.0}, progress{0.0};
	std::atomic<bool> reconfigure{false};
	int64_t playFrame = 0;
	iq::Resampler resampler;
	iq::TestEther test;
	dsp::SchmittTrigger rstTrigger;

	// UI-side information
	std::string path, info, error, missing, lookedNear;
	double seconds = 0;
	std::atomic<bool> forceRate{false};

	Ether() {
		config(PARAMS_LEN, INPUTS_LEN, OUTPUTS_LEN, LIGHTS_LEN);
		configSwitch(PLAY_PARAM, 0.f, 1.f, 1.f, "Play", {"Stop", "Play"});
		configSwitch(FLIP_PARAM, 0.f, 1.f, 0.f, "Flip spectrum (swap I and Q)", {"Off", "On"});
		configParam(LEVEL_PARAM, 0.f, 2.f, 1.f, "Level", "%", 0.f, 100.f);
		configInput(RST_INPUT, "Back to start trigger");
		configOutput(IQ_OUTPUT, "IQ");
	}
	~Ether() {
		delete pending.load();
		delete trash.load();
		delete wav;
	}

	double fileRate(const WavFile* w) { return forceRate ? 333333.0 : w->rate; }

	bool load(const std::string& p) {
		WavFile* w = new WavFile;
		std::string e = w->open(p);
		if (!e.empty()) { delete w; error = e; return false; }
		error = missing = "";
		path = p;
		seconds = w->frames / fileRate(w);
		info = string::f("%g kHz  %s%d  %dch", fileRate(w) / 1000.0, w->isFloat ? "float" : "int", w->bits, w->channels);
		progress = 0.0;
		delete pending.exchange(w);
		return true;
	}

	// Recordings that come with the plugin are saved as "plugin:name.wav", so example patches open on any computer.
	static std::string bundledDir() { return asset::plugin(pluginInstance, "ethers"); }
	static std::string slashes(std::string p) { std::replace(p.begin(), p.end(), '\\', '/'); return p; }
	static std::string baseName(const std::string& p) { std::string q = slashes(p); return q.substr(q.find_last_of('/') + 1); }
	static std::string portable(const std::string& p) {
		std::string dir = slashes(bundledDir()) + "/", q = slashes(p);
		return string::startsWith(q, dir) ? "plugin:" + q.substr(dir.size()) : p;
	}
	/** Opens a saved path. A file that is gone is remembered, so saving the patch does not lose it. */
	void restore(const std::string& saved) {
		bool bundled = string::startsWith(saved, "plugin:");
		// only the name counts: a patch must not reach outside the folder
		if (load(bundled ? system::join(bundledDir(), baseName(saved.substr(7))) : saved)) return;
		missing = saved;
		error = "Not found: " + baseName(bundled ? saved.substr(7) : saved);
	}
	/** Then the file may lie next to the patch: this is how a patch travels with its recording. */
	void lookNearPatch(const std::string& patchPath) {
		if (missing.empty() || patchPath.empty() || patchPath == lookedNear) return;
		lookedNear = patchPath;
		std::string e = error, beside = system::join(system::getDirectory(patchPath), baseName(string::startsWith(missing, "plugin:") ? missing.substr(7) : missing));
		if (!system::isFile(beside) || !load(beside)) error = e;
	}
	void setForce(bool f) {
		forceRate = f;
		if (!path.empty()) load(path);
	}
	void collect() { delete trash.exchange(nullptr); }

	void onSampleRateChange(const SampleRateChangeEvent& e) override { reconfigure = true; }

	void process(const ProcessArgs& args) override {
		if (pending.load(std::memory_order_relaxed) && !trash.load()) {
			trash = wav;
			wav = pending.exchange(nullptr);
			playFrame = 0;
			reconfigure = true;
		}
		if (reconfigure.exchange(false) && wav)
			resampler.configure(fileRate(wav), args.sampleRate);
		if (rstTrigger.process(inputs[RST_INPUT].getVoltage(), 0.1f, 1.f))
			playFrame = 0;

		bool play = params[PLAY_PARAM].getValue() > 0.5f;
		bool flip = params[FLIP_PARAM].getValue() > 0.5f;
		lights[PLAY_LIGHT].setBrightness(play);
		lights[FLIP_LIGHT].setBrightness(flip);
		iq::Cx x;
		if (play && wav) {
			double s = seekTo.exchange(-1.0);
			if (s >= 0.0) playFrame = std::min(int64_t(s * wav->frames), wav->frames - 1);
			x = resampler.step([this]() {
				iq::Cx f = wav->frame(playFrame);
				if (++playFrame >= wav->frames) playFrame = 0;
				return f;
			});
			wav->readPos.store(playFrame, std::memory_order_relaxed);
			progress.store(double(playFrame) / wav->frames, std::memory_order_relaxed);
		}
		else if (play) {
			x = test.step(args.sampleRate);
		}
		float g = params[LEVEL_PARAM].getValue() * FULL_SCALE;
		if (flip) std::swap(x.i, x.q);
		setIQ(outputs[IQ_OUTPUT], iq::Cx(x.i * g, x.q * g));
	}

	json_t* dataToJson() override {
		json_t* root = json_object();
		json_object_set_new(root, "path", json_string((missing.empty() ? portable(path) : missing).c_str()));
		json_object_set_new(root, "force333", json_boolean(forceRate));
		return root;
	}
	void dataFromJson(json_t* root) override {
		forceRate = json_is_true(json_object_get(root, "force333"));
		json_t* p = json_object_get(root, "path");
		if (p && json_string_length(p)) restore(json_string_value(p));
	}
	void dialog() {
		std::string dir = path.empty() ? asset::user("") : system::getDirectory(path);
		osdialog_filters* f = osdialog_filters_parse("WAV:wav,WAV");
		char* p = osdialog_file(OSDIALOG_OPEN, dir.c_str(), NULL, f);
		osdialog_filters_free(f);
		if (p) { load(p); std::free(p); }
	}
};

struct EtherScreen : ui2::Graph {
	Ether* m = nullptr;
	void step() override {
		if (m) {
			m->collect();
			m->lookNearPatch(APP->patch->path);
		}
		Graph::step();
	}
};

struct EtherWidget : ui2::Panel {
	static std::string clock(double s) { return string::f("%d:%02d", int(s) / 60, int(s) % 60); }
	EtherWidget(Ether* m) {
		using namespace ui2;
		base(m, "Ether", "Ether");
		EtherScreen* g = new EtherScreen;
		g->m = m;
		g->box.pos = Vec(6, 24);
		g->box.size = Vec(168, 100);
		g->paint = [=](NVGcontext* vg, float w, float h) {
			bool file = m && !m->path.empty();
			std::string name = file ? system::getFilename(m->path) : "test ether";
			if (name.size() > 27) name = name.substr(0, 14) + ".." + name.substr(name.size() - 11);
			text(vg, 7, 12, name, 11, TRACE, NVG_ALIGN_LEFT);
			if (m && !m->error.empty()) text(vg, 7, 28, m->error.substr(0, 32), 9.5, SIG_GATE, NVG_ALIGN_LEFT);
			else text(vg, 7, 28, file ? m->info : "AM -60    FM +40    USB +100", 9.5, PAPER, NVG_ALIGN_LEFT);
			text(vg, 7, 45, "click to load a WAV", 9.5, nvgRGB(0x7a, 0x92, 0x9a), NVG_ALIGN_LEFT);
			double p = file ? m->progress.load() : 0.0;
			if (file) {
				text(vg, 7, h - 25, clock(p * m->seconds), 9.5, PAPER, NVG_ALIGN_LEFT);
				text(vg, w - 7, h - 25, clock(m->seconds), 9.5, PAPER, NVG_ALIGN_RIGHT);
			}
			ui2::box(vg, 7, h - 15, w - 14, 8, GRID);
			ui2::box(vg, 7, h - 15, (w - 14) * p, 8, TRACE);
		};
		g->click = [=](Vec pos) {
			if (!m) return false;
			if (pos.y < 78) m->dialog();
			else if (!m->path.empty()) m->seekTo = clamp((pos.x - 7.f) / 154.f, 0.f, 1.f);
			return true;
		};
		addChild(g);
		segments(6, 134, 80, 22, Ether::PLAY_PARAM, {"Play"}, 1)->fontSize = 11;
		segments(94, 134, 80, 22, Ether::FLIP_PARAM, {"Flip I / Q"}, 1)->fontSize = 11;
		rule(172);
		label(90, 188, "Level"); knob(90, 218, Ether::LEVEL_PARAM, 44);
		readout(68, 245, 44, 16, [=]() { return string::f("%.0f%%", 100.f * (m ? m->params[Ether::LEVEL_PARAM].getValue() : 1.f)); });
		rule(284);
		label(30, 306, "Restart"); in(30, 327, SIG_GATE, Ether::RST_INPUT);
		label(150, 306, "IQ"); out(150, 327, SIG_IQ, Ether::IQ_OUTPUT);
	}
	void appendContextMenu(Menu* menu) override {
		Ether* m = getModule<Ether>();
		menu->addChild(new MenuSeparator);
		menu->addChild(createMenuItem("Load IQ WAV", "", [=]() { m->dialog(); }));
		std::vector<std::string> bundled;
		if (system::isDirectory(Ether::bundledDir()))
			for (const std::string& f : system::getEntries(Ether::bundledDir()))
				if (string::lowercase(system::getExtension(f)) == ".wav") bundled.push_back(f);
		if (!bundled.empty()) {
			std::sort(bundled.begin(), bundled.end());
			menu->addChild(createSubmenuItem("Example ethers", "", [=](Menu* sub) {
				for (const std::string& f : bundled)
					sub->addChild(createCheckMenuItem(system::getStem(f), "", [=]() { return m->path == f; }, [=]() { m->load(f); }));
			}));
		}
		menu->addChild(createBoolMenuItem("Treat file as 333333 Hz", "",
			[=]() { return m->forceRate.load(); }, [=](bool v) { m->setForce(v); }));
	}
};
Model* modelEther = createModel<Ether, EtherWidget>("Ether");

}  // namespace baseband
