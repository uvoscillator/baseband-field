// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Slow signals, scanner, carrier tracking. No Rack dependencies.
#pragma once
#include "osc_engine.hpp"

namespace iq { inline namespace baseband {

inline float toGrid(float khz, int grid) {
	static const float step[6] = {0.f, 1.f, 5.f, 9.f, 10.f, 12.5f};
	float s = step[std::max(0, std::min(5, grid))];
	return s > 0.f ? s * std::floor(khz / s + 0.5f) : khz;
}

struct Orbit {
	double p = 0.0, q = 0.0;
	float x = 1.f, y = 0.f, rnd = 0.f, a = 0.f, b = 0.f;
	Rng rng;
	static void curve(float t, float shape, float& x, float& y) {
		float r = 1.f - shape * (0.5f - 0.5f * std::cos(float(2 * PI) * 5.f * t));
		x = r * std::cos(float(2 * PI) * t);
		y = r * std::sin(float(2 * PI) * t);
	}
	void reset() { p = q = 0.0; }
	void step(float hz, float shape, float dt) {
		p += hz * dt;
		p -= std::floor(p);
		curve(float(p), shape, x, y);
		q += std::fabs(hz) * dt;
		if (q >= 1.0) { q -= std::floor(q); a = b; b = rng.bi(); }
		rnd = a + (b - a) * smooth01(float(q));
	}
};

struct Glide {
	double y = 0.0;  // kHz
	/** Speeds in kHz/s. Returns true while on the way. */
	bool step(float x, float up, float down, bool soft, float dt) {
		double d = x - y;
		if (std::fabs(d) < 1e-3) { y = x; return false; }
		double v = d > 0 ? up : down;
		if (soft) v = std::min(v, std::fabs(d) * 6.0 + 0.02 * v);  // slows down on approach
		double s = v * dt;
		y = (std::fabs(d) <= s) ? x : y + (d > 0 ? s : -s);
		return true;
	}
};

/** Slow wander, roughly within +-1, with a little fast unrest. */
struct Drift {
	Rng rng;
	float slow = 0.f, target = 0.f, fast = 0.f, t = 0.f;
	float step(float dt) {
		t -= dt;
		if (t <= 0.f) { t = 0.5f + 3.f * rng.uni(); target = 0.95f * rng.bi(); fast = 0.05f * rng.bi(); }
		slow += (target + fast - slow) * std::min(1.f, 0.4f * dt);
		return slow;
	}
};

struct Adsr {
	enum Stage { REST, ATTACK, DECAY, RELEASE } stage = REST;
	float v = 0.f;
	bool ended = false, was = false;
	float step(bool gate, bool again, float a, float d, float s, float r, float dt) {
		if (gate && (!was || again)) stage = ATTACK;
		if (!gate && was) stage = RELEASE;
		was = gate;
		switch (stage) {
			case ATTACK: v += dt / a; if (v >= 1.f) { v = 1.f; stage = DECAY; } break;
			case DECAY: v += (s - v) * (1.f - std::exp(-3.f * dt / d)); break;
			case RELEASE:
				v += (-0.01f - v) * (1.f - std::exp(-4.6f * dt / r));
				if (v <= 0.f) { v = 0.f; stage = REST; ended = true; }
				break;
			default: break;
		}
		return v;
	}
};

/** Drives the cursor through the band, stops where the gate opens. */
struct Scanner {
	enum Mode { UP, BOTH, RANDOM };
	float pos = 0.f;   // kHz
	float dir = 1.f, timer = 0.f, blind = 0.f;
	bool holding = false, found = false, wasGate = false;
	Rng rng;
	void step(bool gate, bool skip, Mode mode, float from, float to, float speed, float hold, float dt) {
		float lo = std::min(from, to), hi = std::max(from, to);
		found = false;
		// a pulsing station makes the gate flutter: only a real pause counts as its end
		quietTime = gate ? 0.f : quietTime + dt;
		quietWay = gate ? 0.f : quietWay + speed * dt;
		bool gone = quietWay > 1.5f && quietTime > 0.02f;
		if (holding) {
			timer += dt;
			if (skip || (hold > 0.f && timer >= hold) || (quietTime > 0.5f && timer > 0.5f)) { holding = false; blind = 0.f; timer = 0.f; leaving = true; quietWay = 0.f; }
			return;
		}
		// after leaving a station the same station must not stop us again
		if (leaving && mode == RANDOM) { jump(lo, hi); return; }
		if (leaving) { blind += speed * dt; if (gone || blind > 0.25f * (hi - lo)) leaving = false; }
		else if (gate && settle <= 0.f && mode == RANDOM) { land(); return; }
		else if (gate && settle <= 0.f && !crossing) { crossing = true; entered = pos; travelled = 0.f; }
		else if (crossing && (gone || travelled > 30.f || travelled > hi - lo)) {
			// drive across the station and come back to its middle; detectors answer about 5 ms late
			float way = pos >= entered ? 1.f : -1.f;
			float exit = pos - way * std::min(quietWay, travelled);
			pos = 0.5f * (entered + exit) - way * std::min(0.005f * speed, 0.5f * travelled);
			crossing = false;
			land();
			return;
		}
		settle = std::max(0.f, settle - dt);
		if (mode == RANDOM) {
			timer += dt;
			if (timer >= std::max(0.06f, 5.f / speed)) jump(lo, hi);
		}
		else {
			float d = (mode == UP) ? (to >= from ? 1.f : -1.f) : dir;
			pos += d * speed * dt;
			travelled += speed * dt;
			if (mode == UP) { if (pos > hi || pos < lo) { pos = from; settle = 0.04f; crossing = false; } }
			else { if (pos >= hi) { pos = hi; dir = -1.f; crossing = false; } if (pos <= lo) { pos = lo; dir = 1.f; crossing = false; } }
		}
		if (pos < lo) pos = lo;
		if (pos > hi) pos = hi;
	}
	void jump(float lo, float hi) { timer = 0.f; pos = lo + (hi - lo) * rng.uni(); settle = 0.05f; leaving = crossing = false; }
	void land() { holding = found = true; timer = 0.f; }
	bool leaving = false, crossing = false;
	float entered = 0.f, travelled = 0.f, quietTime = 0.f, quietWay = 0.f;
	float settle = 0.05f;  // detectors need a moment after a jump
};

/** Follows a carrier: a frequency-locked loop finds it, a phase-locked loop holds it. */
struct Tracker {
	Quad lo;
	Lowpass<2> lp;
	Cx prev, out;
	double fs = 48000, integral = 0.0;  // Hz
	float offset = 0.f, error = 0.f, level = 0.f, coh = 0.f, range = 5000.f, bw = 100.f, fdSmooth = 0.f;
	bool locked = false;
	void configure(float rangeHz, float loopHz, double sampleRate) {
		range = rangeHz; bw = loopHz; fs = sampleRate;
		lp.set(std::max(range, 8.f * bw), fs);
	}
	void step(Cx x, double tune) {
		out = lp.step(mulConj(x, lo.step(tune + offset, fs)));
		float m2 = out.i * out.i + out.q * out.q, m = std::sqrt(m2);
		float k = float(1.0 / (0.01 * fs));
		level += (m - level) * k;
		if (level < 3e-4f) {  // nothing to hold on to
			locked = false; coh = 0.f; integral *= 1.0 - 2.0 / fs; offset = float(integral); prev = out; error = 0.f;
			return;
		}
		error = float(std::atan2(out.q, out.i));
		coh += ((m > 0.f ? out.i / m : 0.f) - coh) * k * 0.5f;
		if (coh > 0.85f) locked = true;
		else if (coh < 0.5f) locked = false;
		double w = 2 * PI * bw;
		if (!locked) {
			Cx d = mulConj(out, prev);
			float fd = float(std::atan2(d.q, d.i) * fs / (2 * PI));
			fdSmooth += (fd - fdSmooth) * float(std::min(1.0, 2 * PI * std::max(20.f, range * 0.05f) / fs));
			integral += fdSmooth * (4.0 * bw / fs);
		}
		else fdSmooth = 0.f;
		integral += w * w * error / (2 * PI) / fs;
		integral = std::max(double(-range), std::min(double(range), integral));
		offset = float(integral + 1.414 * w * error / (2 * PI));
		prev = out;
	}
};

}}  // namespace iq::baseband
