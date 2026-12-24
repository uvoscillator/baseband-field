// Baseband Field: a modular for the radio spectrum (VCV Rack 2)
// Copyright (C) 2026 Sergei Komarov
// SPDX-License-Identifier: GPL-3.0-or-later
// Field oscillator, transmitter and spiral delay. No Rack dependencies, plain C++11.
#pragma once
#include "dsp_iq.hpp"
#include "formula.hpp"

namespace iq { inline namespace baseband {

inline float smooth01(float x) { x = std::max(0.f, std::min(1.f, x)); return x * x * (3.f - 2.f * x); }

/** cos and sin of `t` turns, t in -0.5..0.5. Error is about 1e-6; the loop around it vectorizes. */
inline void fastCis(float t, float& c, float& s) {
	float a = t * float(PI), z = a * a;  // half angle, -pi/2..pi/2
	float sh = a * (1.f + z * (-1.f / 6 + z * (1.f / 120 + z * (-1.f / 5040 + z * (1.f / 362880 - z * (1.f / 39916800))))));
	float ch = 1.f + z * (-0.5f + z * (1.f / 24 + z * (-1.f / 720 + z * (1.f / 40320 + z * (-1.f / 3628800 + z * (1.f / 479001600))))));
	c = ch * ch - sh * sh;
	s = 2.f * sh * ch;
}

struct Rng {
	uint32_t s = 2463534242u;
	uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
	float uni() { return next() * (1.f / 4294967296.f); }
	float bi() { return uni() * 2.f - 1.f; }
};

/** Greyscale picture, 0..1. Row 0 is the top. */
struct Picture {
	int w = 0, h = 0;
	std::vector<float> px;
	float at(int x, int y) const { return px[size_t(y) * w + x]; }
	/** Default picture: a zone plate, which makes its own moire. */
	void zonePlate() {
		w = h = 256;
		px.resize(w * h);
		for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) {
			float u = (x - 127.5f) / 128.f, v = (y - 127.5f) / 128.f;
			px[y * w + x] = 0.5f + 0.5f * std::cos(60.f * (u * u + v * v));
		}
	}
};

/** x -1..1 across, v 0..1 upwards and around: a waterfall shows the newest row on top. */
inline float pictureAt(const Picture* q, float x, float v) {
	if (!q || !q->w || !(x >= -1.f && x <= 1.f) || !(v - v == 0.f)) return 0.f;
	v -= std::floor(v);
	float y = (1.f - v) * q->h - 0.5f, u = (x * 0.5f + 0.5f) * q->w - 0.5f;
	int y0 = int(std::floor(y)), x0 = std::max(0, std::min(q->w - 1, int(std::floor(u)))), x1 = std::min(q->w - 1, x0 + 1);
	float fy = y - y0, fx = std::max(0.f, u - x0);
	int a = (y0 + q->h) % q->h, b = (y0 + 1) % q->h;
	return (q->at(x0, a) * (1 - fx) + q->at(x1, a) * fx) * (1 - fy) + (q->at(x0, b) * (1 - fx) + q->at(x1, b) * fx) * fy;
}

/** One set of controls, eight kinds of spectrum. The output is centred on 0 Hz. */
struct FieldOsc {
	enum Mode { COMB, SWARM, CHIRP, ENDLESS, MOIRE, CFM, FORMULA, NOISE, MODES };
	static const int MAX_LINES = 512, BLOCK = 64;

	// controls
	Mode mode = COMB;
	float width = 20000.f, spacing = 261.6f, rate = 0.f, shape = 0.f;  // Hz, Hz, Hz (signed), 0..1
	float center = 0.f;   // only to mute lines which would fold over the edge of the band
	const Picture* picture = nullptr;
	const Formula* formula = nullptr;
	float knobB = 0.f;    // RATE as a plain -1..1 value
	double clock = 0.0;   // t
	float lineX[MAX_LINES], lineN[MAX_LINES], lineF[MAX_LINES], bent[MAX_LINES];
	std::vector<float> scratch;

	// line bank: every mode only decides where the lines are and how loud
	double phase[MAX_LINES];
	float freq[MAX_LINES], amp[MAX_LINES], ampNow[MAX_LINES], offset[MAX_LINES];
	float pi[MAX_LINES], pq[MAX_LINES], ri[MAX_LINES], rq[MAX_LINES], da[MAX_LINES];
	float pos[MAX_LINES], vel[MAX_LINES], weight[MAX_LINES];
	float outI[BLOCK], outQ[BLOCK];
	int at = 0, len = 0, active = 0;
	Mode lastMode = MODES;
	double travel = 0.0, lfo = 0.0;
	Quad modulator;
	Rng rng;
	Lowpass<4> noiseLp;
	float noiseWidth = 0.f, noiseFs = 0.f, grain = 1.f, grainTarget = 1.f;
	double grainPhase = 0.0;
	int shownLines = 0;

	FieldOsc() : scratch(Formula::DEPTH * Formula::MAX) { scatter(rng.s); }
	void scatter(uint32_t seed) {
		rng.s = seed;
		for (int n = 0; n < MAX_LINES; n++) {
			pos[n] = rng.bi(); vel[n] = 0.f; weight[n] = 0.3f + 0.7f * rng.uni();
			ampNow[n] = amp[n] = freq[n] = offset[n] = 0.f;
			phase[n] = 0.0;
		}
	}
	void sync() {
		travel = lfo = grainPhase = clock = 0.0;
		modulator.phase = 0.0;
		for (int n = 0; n < MAX_LINES; n++) { phase[n] = coherent(mode) ? 0.0 : rng.uni(); offset[n] = 0.f; }
		at = len;
	}
	static bool coherent(Mode m) { return m == COMB; }

	Cx step(double fs) {
		if (at >= len) { render(fs); at = 0; }
		Cx r(outI[at], outQ[at]);
		at++;
		return r;
	}

	void render(double fs) {
		if (mode != lastMode) {
			lastMode = mode;
			sync();
			for (int n = 0; n < MAX_LINES; n++) ampNow[n] = 0.f;
			active = 0;
		}
		len = (mode == CHIRP) ? 16 : BLOCK;
		double dt = len / fs;
		if (mode == CFM) { renderCfm(fs); return; }
		if (mode == NOISE) { renderNoise(fs); return; }

		int lines = 0;
		float gain = 0.f;  // 0 = normalize total power
		switch (mode) {
			case COMB: lines = layComb(dt); break;
			case SWARM: lines = laySwarm(dt); break;
			case CHIRP: lines = layChirp(dt); break;
			case ENDLESS: lines = layEndless(dt); break;
			case MOIRE: lines = layMoire(dt); break;
			default: lines = layFormula(dt); gain = 0.7f / std::sqrt(float(lines)); break;
		}
		shownLines = lines;
		float limit = float(0.49 * fs), sum = 0.f;
		for (int n = 0; n < lines; n++) {
			if (std::fabs(freq[n] + center) > limit || std::fabs(freq[n]) > limit) amp[n] = 0.f;
			sum += amp[n] * amp[n];
		}
		if (gain == 0.f) gain = 0.35f / std::sqrt(std::max(sum, 0.25f));
		for (int n = 0; n < lines; n++) amp[n] *= gain;
		for (int n = lines; n < active; n++) amp[n] = 0.f;  // fade out lines that just vanished
		int count = std::max(lines, active);
		active = lines;

		float inv = 1.f / len, turns = float(1.0 / fs);
		for (int n = 0; n < count; n++) {
			double p = phase[n] + offset[n];
			float t = float(p - std::floor(p + 0.5));
			fastCis(t, pi[n], pq[n]);
			fastCis(freq[n] * turns, ri[n], rq[n]);
			da[n] = (amp[n] - ampNow[n]) * inv;
		}
		for (int k = 0; k < len; k++) {
			float si = 0.f, sq = 0.f;
			for (int n = 0; n < count; n++) {
				ampNow[n] += da[n];
				si += ampNow[n] * pi[n];
				sq += ampNow[n] * pq[n];
				float a = pi[n] * ri[n] - pq[n] * rq[n];
				pq[n] = pi[n] * rq[n] + pq[n] * ri[n];
				pi[n] = a;
			}
			outI[k] = si;
			outQ[k] = sq;
		}
		for (int n = 0; n < count; n++) {
			ampNow[n] = amp[n];
			phase[n] += freq[n] * dt;
			phase[n] -= std::floor(phase[n]);
		}
	}

	static float edge(float u) { return smooth01((1.f - std::fabs(u)) / 0.12f); }

	// RATE stretches the comb (harmonics become inharmonic), SHAPE disperses phases (pulses become sweeps)
	int layComb(double dt) {
		int K = std::max(0, std::min((MAX_LINES - 2) / 2, int(0.5f * width / spacing)));
		float k1 = std::max(1, K);
		bool pure = std::fabs(rate) < 1e-3f;
		// a line keeps its slot when K changes: 0, +1, -1, +2, -2 ...
		int lines = 2 * K + 1;
		for (int n = 0; n < MAX_LINES; n++) {
			float k = (n & 1) ? float((n + 1) / 2) : -float(n / 2);
			float extra = pure ? 0.f : float(rate * 0.05 * k * std::fabs(k) / k1 * spacing);
			freq[n] = k * spacing + extra;
			offset[n] = 0.25f * shape * k * k / k1;
			amp[n] = edge(k * spacing / (0.5f * width) * 0.98f);
			if (n >= lines) { phase[n] += freq[n] * dt; phase[n] -= std::floor(phase[n]); }
		}
		if (K == 0) amp[0] = 1.f;
		if (pure) {  // pull lines back into a true harmonic series
			double base = phase[1];
			for (int n = 0; n < lines; n++) {
				double k = (n & 1) ? (n + 1) / 2 : -(n / 2);
				double e = phase[n] - k * base;
				e -= std::floor(e + 0.5);
				phase[n] -= e * std::min(1.0, dt * 8.0);
			}
		}
		return lines;
	}
	// RATE = how fast lines wander, SHAPE = how strongly they flock together
	int laySwarm(double dt) {
		int lines = std::max(1, std::min(256, int(width / spacing)));
		float speed = std::fabs(rate), d = float(dt);
		lfo += dt * speed * 0.1;
		float kick = std::sqrt(d * speed) * 1.2f, drag = std::exp(-d * (1.f + 2.f * speed));
		for (int n = 0; n < lines; n++) {
			float home = 0.8f * float(std::sin(2 * PI * (lfo * (1 + (n % 5) * 0.37) + (n % 5) * 0.21)));
			vel[n] = vel[n] * drag + rng.bi() * kick + (home - pos[n]) * shape * shape * 30.f * speed * d;
			pos[n] += vel[n] * d;
			if (pos[n] > 1.f) { pos[n] = 1.f; vel[n] = -std::fabs(vel[n]); }
			if (pos[n] < -1.f) { pos[n] = -1.f; vel[n] = std::fabs(vel[n]); }
			freq[n] = pos[n] * 0.5f * width;
			offset[n] = 0.f;
			amp[n] = weight[n];
		}
		return lines;
	}
	// RATE = sweeps per second and direction, SHAPE bends straight lines into S-curves
	int layChirp(double dt) {
		int lines = std::max(1, std::min(32, int(width / spacing + 0.5f)));
		travel += rate * dt;
		travel -= std::floor(travel);
		double mid = travel - 0.5 * rate * dt;
		for (int n = 0; n < lines; n++) {
			double p = mid + double(n) / lines;
			p -= std::floor(p);
			amp[n] = smooth01(float(std::min(p, 1.0 - p)) * 25.f);
			p -= shape * 0.95 * std::sin(2 * PI * p) / (2 * PI);
			freq[n] = float(p - 0.5) * width;
			offset[n] = 0.f;
		}
		return lines;
	}
	// Shepard glide of the whole band: RATE = steps per second, SHAPE = linear to octave-like spacing
	int layEndless(double dt) {
		int lines = std::max(2, std::min(MAX_LINES, int(width / spacing + 0.5f)));
		travel += rate * dt / lines;
		travel -= std::floor(travel);
		float s = 6.f * shape, den = (s > 0.01f) ? 1.f / (std::exp2(s) - 1.f) : 0.f;
		for (int n = 0; n < lines; n++) {
			double p = travel + double(n) / lines;
			float u = float(p - std::floor(p));
			float c = std::sin(float(PI) * u);
			amp[n] = c * c;
			float v = (s > 0.01f) ? (std::exp2(s * u) - 1.f) * den : u;
			freq[n] = (v - 0.5f) * width;
			offset[n] = 0.f;
		}
		return lines;
	}
	// Two gratings: SHAPE = difference of spacing (up to 20%), RATE = the second one slides
	int layMoire(double dt) {
		int half = std::max(2, std::min(MAX_LINES / 2, int(width / spacing + 0.5f)));
		float ratio = 1.f + 0.2f * shape;
		int other = std::max(1, int(half / ratio + 0.5f));
		travel += rate * dt / other;
		travel -= std::floor(travel);
		for (int n = 0; n < half; n++) {
			float u = (n + 0.5f) / half * 2.f - 1.f;
			freq[2 * n] = u * 0.5f * width;
			amp[2 * n] = edge(u);
			double p = travel + (n + 0.5) / other;
			float v = float(p - std::floor(p)) * 2.f - 1.f;
			freq[2 * n + 1] = v * 0.5f * width;
			amp[2 * n + 1] = (n < other) ? edge(v) : 0.f;
			offset[2 * n] = offset[2 * n + 1] = 0.f;
		}
		return 2 * half;
	}
	// Loudness (and place) of every line comes from the text the player typed.
	// a = SHAPE 0..1, b = RATE -1..1, p = RATE collected over time, t = seconds
	int layFormula(double dt) {
		int lines = std::max(2, std::min(MAX_LINES, int(width / spacing + 0.5f)));
		clock += dt;
		travel += rate * dt;
		if (std::fabs(travel) > 1e5) travel = 0.0;
		for (int n = 0; n < lines; n++) {
			lineX[n] = (n + 0.5f) / lines * 2.f - 1.f;
			lineN[n] = float(n);
			lineF[n] = (center + lineX[n] * 0.5f * width) * 0.001f;
			offset[n] = 0.f;
			amp[n] = 0.f;
			bent[n] = 0.f;
		}
		if (formula) {
			Formula::Frame f;
			f.scalar[Formula::T] = float(clock);
			f.scalar[Formula::A] = shape;
			f.scalar[Formula::B] = knobB;
			f.scalar[Formula::P] = float(travel);
			f.scalar[Formula::Y] = float(2.0 * (travel - std::floor(travel)) - 1.0);
			f.scalar[Formula::COUNT] = float(lines);
			f.scalar[Formula::X] = f.scalar[Formula::N] = f.scalar[Formula::F] = 0.f;
			f.x = lineX; f.n = lineN; f.f = lineF;
			f.picture = picture;
			if (!formula->loud.empty()) Formula::run(formula->loud, f, lines, scratch.data(), amp);
			if (!formula->bend.empty()) Formula::run(formula->bend, f, lines, scratch.data(), bent);
		}
		for (int n = 0; n < lines; n++) {
			float v = amp[n], u = bent[n];
			amp[n] = std::isfinite(v) ? std::max(0.f, std::min(1.f, v)) : 0.f;
			u = std::isfinite(u) ? std::max(-3.f, std::min(3.f, u)) : 0.f;
			freq[n] = (lineX[n] + u) * 0.5f * width;
		}
		return lines;
	}
	// STEP = modulator, WIDTH = deviation, SHAPE removes one side of the sidebands
	// (upper side stays for RATE >= 0, lower for RATE < 0), RATE = slow breathing of the index
	void renderCfm(double fs) {
		shownLines = 1;
		lfo += std::fabs(rate) * len / fs;
		lfo -= std::floor(lfo);
		float beta = 0.5f * width / spacing;
		if (rate != 0.f) beta *= 0.5f + 0.5f * float(std::cos(2 * PI * lfo));
		float a = beta * shape, side = (rate < 0.f) ? -1.f : 1.f;
		float g = 0.35f * std::pow(1.f + 4.f * float(PI) * a, 0.25f);
		for (int k = 0; k < len; k++) {
			Cx m = modulator.step(spacing, fs);
			float e = g * std::exp(a * (m.i - 1.f)), t = side * beta * m.q;
			outI[k] = e * std::cos(t);
			outQ[k] = e * std::sin(t);
		}
	}
	// WIDTH = band, STEP = grains per second, SHAPE = from steady noise to rare sparks, RATE = sway
	void renderNoise(double fs) {
		shownLines = 1;
		if (std::fabs(width - noiseWidth) > 1e-3f * width || float(fs) != noiseFs) {
			noiseWidth = width; noiseFs = float(fs);
			noiseLp.set(0.5 * width, fs);
		}
		float g = 0.35f * std::sqrt(1.5f * std::max(1.f, float(0.9 * fs / width)));
		float fall = std::exp(-3.f * spacing / float(fs));
		for (int k = 0; k < len; k++) {
			grainPhase += spacing / fs;
			if (grainPhase >= 1.0) {
				grainPhase -= std::floor(grainPhase);
				if (rng.uni() > 0.97f * shape) grainTarget = 1.f;
			}
			grain += (grainTarget - grain) * 0.05f;
			if (grain > 0.95f) grainTarget = 0.f;
			if (grainTarget == 0.f) grain = std::max(grain * fall, 0.f);
			float e = g * (1.f - shape + shape * 1.5f * grain);
			Cx w = noiseLp.step(Cx(rng.bi(), rng.bi()));
			outI[k] = e * w.i;
			outQ[k] = e * w.q;
		}
	}
	/** Extra shift of the centre asked for by the mode itself. */
	float sway(double fs) {
		if (mode != NOISE || rate == 0.f) return 0.f;
		travel += rate / fs;
		travel -= std::floor(travel);
		return 0.5f * width * float(std::sin(2 * PI * travel));
	}
};

/** One station: audio to AM / FM / USB / LSB around a carrier. */
struct Transmitter {
	double fs = 48000;
	float band = 5000.f;
	Lowpass<4> audioLp;
	Lowpass<8> side;
	Quad carrier, rot;
	void configure(float bandwidth, double sampleRate) {
		band = bandwidth; fs = sampleRate;
		audioLp.set(band, fs);
		side.set(0.5 * band, fs);
	}
	/** audio: +-1. mode as in Detector. depth 0..1. FM deviation at depth 1 equals the audio band. */
	Cx step(float audio, int mode, double freq, float depth) {
		if (mode == Detector::AM) {
			float a = audioLp.stepReal(audio) * depth;
			Cx c = carrier.step(freq, fs);
			float g = 0.5f * std::max(0.f, 1.f + a);
			return Cx(g * c.i, g * c.q);
		}
		if (mode == Detector::FM) {
			float a = audioLp.stepReal(audio) * depth;
			Cx c = carrier.step(freq + a * band, fs);
			return Cx(0.5f * c.i, 0.5f * c.q);
		}
		double c = (0.5 * band + 150.0) * (mode == Detector::USB ? 1.0 : -1.0);
		Cx r = rot.step(c, fs);
		Cx w = mul(side.step(mulConj(Cx(audio * depth, 0.f), r)), r);
		return mul(w, carrier.step(freq, fs));
	}
};

/** Measures the period of a clock. Smooths jitter, follows tempo changes at once, survives pauses. */
struct ClockFollower {
	double period = 0.0;      // seconds, 0 = not known yet
	double since = -1.0, mean = 0.0, odd = 0.0;
	int steady = 0;
	bool high = false;
	void reset() { *this = ClockFollower(); }
	static bool close(double a, double b) { return std::fabs(a - b) < 0.03 * b; }
	void step(float v, double dt) {
		if (since >= 0.0) since += dt;
		if (high) { if (v <= 0.1f) high = false; return; }
		if (v < 1.f) return;
		high = true;
		double d = since;
		since = 0.0;
		if (d < 0.0005) return;
		if (period <= 0.0) { period = mean = d; return; }
		if (close(d, mean)) {
			odd = 0.0;
			mean += 0.25 * (d - mean);
			if (++steady >= 8 || std::fabs(mean - period) > 0.003 * period) { period = mean; steady = 0; }
			return;
		}
		// a long gap may be a new tempo or just a pause: believe it when it repeats
		if (d > 1.9 * mean && !(odd > 0.0 && close(d, odd))) { odd = d; return; }
		period = mean = d;
		odd = 0.0;
		steady = 0;
	}
};

/** Delay times in clock beats. The knob's default position is one beat. */
struct Beats {
	static const int COUNT = 17;
	static const char* name(int n) {
		static const char* names[COUNT] = {"1/16", "1/12", "1/8", "1/6", "3/16", "1/4", "1/3", "3/8", "1/2", "5/8", "2/3", "3/4", "1", "3/2", "2", "3", "4"};
		return names[n];
	}
	static double value(int n) {
		static const double v[COUNT] = {1. / 16, 1. / 12, 1. / 8, 1. / 6, 3. / 16, 1. / 4, 1. / 3, 3. / 8, 1. / 2, 5. / 8, 2. / 3, 3. / 4, 1, 1.5, 2, 3, 4};
		return v[n];
	}
	/** place 0..1 on the knob, steps from CV */
	static int pick(float place, float steps) { return std::max(0, std::min(COUNT - 1, int(std::floor(place * (COUNT - 1) + steps + 0.5f)))); }
};

/** Echo in which every repeat is also shifted in frequency. */
struct Spiral {
	std::vector<Cx> mem;
	size_t mask = 0, pos = 0;
	double fs = 0;
	Quad lo;
	Lowpass<4> band;
	int delayA = 1000, delayB = 1000;
	float fade = 1.f, env = 0.f, attack = 0.f, release = 0.f;
	bool wrap = false;
	void configure(double sampleRate, double maxSeconds) {
		fs = sampleRate;
		size_t n = 1;
		while (n < size_t(maxSeconds * fs) + 64) n <<= 1;
		mem.assign(n, Cx());
		mask = n - 1;
		pos = 0;
		env = 0.f;
		attack = float(1.0 - std::exp(-1.0 / (0.002 * fs)));
		release = float(1.0 - std::exp(-1.0 / (0.3 * fs)));
		band.set(0.43 * fs, fs);
	}
	Cx step(Cx in, double seconds, double shift, float feedback, float mix) {
		// whole-sample delays only, crossfaded: interpolation would dull the edges of the band
		int want = std::max(1, std::min(int(mask) - 1, int(seconds * fs + 0.5)));
		if (fade >= 1.f) {
			delayA = delayB;
			if (std::abs(want - delayB) > std::max(1, delayB / 2000)) { delayB = want; fade = 0.f; }
		}
		fade = std::min(1.f, fade + float(1.0 / (0.02 * fs)));
		Cx a = mem[(pos - delayA) & mask], b = mem[(pos - delayB) & mask];
		Cx d(a.i + fade * (b.i - a.i), a.q + fade * (b.q - a.q));
		d = mul(d, lo.step(shift, fs));
		if (!wrap) d = band.step(d);
		Cx w(in.i + feedback * d.i, in.q + feedback * d.q);
		float m = std::sqrt(w.i * w.i + w.q * w.q);
		// Feedback above 100% must howl inside the scale. A slow gain does it: clipping every sample
		// would smear intermodulation over the whole ether. The hard stop is only for sudden jumps.
		env += (m - env) * (m > env ? attack : release);
		float g = std::min(1.f, 0.7f / std::max(env, 1e-6f));
		if (m * g > 1.2f) g = 1.2f / m;
		w.i *= g;
		w.q *= g;
		mem[pos] = w;
		pos = (pos + 1) & mask;
		return Cx(in.i * (1.f - mix) + d.i * mix, in.q * (1.f - mix) + d.q * mix);
	}
};

}}  // namespace iq::baseband
