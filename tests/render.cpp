// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Plays a patch without Rack: render patch.json seconds out.wav [rate]
// FUNDAMENTAL=<path to the plugin.so of VCV Free> lets it play patches with the standard modules
#include "../src/ui.hpp"
#include "../src/util_dsp.hpp"
#include <map>
#include <dlfcn.h>
Plugin plug;
int main(int argc, char** argv) {
	random::init(); init(&plug); Plugin std2; std2.slug = "Fundamental"; if (const char* so = getenv("FUNDAMENTAL")) { std2.path = system::getDirectory(so); void* h = dlopen(so, RTLD_NOW | RTLD_LOCAL); if (!h) { puts(dlerror()); return 1; } ((void (*)(Plugin*)) dlsym(h, "init"))(&std2); }
	json_error_t je; json_t* root = json_load_file(argv[1], 0, &je); double secs = atof(argv[2]); float fs = argc > 4 ? atof(argv[4]) : 384000;
	std::map<int64_t, Module*> mods; std::vector<Module*> list; std::vector<std::string> names; int64_t audioId = -1; float audio[2] = {0, 0}, audioIn[2] = {0, 0}; size_t i; json_t* j;
	json_array_foreach(json_object_get(root, "modules"), i, j) { std::string slug = json_string_value(json_object_get(j, "model")); int64_t id = json_integer_value(json_object_get(j, "id")); if (slug == "AudioInterface2") { audioId = id; continue; }
		if (slug == "Notes") continue; bool found = false; for (Model* m : (!strcmp(json_string_value(json_object_get(j, "plugin")), "Fundamental") ? std2 : plug).models) if (m->slug == slug) { found = true; Module* x = m->createModule(); size_t k; json_t* p; json_array_foreach(json_object_get(j, "params"), k, p) x->params[json_integer_value(json_object_get(p, "id"))].setValue(json_number_value(json_object_get(p, "value"))); if (json_t* d = json_object_get(j, "data")) x->dataFromJson(d); Module::SampleRateChangeEvent e; e.sampleRate = fs; e.sampleTime = 1 / fs; x->onSampleRateChange(e); mods[id] = x; list.push_back(x); names.push_back(slug + "#" + std::to_string(id)); for (auto& o : x->outputs) o.channels = 0; } if (!found) { printf("no module %s\n", slug.c_str()); return 1; } }
	struct C { Module *a, *b; int o, i; }; std::vector<C> cs;
	json_array_foreach(json_object_get(root, "cables"), i, j) { C c; int64_t a = json_integer_value(json_object_get(j, "outputModuleId")), b = json_integer_value(json_object_get(j, "inputModuleId")); c.o = json_integer_value(json_object_get(j, "outputId")); c.i = json_integer_value(json_object_get(j, "inputId")); if (!mods.count(a) || (b != audioId && !mods.count(b))) { printf("bad cable\n"); return 1; } c.a = mods[a]; c.b = b == audioId ? NULL : mods[b]; c.a->outputs[c.o].channels = 1; if (c.b) c.b->inputs[c.i].channels = 1; cs.push_back(c); }
	iq::Resampler rs; rs.configure(fs, 48000); FILE* f = fopen(argv[3], "wb"); std::vector<int16_t> pcm; std::vector<float> peak(list.size() * 8, 0.f); Module::ProcessArgs a; a.sampleRate = fs; a.sampleTime = 1 / fs; a.frame = 0; int64_t outN = secs * 48000; double t0 = system::getTime();
	auto tick = [&]() { for (Module* m : list) m->process(a); a.frame++; audioIn[0] = audioIn[1] = 0; for (C& c : cs) { Output& o = c.a->outputs[c.o]; if (!c.b) { audioIn[c.i] += o.voltages[0]; continue; } Input& in = c.b->inputs[c.i]; in.channels = o.channels; for (int k = 0; k < o.channels; k++) in.voltages[k] = o.voltages[k]; } audio[0] = audioIn[0]; audio[1] = audioIn[1];
		if (a.frame % 16 == 0) for (size_t m = 0; m < list.size(); m++) for (size_t o = 0; o < list[m]->outputs.size() && o < 8; o++) peak[m * 8 + o] = std::max(peak[m * 8 + o], std::fabs(list[m]->outputs[o].voltages[0])); return iq::Cx(audio[0] / 10, audio[1] / 10); };
	Module* scan = NULL; for (size_t m = 0; m < list.size(); m++) if (names[m].find("Scan") == 0) scan = list[m]; float last = 0;
	for (int64_t n = 0; n < outN; n++) { iq::Cx v = rs.step(tick); pcm.push_back(int16_t(clamp(v.i, -1.f, 1.f) * 32767)); pcm.push_back(int16_t(clamp(v.q, -1.f, 1.f) * 32767)); if (scan) { float h = scan->outputs[1].voltages[0]; if (h > 5 && last < 5) printf("%.1fs:%+.0f ", n / 48000., scan->outputs[0].voltages[0] * 30); last = h; } }
	printf("\nCPU %.0f%% of one core\n", 100 * (system::getTime() - t0) / secs); for (size_t m = 0; m < list.size(); m++) { printf("%-10s", names[m].c_str()); for (size_t o = 0; o < list[m]->outputs.size() && o < 8; o++) printf(" %6.2f", peak[m * 8 + o]); printf("\n"); }
	uint32_t ds = pcm.size() * 2; auto w32 = [&](uint32_t v) { fwrite(&v, 4, 1, f); }; auto w16 = [&](uint16_t v) { fwrite(&v, 2, 1, f); }; fwrite("RIFF", 4, 1, f); w32(36 + ds); fwrite("WAVEfmt ", 8, 1, f); w32(16); w16(1); w16(2); w32(48000); w32(192000); w16(4); w16(16); fwrite("data", 4, 1, f); w32(ds); fwrite(pcm.data(), 2, pcm.size(), f); fclose(f); return 0;
}
