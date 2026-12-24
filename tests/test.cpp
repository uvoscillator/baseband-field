// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Runs the real modules from the plugin, outside the Rack window.
#include "../src/plugin.hpp"
#include "../src/wav.hpp"
#include <chrono>
#include <cstdio>
static int fails = 0;
static void check(const char* n, bool ok, double v, const char* u) { printf("%s  %-52s %9.2f %s\n", ok ? "ok  " : "FAIL", n, v, u); if (!ok) fails++; }
static double db(double x) { return 20 * std::log10(x + 1e-15); }
// amplitude of complex tone f in the signal (Hann window)
static double tone(const std::vector<iq::Cx>& s, double f, double fs) {
	double re = 0, im = 0, W = 0; size_t N = s.size();
	for (size_t n = 0; n < N; n++) { double w = .5 - .5 * cos(2 * iq::PI * n / N), a = -2 * iq::PI * f * n / fs; W += w;
		re += w * (s[n].i * cos(a) - s[n].q * sin(a)); im += w * (s[n].i * sin(a) + s[n].q * cos(a)); }
	return std::sqrt(re * re + im * im) / W;
}
static void run(Module* m, float fs) { Module::ProcessArgs a; a.sampleRate = fs; a.sampleTime = 1 / fs; a.frame = 0; m->process(a); }
static void feed(Input& in, iq::Cx x) { in.setChannels(2); in.setVoltage(x.i, 0); in.setVoltage(x.q, 1); }
static void writeWav(const char* p, uint32_t rate, double sec, double f, int bits) {
	FILE* o = fopen(p, "wb"); uint32_t n = rate * sec, by = bits / 8 * 2, ds = n * by;
	auto w32 = [&](uint32_t v) { fwrite(&v, 4, 1, o); }; auto w16 = [&](uint16_t v) { fwrite(&v, 2, 1, o); };
	fwrite("RIFF", 4, 1, o); w32(36 + ds); fwrite("WAVEfmt ", 8, 1, o); w32(16); w16(bits == 32 ? 3 : 1); w16(2); w32(rate); w32(rate * by); w16(by); w16(bits);
	fwrite("data", 4, 1, o); w32(ds);
	for (uint32_t i = 0; i < n; i++) for (int c = 0; c < 2; c++) { double a = 2 * iq::PI * f * i / rate, v = .5 * (c ? sin(a) : cos(a));
		if (bits == 16) w16(int16_t(lrint(v * 32767))); else if (bits == 24) { int32_t x = lrint(v * 8388607); fwrite(&x, 3, 1, o); } else { float x = v; fwrite(&x, 4, 1, o); } }
	fclose(o);
}
Plugin plug;
int main() {
	random::init(); init(&plug);
	const int N = 1 << 16;
	for (float fs : {192000.f, 384000.f, 768000.f}) {
		printf("--- engine %g kHz\n", fs / 1000);
		Module *qlo = modelQLO->createModule(), *sh = modelShift->createModule();
		qlo->params[0].setValue(30.f);
		std::vector<iq::Cx> up, dn; iq::Quad src;
		for (int n = 0; n < N; n++) { run(qlo, fs); iq::Cx x = src.step(20000, fs); feed(sh->inputs[0], iq::Cx(5 * x.i, 5 * x.q));
			sh->inputs[1].channels = 2; for (int c = 0; c < 2; c++) sh->inputs[1].voltages[c] = qlo->outputs[0].voltages[c];
			run(sh, fs); up.push_back({sh->outputs[0].voltages[0], sh->outputs[0].voltages[1]}); dn.push_back({sh->outputs[1].voltages[0], sh->outputs[1].voltages[1]}); }
		check("SHIFT up: +20 -> +50 kHz level", std::fabs(db(tone(up, 50000, fs) / 5)) < .1, db(tone(up, 50000, fs) / 5), "dB");
		check("SHIFT up: mirror at -50 kHz", db(tone(up, -50000, fs) / 5) < -90, db(tone(up, -50000, fs) / 5), "dB");
		check("SHIFT up: other product at -10 kHz", db(tone(up, -10000, fs) / 5) < -90, db(tone(up, -10000, fs) / 5), "dB");
		check("SHIFT down: +20 -> -10 kHz level", std::fabs(db(tone(dn, -10000, fs) / 5)) < .1, db(tone(dn, -10000, fs) / 5), "dB");
		// files
		for (int bits : {16, 24, 32}) for (double f : {40000., -150000.}) {
			if (std::fabs(f) > fs * .45) continue;
			const char* p = "/tmp/t.wav"; writeWav(p, 333333, 1.0, f, bits);
			Module* e = modelEther->createModule(); e->dataFromJson(json_pack("{s:s}", "path", p)); e->onSampleRateChange(Module::SampleRateChangeEvent());
			std::vector<iq::Cx> s; auto t0 = std::chrono::steady_clock::now();
			for (int n = 0; n < N + 4000; n++) { run(e, fs); if (n >= 4000) s.push_back({e->outputs[0].voltages[0], e->outputs[0].voltages[1]}); }
			double us = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / (N + 4000) * fs * 100;
			double a = tone(s, f, fs) / 2.5; char nm[80]; snprintf(nm, 80, "ETHER %d bit, tone %+.0f kHz: level", bits, f / 1000);
			check(nm, std::fabs(db(a)) < .5, db(a), "dB"); if (bits == 24 && f > 0) check("ETHER mirror", db(tone(s, -f, fs) / 2.5) < -80, db(tone(s, -f, fs) / 2.5), "dB");
			if (bits == 24 && f > 0) { iq::Cx d; double A = tone(s, f, fs), worst = -200; for (double g = -fs * .49; g < fs * .49; g += 3331) if (std::fabs(g - f) > 200) worst = std::max(worst, db(tone(s, g, fs) / A)); check("ETHER worst spur", worst < -75, worst, "dB"); }
			if (bits == 16 && f > 0) check("ETHER CPU of one core", us < 40, us, "%");
			delete e;
		}
		// Built-in ether received by DET. All three stations.
		struct S { float khz; int mode; double f1, f2; } st[] = {{-60, 0, 0, 0}, {40, 1, 0, 0}, {100, 2, 700, 1100}, {100, 3, 700, 1100}, {0, 0, 0, 0}};
		for (S& c : st) {
			if (std::fabs(c.khz) > fs / 2000 - 5) continue;
			Module *e = modelEther->createModule(), *det = modelDet->createModule(); qlo->params[0].setValue(c.khz);
			det->params[0].setValue(c.mode); det->params[1].setValue(c.mode >= 2 ? std::log10(3.f) : c.mode == 1 ? std::log10(15.f) : 1.f);
			std::vector<iq::Cx> a; int open = 0, T = int(fs * .8); double e2 = 0, cpu = 0;
			for (int n = 0; n < T; n++) { run(e, fs); run(qlo, fs); feed(sh->inputs[0], {e->outputs[0].voltages[0], e->outputs[0].voltages[1]});
				for (int k = 0; k < 2; k++) sh->inputs[1].voltages[k] = qlo->outputs[0].voltages[k]; run(sh, fs);
				feed(det->inputs[0], {sh->outputs[1].voltages[0], sh->outputs[1].voltages[1]}); run(det, fs);
				if (n > T / 4) { float v = det->outputs[3].voltages[0]; a.push_back({v, 0}); open += det->outputs[2].voltages[0] > 5; e2 += v * v; } }
			double rms = std::sqrt(e2 / a.size()), op = 100. * open / a.size(); char nm[80]; const char* M[] = {"AM", "FM", "USB", "LSB"};
			bool live = !(c.khz == 0 || c.mode == 3);
			snprintf(nm, 80, "DET %s at %+g kHz: audio rms%s", M[c.mode], c.khz, live ? "" : " (must be silent)"); check(nm, live ? rms > .3 : rms < .02, rms, "V");
			snprintf(nm, 80, "DET %s at %+g kHz: gate open", M[c.mode], c.khz); check(nm, live ? op > 95 : op < 1, op, "%");
			if (c.mode == 2) { double t1 = 2 * tone(a, 700, fs), im = 2 * tone(a, 400, fs); check("USB tone 700 Hz", t1 > 1, t1, "V"); check("USB: spur at 400 Hz", db(im / t1) < -50, db(im / t1), "dB"); }
			if (c.mode == 0 && c.khz) { double t1 = 2 * tone(a, 275, fs); check("AM melody note 275 Hz", t1 > .1, t1, "V"); }
			delete e; delete det;
		}
		// LSB tuned properly + mono (TS) cable in IQ input makes spectrum symmetric
		sh->inputs[0].setChannels(1); std::vector<iq::Cx> m; iq::Quad s2; sh->inputs[1].channels = 0;
		for (int n = 0; n < N; n++) { sh->inputs[0].voltages[0] = 5 * s2.step(20000, fs).i; sh->inputs[0].voltages[1] = 0; run(sh, fs); m.push_back({sh->outputs[0].voltages[0], sh->outputs[0].voltages[1]}); }
		check("TS cord into IQ input: +20 / -20 kHz equal", std::fabs(tone(m, 20000, fs) - tone(m, -20000, fs)) < .01, db(tone(m, 20000, fs) / tone(m, -20000, fs)), "dB");
		Module* d = modelDet->createModule(); d->params[1].setValue(0); auto t0 = std::chrono::steady_clock::now(); for (int n = 0; n < N; n++) { feed(d->inputs[0], up[n]); run(d, fs); }
		double p = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / N * fs * 100; check("DET CPU of one core", p < 40, p, "%"); delete d;
	}
	for (float fs : {192000.f, 384000.f, 768000.f}) {
		printf("--- FALL, engine %g kHz\n", fs / 1000);
		Module *f = modelFall->createModule(), *e = modelEther->createModule();
		auto cpu = [&](int n) { auto t0 = std::chrono::steady_clock::now(); for (int k = 0; k < n; k++) run(f, fs); return std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / n * fs * 100; };
		for (float khz : {-60.f, 40.f, 0.f}) {
			f->params[0].setValue(khz); int open = 0, T = fs * .5;
			for (int n = 0; n < T; n++) { run(e, fs); feed(f->inputs[0], {e->outputs[0].voltages[0], e->outputs[0].voltages[1]}); run(f, fs); open += n > T / 2 && f->outputs[2].voltages[0] > 5; }
			char nm[80]; snprintf(nm, 80, "gate at %+g kHz", khz); double op = 200. * open / T; check(nm, khz ? op > 99 : op < 1, op, "%");
			// TUNE -> QLO
			Module* q = modelQLO->createModule(); q->inputs[0].setChannels(1); q->inputs[0].setVoltage(f->outputs[0].voltages[0]); std::vector<iq::Cx> s; for (int n = 0; n < 65536; n++) { run(q, fs); s.push_back({q->outputs[0].voltages[0], q->outputs[0].voltages[1]}); }
			check("  TUNE into QLO lands on the cursor", std::fabs(db(tone(s, khz * 1000, fs) / 5)) < .05, db(tone(s, khz * 1000, fs) / 5), "dB"); delete q;
		}
		double c = cpu(100000); check("CPU of one core", c < 30, c, "%"); delete f; delete e;
	}
	for (int n : {2048, 65536}) { iq::Spectrum sp; sp.setSize(n); std::vector<float> pw(n, 0.f); iq::Quad q; auto t0 = std::chrono::steady_clock::now();
		int bin = n / 2 + n / 8; for (int k = 0; k < n; k++) sp.load(k, q.step(.125, 1)); sp.add(pw, 1.f); double ms = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() * 1e3;
		check("FFT tone in the right bin, 0 dB", std::fabs(10 * log10(pw[bin])) < .01 && std::max_element(pw.begin(), pw.end()) - pw.begin() == bin, 10 * log10(pw[bin]), "dB");
		float w = 0; for (int k = 0; k < n; k++) if (abs(k - bin) > 2) w = std::max(w, pw[k]); check("FFT worst leakage", 10 * log10(w) < -110, 10 * log10(w), "dB"); check("FFT time", ms < 8, ms, "ms"); }
	const char* MN[] = {"COMB", "SWARM", "CHIRP", "ENDLESS", "MOIRE", "CFM", "FORMULA", "NOISE"};
	for (float fs : {384000.f, 768000.f}) {
		printf("--- OSC, engine %g kHz\n", fs / 1000);
		for (int m = 0; m < 8; m++) for (int heavy = 0; heavy < 2; heavy++) {
			Module* o = modelOsc->createModule(); o->params[5].setValue(m); o->params[0].setValue(50); o->params[3].setValue(m == 0 ? 0 : .3); o->params[4].setValue(heavy ? .5 : 0);
			o->params[1].setValue(log2f(heavy ? 100000 : 20000)); o->params[2].setValue(heavy ? -2 : 0);
			std::vector<iq::Cx> s; int T = 65536 + 8192; double pw = 0, peak = 0, in = 0, all = 0; auto t0 = std::chrono::steady_clock::now();
			for (int n = 0; n < T; n++) { run(o, fs); if (n >= 8192) s.push_back({o->outputs[0].voltages[0], o->outputs[0].voltages[1]}); }
			double cpu = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / T * fs * 100;
			for (auto& x : s) { double e = x.i * x.i + x.q * x.q; pw += e; peak = std::max(peak, e); }
			iq::Spectrum sp; sp.setSize(65536); std::vector<float> p(65536, 0.f); for (int k = 0; k < 65536; k++) sp.load(k, s[k]); sp.add(p, 1.f);
			double w = heavy ? 100000 : 20000; for (int k = 0; k < 65536; k++) { double f = (k - 32768) * fs / 65536; all += p[k]; if (std::fabs(f - 50000) < w * (m == 5 || m == 7 ? 1.2 : .52)) in += p[k]; }
			char nm[99]; snprintf(nm, 99, "%-8s%s rms", MN[m], heavy ? " wide" : ""); double r = std::sqrt(pw / s.size()); check(nm, r > .2 && r < 6 && std::isfinite(r), r, "V");
			snprintf(nm, 99, "%-8s%s power inside its band", MN[m], heavy ? " wide" : ""); check(nm, in / all > .98, 100 * in / all, "%");
			snprintf(nm, 99, "%-8s%s CPU", MN[m], heavy ? " wide" : ""); check(nm, cpu < 35, cpu, "%"); delete o;
		}
		// comb line purity and pitch
		{ Module* o = modelOsc->createModule(); o->params[1].setValue(log2f(4000)); o->params[2].setValue(log2f(375 / dsp::FREQ_C4)); std::vector<iq::Cx> s; for (int n = 0; n < 200000 + 65536; n++) { run(o, fs); if (n >= 200000) s.push_back({o->outputs[0].voltages[0], o->outputs[0].voltages[1]}); }
		  double a = tone(s, 375, fs), b = tone(s, 187.5, fs); check("COMB: between the lines", db(b / a) < -85, db(b / a), "dB"); delete o; }
		// one-sided CFM
		{ Module* o = modelOsc->createModule(); o->params[5].setValue(5); o->params[4].setValue(1); o->params[1].setValue(log2f(12000)); o->params[2].setValue(log2f(3000 / dsp::FREQ_C4)); std::vector<iq::Cx> s; for (int n = 0; n < 70000; n++) { run(o, fs); if (n > 4463) s.push_back({o->outputs[0].voltages[0], o->outputs[0].voltages[1]}); }
		  double r = db(tone(s, -3000, fs) / tone(s, 3000, fs)); check("CFM one side: other sideband", r < -80, r, "dB"); delete o; }
		printf("--- TX -> DET, engine %g kHz\n", fs / 1000);
		for (int wide = 0; wide < 2; wide++) for (int m = 0; m < 4; m++) { if (wide && m != 1) continue; Module *t = modelTX->createModule(), *d = modelDet->createModule(), *q = modelQLO->createModule(), *sh = modelShift->createModule();
			t->params[2].setValue(m); t->params[0].setValue(-70); q->params[0].setValue(-70); d->params[0].setValue(m); d->params[1].setValue(m == 1 ? log10f(wide ? 60 : 16) : m == 0 ? 1 : log10f(4)); t->inputs[0].setChannels(1);
			std::vector<iq::Cx> a, io; int T = fs * .8; for (int n = 0; n < T; n++) { t->inputs[0].setVoltage(3 * sin(2 * iq::PI * 1000 * n / fs)); run(t, fs); run(q, fs); feed(sh->inputs[0], {t->outputs[0].voltages[0], t->outputs[0].voltages[1]}); feed(sh->inputs[1], {q->outputs[0].voltages[0], q->outputs[0].voltages[1]}); sh->inputs[1].channels = 2; run(sh, fs); feed(d->inputs[0], {sh->outputs[1].voltages[0], sh->outputs[1].voltages[1]}); run(d, fs); if (n > T / 2) a.push_back({d->outputs[3].voltages[0], 0}); if (n > T / 2) io.push_back({t->outputs[0].voltages[0], t->outputs[0].voltages[1]}); }
			const char* M[] = {"AM", "FM", "USB", "LSB"}; char nm[99]; double t1 = 2 * tone(a, 1000, fs), h2 = 2 * tone(a, 2000, fs), h3 = 2 * tone(a, 3000, fs); snprintf(nm, 99, "%s: 1 kHz tone received", M[m]); check(nm, t1 > (wide ? .2 : .5), t1, "V");
			snprintf(nm, 99, "%s: distortion%s", M[m], wide ? ", wide window" : ""); double th = db(std::sqrt(h2 * h2 + h3 * h3) / t1); check(nm, th < (m == 1 && !wide ? -40 : -60), th, "dB");
			if (m >= 2) { double s = m == 2 ? 1 : -1, r = db(tone(io, -70000 - s * 1000, fs) / tone(io, -70000 + s * 1000, fs)); snprintf(nm, 99, "%s: opposite sideband", M[m]); check(nm, r < -50, r, "dB"); }
			delete t; delete d; delete q; delete sh; }
		{ Module* t = modelTX->createModule(); t->inputs[0].channels = 16; t->params[5].setValue(10); t->params[0].setValue(-75); std::vector<iq::Cx> s; auto t0 = std::chrono::steady_clock::now(); for (int n = 0; n < 65536; n++) { run(t, fs); s.push_back({t->outputs[0].voltages[0], t->outputs[0].voltages[1]}); } double c = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / 65536 * fs * 100; double lo = 9, hi = 0; for (int k = 0; k < 16; k++) { double a = tone(s, -75000 + 10000 * k, fs); lo = std::min(lo, a); hi = std::max(hi, a); } check("TX poly: weakest / strongest of 16 carriers", lo > .9 * hi && lo > 1, db(lo / hi), "dB"); check("TX 16 stations CPU", c < 60, c, "%"); delete t; }
		printf("--- MIX, SPIRAL\n");
		{ Module* x = modelMix->createModule(); x->inputs[0].channels = 2; x->params[4].setValue(25); iq::Quad q; std::vector<iq::Cx> s; for (int n = 0; n < N; n++) { iq::Cx v = q.step(10000, fs); feed(x->inputs[0], v); x->inputs[0].channels = 2; run(x, fs); s.push_back({x->outputs[0].voltages[0], x->outputs[0].voltages[1]}); } check("MIX: 10 kHz + 25 kHz shift", std::fabs(db(tone(s, 35000, fs))) < .1, db(tone(s, 35000, fs)), "dB"); delete x; }
		{ Module* x = modelSpiral->createModule(); x->params[0].setValue(log2f(.05)); x->params[1].setValue(cbrtf(5000 / 20000.f)); x->params[2].setValue(.5); x->params[3].setValue(1); iq::Quad q; std::vector<iq::Cx> s; int T = fs * .8; auto t0 = std::chrono::steady_clock::now(); for (int n = 0; n < T; n++) { feed(x->inputs[0], q.step(10000, fs)); run(x, fs); if (n >= T - N) s.push_back({x->outputs[0].voltages[0], x->outputs[0].voltages[1]}); }
		  double c = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() / T * fs * 100; for (int k = 1; k < 5; k++) { char nm[99]; snprintf(nm, 99, "SPIRAL repeat %d at %d kHz, relative to theory", k, 10 + 5 * k); double r = db(tone(s, 10000 + 5000 * k, fs)) + 6.0206 * (k - 1); check(nm, std::fabs(r) < .2, r, "dB"); }
		  check("SPIRAL CPU", c < 30, c, "%");
		  x->params[2].setValue(1.1); double pk = 0; for (int n = 0; n < fs * 3; n++) { feed(x->inputs[0], {5, 5}); run(x, fs); pk = std::max<double>(pk, std::fabs(x->outputs[0].voltages[0])); } check("SPIRAL at 110% feedback stays inside the scale", pk < 7.5, pk, "V"); delete x; }
	}
	printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails); return fails;
}
