// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "plugin.hpp"
inline namespace baseband {
Plugin* pluginInstance;
bool& jackColours() { static bool on = true; return on; }
}
json_t* settingsToJson() {
	json_t* root = json_object();
	json_object_set_new(root, "jackColours", json_boolean(jackColours()));
	return root;
}
void settingsFromJson(json_t* root) {
	json_t* j = json_object_get(root, "jackColours");
	if (json_is_boolean(j)) jackColours() = json_boolean_value(j);
}
void init(Plugin* p) {
	pluginInstance = p;
	p->addModel(modelEther);
	p->addModel(modelQLO);
	p->addModel(modelShift);
	p->addModel(modelDet);
	p->addModel(modelTRS);
	p->addModel(modelFall);
	p->addModel(modelOsc);
	p->addModel(modelTX);
	p->addModel(modelMix);
	p->addModel(modelSpiral);
	p->addModel(modelOrbit);
	p->addModel(modelVCA);
	p->addModel(modelGlide);
	p->addModel(modelEnv);
	p->addModel(modelCal);
	p->addModel(modelScan);
	p->addModel(modelSteps);
	p->addModel(modelLock);
	p->addModel(modelScope);
	p->addModel(modelSink);
}
