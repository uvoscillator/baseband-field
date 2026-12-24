// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"

inline namespace baseband {


/** Complex frequency shifter: four multipliers and two adders per direction. */
struct Shift : Module {
	enum InputId { IQ_INPUT, LO_INPUT, INPUTS_LEN };
	enum OutputId { UP_OUTPUT, DOWN_OUTPUT, OUTPUTS_LEN };
	Shift() {
		config(0, INPUTS_LEN, OUTPUTS_LEN, 0);
		configInput(IQ_INPUT, "IQ");
		configInput(LO_INPUT, "Quadrature LO (IQ)");
		configOutput(UP_OUTPUT, "Shifted up by LO (IQ)");
		configOutput(DOWN_OUTPUT, "Shifted down by LO (IQ)");
		configBypass(IQ_INPUT, UP_OUTPUT);
		configBypass(IQ_INPUT, DOWN_OUTPUT);
	}
	void process(const ProcessArgs& args) override {
		iq::Cx x = getIQ(inputs[IQ_INPUT]);
		iq::Cx lo(1.f, 0.f);
		if (inputs[LO_INPUT].isConnected()) {
			lo = getIQ(inputs[LO_INPUT]);
			lo.i /= FULL_SCALE;
			lo.q /= FULL_SCALE;
		}
		setIQ(outputs[UP_OUTPUT], iq::mul(x, lo));
		setIQ(outputs[DOWN_OUTPUT], iq::mulConj(x, lo));
	}
};

struct ShiftWidget : ui2::Panel {
	ShiftWidget(Shift* m) {
		using namespace ui2;
		base(m, "Shift", "Shift");
		graph(6, 24, 63, 74, [=](NVGcontext* vg, float w, float h) {
			auto hump = [&](float x, float y, NVGcolor c) {
				nvgBeginPath(vg);
				nvgMoveTo(vg, x - 9, y); nvgLineTo(vg, x - 4, y - 14); nvgLineTo(vg, x + 1, y - 6); nvgLineTo(vg, x + 4, y - 10); nvgLineTo(vg, x + 9, y);
				nvgStrokeColor(vg, c);
				nvgStrokeWidth(vg, 1.3f);
				nvgStroke(vg);
			};
			for (float y : {22.f, 45.f, 68.f}) line(vg, 3, y, w - 3, y, GRID);
			hump(w / 2, 45, PAPER);
			hump(w / 2 + 17, 22, TRACE);
			hump(w / 2 - 17, 68, TRACE);
			line(vg, w / 2 + 3, 30, w / 2 + 10, 24, TRACE);
			line(vg, w / 2 - 3, 49, w / 2 - 10, 54, TRACE);
		});
		label(37.5f, 118, "IQ"); in(37.5f, 137, SIG_IQ, Shift::IQ_INPUT);
		label(37.5f, 168, "LO"); in(37.5f, 187, SIG_IQ, Shift::LO_INPUT);
		wire(37.5f, 147, 37.5f, 160);
		rule(224);
		label(37.5f, 244, "Up  + LO"); out(37.5f, 264, SIG_IQ, Shift::UP_OUTPUT);
		label(37.5f, 305, "Down  \xe2\x88\x92 LO"); out(37.5f, 325, SIG_IQ, Shift::DOWN_OUTPUT);
	}
};
Model* modelShift = createModel<Shift, ShiftWidget>("Shift");

}  // namespace baseband
