// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include <context.hpp>       // before rack.hpp: the test drives the engine itself
#include <engine/Engine.hpp>
#undef PRIVATE
// Frequency knobs follow the engine rate; saved frequencies survive any rate.
#include "../src/ui.hpp"
#include "../src/osc_engine.hpp"
#include <cstdio>
#include <map>
static int fails = 0;
static void check(const std::string& n, bool ok, double v) { printf("%s  %-66s %g\n", ok ? "ok  " : "FAIL", n.c_str(), v); if (!ok) fails++; }
Plugin plug;
int main() {
	random::init(); init(&plug); plug.slug = "BasebandField"; plug.version = "2"; plugin::plugins.push_back(&plug); settings::headless = true;
	contextSet(new Context); APP->engine = new engine::Engine;
	auto rate = [](float f) { settings::sampleRate = f; APP->engine->setSampleRate(f); APP->engine->setSuggestedSampleRate(f); };
	rate(384000); check("engine rate is set", edgeKhz() == 192.f, edgeKhz());
	struct K { Model* m; int id; const char* n; }; std::vector<K> ks = {{modelQLO, 0, "QLO"}, {modelFall, 0, "Fall cursor"}, {modelFall, 1, "Fall center"}, {modelOsc, 0, "Osc center"}, {modelTX, 0, "TX"}, {modelMix, 4, "Mix shift 1"}, {modelMix, 7, "Mix shift 4"}, {modelScan, 1, "Scan from"}, {modelScan, 2, "Scan to"}, {modelSteps, 0, "Steps 1"}, {modelSteps, 7, "Steps 8"}, {modelLock, 0, "Lock"}, {modelEnv, 4, "Env sweep"}, {modelCal, 1, "Cal offset"}};
	for (K& k : ks) {
		Module* m = k.m->createModule(); APP->engine->addModule(m); ParamQuantity* q = m->paramQuantities[k.id]; std::string n = k.n;
		rate(384000); q->setValue(999); bool a = q->getValue() == 192.f && q->getScaledValue() == 1.f; q->setValue(-999); a = a && q->getValue() == -192.f; rate(768000); q->setValue(999); a = a && q->getValue() == 384.f; check(n + ": edges 192 and 384", a, q->getValue());
		q->setValue(300); json_t* j = m->toJson(); rate(384000); Module* c = k.m->createModule(); APP->engine->addModule(c); c->fromJson(j); ParamQuantity* r = c->paramQuantities[k.id];
		check(n + ": saved at 768, opened at 384 and 48", r->getValue() == 300.f && r->getMaxValue() == 300.f && KhzQuantity::loading() == 0, r->getValue());
		rate(48000); check(n + ": still there after 48 kHz", r->getValue() == 300.f, r->getValue()); json_t* j2 = c->toJson(); Module* d = k.m->createModule(); APP->engine->addModule(d); d->fromJson(j2); check(n + ": saved and opened at 48", d->paramQuantities[k.id]->getValue() == 300.f, 0);
		rate(384000); r->setValue(10); r->setValue(999); check(n + ": once moved inside, edge is 192 again", r->getValue() == 192.f, r->getValue()); for (Module* x : {m, c, d}) APP->engine->removeModule(x);
	}
	{ Module* m = modelOrbit->createModule(); APP->engine->addModule(m); ParamQuantity* q = m->paramQuantities[1]; rate(768000); q->setValue(-5); bool a = q->getValue() == 0.f; q->setValue(999); check("Orbit span 0..384", a && q->getValue() == 384.f, q->getValue()); }
	{ Module* m = modelOsc->createModule(); APP->engine->addModule(m); ParamQuantity* q = m->paramQuantities[1]; rate(384000); q->setValue(99); double a = q->getDisplayValue(); rate(768000); q->setValue(99); double b = q->getDisplayValue(); check("Osc width: whole ether", fabs(a - 384000) < 200 && fabs(b - 768000) < 400, b); }
	// sound at 768: a station at 300 kHz is made, found by the cursor and received
	{ rate(768000); Module::ProcessArgs a; a.sampleRate = 768000; a.sampleTime = 1 / 768000.f; a.frame = 0; Module *t = modelTX->createModule(), *f = modelFall->createModule(), *q = modelQLO->createModule(), *s = modelShift->createModule(), *d = modelDet->createModule(); t->params[0].setValue(300); f->params[0].setValue(300); f->params[6].setValue(-40); d->params[2].setValue(-80); t->inputs[0].channels = 1; auto w = [](Module* x, int o, Module* y, int i) { y->inputs[i].channels = std::max<int>(1, x->outputs[o].channels); for (int k = 0; k < 2; k++) y->inputs[i].voltages[k] = x->outputs[o].voltages[k]; }; double p = 0; for (int n = 0; n < 768000; n++) { t->inputs[0].voltages[0] = 5 * sin(2 * M_PI * 700 * n / 768000.); for (Module* x : {t, f, q, s, d}) x->process(a); w(t, 0, f, 0); w(t, 0, s, 0); w(f, 0, q, 0); w(q, 0, s, 1); w(s, 1, d, 0); if (n > 400000) p += pow(d->outputs[3].voltages[0], 2); } check("768: station at +300 kHz heard through the waterfall cursor", sqrt(p / 368000) > .5 && f->outputs[2].voltages[0] > 5 && fabs(f->outputs[0].voltages[0] - 10) < .01, sqrt(p / 368000)); }
	printf(fails ? "\n%d FAILED\n" : "\nALL PASSED\n", fails); return fails;
}
