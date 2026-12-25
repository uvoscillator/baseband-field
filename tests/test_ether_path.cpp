// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// How ETHER finds its recording: inside the plugin, by a full path, next to the patch.
#include "../src/plugin.hpp"
#include <sys/stat.h>
#include <cstdio>
static int fails = 0;
static void check(const char* n, bool ok, const std::string& v = "") { printf("%s  %-58s %s\n", ok ? "ok  " : "FAIL", n, v.c_str()); if (!ok) fails++; }
static void wav(const std::string& p) {
	FILE* o = fopen(p.c_str(), "wb"); uint32_t n = 33333, ds = n * 2;
	auto w32 = [&](uint32_t v) { fwrite(&v, 4, 1, o); }; auto w16 = [&](uint16_t v) { fwrite(&v, 2, 1, o); };
	fwrite("RIFF", 4, 1, o); w32(36 + ds); fwrite("WAVEfmt ", 8, 1, o); w32(16); w16(1); w16(2); w32(333333); w32(666666); w16(2); w16(8); fwrite("data", 4, 1, o); w32(ds);
	for (uint32_t i = 0; i < n; i++) { double a = 2 * iq::PI * 40000. * i / 333333.; fputc(128 + int(lrint(100 * cos(a))), o); fputc(128 + int(lrint(100 * sin(a))), o); }
	fclose(o);
}
static std::string open(const std::string& path, float* level = nullptr) {
	Module* e = modelEther->createModule();
	Module::SampleRateChangeEvent r; r.sampleRate = 384000; r.sampleTime = 1 / 384000.f; e->onSampleRateChange(r);
	json_t* j = json_pack("{s:s}", "path", path.c_str()); e->dataFromJson(j); json_decref(j);
	Module::ProcessArgs a; a.sampleRate = 384000; a.sampleTime = 1 / 384000.f; a.frame = 0;
	double p = 0; for (int n = 0; n < 8000; n++) { e->process(a); if (n > 4000) p += pow(e->outputs[0].getVoltage(0), 2) + pow(e->outputs[0].getVoltage(1), 2); }
	if (level) *level = sqrt(p / 4000);
	j = e->dataToJson(); std::string s = json_string_value(json_object_get(j, "path")); json_decref(j); delete e; return s;
}
Plugin plug;
int main() {
	random::init(); plug.path = "/tmp/ether plugin"; init(&plug);
	mkdir(plug.path.c_str(), 0777); mkdir((plug.path + "/ethers").c_str(), 0777); mkdir("/tmp/ether other", 0777);
	std::string in = plug.path + "/ethers/ночь.wav", out = "/tmp/ether other/x.wav"; wav(in); wav(out); float v = 0;
	std::string s = open("plugin:ночь.wav", &v);
	check("bundled 8-bit file opens and plays at 3.9 V", fabs(v - 5 * 100 / 128.) < .1, std::to_string(v)); check("and is saved without a full path", s == "plugin:ночь.wav", s);
	s = open(in); check("chosen by its full path, saved as bundled", s == "plugin:ночь.wav", s);
	s = open(out); check("any other file keeps its full path", s == out, s);
	s = open("/nowhere/lost.wav"); check("a missing file is not forgotten", s == "/nowhere/lost.wav", s);
	s = open("plugin:../../ether other/x.wav"); check("a patch cannot reach outside the folder", s == "plugin:../../ether other/x.wav", s);
	s = open(""); check("no file: test ether", s.empty(), s);
	printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails); return fails;
}
