// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui.hpp"

inline namespace baseband {


/** TRS <-> two TS breakout. */
struct TRS : Module {
	enum InputId { IQ_INPUT, I_INPUT, Q_INPUT, INPUTS_LEN };
	enum OutputId { I_OUTPUT, Q_OUTPUT, IQ_OUTPUT, OUTPUTS_LEN };
	TRS() {
		config(0, INPUTS_LEN, OUTPUTS_LEN, 0);
		configInput(IQ_INPUT, "IQ");
		configOutput(I_OUTPUT, "I (tip)");
		configOutput(Q_OUTPUT, "Q (ring)");
		configInput(I_INPUT, "I (tip)");
		configInput(Q_INPUT, "Q (ring)");
		configOutput(IQ_OUTPUT, "IQ");
	}
	void process(const ProcessArgs& args) override {
		outputs[I_OUTPUT].setVoltage(inputs[IQ_INPUT].getVoltage(0));
		outputs[Q_OUTPUT].setVoltage(inputs[IQ_INPUT].getVoltage(1));
		setIQ(outputs[IQ_OUTPUT], iq::Cx(inputs[I_INPUT].getVoltage(), inputs[Q_INPUT].getVoltage()));
	}
};

struct TRSWidget : ui2::Panel {
	TRSWidget(TRS* m) {
		using namespace ui2;
		base(m, "TRS", "TRS");
		label(22.5f, 40, "IQ"); in(22.5f, 58, SIG_IQ, TRS::IQ_INPUT);
		wire(22.5f, 68, 22.5f, 162);
		label(9, 104, "I"); out(22.5f, 104, SIG_AUDIO, TRS::I_OUTPUT);
		label(8, 160, "Q"); out(22.5f, 160, SIG_AUDIO, TRS::Q_OUTPUT);
		rule(196);
		wire(22.5f, 222, 22.5f, 320);
		label(9, 224, "I"); in(22.5f, 224, SIG_AUDIO, TRS::I_INPUT);
		label(8, 272, "Q"); in(22.5f, 272, SIG_AUDIO, TRS::Q_INPUT);
		label(22.5f, 344, "IQ"); out(22.5f, 326, SIG_IQ, TRS::IQ_OUTPUT);
	}
};
Model* modelTRS = createModel<TRS, TRSWidget>("TRS");

}  // namespace baseband
