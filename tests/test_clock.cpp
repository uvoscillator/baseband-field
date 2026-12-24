// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "../src/ui.hpp"
#include "../src/osc_engine.hpp"
#include <cstdio>
using namespace iq;
static int fails = 0;
static void check(const std::string& n, bool ok, double v) { printf("%s  %-62s %g\n", ok ? "ok  " : "FAIL", n.c_str(), v); if (!ok) fails++; }
Plugin plug;
struct Rig {
	Module* m = modelSpiral->createModule(); Module::ProcessArgs a; double fs, phase = 1; Rng r;
	Rig(double f) : fs(f) { a.sampleRate = f; a.sampleTime = 1 / f; a.frame = 0; m->params[1].setValue(0); m->params[2].setValue(0); m->params[3].setValue(1); m->inputs[0].channels = 2; }
	void knob(int beat) { m->params[0].setValue(log2f(.001f) + (1 - log2f(.001f)) * beat / 16.f); }
	// run with a clock of this period; jitter is a part of it
	void run(double secs, double period, double jitter = 0) { static double next = 0; for (int64_t n = secs * fs; n > 0; n--) { if (period > 0) { phase += 1 / (period * fs); if (phase >= 1 + next) { phase -= 1; next = jitter * r.bi(); } m->inputs[5].channels = 1; m->inputs[5].voltages[0] = phase < .3 && phase >= next ? 10 : 0; } else if (period < 0) m->inputs[5].voltages[0] = 0; else m->inputs[5].channels = 0, m->inputs[5].voltages[0] = 0; m->process(a); } }
	// send one short burst, find when it returns
	double echo(double period) { m->inputs[0].voltages[0] = 0; run(4.2, period); double best = 0, at = 0; for (int64_t n = 0; n < 4.1 * fs; n++) { m->inputs[0].voltages[0] = n < fs * .0005 ? 4 : 0; run(1.01 / fs, period); double v = fabs(m->outputs[0].voltages[0]); if (v > best * 1.02) best = v, at = n / fs; } return at; }
};
int main() {
	random::init(); init(&plug);
	for (double fs : {48000., 384000.}) { Rig g(fs); g.knob(12); double e = g.echo(.5); check(string::f("%.0f: beat 0.5 s, default knob = one beat", fs), fabs(e - .5) < .002, e); g.knob(11); e = g.echo(.5); check("3/4 of a beat", fabs(e - .375) < .002, e); g.knob(16); e = g.echo(.5); check("4 beats = 2 s", fabs(e - 2) < .003, e); }
	{ Rig g(48000); g.knob(16); double e = g.echo(1.5); check("4 beats of 1.5 s do not fit: halved, in time", fabs(e - 3) < .003, e); }
	{ Rig g(48000); check("default knob is one beat", Beats::pick((log2f(.3f) - log2f(.001f)) / (1 - log2f(.001f)), 0) == 12, 0); double e = g.echo(0); check("no clock: seconds as before", fabs(e - .3) < .002, e); g.run(3, .4); e = g.echo(.4); check("clock plugged in", fabs(e - .4) < .002, e); g.m->inputs[1].channels = 1; g.m->inputs[1].voltages[0] = 1; e = g.echo(.4); check("TIME CV 1 V = next step (3/2)", fabs(e - .6) < .002, e); g.m->inputs[1].voltages[0] = 0; e = g.echo(-1); check("clock stands still: tempo is kept", fabs(e - .4) < .002, e); e = g.echo(.4); check("goes on after the pause", fabs(e - .4) < .002, e); e = g.echo(.25); check("new faster tempo", fabs(e - .25) < .002, e); e = g.echo(.9); check("new slower tempo", fabs(e - .9) < .003, e); e = g.echo(0); check("clock unplugged: seconds again", fabs(e - .3) < .002, e); }
	{ Rig g(48000); g.knob(12); g.run(5, .5); ClockFollower c; Rng r; int changes = 0; double was = 0, worst = 0, late = 0; for (int k = 0; k < 400; k++) { double j = r.bi() * .001; int n = (.5 + j - late) * 48000; late = j; for (int i = 0; i < n; i++) c.step(i < 480 ? 10 : 0, 1 / 48000.); if (k > 20) { if (c.period != was) changes++; worst = std::max(worst, fabs(c.period - .5)); } was = c.period; } check("1 ms jitter (MIDI clock): worst error, s", worst < .0021, worst); }
	{ ClockFollower c; Rng r; bool ok = true; for (int k = 0; k < 3000000; k++) { c.step(r.next() % 3 ? r.bi() * 10 : NAN, 1 / 48000.); ok = ok && std::isfinite(c.period); } check("noise and NAN in the clock", ok, c.period); }
	printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails); return fails;
}
