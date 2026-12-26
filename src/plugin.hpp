// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <rack.hpp>
#include "dsp_iq.hpp"
using namespace rack;

// macOS merges same-named classes of different plugins, so everything of ours lives in a namespace
inline namespace baseband {

extern Plugin* pluginInstance;
extern Model *modelEther, *modelQLO, *modelShift, *modelDet, *modelTRS, *modelFall, *modelOsc, *modelTX, *modelMix, *modelSpiral,
	*modelOrbit, *modelVCA, *modelGlide, *modelEnv, *modelCal, *modelScan, *modelSteps, *modelLock, *modelScope, *modelSink;

// Patching standard: one poly cable = one TRS cord. Channel 1 = I (tip), channel 2 = Q (ring).
static const float FULL_SCALE = 5.f;        // volts
static const float TUNE_HZ_PER_V = 30000.f; // +-5 V covers +-150 kHz

/** New cables take the colour of the jack they are pulled from. One switch for the whole plugin, UI thread only. */
bool& jackColours();

/** Edge of the ether, kHz: half of the engine sample rate chosen by the player. */
inline float edgeKhz() { return APP && APP->engine ? std::max(1.f, float(APP->engine->getSampleRate() / 2000.0)) : 192.f; }

/** Frequency knobs go from edge to edge of the ether, whatever the engine rate is. The value itself is
always in kHz: when the rate gets lower, a knob that stands beyond the edge keeps its frequency. */
struct KhzQuantity : ParamQuantity {
	/** Rack clamps loaded values, so while a patch loads the range is open. UI thread only. */
	static int& loading() { static int n = 0; return n; }
	float reach() {
		if (loading()) return 1e4f;
		engine::Param* p = getParam();
		return std::max(edgeKhz(), p ? std::fabs(p->getValue()) : 0.f);
	}
	float getMinValue() override { return minValue < 0.f ? -reach() : minValue; }
	float getMaxValue() override { return reach(); }
};
/** Width in octaves of Hz: up to the whole ether. */
struct WidthQuantity : ParamQuantity {
	float getMaxValue() override {
		if (KhzQuantity::loading()) return 24.f;
		engine::Param* p = getParam();
		return std::max(std::log2(edgeKhz() * 2000.f), p ? p->getValue() : 0.f);
	}
};
struct KhzModule : Module {
	void paramsFromJson(json_t* root) override {
		KhzQuantity::loading()++;
		Module::paramsFromJson(root);
		KhzQuantity::loading()--;
	}
};

/** Every module instance wanders in its own way, and differently each time. */
inline uint32_t freshSeed() { return random::u32() | 1u; }

inline iq::Cx getIQ(Input& in) { return iq::Cx(in.getVoltage(0), in.getVoltage(1)); }
inline void setIQ(Output& out, iq::Cx x) {
	out.setChannels(2);
	out.setVoltage(x.i, 0);
	out.setVoltage(x.q, 1);
}

/** Dark box that stays lit when the room is dimmed. */
struct Display : OpaqueWidget {
	void draw(const DrawArgs& args) override {
		nvgBeginPath(args.vg);
		nvgRect(args.vg, 0, 0, box.size.x, box.size.y);
		nvgFillColor(args.vg, nvgRGB(0x0a, 0x0e, 0x10));
		nvgFill(args.vg);
	}
	virtual void drawLit(NVGcontext* vg) {}
	void drawLayer(const DrawArgs& args, int layer) override {
		if (layer == 1) {
			nvgSave(args.vg);
			nvgScissor(args.vg, 0, 0, box.size.x, box.size.y);
			drawLit(args.vg);
			nvgRestore(args.vg);
		}
		OpaqueWidget::drawLayer(args, layer);
	}
};

}  // namespace baseband
